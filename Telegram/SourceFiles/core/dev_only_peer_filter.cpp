/*
This file is part of Telegram Desktop,
the official desktop application for the Telegram messaging service.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#include "core/dev_only_peer_filter.h"

#ifdef _DEBUG

#include "base/debug_log.h"

#include <atomic>
#include <cstdlib>

namespace Core {
namespace {

constexpr auto kUninitializedPeerValue = ~uint64(0);

std::atomic<uint64> GlobalAllowedPeerValue{ kUninitializedPeerValue };

[[nodiscard]] uint64 ResolveFromEnv(bool *hadNonEmptyInvalid = nullptr) {
	if (hadNonEmptyInvalid) {
		*hadNonEmptyInvalid = false;
	}
	const auto raw = std::getenv(kDevOnlyPeerEnvVar);
	if (!raw || !*raw) {
		return 0;
	}
	const auto parsed = ParseDevOnlyPeerId(std::string_view(raw));
	if (!parsed) {
		if (hadNonEmptyInvalid) {
			*hadNonEmptyInvalid = true;
		}
		return 0;
	}
	return parsed->value;
}

[[nodiscard]] uint64 LoadAllowedPeerValue() {
	auto value = GlobalAllowedPeerValue.load(std::memory_order_acquire);
	if (value == kUninitializedPeerValue) {
		value = ResolveFromEnv();
		auto expected = kUninitializedPeerValue;
		if (!GlobalAllowedPeerValue.compare_exchange_strong(
				expected,
				value,
				std::memory_order_acq_rel,
				std::memory_order_acquire)) {
			value = expected;
		}
	}
	return value;
}

} // namespace

std::optional<PeerId> ParseDevOnlyPeerId(std::string_view raw) {
	if (raw.empty() || raw.front() == '0') {
		return std::nullopt;
	}
	constexpr auto kMaxBareId = PeerId::kChatTypeMask;
	auto parsed = uint64(0);
	for (const auto ch : raw) {
		if (ch < '0' || ch > '9') {
			return std::nullopt;
		}
		const auto digit = uint64(ch - '0');
		if (parsed > (kMaxBareId - digit) / 10) {
			return std::nullopt;
		}
		parsed = parsed * 10 + digit;
	}
	if (parsed == 0) {
		return std::nullopt;
	}
	return peerFromUser(UserId(parsed));
}

bool IsDevOnlyPeerActive() {
	return LoadAllowedPeerValue() != 0;
}

PeerId AllowedPeerId() {
	const auto value = LoadAllowedPeerValue();
	return value ? PeerId(PeerIdHelper(value)) : PeerId(0);
}

bool IsPeerAllowed(PeerId peerId) {
	const auto allowed = LoadAllowedPeerValue();
	return !allowed || (peerId.value == allowed);
}

void ReloadDevOnlyPeerFilter() {
	GlobalAllowedPeerValue.store(
		ResolveFromEnv(),
		std::memory_order_release);
}

void LogDevOnlyPeerStartupStatus() {
	auto hadNonEmptyInvalid = false;
	const auto value = ResolveFromEnv(&hadNonEmptyInvalid);
	GlobalAllowedPeerValue.store(value, std::memory_order_release);
	if (value != 0) {
		LOG(("[DevOnlyPeer] active "
			"(single-peer whitelist mode enabled; peer id redacted)"));
	} else if (hadNonEmptyInvalid) {
		LOG(("[DevOnlyPeer] inactive "
			"(invalid ANVA_DEV_ONLY_PEER_ID ignored)"));
	}
}

void LogDevOnlyPeerBlocked(const char *surface) {
	DEBUG_LOG(("[DevOnlyPeer] blocked non-whitelisted peer on %1")
		.arg(QLatin1String(surface ? surface : "unknown")));
}

} // namespace Core

#endif // _DEBUG
