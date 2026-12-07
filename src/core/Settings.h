#pragma once

#include "core/Limits.h"

#include <atomic>
#include <cstdint>
#include <vector>

namespace optipiston::core {

// Behavior when a block is pushed again before its earlier push finishes.
enum class RepushMode : uint8_t {
    InterruptBatch, // end the entire earlier push and start the new one immediately
    InterruptBlock, // end only the re-pushed block's earlier animation
    Diagonal        // blend both pushes simultaneously
};

// Synchronization mode for falling block entities.
enum class FallingBlockMode : uint8_t {
    Auto,   // smooth client prediction at 1x and visual-clock sync under world speed
    Server, // server-authoritative falling block interpolation in local worlds
    Off     // leave falling blocks completely untouched
};

// Values the render and tick hooks read; written by commands and the external API.
struct PistonSettings {
    std::atomic_bool        enabled{true};
    std::atomic<float>      duration{4.0f};
    std::atomic<RepushMode> repush{RepushMode::InterruptBatch};
    // A pushed block is lit like the landed one, and blocks and gives light like the block it carries.
    std::atomic_bool lighting{true};
    // Max distance from the player in blocks; 0 disables the distance limit.
    std::atomic<int> range{DefaultPistonRange};
    // Smooth entities pushed by pistons to match piston animation.
    std::atomic_bool pushEntities{true};
};

[[nodiscard]] PistonSettings& pistonSettings() noexcept;

// Requested singleplayer world speed; applied only while the world qualifies.
struct WorldSpeedSettings {
    std::atomic<float>            requested{1.0f};
    std::atomic_bool              paused{false};
    std::atomic_bool              keepPlayerSpeed{true};
    std::atomic_bool              syncEntities{true};
    std::atomic<FallingBlockMode> fallingBlocks{FallingBlockMode::Auto};
    std::atomic_bool              audio{true};
    std::atomic_bool              particles{true};
    // Speed actually in effect this frame; 1 whenever the world does not qualify.
    std::atomic<float> applied{1.0f};
};

[[nodiscard]] WorldSpeedSettings& worldSpeedSettings() noexcept;

// Next preset strictly above `current`, or the largest one.
[[nodiscard]] float nextPreset(std::vector<float> const& presets, float current) noexcept;

// Next preset strictly below `current`, or the smallest one.
[[nodiscard]] float previousPreset(std::vector<float> const& presets, float current) noexcept;

} // namespace optipiston::core
