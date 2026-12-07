#pragma once

#include "core/Clock.h"
#include "core/EntityMovement.h"

#include <optional>

class Level;

// Implemented by each src/platform/mcXXXX adapter.

namespace optipiston::platform {

[[nodiscard]] bool hookPistonRender(bool enable);

// Timer, particle and audio hooks for singleplayer world speed.
[[nodiscard]] bool hookWorldSpeed(bool enable);

// Re-evaluates whether the current world may be sped up; call once per client tick.
void refreshWorldSpeed();

// I18n key for why world speed is not applied, or nullptr if it is.
[[nodiscard]] char const* worldSpeedBlocker();

// Visual tick for the local world, independent of client movement detachment and world pause.
[[nodiscard]] core::ClockSample worldVisualClock(::Level const& level);

// Visual time (tick - 1 + partial) when the world visual clock is detached from client ticks.
[[nodiscard]] std::optional<double> latestDetachedVisualTime();

[[nodiscard]] bool isLocalServerTicking() noexcept;

[[nodiscard]] bool                                  hookEntityMovement(bool enable);
[[nodiscard]] bool                                  isEntityMovementHooked() noexcept;
void                                                onEntityMovementConfigChanged();
void                                                onWorldSpeedConfigChanged();
[[nodiscard]] std::optional<core::ClockSample>      pistonVisualClock();
[[nodiscard]] std::optional<float>                  fallingBlockVisualAlpha(::Level const& level, float nativeAlpha);
[[nodiscard]] std::optional<core::PistonMotionInfo> queryPistonMotion(core::BlockPos3i const& pistonPos);

} // namespace optipiston::platform
