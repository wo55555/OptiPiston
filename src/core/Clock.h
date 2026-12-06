#pragma once

#include <cstdint>
#include <optional>

namespace optipiston::core {

// Tick source for piston visuals at one instant.
struct ClockSample {
    int64_t  tick{};
    uint64_t epoch{};
    bool     external{};
    // Frame fraction from the clock owner; replaces the native render alpha when set.
    std::optional<float> partial;
};

// Samples Playback's replay clock via playback-sdk while a replay session is active.
[[nodiscard]] std::optional<ClockSample> samplePlaybackClock() noexcept;

// True while Playback drives the simulation clock (active replay or export).
[[nodiscard]] bool isPlaybackClockActive() noexcept;

// Visual tick clock used while the client simulation timer is paused or stays unscaled.
class WorldVisualClock {
public:
    [[nodiscard]] std::optional<float> advance(int64_t tick, bool detached, float alpha, double delta) noexcept;
    [[nodiscard]] ClockSample          sample(int64_t tick) const noexcept;

private:
    int64_t                mOffset{};
    std::optional<int64_t> mTick;
    double                 mPartial{};
};

// Detects when timings recorded on the previous clock no longer mean anything.
class ClockTracker {
public:
    // True if the source or epoch changed, or the tick went backwards since the last call.
    [[nodiscard]] bool invalidated(ClockSample const& sample) noexcept;
    void               reset() noexcept;
    // Returns false if this tick was already seen.
    [[nodiscard]] bool advance(int64_t tick) noexcept;

private:
    std::optional<ClockSample> mLast;
    std::optional<int64_t>     mLastSweep;
};

} // namespace optipiston::core
