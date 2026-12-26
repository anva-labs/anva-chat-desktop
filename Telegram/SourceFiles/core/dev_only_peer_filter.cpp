/*
This file is part of Telegram Desktop,
the official desktop application for the Telegram messaging service.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#include "core/dev_only_peer_filter.h"

#ifdef _DEBUG

#include "base/debug_log.h"

#include <cstdlib>

namespace Core {
namespace {

struct Config {
	PeerId allowed = PeerId(0);
	bool hadNonEmptyInvalid = false;
};

[[nodiscard]] const Config &CachedConfig() {
	static const auto kConfig = [] {
		auto result = Config();
		const auto raw = std::getenv(kDevOnlyPeerEnvVar);
		if (!raw || !*raw) {
			return result;
		}
		if (const auto parsed = ParseDevOnlyPeerId(std::string_view(raw))) {
			result.allowed = *parsed;
		} else {
			result.hadNonEmptyInvalid = true;
		}
		return result;
	}();
	return kConfig;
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
	return CachedConfig().allowed != PeerId(0);
}

PeerId AllowedPeerId() {
	return CachedConfig().allowed;
}

bool IsPeerAllowed(PeerId peerId) {
	const auto allowed = CachedConfig().allowed;
	return !allowed || (peerId == allowed);
}

void LogDevOnlyPeerStartupStatus() {
	const auto &config = CachedConfig();
	if (config.allowed != PeerId(0)) {
		LOG(("[DevOnlyPeer] active "
			"(single-peer whitelist mode enabled; peer id redacted)"));
	} else if (config.hadNonEmptyInvalid) {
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
