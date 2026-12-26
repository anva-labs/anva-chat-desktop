/*
This file is part of Telegram Desktop,
the official desktop application for the Telegram messaging service.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#include "core/dev_only_peer_filter.h"

#ifdef _DEBUG
#include <QtCore/QProcess>
#include <QtCore/QProcessEnvironment>
#endif // _DEBUG

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <initializer_list>
#include <string>

namespace {

struct Check {
	const char *name = nullptr;
	std::string (*run)(const char *argv0) = nullptr;
};

[[nodiscard]] std::string Expect(bool condition, const char *failure) {
	return condition ? std::string() : std::string(failure);
}

[[nodiscard]] std::string Failures(std::initializer_list<std::string> items) {
	auto joined = std::string();
	for (const auto &item : items) {
		if (!item.empty()) {
			if (!joined.empty()) {
				joined += "; ";
			}
			joined += item;
		}
	}
	return joined;
}

#ifdef _DEBUG

[[nodiscard]] std::string RunChildCase(
		const char *argv0,
		const char *caseName,
		const char *envValue) {
	auto env = QProcessEnvironment::systemEnvironment();
	const auto key = QString::fromLatin1(Core::kDevOnlyPeerEnvVar);
	if (envValue) {
		env.insert(key, QString::fromLatin1(envValue));
	} else {
		env.remove(key);
	}
	QProcess process;
	process.setProcessEnvironment(env);
	process.start(
		QString::fromLocal8Bit(argv0),
		{ QString::fromLatin1("--child-case"), QString::fromLatin1(caseName) });
	if (!process.waitForFinished(10000)) {
		process.kill();
		return std::string("child timed out: ") + caseName;
	}
	if (process.exitStatus() != QProcess::NormalExit
		|| process.exitCode() != 0) {
		const auto err = process.readAllStandardError().trimmed();
		return std::string("child failed (") + caseName + "): "
			+ err.toStdString();
	}
	return {};
}

[[nodiscard]] std::string VerifyChildCase(const char *caseName) {
	constexpr auto kAllowedRaw = BareId(123456789);
	constexpr auto kOtherRaw = BareId(987654321);
	const auto allowedUser = peerFromUser(UserId(kAllowedRaw));
	const auto otherUser = peerFromUser(UserId(kOtherRaw));
	const auto sameBareChat = peerFromChat(ChatId(kAllowedRaw));
	const auto sameBareChannel = peerFromChannel(ChannelId(kAllowedRaw));

	if (std::strcmp(caseName, "env_unset") == 0
		|| std::strcmp(caseName, "env_empty") == 0
		|| std::strcmp(caseName, "env_invalid") == 0) {
		return Failures({
			Expect(!Core::IsDevOnlyPeerActive(), "env must be inactive"),
			Expect(Core::AllowedPeerId() == PeerId(0), "AllowedPeerId != 0"),
			Expect(Core::IsPeerAllowed(allowedUser), "must allow user"),
			Expect(Core::IsPeerAllowed(otherUser), "must allow other user"),
			Expect(Core::IsPeerAllowed(sameBareChat), "must allow chat"),
			Expect(Core::IsPeerAllowed(sameBareChannel), "must allow channel"),
			Expect(Core::IsPeerAllowed(PeerId(0)), "must allow PeerId(0)"),
		});
	}
	if (std::strcmp(caseName, "env_valid") == 0) {
		return Failures({
			Expect(Core::IsDevOnlyPeerActive(), "valid env must be active"),
			Expect(
				Core::AllowedPeerId() == allowedUser,
				"AllowedPeerId mismatch"),
			Expect(
				Core::IsPeerAllowed(allowedUser),
				"whitelisted user/bot peer must be allowed"),
			Expect(
				!Core::IsPeerAllowed(otherUser),
				"other user/bot peer must be rejected"),
			Expect(
				!Core::IsPeerAllowed(sameBareChat),
				"chat peer with same bare id must be rejected"),
			Expect(
				!Core::IsPeerAllowed(sameBareChannel),
				"channel peer with same bare id must be rejected"),
			Expect(
				!Core::IsPeerAllowed(PeerId(0)),
				"zero PeerId must be rejected while active"),
		});
	}
	return std::string("unknown child case: ") + caseName;
}

[[nodiscard]] std::string CheckParseValidIds(const char *) {
	const auto basic = Core::ParseDevOnlyPeerId("123456789");
	const auto minId = Core::ParseDevOnlyPeerId("1");
	const auto maxId = Core::ParseDevOnlyPeerId("281474976710655"); // 2^48 - 1
	return Failures({
		Expect(
			basic.has_value()
				&& *basic == peerFromUser(UserId(123456789))
				&& peerIsUser(*basic),
			"expected 123456789 to parse as UserId PeerId"),
		Expect(
			minId.has_value() && *minId == peerFromUser(UserId(1)),
			"expected 1 to parse as UserId(1)"),
		Expect(
			maxId.has_value()
				&& *maxId == peerFromUser(UserId(PeerId::kChatTypeMask))
				&& peerIsUser(*maxId),
			"expected max 48-bit id to parse as UserId"),
	});
}

[[nodiscard]] std::string CheckParseInvalidIds(const char *) {
	const char *invalid[] = {
		"",
		"0",
		"00",
		"0123456789",
		"-1",
		"-123456789",
		"+123456789",
		" 123456789",
		"123456789 ",
		"123abc",
		"abc",
		"0x123",
		"123.45",
		"281474976710656", // 2^48 (overflows 48-bit user id mask)
		"99999999999999999999999999999",
	};
	for (const auto *raw : invalid) {
		if (Core::ParseDevOnlyPeerId(raw).has_value()) {
			return std::string("expected invalid value to be rejected: ")
				+ raw;
		}
	}
	return {};
}

[[nodiscard]] std::string CheckUnsetAndInvalidEnvInactive(const char *argv0) {
	return Failures({
		RunChildCase(argv0, "env_unset", nullptr),
		RunChildCase(argv0, "env_empty", ""),
		RunChildCase(argv0, "env_invalid", "-42"),
	});
}

[[nodiscard]] std::string CheckActiveWhitelistFiltering(const char *argv0) {
	return RunChildCase(argv0, "env_valid", "123456789");
}

#else // _DEBUG

void SetEnv(const char *name, const char *value) {
#ifdef Q_OS_WIN
	_putenv_s(name, value ? value : "");
#else
	if (value) {
		setenv(name, value, 1);
	} else {
		unsetenv(name);
	}
#endif
}

[[nodiscard]] std::string CheckReleaseNoOp(const char *) {
	SetEnv(Core::kDevOnlyPeerEnvVar, "123456789");
	Core::LogDevOnlyPeerStartupStatus();
	Core::LogDevOnlyPeerBlocked("release_check");
	const auto result = Failures({
		Expect(
			!Core::ParseDevOnlyPeerId("123456789").has_value(),
			"Release ParseDevOnlyPeerId must return nullopt"),
		Expect(
			!Core::IsDevOnlyPeerActive(),
			"Release IsDevOnlyPeerActive must always be false"),
		Expect(
			Core::AllowedPeerId() == PeerId(0),
			"Release AllowedPeerId must always be 0"),
		Expect(
			Core::IsPeerAllowed(peerFromUser(UserId(123456789))),
			"Release IsPeerAllowed must allow user"),
		Expect(
			Core::IsPeerAllowed(peerFromUser(UserId(987654321))),
			"Release IsPeerAllowed must allow other user"),
		Expect(
			Core::IsPeerAllowed(peerFromChat(ChatId(123456789))),
			"Release IsPeerAllowed must allow chat"),
		Expect(
			Core::IsPeerAllowed(peerFromChannel(ChannelId(123456789))),
			"Release IsPeerAllowed must allow channel"),
		Expect(
			Core::IsPeerAllowed(PeerId(0)),
			"Release IsPeerAllowed must allow PeerId(0)"),
	});
	SetEnv(Core::kDevOnlyPeerEnvVar, nullptr);
	return result;
}

#endif // _DEBUG

} // namespace

int main(int argc, char **argv) {
#ifdef _DEBUG
	if (argc == 3 && std::strcmp(argv[1], "--child-case") == 0) {
		const auto failure = VerifyChildCase(argv[2]);
		if (!failure.empty()) {
			std::fprintf(stderr, "%s\n", failure.c_str());
			return 1;
		}
		return 0;
	}
#endif // _DEBUG

	const Check checks[] = {
#ifdef _DEBUG
		{ "parse_valid_ids", &CheckParseValidIds },
		{ "parse_invalid_ids", &CheckParseInvalidIds },
		{ "unset_and_invalid_env_inactive", &CheckUnsetAndInvalidEnvInactive },
		{ "active_whitelist_filtering", &CheckActiveWhitelistFiltering },
#else // _DEBUG
		{ "release_noop", &CheckReleaseNoOp },
#endif // _DEBUG
	};

	auto failed = 0;
	for (const auto &check : checks) {
		const auto failure = check.run(argc > 0 ? argv[0] : "");
		if (failure.empty()) {
			std::printf("[PASS] %s\n", check.name);
		} else {
			std::fprintf(stderr, "[FAIL] %s: %s\n", check.name, failure.c_str());
			++failed;
		}
	}
	return failed ? 1 : 0;
}
