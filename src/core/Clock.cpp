#include "core/Clock.h"

#include <playback_sdk.hpp>

namespace optipiston::core {

std::optional<ClockSample> samplePlaybackClock() noexcept {
    auto const state = playback::sdk::state();
    if (!state || !state->isReplaying()) return std::nullopt;
    std::optional<float> partial;
    if (state->hasTickAlpha() && state->tickAlpha >= 0.0f && state->tickAlpha <= 1.0f) {
        partial = state->tickAlpha;
    }
    return ClockSample{state->currentTick, state->seekGeneration, true, partial};
}

bool isPlaybackClockActive() noexcept {
    auto const state = playback::sdk::state();
    return state && (state->isReplaying() || state->isExporting());
}

std::optional<float> WorldVisualClock::advance(int64_t tick, bool detached, float alpha, double delta) noexcept {
    if (detached) {
        if (!mTick) {
            mTick    = tick - mOffset;
            mPartial = alpha;
        }
        mPartial         += delta;
        auto const whole  = static_cast<int64_t>(mPartial);
        *mTick           += whole;
        mPartial         -= static_cast<double>(whole);
    } else if (mTick) {
        mOffset = tick - *mTick;
        mTick.reset();
        return static_cast<float>(mPartial);
    }
    return std::nullopt;
}

ClockSample WorldVisualClock::sample(int64_t tick) const noexcept {
    return {
        mTick.value_or(tick - mOffset),
        0,
        false,
        mTick ? std::optional{static_cast<float>(mPartial)} : std::nullopt
    };
}

bool ClockTracker::invalidated(ClockSample const& sample) noexcept {
    bool const stale =
        mLast && (mLast->external != sample.external || mLast->epoch != sample.epoch || sample.tick < mLast->tick);
    mLast = sample;
    if (stale) mLastSweep.reset();
    return stale;
}

void ClockTracker::reset() noexcept {
    mLast.reset();
    mLastSweep.reset();
}

bool ClockTracker::advance(int64_t tick) noexcept {
    if (mLastSweep == tick) return false;
    mLastSweep = tick;
    return true;
}

} // namespace optipiston::core
