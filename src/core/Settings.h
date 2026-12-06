#pragma once

#include "core/Limits.h"

#include <atomic>
#include <cstdint>
#include <vector>

namespace optipiston::core {

// Path of a block pushed again before its earlier push finished.
enum class RedirectType : uint8_t {
    Diagonal, // both pushes play at once
    Corner    // the earlier push is interrupted and the new push starts immediately
};

// Scope of interruption when a block is pushed again mid-push in Corner mode.
enum class InterruptMode : uint8_t {
    Batch, // end the entire interrupted push (all moved blocks and the piston arm)
    Block  // end only the re-pushed block's earlier animation
};

// Client synchronization mode for falling block entities.
enum class SandSyncMode : uint8_t { Off, Predict, Server };

// Values the render and tick hooks read; written by commands and the external API.
struct PistonSettings {
    std::atomic_bool           enabled{true};
    std::atomic<float>         durationTicks{4.0f};
    std::atomic<RedirectType>  redirectType{RedirectType::Corner};
    std::atomic<InterruptMode> interruptMode{InterruptMode::Batch};
    // A pushed block is lit like the landed one, and blocks and gives light like the block it carries.
    std::atomic_bool movingBlockLighting{true};
    // Max distance from the player in blocks; 0 disables the distance limit.
    std::atomic<int> range{DefaultPistonRange};
};

[[nodiscard]] PistonSettings& pistonSettings() noexcept;

struct EntitySettings {
    std::atomic_bool          pistonPush{true};
    std::atomic_bool          worldSpeedSync{true};
    std::atomic<SandSyncMode> sandMode{SandSyncMode::Predict};
};

[[nodiscard]] EntitySettings& entitySettings() noexcept;

// Requested singleplayer world speed; applied only while the world qualifies.
struct WorldSpeedSettings {
    std::atomic<float> requested{1.0f};
    std::atomic_bool   paused{false};
    std::atomic_bool   audio{true};
    std::atomic_bool   particles{true};
    std::atomic_bool   normalMovement{true};
    // Speed actually in effect this frame; 1 whenever the world does not qualify.
    std::atomic<float> applied{1.0f};
};

[[nodiscard]] WorldSpeedSettings& worldSpeedSettings() noexcept;

// Next preset strictly above `current`, or the largest one.
[[nodiscard]] float nextPreset(std::vector<float> const& presets, float current) noexcept;

// Next preset strictly below `current`, or the smallest one.
[[nodiscard]] float previousPreset(std::vector<float> const& presets, float current) noexcept;

} // namespace optipiston::core
