/*
This file is part of Telegram Desktop,
the official desktop application for the Telegram messaging service.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#pragma once

#include "data/data_peer_id.h"

#include <optional>
#include <string_view>

namespace Core {

inline constexpr auto kDevOnlyPeerEnvVar = "ANVA_DEV_ONLY_PEER_ID";

#ifdef _DEBUG

[[nodiscard]] std::optional<PeerId> ParseDevOnlyPeerId(std::string_view raw);
[[nodiscard]] bool IsDevOnlyPeerActive();
[[nodiscard]] PeerId AllowedPeerId();
[[nodiscard]] bool IsPeerAllowed(PeerId peerId);
void ReloadDevOnlyPeerFilter();
void LogDevOnlyPeerStartupStatus();
void LogDevOnlyPeerBlocked(const char *surface);

#else // _DEBUG

[[nodiscard]] inline constexpr std::optional<PeerId> ParseDevOnlyPeerId(
		std::string_view) noexcept {
	return std::nullopt;
}

[[nodiscard]] inline constexpr bool IsDevOnlyPeerActive() noexcept {
	return false;
}

[[nodiscard]] inline constexpr PeerId AllowedPeerId() noexcept {
	return PeerId(0);
}

[[nodiscard]] inline constexpr bool IsPeerAllowed(PeerId) noexcept {
	return true;
}

inline void ReloadDevOnlyPeerFilter() noexcept {
}

inline void LogDevOnlyPeerStartupStatus() noexcept {
}

inline void LogDevOnlyPeerBlocked(const char *) noexcept {
}

#endif // _DEBUG

} // namespace Core
