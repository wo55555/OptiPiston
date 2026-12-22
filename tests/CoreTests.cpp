#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include <doctest/doctest.h>

#include "core/Clock.h"
#include "core/EntityMovement.h"
#include "core/Limits.h"
#include "core/Segment.h"
#include "core/Settings.h"

#include <playback_sdk.hpp>
#include <testing.hpp>

#include <algorithm>
#include <limits>
#include <optional>
#include <vector>

using namespace optipiston::core;

TEST_CASE("world visuals keep their own time while player movement is detached") {
    WorldVisualClock clock;
    clock.advance(100, true, 0.25f, 0.0);
    CHECK(clock.sample(140).tick == 100);
    REQUIRE(clock.sample(140).partial);
    CHECK(*clock.sample(140).partial == doctest::Approx(0.25));
    clock.advance(140, true, 0.0f, 0.5);
    clock.advance(160, true, 0.0f, 3.5);
    auto const held = clock.sample(160);
    CHECK(held.tick == 104);
    REQUIRE(held.partial);
    CHECK(*held.partial == 0.25f);
    auto const before = visualTime(held.tick, *held.partial);

    auto checkRejoin = [&](float alpha, int64_t carry) {
        clock.advance(160, false, alpha, 0.0);
        auto const resumed = clock.sample(160);
        CHECK_FALSE(resumed.partial);
        CHECK(resumed.tick == held.tick + carry);
        auto const after = visualTime(resumed.tick, alpha);
        CHECK(after >= before);
        CHECK(after < before + 1.0);
        if (alpha == *held.partial) CHECK(after == before);
        CHECK(clock.sample(161).tick == resumed.tick + 1);
        CHECK_FALSE(clock.sample(161).partial);
    };
    SUBCASE("native phase behind") { checkRejoin(0.0f, 1); }
    SUBCASE("native phase ahead") { checkRejoin(0.5f, 0); }
    SUBCASE("native phase equal") { checkRejoin(0.25f, 0); }
}

TEST_CASE("duration and speed clamp to their ranges") {
    CHECK(clampDuration(1.5f) == 2.0f);
    CHECK(clampDuration(2.5f) == 2.5f);
    CHECK(clampDuration(9.0f) == 4.0f);
    CHECK(clampDuration(std::numeric_limits<float>::quiet_NaN()) == 4.0f);
    CHECK(clampWorldSpeed(0.0f) == MinWorldSpeed);
    CHECK(clampWorldSpeed(0.01f) == doctest::Approx(0.01f));
    CHECK(clampWorldSpeed(100.0f) == doctest::Approx(100.0f));
    CHECK(clampWorldSpeed(1000.0f) == MaxWorldSpeed);
    CHECK(clampWorldSpeed(std::numeric_limits<float>::quiet_NaN()) == 1.0f);
    CHECK(clampPistonRange(-5) == MinPistonRange);
    CHECK(clampPistonRange(0) == 0);
    CHECK(clampPistonRange(64) == 64);
    CHECK(clampPistonRange(5000) == MaxPistonRange);
}

TEST_CASE("settings expose RepushMode and FallingBlockMode enumerators") {
    CHECK(RepushMode::InterruptBatch != RepushMode::InterruptBlock);
    CHECK(RepushMode::InterruptBlock != RepushMode::Diagonal);
    CHECK(FallingBlockMode::Auto != FallingBlockMode::Server);
    CHECK(FallingBlockMode::Server != FallingBlockMode::Off);
}

TEST_CASE("piston range check matches 3D block-center distance and treats 0 as unlimited") {
    CHECK(withinPistonRange(0.5, 64.5, 0.5, 1000, 64, 1000, 0));
    CHECK(withinPistonRange(0.5, 64.5, 0.5, 64, 64, 0, 64));
    CHECK_FALSE(withinPistonRange(0.5, 64.5, 0.5, 65, 64, 0, 64));
    CHECK(withinPistonRange(0.5, 64.5, 0.5, 3, 68, 0, 5));
    CHECK_FALSE(withinPistonRange(0.5, 64.5, 0.5, 4, 68, 0, 5));
    // Large coordinates must not lose precision or overflow squared distance.
    CHECK(withinPistonRange(10000000.5, 64.5, -10000000.5, 10000128, 64, -10000001, 128));
    CHECK_FALSE(withinPistonRange(10000000.5, 64.5, -10000000.5, 10000129, 64, -10000001, 128));
}

TEST_CASE("4gt matches the original fixed timing") {
    auto const segment = makeSegment(100, 0.0f, 1.0f, 4.0f);
    CHECK(segment.length == doctest::Approx(4.0));
    CHECK(segmentValue(segment, 100.0) == doctest::Approx(0.0f));
    CHECK(segmentValue(segment, 102.0) == doctest::Approx(0.5f));
    CHECK(segmentValue(segment, 104.0) == doctest::Approx(1.0f));
    // Original rule: expired when tick > start + 4 or tick < start.
    CHECK(segmentRunning(segment, 100));
    CHECK(segmentRunning(segment, 104));
    CHECK_FALSE(segmentRunning(segment, 105));
    CHECK_FALSE(segmentRunning(segment, 99));
}

TEST_CASE("shorter durations finish sooner but keep the 4gt lifetime") {
    auto const segment = makeSegment(10, 1.0f, 0.0f, 2.0f);
    CHECK(segmentValue(segment, 11.0) == doctest::Approx(0.5f));
    CHECK(segmentValue(segment, 12.0) == doctest::Approx(0.0f));
    CHECK(segmentValue(segment, 13.5) == doctest::Approx(0.0f));
    CHECK(segmentRunning(segment, 14));
    CHECK_FALSE(segmentRunning(segment, 15));
}

TEST_CASE("fractional durations set the visual length") {
    auto const segment = makeSegment(0, 0.0f, 1.0f, 2.5f);
    CHECK(segment.length == doctest::Approx(2.5));
    CHECK(segmentValue(segment, 1.25) == doctest::Approx(0.5f));
    CHECK(segmentValue(segment, 3.0) == doctest::Approx(1.0f));
    CHECK(segmentRunning(segment, 4));
    CHECK_FALSE(segmentRunning(segment, 5));
}

TEST_CASE("a corner path accelerates its signed tail and plays the new push at normal speed") {
    auto const first = carryPushPath(
        {
            makeSegment(8, 0.0f, 1.0f, 4.0f),
            {1, 0, 0}
    },
        {},
        false
    );
    auto const path = carryPushPath(
        {
            makeSegment(10, 0.0f, 1.0f, 4.0f),
            {0, 0, 1}
    },
        first,
        true
    );
    REQUIRE(path.size() == 2);
    CHECK(path[0].segment.length == doctest::Approx(1.0));
    CHECK(path[1].delay == doctest::Approx(1.0));
    CHECK(path[1].segment.length == doctest::Approx(4.0));
    CHECK(segmentEndTick(path[1].segment) == 15);
    auto offset = pushPathOffset(path, 10.0);
    CHECK(offset[0] == doctest::Approx(-0.5f));
    CHECK(offset[2] == doctest::Approx(-1.0f));
    offset = pushPathOffset(path, 10.5);
    CHECK(offset[0] == doctest::Approx(-0.25f));
    CHECK(offset[2] == doctest::Approx(-1.0f));
    offset = pushPathOffset(path, 11.0);
    CHECK(offset[0] == doctest::Approx(0.0f));
    CHECK(offset[2] == doctest::Approx(-1.0f));
    offset = pushPathOffset(path, 12.0);
    CHECK(offset[0] == doctest::Approx(0.0f));
    CHECK(offset[2] == doctest::Approx(-0.75f));
    offset = pushPathOffset(path, 14.0);
    CHECK(offset[0] == doctest::Approx(0.0f));
    CHECK(offset[2] == doctest::Approx(-0.25f));
    CHECK((pushPathOffset(path, 15.0) == std::array<float, 3>{}));
}

TEST_CASE("a corner head shares the front block's retimed progress in every direction") {
    for (int axis = 0; axis < 3; ++axis) {
        for (int sign : {-1, 1}) {
            PushPathLeg previous{makeSegment(8, 0.0f, 1.0f, 4.0f)};
            previous.facing[(axis + 1) % 3] = 1;
            PushPathLeg next{makeSegment(10, 0.0f, 1.0f, 4.0f)};
            next.facing[axis] = sign;
            auto const path   = carryPushPath(next, {previous}, true);
            CHECK(pushPathProgress(path, 11.0) == doctest::Approx(0.0f));
            CHECK(pushPathProgress(path, 12.0) == doctest::Approx(0.25f));
            CHECK(pushPathProgress(path, 15.0) == doctest::Approx(1.0f));
            for (int sample = 0; sample <= 100; ++sample) {
                auto const time   = 10.0 + sample * 0.05;
                auto const offset = pushPathOffset(path, time);
                CHECK(pushPathProgress(path, time) == doctest::Approx(1.0f + sign * offset[axis]));
            }

            PushPathLeg pull{makeSegment(10, 1.0f, 0.0f, 4.0f)};
            pull.facing[axis]   = sign;
            auto const pullPath = carryPushPath(pull, {previous}, true);
            CHECK(pushPathProgress(pullPath, 10.5) == doctest::Approx(1.0f));
            CHECK(pushPathProgress(pullPath, 11.0) == doctest::Approx(1.0f));
            CHECK(pushPathProgress(pullPath, 13.0) == doctest::Approx(0.5f));
            CHECK(pushPathProgress(pullPath, 15.0) == doctest::Approx(0.0f));
        }
    }
}

TEST_CASE("path progress uses the newest push rather than older motion on the same axis") {
    PushPath path{
        {makeSegment(10, 0.0f, 1.0f, 4.0f), {1, 0, 0}},
        {makeSegment(12, 0.0f, 1.0f, 4.0f), {-1, 0, 0}, 1.0}
    };
    CHECK(pushPathProgress(path, 12.5) == doctest::Approx(0.0f));
    CHECK(pushPathProgress(path, 14.0) == doctest::Approx(0.25f));
    CHECK(pushPathProgress(path, 17.0) == doctest::Approx(1.0f));
}

TEST_CASE("a third push preserves the retimed path and walks the oldest tail first") {
    auto const first = carryPushPath(
        {
            makeSegment(0, 0.0f, 1.0f, 4.0f),
            {1, 0, 0}
    },
        {},
        false
    );
    auto const second = carryPushPath(
        {
            makeSegment(1, 0.0f, 1.0f, 4.0f),
            {0, 0, 1}
    },
        first,
        false
    );
    auto const third = carryPushPath(
        {
            makeSegment(2, 0.0f, 1.0f, 4.0f),
            {-1, 0, 0}
    },
        second,
        true
    );
    REQUIRE(third.size() == 3);
    auto       offset = pushPathOffset(third, 2.0);
    auto const before = pushPathOffset(second, 2.0);
    CHECK(offset[0] == doctest::Approx(before[0] + 1.0f));
    CHECK(offset[2] == doctest::Approx(before[2]));
    CHECK(offset[0] == doctest::Approx(0.5f));
    CHECK(offset[2] == doctest::Approx(-0.75f));
    offset = pushPathOffset(third, 2.2);
    CHECK(offset[0] == doctest::Approx(0.75f));
    CHECK(offset[2] == doctest::Approx(-0.75f));
    offset = pushPathOffset(third, 2.4);
    CHECK(offset[0] == doctest::Approx(1.0f));
    CHECK(offset[2] == doctest::Approx(-0.75f));
    offset = pushPathOffset(third, 2.7);
    CHECK(offset[0] == doctest::Approx(1.0f));
    CHECK(offset[2] == doctest::Approx(-0.375f));
    offset = pushPathOffset(third, 3.0);
    CHECK(offset[0] == doctest::Approx(1.0f));
    CHECK(offset[2] == doctest::Approx(0.0f));
    offset = pushPathOffset(third, 5.0);
    CHECK(offset[0] == doctest::Approx(0.5f));
    CHECK(offset[2] == doctest::Approx(0.0f));
    CHECK((pushPathOffset(third, 7.0) == std::array<float, 3>{}));
}

TEST_CASE("a handoff drops only finished legs and keeps delayed legs") {
    auto const first = carryPushPath(
        {
            makeSegment(0, 0.0f, 1.0f, 4.0f),
            {1, 0, 0}
    },
        {},
        false
    );
    auto const second = carryPushPath(
        {
            makeSegment(1, 0.0f, 1.0f, 4.0f),
            {0, 0, 1}
    },
        first,
        true
    );
    auto const third = carryPushPath(
        {
            makeSegment(4, 0.0f, 1.0f, 4.0f),
            {-1, 0, 0}
    },
        second,
        true
    );
    REQUIRE(third.size() == 2);
    CHECK(third[0].facing[2] == 1);
    auto offset = pushPathOffset(third, 4.0);
    CHECK(offset[0] == doctest::Approx(1.0f));
    CHECK(offset[2] == doctest::Approx(-0.5f));
    offset = pushPathOffset(third, 5.0);
    CHECK(offset[0] == doctest::Approx(1.0f));
    CHECK(offset[2] == doctest::Approx(0.0f));
    offset = pushPathOffset(third, 7.0);
    CHECK(offset[0] == doctest::Approx(0.5f));
    CHECK(offset[2] == doctest::Approx(0.0f));
    CHECK((pushPathOffset(third, 9.0) == std::array<float, 3>{}));
}

TEST_CASE("a path without a tail is the plain segment including retraction") {
    auto const next = makeSegment(0, 1.0f, 0.0f, 2.0f);
    auto const path = carryPushPath(
        {
            next,
            {0, 1, 0}
    },
        {},
        true
    );
    for (double t : {0.0, 0.5, 1.0, 1.5, 2.0, 3.0}) {
        auto const offset = pushPathOffset(path, t);
        CHECK(offset[0] == doctest::Approx(0.0f));
        CHECK(offset[1] == doctest::Approx(segmentValue(next, t)));
        CHECK(offset[2] == doctest::Approx(0.0f));
    }
}

TEST_CASE("diagonal redirects continue the previous path without retiming it") {
    auto const first = carryPushPath(
        {
            makeSegment(0, 0.0f, 1.0f, 4.0f),
            {1, 0, 0}
    },
        {},
        false
    );
    auto const path = carryPushPath(
        {
            makeSegment(1, 0.0f, 1.0f, 4.0f),
            {0, 0, 1}
    },
        first,
        false
    );
    auto const offset = pushPathOffset(path, 2.0);
    CHECK(offset[0] == doctest::Approx(-0.5f));
    CHECK(offset[2] == doctest::Approx(-0.75f));
}

TEST_CASE("a carried retracting push keeps its direction when the path is retimed") {
    auto const first = carryPushPath(
        {
            makeSegment(0, 1.0f, 0.0f, 4.0f),
            {1, 0, 0}
    },
        {},
        false
    );
    auto const path = carryPushPath(
        {
            makeSegment(1, 0.0f, 1.0f, 4.0f),
            {0, 1, 0}
    },
        first,
        true
    );
    auto const offset = pushPathOffset(path, 1.0);
    CHECK(offset[0] == doctest::Approx(0.75f));
    CHECK(offset[1] == doctest::Approx(-1.0f));
}

TEST_CASE("repeated redirects keep the handoff continuous and discard finished history") {
    PushPath path;
    for (int tick = 0; tick < 1000; ++tick) {
        auto const  before = pushPathOffset(path, tick);
        PushPathLeg next{
            makeSegment(tick, 0.0f, 1.0f, 4.0f),
            {0, 0, 0}
        };
        next.facing[tick % 3] = (tick / 3) % 2 == 0 ? 1 : -1;
        path                  = carryPushPath(next, path, true);
        auto const after      = pushPathOffset(path, tick);
        for (int axis = 0; axis < 3; ++axis) CHECK(after[axis] == doctest::Approx(before[axis] - next.facing[axis]));
        CHECK(path.size() <= 16);
        auto const landed = pushPathOffset(path, tick + 5.000001);
        for (auto const axis : landed) CHECK(axis == doctest::Approx(0.0f));
    }
}

TEST_CASE("visual time lags the tick by one") {
    CHECK(visualTime(10, 0.0f) == doctest::Approx(9.0));
    CHECK(visualTime(10, 0.5f) == doctest::Approx(9.5));
}

TEST_CASE("clock tracker invalidates on switch, epoch and backward jump") {
    ClockTracker tracker;
    CHECK_FALSE(tracker.invalidated({5, 0, false}));
    CHECK_FALSE(tracker.invalidated({6, 0, false}));
    CHECK(tracker.invalidated({6, 1, true}));
    CHECK_FALSE(tracker.invalidated({7, 1, true}));
    CHECK(tracker.invalidated({7, 2, true}));
    CHECK(tracker.invalidated({3, 2, true}));
    CHECK(tracker.invalidated({3, 2, false}));
}

TEST_CASE("clock tracker advances once per tick") {
    ClockTracker tracker;
    CHECK(tracker.advance(1));
    CHECK_FALSE(tracker.advance(1));
    CHECK(tracker.advance(2));
    tracker.reset();
    CHECK(tracker.advance(2));
}

TEST_CASE("playback clock is inactive when unloaded, unsupported, idle or recording") {
    playback::sdk::testing::FakePlayback fake;
    fake.setLoaded(true);
    fake.setSupported(true);
    fake.setReplay(false);
    fake.setRecording(false);
    fake.setExporting(false);

    CHECK_FALSE(samplePlaybackClock().has_value());
    CHECK_FALSE(isPlaybackClockActive());

    fake.setRecording(true);
    CHECK_FALSE(samplePlaybackClock().has_value());
    CHECK_FALSE(isPlaybackClockActive());

    fake.setRecording(false);
    fake.setReplay(true);
    fake.setLoaded(false);
    CHECK_FALSE(samplePlaybackClock().has_value());
    CHECK_FALSE(isPlaybackClockActive());

    fake.setLoaded(true);
    fake.setSupported(false);
    CHECK_FALSE(samplePlaybackClock().has_value());
    CHECK_FALSE(isPlaybackClockActive());
}

TEST_CASE("playback clock samples replay tick, epoch and exporting state") {
    playback::sdk::testing::FakePlayback fake;
    fake.setLoaded(true);
    fake.setSupported(true);
    fake.setReplay(true);
    fake.setCurrentTick(42);
    fake.bumpSeekGeneration();

    CHECK(isPlaybackClockActive());
    auto const sample = samplePlaybackClock();
    REQUIRE(sample.has_value());
    CHECK(sample->tick == 42);
    CHECK(sample->epoch == fake.state().seekGeneration);
    CHECK(sample->external);
    CHECK_FALSE(sample->partial.has_value());

    fake.setReplay(false);
    CHECK_FALSE(samplePlaybackClock().has_value());
    CHECK_FALSE(isPlaybackClockActive());

    fake.setExporting(true);
    CHECK(isPlaybackClockActive());
}

TEST_CASE("playback tick alpha sets partial, rejects out of range and clears") {
    playback::sdk::testing::FakePlayback fake;
    fake.setLoaded(true);
    fake.setSupported(true);
    fake.setReplay(true);
    fake.setCurrentTick(10);

    auto sample = samplePlaybackClock();
    REQUIRE(sample.has_value());
    CHECK_FALSE(sample->partial.has_value());

    fake.setTickAlpha(0.25f);
    sample = samplePlaybackClock();
    REQUIRE(sample.has_value());
    REQUIRE(sample->partial.has_value());
    CHECK(*sample->partial == doctest::Approx(0.25f));
    CHECK(visualTime(sample->tick, *sample->partial) == doctest::Approx(9.25));

    fake.setTickAlpha(1.5f);
    sample = samplePlaybackClock();
    REQUIRE(sample.has_value());
    CHECK_FALSE(sample->partial.has_value());

    fake.setTickAlpha(-0.1f);
    sample = samplePlaybackClock();
    REQUIRE(sample.has_value());
    CHECK_FALSE(sample->partial.has_value());

    fake.setTickAlpha(std::numeric_limits<float>::quiet_NaN());
    sample = samplePlaybackClock();
    REQUIRE(sample.has_value());
    CHECK_FALSE(sample->partial.has_value());

    fake.setTickAlpha(0.5f);
    sample = samplePlaybackClock();
    REQUIRE(sample.has_value());
    REQUIRE(sample->partial.has_value());
    CHECK(*sample->partial == doctest::Approx(0.5f));

    fake.setTickAlpha(std::nullopt);
    sample = samplePlaybackClock();
    REQUIRE(sample.has_value());
    CHECK_FALSE(sample->partial.has_value());
}

TEST_CASE("playback seek and exit invalidate clock tracker") {
    playback::sdk::testing::FakePlayback fake;
    fake.setLoaded(true);
    fake.setSupported(true);
    fake.setReplay(true);
    fake.setCurrentTick(10);

    ClockTracker tracker;
    auto const   initial = samplePlaybackClock();
    REQUIRE(initial.has_value());
    CHECK_FALSE(tracker.invalidated(*initial));

    fake.setCurrentTick(11);
    auto const advanced = samplePlaybackClock();
    REQUIRE(advanced.has_value());
    CHECK_FALSE(tracker.invalidated(*advanced));

    fake.bumpSeekGeneration();
    auto const sought = samplePlaybackClock();
    REQUIRE(sought.has_value());
    CHECK(tracker.invalidated(*sought));

    fake.setReplay(false);
    CHECK_FALSE(samplePlaybackClock().has_value());
    CHECK(tracker.invalidated({12, 0, false}));
}

TEST_CASE("presets step to neighbours and stop at the ends") {
    std::vector<float> const presets{0.1f, 0.25f, 0.5f, 1.0f, 2.0f, 4.0f};
    CHECK(nextPreset(presets, 1.0f) == 2.0f);
    CHECK(nextPreset(presets, 4.0f) == 4.0f);
    CHECK(nextPreset(presets, 1.5f) == 2.0f);
    CHECK(previousPreset(presets, 1.0f) == 0.5f);
    CHECK(previousPreset(presets, 0.1f) == 0.1f);
    CHECK(previousPreset(presets, 3.0f) == 2.0f);
}

TEST_CASE("segmentVisualEnd ignores extra landing lifetime") {
    auto const shortSeg = makeSegment(100, 0.0f, 1.0f, 2.0f);
    CHECK(shortSeg.lifetime == doctest::Approx(4.0));
    CHECK(segmentVisualEnd(shortSeg) == doctest::Approx(102.0));

    auto const fullSeg = makeSegment(100, 0.0f, 1.0f, 4.0f);
    CHECK(segmentVisualEnd(fullSeg) == doctest::Approx(104.0));

    Segment const zeroSeg{100, 0.0f, 1.0f, 0.0, 4.0};
    CHECK(segmentVisualEnd(zeroSeg) == doctest::Approx(100.0));
}

TEST_CASE("pushPathVisualEnd returns latest visual end across legs") {
    CHECK(pushPathVisualEnd({}) == doctest::Approx(0.0));

    PushPath const single{
        {makeSegment(100, 0.0f, 1.0f, 3.0f), {1, 0, 0}, 0.0}
    };
    CHECK(pushPathVisualEnd(single) == doctest::Approx(103.0));

    PushPath const delayed{
        {Segment{100, 0.0f, 1.0f, 1.0, 4.0}, {1, 0, 0}, 0.0},
        {makeSegment(100, 0.0f, 1.0f, 4.0f), {0, 0, 1}, 1.5}
    };
    CHECK(pushPathVisualEnd(delayed) == doctest::Approx(105.5));
}

TEST_CASE("shouldInterruptPush respects 2gt window and visual completion") {
    // duration = 4.0 (oldStart = 100, oldEnd = 104.0)
    for (bool landed : {false, true}) {
        CHECK_FALSE(shouldInterruptPush(100, 104.0, 100, landed));
        CHECK_FALSE(shouldInterruptPush(100, 104.0, 101, landed));
        CHECK(shouldInterruptPush(100, 104.0, 102, landed));
        CHECK_FALSE(shouldInterruptPush(100, 104.0, 104, landed));
        CHECK_FALSE(shouldInterruptPush(100, 104.0, 105, landed));
    }
    CHECK(shouldInterruptPush(100, 104.0, 103, false));
    CHECK_FALSE(shouldInterruptPush(100, 104.0, 103, true));

    // duration = 3.0 (oldStart = 100, oldEnd = 103.0)
    CHECK(shouldInterruptPush(100, 103.0, 102, false));
    CHECK_FALSE(shouldInterruptPush(100, 103.0, 102, true));
    CHECK_FALSE(shouldInterruptPush(100, 103.0, 103, false));
    CHECK_FALSE(shouldInterruptPush(100, 103.0, 103, true));

    // duration = 2.0 (oldStart = 100, oldEnd = 102.0)
    CHECK_FALSE(shouldInterruptPush(100, 102.0, 102, false));
    CHECK_FALSE(shouldInterruptPush(100, 102.0, 102, true));
}

TEST_CASE("EntityPushTracker smooths 4gt extending push across all ticks and expires") {
    EntityPushTracker  tracker;
    constexpr int64_t  actorId = 42;
    constexpr int64_t  t0      = 100;
    constexpr float    x0      = 10.0f;
    BlockPos3i const   piston{1, 64, 2};
    PistonMotionInfo   info{1, makeSegment(t0, 0.0f, 1.0f, 4.0f), true};
    PistonMotionLookup lookup = [&](BlockPos3i const& pos) -> std::optional<PistonMotionInfo> {
        return pos == piston ? std::optional<PistonMotionInfo>{info} : std::nullopt;
    };

    tracker.recordPush(actorId, piston, {0.5f, 0.0f, 0.0f}, true, t0, t0);
    tracker.recordPush(actorId, piston, {0.5f, 0.0f, 0.0f}, false, t0 + 1, t0);

    // Tick 1 (t0 + 0.5): native lerps 0.5 -> 1.0 at alpha 0.5 (= 0.75); u = 0.125
    {
        float const nativePos = x0 + 0.75f;
        auto const  off       = tracker.visualOffset(actorId, t0 + 1, 0.5f, visualTime(t0 + 1, 0.5f), lookup);
        CHECK(nativePos + off.x == doctest::Approx(x0 + 0.125f));
        CHECK(off.y == doctest::Approx(0.0f));
        CHECK(off.z == doctest::Approx(0.0f));
    }
    // Ticks 2..4 (t0 + 1.5, t0 + 2.5, t0 + 3.5): native is already at x0 + 1.0
    for (int step = 2; step <= 4; ++step) {
        int64_t const tick      = t0 + step;
        double const  visTime   = visualTime(tick, 0.5f);
        float const   u         = static_cast<float>(visTime - static_cast<double>(t0)) / 4.0f;
        float const   nativePos = x0 + 1.0f;
        auto const    off       = tracker.visualOffset(actorId, tick, 0.5f, visTime, lookup);
        CHECK(nativePos + off.x == doctest::Approx(x0 + u));
    }
    // End of stroke at t0 + 4.0 (nativeTick > lastPushNativeTick): returns 0 and expires.
    auto const endOff = tracker.visualOffset(actorId, t0 + 5, 0.0f, static_cast<double>(t0) + 4.0, lookup);
    CHECK(endOff.x == doctest::Approx(0.0f));
    CHECK(endOff.y == doctest::Approx(0.0f));
    CHECK(endOff.z == doctest::Approx(0.0f));
    CHECK(tracker.empty());
}

TEST_CASE("EntityPushTracker smooths retracting sticky piston push") {
    EntityPushTracker  tracker;
    constexpr int64_t  actorId = 7;
    constexpr int64_t  t0      = 200;
    constexpr float    x0      = 20.0f;
    BlockPos3i const   piston{5, 64, -3};
    PistonMotionInfo   info{2, makeSegment(t0, 1.0f, 0.0f, 4.0f), false};
    PistonMotionLookup lookup = [&](BlockPos3i const& pos) -> std::optional<PistonMotionInfo> {
        return pos == piston ? std::optional<PistonMotionInfo>{info} : std::nullopt;
    };

    tracker.recordPush(actorId, piston, {-0.5f, 0.0f, 0.0f}, true, t0, t0);
    tracker.recordPush(actorId, piston, {-0.5f, 0.0f, 0.0f}, false, t0 + 1, t0);

    {
        float const nativePos = x0 - 0.75f;
        auto const  off       = tracker.visualOffset(actorId, t0 + 1, 0.5f, visualTime(t0 + 1, 0.5f), lookup);
        CHECK(nativePos + off.x == doctest::Approx(x0 - 0.125f));
    }
    for (int step = 2; step <= 4; ++step) {
        int64_t const tick      = t0 + step;
        double const  visTime   = visualTime(tick, 0.5f);
        float const   u         = static_cast<float>(visTime - static_cast<double>(t0)) / 4.0f;
        float const   nativePos = x0 - 1.0f;
        auto const    off       = tracker.visualOffset(actorId, tick, 0.5f, visTime, lookup);
        CHECK(nativePos + off.x == doctest::Approx(x0 - u));
    }
    auto const endOff = tracker.visualOffset(actorId, t0 + 5, 0.0f, static_cast<double>(t0) + 4.0, lookup);
    CHECK(endOff.x == doctest::Approx(0.0f));
    CHECK(tracker.empty());
}

TEST_CASE("EntityPushTracker handles second-half-only overlap") {
    EntityPushTracker  tracker;
    constexpr int64_t  actorId = 11;
    constexpr int64_t  t0      = 50;
    constexpr float    x0      = 4.0f;
    BlockPos3i const   piston{0, 64, 0};
    PistonMotionInfo   info{3, makeSegment(t0, 0.0f, 1.0f, 4.0f), true};
    PistonMotionLookup lookup = [&](BlockPos3i const&) { return std::optional<PistonMotionInfo>{info}; };

    tracker.recordPush(actorId, piston, {0.5f, 0.0f, 0.0f}, false, t0 + 1, t0);

    // u <= 0.5: entity has not been touched yet, so visual position stays at x0.
    for (double vis : {50.5, 51.0, 51.5, 52.0}) {
        float const nativePos = (vis < 51.0) ? (x0 + 0.25f) : (x0 + 0.5f);
        int64_t     tick      = (vis < 51.0) ? (t0 + 1) : (t0 + 2);
        float       alpha     = (vis < 51.0) ? 0.5f : 0.0f;
        auto const  off       = tracker.visualOffset(actorId, tick, alpha, vis, lookup);
        CHECK(nativePos + off.x == doctest::Approx(x0));
    }
    // u in (0.5, 1.0]: smooth ramp from 0 to 0.5.
    auto const midOff = tracker.visualOffset(actorId, t0 + 3, 0.5f, 52.5, lookup);
    CHECK((x0 + 0.5f) + midOff.x == doctest::Approx(x0 + 0.125f));
    auto const lateOff = tracker.visualOffset(actorId, t0 + 4, 0.5f, 53.5, lookup);
    CHECK((x0 + 0.5f) + lateOff.x == doctest::Approx(x0 + 0.375f));
    auto const endOff = tracker.visualOffset(actorId, t0 + 5, 0.0f, 54.0, lookup);
    CHECK(endOff.x == doctest::Approx(0.0f));
    CHECK(tracker.empty());
}

TEST_CASE("EntityPushTracker handles slime bounce or blocked second half without snap") {
    EntityPushTracker  tracker;
    constexpr int64_t  actorId = 15;
    constexpr int64_t  t0      = 80;
    constexpr float    y0      = 64.0f;
    BlockPos3i const   piston{2, 63, 2};
    PistonMotionInfo   info{4, makeSegment(t0, 0.0f, 1.0f, 4.0f), true};
    PistonMotionLookup lookup = [&](BlockPos3i const&) { return std::optional<PistonMotionInfo>{info}; };

    tracker.recordPush(actorId, piston, {0.0f, 0.5f, 0.0f}, true, t0, t0);

    // u = 0.125 (vis = t0 + 0.5) at nativeTick = t0, alpha = 0.0 -> native = 0.0, smooth = 0.125
    auto const earlyOff = tracker.visualOffset(actorId, t0, 0.0f, 80.5, lookup);
    CHECK(y0 + earlyOff.y == doctest::Approx(y0 + 0.125f));

    // u = 0.25 (vis = t0 + 1.0) at nativeTick = t0, alpha = 0.5 -> native = 0.25, smooth = 0.25
    auto const qOff = tracker.visualOffset(actorId, t0, 0.5f, 81.0, lookup);
    CHECK((y0 + 0.25f) + qOff.y == doctest::Approx(y0 + 0.25f));

    // u = 0.5 (vis = t0 + 2.0) -> ramps to 0.5
    auto const hOff = tracker.visualOffset(actorId, t0 + 1, 0.0f, 82.0, lookup);
    CHECK((y0 + 0.5f) + hOff.y == doctest::Approx(y0 + 0.5f));

    // u > 0.5 -> holds 0.5 cleanly, zero residual & zero snap
    auto const holdOff = tracker.visualOffset(actorId, t0 + 2, 0.5f, 83.0, lookup);
    CHECK((y0 + 0.5f) + holdOff.y == doctest::Approx(y0 + 0.5f));
    CHECK(holdOff.y == doctest::Approx(0.0f));

    auto const endOff = tracker.visualOffset(actorId, t0 + 3, 0.0f, 84.0, lookup);
    CHECK(endOff.y == doctest::Approx(0.0f));
    CHECK(tracker.empty());
}

TEST_CASE("EntityPushTracker sums chained two-piston pushes and expires each independently") {
    EntityPushTracker tracker;
    constexpr int64_t actorId = 23;
    constexpr int64_t t0      = 300;
    BlockPos3i const  pistonA{0, 64, 0};
    BlockPos3i const  pistonB{1, 64, 0};
    PistonMotionInfo  infoA{10, makeSegment(t0, 0.0f, 1.0f, 4.0f), true};
    PistonMotionInfo  infoB{11, makeSegment(t0 + 2, 0.0f, 1.0f, 4.0f), true};

    PistonMotionLookup lookup = [&](BlockPos3i const& pos) -> std::optional<PistonMotionInfo> {
        if (pos == pistonA) return infoA;
        if (pos == pistonB) return infoB;
        return std::nullopt;
    };

    tracker.recordPush(actorId, pistonA, {0.5f, 0.0f, 0.0f}, true, t0, t0);
    tracker.recordPush(actorId, pistonA, {0.5f, 0.0f, 0.0f}, false, t0 + 1, t0);
    tracker.recordPush(actorId, pistonB, {0.0f, 0.5f, 0.0f}, true, t0 + 2, t0 + 2);
    tracker.recordPush(actorId, pistonB, {0.0f, 0.5f, 0.0f}, false, t0 + 3, t0 + 2);

    // At vis = t0 + 3.0 (nativeTick = t0 + 3, alpha = 0.5):
    // Piston A: uA = 0.75 -> smoothX = 0.75, nativeX = 1.0 -> offX = -0.25
    // Piston B: uB = 0.25 -> smoothY = 0.25, nativeY = lerp(0.5, 1.0, 0.5) = 0.75 -> offY = -0.5
    auto const bothOff = tracker.visualOffset(actorId, t0 + 3, 0.5f, static_cast<double>(t0) + 3.0, lookup);
    CHECK(bothOff.x == doctest::Approx(-0.25f));
    CHECK(bothOff.y == doctest::Approx(-0.5f));

    // At vis = t0 + 4.0 (nativeTick = t0 + 4, alpha = 0):
    // Piston A expires (uA = 1.0, nativeTick > t0 + 1), Piston B still active (uB = 0.5, offY = 0.5 - 1.0 = -0.5)
    auto const midOff = tracker.visualOffset(actorId, t0 + 4, 0.0f, static_cast<double>(t0) + 4.0, lookup);
    CHECK(midOff.x == doctest::Approx(0.0f));
    CHECK(midOff.y == doctest::Approx(-0.5f));
    CHECK_FALSE(tracker.empty());

    // At vis = t0 + 6.0 (nativeTick = t0 + 6, alpha = 0): Piston B expires too.
    auto const doneOff = tracker.visualOffset(actorId, t0 + 6, 0.0f, static_cast<double>(t0) + 6.0, lookup);
    CHECK(doneOff.x == doctest::Approx(0.0f));
    CHECK(doneOff.y == doctest::Approx(0.0f));
    CHECK(tracker.empty());
}

TEST_CASE("EntityPushTracker supports lazy binding and expires unbound legs") {
    EntityPushTracker tracker;
    constexpr int64_t actorId = 31;
    constexpr int64_t t0      = 400;
    BlockPos3i const  piston{3, 64, 3};

    // Recorded before lookup publishes the piston segment.
    tracker.recordPush(actorId, piston, {0.5f, 0.0f, 0.0f}, true, t0, t0);
    PistonMotionLookup emptyLookup = [](BlockPos3i const&) -> std::optional<PistonMotionInfo> { return std::nullopt; };

    auto const waitingOff = tracker.visualOffset(actorId, t0, 0.5f, static_cast<double>(t0) + 0.5, emptyLookup);
    CHECK(waitingOff.x == doctest::Approx(0.0f));
    CHECK_FALSE(tracker.empty());

    // Lookup publishes segment on render: binds lazily and computes offset (u = 0.25 -> smooth = 0.25, native = 0.5).
    PistonMotionInfo   info{99, makeSegment(t0, 0.0f, 1.0f, 4.0f), true};
    PistonMotionLookup readyLookup = [&](BlockPos3i const&) { return std::optional<PistonMotionInfo>{info}; };
    auto const boundOff = tracker.visualOffset(actorId, t0 + 1, 0.0f, static_cast<double>(t0) + 1.0, readyLookup);
    CHECK(boundOff.x == doctest::Approx(-0.25f));

    // Unbound leg expires if lookup never publishes within wait window.
    EntityPushTracker unboundTracker;
    unboundTracker.recordPush(actorId, piston, {0.5f, 0.0f, 0.0f}, true, t0, t0);
    auto const expiredOff =
        unboundTracker.visualOffset(actorId, t0 + 4, 0.0f, static_cast<double>(t0) + 3.0, emptyLookup);
    CHECK(expiredOff.x == doctest::Approx(0.0f));
    CHECK(unboundTracker.empty());
}

TEST_CASE("EntityPushTracker prune, clear, and input filtering work as specified") {
    EntityPushTracker tracker;
    BlockPos3i const  piston{0, 64, 0};

    // Tiny and huge deltas are ignored.
    tracker.recordPush(1, piston, {1e-5f, 0.0f, 0.0f}, true, 10, 10);
    tracker.recordPush(1, piston, {4.5f, 0.0f, 0.0f}, true, 10, 10);
    CHECK(tracker.empty());

    // Prune removes legs older than 60 visual ticks and handles clock rewind > 60 ticks.
    tracker.recordPush(1, piston, {0.5f, 0.0f, 0.0f}, true, 100, 100);
    tracker.recordPush(2, piston, {0.5f, 0.0f, 0.0f}, true, 150, 150);
    tracker.prune(161);
    CHECK_FALSE(tracker.empty());
    // Actor 1 (161 - 100 == 61 > 60) was pruned; actor 2 remains until clock reset.
    tracker.prune(50); // 150 - 50 == 100 > 60 (clock reset)
    CHECK(tracker.empty());

    // Prune uses visualTick rather than nativeTick (slow-mo nativeTick far ahead survives).
    tracker.recordPush(4, piston, {0.5f, 0.0f, 0.0f}, true, 1000, 100);
    tracker.prune(105);
    CHECK_FALSE(tracker.empty());
    tracker.prune(161);
    CHECK(tracker.empty());

    // Clear removes all entries immediately.
    tracker.recordPush(3, piston, {0.5f, 0.0f, 0.0f}, true, 200, 200);
    CHECK_FALSE(tracker.empty());
    tracker.clear();
    CHECK(tracker.empty());
}

TEST_CASE("EntitySpeedTracker interpolates smoothly across slow-mo ticks without discontinuity") {
    EntitySpeedTracker tracker;
    constexpr int64_t  actorId = 101;

    tracker.observeClient(actorId, {0.0f, 64.0f, 0.0f}, 10);
    // Before first server sample, unpaused sampling yields nullopt so vanilla renders.
    CHECK_FALSE(tracker.samplePosition(actorId, 100.0, false).has_value());

    tracker.recordServerSample(actorId, {1.0f, 64.0f, 0.0f}, {0.0f, 64.0f, 0.0f}, 200, 100.0);

    auto const s0 = tracker.samplePosition(actorId, 100.0, false);
    REQUIRE(s0.has_value());
    CHECK(s0->serverTick == 200);
    CHECK(s0->alpha == doctest::Approx(0.0f));
    CHECK(s0->pos.x == doctest::Approx(0.0f));

    auto const sMid = tracker.samplePosition(actorId, 100.5, false);
    REQUIRE(sMid.has_value());
    CHECK(sMid->alpha == doctest::Approx(0.5f));
    CHECK(sMid->pos.x == doctest::Approx(0.5f));

    auto const sEnd = tracker.samplePosition(actorId, 101.0, false);
    REQUIRE(sEnd.has_value());
    CHECK(sEnd->alpha == doctest::Approx(1.0f));
    CHECK(sEnd->pos.x == doctest::Approx(1.0f));

    // Next server tick arrives at visualTime = 101.0: C0 continuity at boundary (alpha resets to 0 at pos 1.0).
    tracker.recordServerSample(actorId, {2.0f, 64.0f, 0.0f}, {1.0f, 64.0f, 0.0f}, 201, 101.0);
    auto const sNext0 = tracker.samplePosition(actorId, 101.0, false);
    REQUIRE(sNext0.has_value());
    CHECK(sNext0->serverTick == 201);
    CHECK(sNext0->alpha == doctest::Approx(0.0f));
    CHECK(sNext0->pos.x == doctest::Approx(1.0f));

    auto const sNextMid = tracker.samplePosition(actorId, 101.5, false);
    REQUIRE(sNextMid.has_value());
    CHECK(sNextMid->alpha == doctest::Approx(0.5f));
    CHECK(sNextMid->pos.x == doctest::Approx(1.5f));
}

TEST_CASE("EntitySpeedTracker clamps late server ticks at alpha 1.0 with zero backward snap") {
    EntitySpeedTracker tracker;
    constexpr int64_t  actorId = 102;

    tracker.observeClient(actorId, {0.0f, 64.0f, 0.0f}, 10);
    tracker.recordServerSample(actorId, {1.0f, 64.0f, 0.0f}, {0.0f, 64.0f, 0.0f}, 300, 50.0);

    // Server tick arrives late at visualTime = 51.6; before it arrives, position clamps cleanly at 1.0.
    auto const sLate = tracker.samplePosition(actorId, 51.6, false);
    REQUIRE(sLate.has_value());
    CHECK(sLate->alpha == doctest::Approx(1.0f));
    CHECK(sLate->pos.x == doctest::Approx(1.0f));

    // Tick 301 arrives at visualTime = 51.6: starts smoothly from currPos (1.0), never snapping backward.
    tracker.recordServerSample(actorId, {2.0f, 64.0f, 0.0f}, {1.0f, 64.0f, 0.0f}, 301, 51.6);
    auto const sAfter = tracker.samplePosition(actorId, 51.6, false);
    REQUIRE(sAfter.has_value());
    CHECK(sAfter->alpha == doctest::Approx(0.0f));
    CHECK(sAfter->pos.x == doctest::Approx(1.0f));

    // dt = 1.6 clamped to [0.5, 2.0] -> tickDurationVisual = 1.6, so +0.8 visualTime is alpha = 0.5.
    auto const sHalf = tracker.samplePosition(actorId, 52.4, false);
    REQUIRE(sHalf.has_value());
    CHECK(sHalf->alpha == doctest::Approx(0.5f));
    CHECK(sHalf->pos.x == doctest::Approx(1.5f));
}

TEST_CASE("EntitySpeedTracker freezes on pause and resumes seamlessly") {
    EntitySpeedTracker tracker;
    constexpr int64_t  trackedActor = 103;
    constexpr int64_t  newActor     = 104;

    // Newly observed entity while paused freezes at its initial fallbackPos even if observeClient runs again.
    tracker.observeClient(newActor, {5.0f, 64.0f, -2.0f}, 20);
    tracker.observeClient(newActor, {9.0f, 64.0f, -2.0f}, 21);
    auto const frozenNew = tracker.samplePosition(newActor, 10.0, true);
    REQUIRE(frozenNew.has_value());
    CHECK(frozenNew->serverTick == 0);
    CHECK(frozenNew->alpha == doctest::Approx(1.0f));
    CHECK(frozenNew->pos.x == doctest::Approx(5.0f));
    CHECK(frozenNew->pos.z == doctest::Approx(-2.0f));

    // Existing entity with a server sample freezes mid-tick while paused, then resumes from exact alpha.
    tracker.observeClient(trackedActor, {0.0f, 64.0f, 0.0f}, 20);
    tracker.recordServerSample(trackedActor, {1.0f, 64.0f, 0.0f}, {0.0f, 64.0f, 0.0f}, 400, 10.0);

    auto const pausedMid = tracker.samplePosition(trackedActor, 10.4, true);
    REQUIRE(pausedMid.has_value());
    CHECK(pausedMid->alpha == doctest::Approx(0.4f));
    CHECK(pausedMid->pos.x == doctest::Approx(0.4f));

    auto const pausedStill = tracker.samplePosition(trackedActor, 10.4, true);
    REQUIRE(pausedStill.has_value());
    CHECK(pausedStill->pos.x == doctest::Approx(0.4f));

    auto const resumed = tracker.samplePosition(trackedActor, 10.9, false);
    REQUIRE(resumed.has_value());
    CHECK(resumed->alpha == doctest::Approx(0.9f));
    CHECK(resumed->pos.x == doctest::Approx(0.9f));
}

TEST_CASE("EntitySpeedTracker snaps across teleports over 10 blocks") {
    EntitySpeedTracker tracker;
    constexpr int64_t  actorId = 105;

    tracker.observeClient(actorId, {0.0f, 64.0f, 0.0f}, 30);
    // Initial sample with far prevPos (> 10 blocks) also ignores stale prevPos.
    tracker.recordServerSample(actorId, {1.0f, 64.0f, 0.0f}, {-20.0f, 64.0f, 0.0f}, 500, 20.0);
    auto const sInit = tracker.samplePosition(actorId, 20.0, false);
    REQUIRE(sInit.has_value());
    CHECK(sInit->pos.x == doctest::Approx(1.0f));

    // Subsequent jump > 10 blocks snaps prevPos to new serverPos instead of streaking.
    tracker.recordServerSample(actorId, {15.0f, 64.0f, 0.0f}, {1.0f, 64.0f, 0.0f}, 501, 21.0);
    auto const sTeleport = tracker.samplePosition(actorId, 21.25, false);
    REQUIRE(sTeleport.has_value());
    CHECK(sTeleport->pos.x == doctest::Approx(15.0f));
}

TEST_CASE("EntitySpeedTracker expires stale observations and supports removeActor and clear") {
    EntitySpeedTracker tracker;

    tracker.observeClient(1, {0.0f, 64.0f, 0.0f}, 100);
    tracker.observeClient(2, {1.0f, 64.0f, 0.0f}, 130);
    tracker.observeClient(3, {2.0f, 64.0f, 0.0f}, 145);

    // At latestClientTick = 145: actor 1 (145 - 100 = 45 > 40) expires; actors 2 and 3 remain.
    auto active = tracker.activeObservedIds(145);
    std::sort(active.begin(), active.end());
    CHECK(active == std::vector<int64_t>{2, 3});
    CHECK_FALSE(tracker.samplePosition(1, 0.0, true).has_value());

    // Clock rewind > 40 ticks also prunes stale future observations.
    auto afterRewind = tracker.activeObservedIds(50);
    CHECK(afterRewind.empty());
    CHECK(tracker.empty());

    tracker.observeClient(4, {0.0f, 64.0f, 0.0f}, 60);
    tracker.observeClient(5, {0.0f, 64.0f, 0.0f}, 60);
    tracker.removeActor(4);
    CHECK_FALSE(tracker.samplePosition(4, 0.0, true).has_value());
    CHECK(tracker.samplePosition(5, 0.0, true).has_value());
    tracker.clear();
    CHECK(tracker.empty());
}

TEST_CASE("EntitySpeedTracker isolates falling blocks, clears non-falling, and evicts oldest at capacity") {
    SUBCASE("falling-block filtering and clearNonFalling preserve falling block server samples") {
        EntitySpeedTracker tracker;

        tracker.observeClient(10, {1.0f, 64.0f, 0.0f}, 100, false);
        tracker.observeClient(20, {2.0f, 64.0f, 0.0f}, 100, true);
        tracker.observeClient(30, {3.0f, 64.0f, 0.0f}, 100);
        tracker.observeClient(40, {4.0f, 64.0f, 0.0f}, 100, true);

        tracker.recordServerSample(10, {1.5f, 64.0f, 0.0f}, {1.0f, 64.0f, 0.0f}, 50, 10.0);
        tracker.recordServerSample(20, {2.0f, 63.0f, 0.0f}, {2.0f, 64.0f, 0.0f}, 50, 10.0);

        auto fallingOnly = tracker.activeObservedIds(100, true);
        std::sort(fallingOnly.begin(), fallingOnly.end());
        CHECK(fallingOnly == std::vector<int64_t>{20, 40});

        auto allObserved = tracker.activeObservedIds(100, false);
        std::sort(allObserved.begin(), allObserved.end());
        CHECK(allObserved == std::vector<int64_t>{10, 20, 30, 40});

        tracker.clearNonFalling();

        auto afterClear = tracker.activeObservedIds(100, false);
        std::sort(afterClear.begin(), afterClear.end());
        CHECK(afterClear == std::vector<int64_t>{20, 40});

        CHECK_FALSE(tracker.samplePosition(10, 10.5, false).has_value());
        CHECK_FALSE(tracker.samplePosition(30, 10.5, true).has_value());

        auto const fallingSample = tracker.samplePosition(20, 10.5, false);
        REQUIRE(fallingSample.has_value());
        CHECK(fallingSample->serverTick == 50);
        CHECK(fallingSample->alpha == doctest::Approx(0.5f));
        CHECK(fallingSample->pos.x == doctest::Approx(2.0f));
        CHECK(fallingSample->pos.y == doctest::Approx(63.5f));

        auto const fallingFallback = tracker.samplePosition(40, 10.5, true);
        REQUIRE(fallingFallback.has_value());
        CHECK(fallingFallback->pos.x == doctest::Approx(4.0f));
    }

    SUBCASE("clearFalling removes falling blocks while preserving non-falling actors and samples") {
        EntitySpeedTracker tracker;

        tracker.observeClient(10, {1.0f, 64.0f, 0.0f}, 100, false);
        tracker.observeClient(20, {2.0f, 64.0f, 0.0f}, 100, true);
        tracker.observeClient(30, {3.0f, 64.0f, 0.0f}, 100);
        tracker.observeClient(40, {4.0f, 64.0f, 0.0f}, 100, true);

        tracker.recordServerSample(10, {1.5f, 64.0f, 0.0f}, {1.0f, 64.0f, 0.0f}, 50, 10.0);
        tracker.recordServerSample(20, {2.0f, 63.0f, 0.0f}, {2.0f, 64.0f, 0.0f}, 50, 10.0);

        tracker.clearFalling();

        auto afterClear = tracker.activeObservedIds(100, false);
        std::sort(afterClear.begin(), afterClear.end());
        CHECK(afterClear == std::vector<int64_t>{10, 30});
        CHECK(tracker.activeObservedIds(100, true).empty());

        CHECK_FALSE(tracker.samplePosition(20, 10.5, false).has_value());
        CHECK_FALSE(tracker.samplePosition(40, 10.5, true).has_value());

        auto const actorSample = tracker.samplePosition(10, 10.5, false);
        REQUIRE(actorSample.has_value());
        CHECK(actorSample->serverTick == 50);
        CHECK(actorSample->alpha == doctest::Approx(0.5f));
        CHECK(actorSample->pos.x == doctest::Approx(1.25f));
        CHECK(actorSample->pos.y == doctest::Approx(64.0f));

        auto const actorFallback = tracker.samplePosition(30, 10.5, true);
        REQUIRE(actorFallback.has_value());
        CHECK(actorFallback->pos.x == doctest::Approx(3.0f));
    }

    SUBCASE("evicts oldest clientTick entry at 2048 capacity instead of dropping new actors") {
        EntitySpeedTracker tracker;
        for (int64_t id = 1; id <= 2048; ++id) {
            tracker.observeClient(id, {static_cast<float>(id), 64.0f, 0.0f}, 99 + id);
        }

        tracker.observeClient(9999, {7.0f, 65.0f, -3.0f}, 2200);

        CHECK_FALSE(tracker.samplePosition(1, 0.0, true).has_value());
        CHECK(tracker.samplePosition(2, 0.0, true).has_value());

        auto const newest = tracker.samplePosition(9999, 0.0, true);
        REQUIRE(newest.has_value());
        CHECK(newest->pos.x == doctest::Approx(7.0f));
        CHECK(newest->pos.y == doctest::Approx(65.0f));
        CHECK(newest->pos.z == doctest::Approx(-3.0f));
    }
}

TEST_CASE("PistonCorrectionWindow suppresses small corrections within 3 server ticks of a push") {
    PistonCorrectionWindow window;
    CHECK(window.empty());

    constexpr int64_t playerId = 42;
    Vec3f const       serverPos{10.0f, 64.0f, -4.0f};

    // Unrecorded player is never suppressed.
    CHECK_FALSE(window.shouldSuppressCorrection(playerId, 100, serverPos, serverPos));

    window.recordPlayerPush(playerId, 100);
    CHECK_FALSE(window.empty());

    // Distance <= 1.5 blocks within [0..3] ticks suppresses correction.
    CHECK(window.shouldSuppressCorrection(playerId, 100, serverPos, {11.0f, 64.0f, -4.0f}));  // 1.0 block
    CHECK(window.shouldSuppressCorrection(playerId, 101, serverPos, {10.0f, 65.49f, -4.0f})); // 1.49 blocks
    CHECK(window.shouldSuppressCorrection(playerId, 103, serverPos, {10.0f, 64.0f, -2.5f}));  // exact 1.5 blocks

    // Distance > 1.5 blocks is still corrected (teleports / large desync).
    CHECK_FALSE(window.shouldSuppressCorrection(playerId, 101, serverPos, {11.51f, 64.0f, -4.0f}));
    CHECK_FALSE(window.shouldSuppressCorrection(playerId, 102, serverPos, {15.0f, 64.0f, -4.0f}));

    // Outside the [0..3] tick window (expired or rewound clock) is not suppressed.
    CHECK_FALSE(window.shouldSuppressCorrection(playerId, 104, serverPos, {11.0f, 64.0f, -4.0f}));
    CHECK_FALSE(window.shouldSuppressCorrection(playerId, 99, serverPos, {11.0f, 64.0f, -4.0f}));
}

TEST_CASE("PistonCorrectionWindow rejects non-finite positions and supports prune and clear") {
    PistonCorrectionWindow window;
    constexpr float        nan = std::numeric_limits<float>::quiet_NaN();
    constexpr float        inf = std::numeric_limits<float>::infinity();

    window.recordPlayerPush(1, 100);
    CHECK_FALSE(window.shouldSuppressCorrection(1, 101, {nan, 64.0f, 0.0f}, {0.0f, 64.0f, 0.0f}));
    CHECK_FALSE(window.shouldSuppressCorrection(1, 101, {0.0f, 64.0f, 0.0f}, {0.0f, inf, 0.0f}));

    window.recordPlayerPush(2, 115);
    window.recordPlayerPush(3, 150);

    // At serverTick = 125: player 1 (125 - 100 = 25 > 20) and player 3 (150 - 125 = 25 > 20) are pruned;
    // player 2 (125 - 115 = 10 <= 20) stays.
    window.prune(125);
    CHECK_FALSE(window.empty());
    CHECK_FALSE(window.shouldSuppressCorrection(1, 101, {0.0f, 64.0f, 0.0f}, {0.0f, 64.0f, 0.0f}));
    CHECK(window.shouldSuppressCorrection(2, 116, {0.0f, 64.0f, 0.0f}, {0.5f, 64.0f, 0.0f}));
    CHECK_FALSE(window.shouldSuppressCorrection(3, 151, {0.0f, 64.0f, 0.0f}, {0.0f, 64.0f, 0.0f}));

    window.clear();
    CHECK(window.empty());
    CHECK_FALSE(window.shouldSuppressCorrection(2, 116, {0.0f, 64.0f, 0.0f}, {0.5f, 64.0f, 0.0f}));
}

TEST_CASE("EntityPushTracker smooths Playback replay and camera poses cleanly") {
    constexpr int64_t T              = 500;
    constexpr int64_t actorRuntimeId = 77;
    constexpr float   x0             = 100.0f;
    BlockPos3i const  pistonA{100, 120, 105};
    BlockPos3i const  pistonB{101, 120, 105};

    auto const replaySinglePushPoseX = [&](int64_t tick, float alpha) -> float {
        if (tick == T) return x0 + 0.5f * alpha;
        if (tick == T + 1) return x0 + 0.5f + 0.5f * alpha;
        return x0 + 1.0f;
    };

    SUBCASE("4gt timeline push and idempotent double-query per frame") {
        EntityPushTracker  tracker;
        PistonMotionInfo   infoA{10, makeSegment(T - 1, 0.0f, 1.0f, 4.0f), true};
        PistonMotionLookup lookup = [&](BlockPos3i const& pos) -> std::optional<PistonMotionInfo> {
            return pos == pistonA ? std::optional<PistonMotionInfo>{infoA} : std::nullopt;
        };

        for (int64_t step = 0; step <= 4; ++step) {
            int64_t const tick = T + step;
            if (step == 0) tracker.recordPush(actorRuntimeId, pistonA, {0.5f, 0.0f, 0.0f}, true, tick, tick);
            if (step == 1) tracker.recordPush(actorRuntimeId, pistonA, {0.5f, 0.0f, 0.0f}, false, tick, tick);

            int const maxQuarter = (step == 4) ? 0 : 3;
            for (int q = 0; q <= maxQuarter; ++q) {
                float const  alpha    = 0.25f * static_cast<float>(q);
                float const  basePose = replaySinglePushPoseX(tick, alpha);
                double const vTime    = visualTime(tick, alpha);

                auto const off1 = tracker.visualOffset(actorRuntimeId, tick, alpha, vTime, lookup);
                auto const off2 = tracker.visualOffset(actorRuntimeId, tick, alpha, vTime, lookup);

                CHECK(off2.x == doctest::Approx(off1.x));
                CHECK(off2.y == doctest::Approx(off1.y));
                CHECK(off2.z == doctest::Approx(off1.z));

                float const expectedX = x0 + (static_cast<float>(step) + alpha) / 4.0f;
                CHECK(basePose + off1.x == doctest::Approx(expectedX));
                CHECK(off1.y == doctest::Approx(0.0f));
                CHECK(off1.z == doctest::Approx(0.0f));

                if (step == 3 && q == 3) {
                    CHECK(off1.x == doctest::Approx(-0.0625f));
                    CHECK_FALSE(tracker.empty());
                }
            }
        }
        CHECK(tracker.empty());
    }

    SUBCASE("paused replay stability and seek reset") {
        EntityPushTracker  tracker;
        PistonMotionInfo   infoA{10, makeSegment(T - 1, 0.0f, 1.0f, 4.0f), true};
        PistonMotionLookup lookup = [&](BlockPos3i const& pos) -> std::optional<PistonMotionInfo> {
            return pos == pistonA ? std::optional<PistonMotionInfo>{infoA} : std::nullopt;
        };

        tracker.recordPush(actorRuntimeId, pistonA, {0.5f, 0.0f, 0.0f}, true, T, T);
        tracker.recordPush(actorRuntimeId, pistonA, {0.5f, 0.0f, 0.0f}, false, T + 1, T + 1);

        // Frozen mid-stroke during the second half of the native push.
        double const frozenVTime1 = visualTime(T + 1, 0.5f);
        for (int i = 0; i < 8; ++i) {
            auto const off = tracker.visualOffset(actorRuntimeId, T + 1, 0.5f, frozenVTime1, lookup);
            CHECK(off.x == doctest::Approx(-0.375f));
            CHECK(off.y == doctest::Approx(0.0f));
            CHECK(off.z == doctest::Approx(0.0f));
            CHECK_FALSE(tracker.empty());
        }

        // Frozen mid-stroke after the native push finished.
        double const frozenVTime2 = visualTime(T + 2, 0.25f);
        for (int i = 0; i < 8; ++i) {
            auto const off = tracker.visualOffset(actorRuntimeId, T + 2, 0.25f, frozenVTime2, lookup);
            CHECK(off.x == doctest::Approx(-0.4375f));
            CHECK(off.y == doctest::Approx(0.0f));
            CHECK(off.z == doctest::Approx(0.0f));
            CHECK_FALSE(tracker.empty());
        }

        // Seek or replay restart clears all tracked push state immediately.
        tracker.clear();
        CHECK(tracker.empty());
        auto const clearedOff = tracker.visualOffset(actorRuntimeId, T + 2, 0.25f, frozenVTime2, lookup);
        CHECK(clearedOff.x == doctest::Approx(0.0f));
        CHECK(clearedOff.y == doctest::Approx(0.0f));
        CHECK(clearedOff.z == doctest::Approx(0.0f));
        CHECK(tracker.empty());
    }

    SUBCASE("chained back-to-back and overlapping same-direction pushes") {
        // Back-to-back: Piston A [T..T+4], Piston B [T+4..T+8].
        {
            EntityPushTracker  tracker;
            PistonMotionInfo   infoA{10, makeSegment(T - 1, 0.0f, 1.0f, 4.0f), true};
            PistonMotionInfo   infoB{11, makeSegment(T + 3, 0.0f, 1.0f, 4.0f), true};
            PistonMotionLookup lookup = [&](BlockPos3i const& pos) -> std::optional<PistonMotionInfo> {
                if (pos == pistonA) return infoA;
                if (pos == pistonB) return infoB;
                return std::nullopt;
            };

            auto const backToBackBasePoseX = [&](int64_t tick, float alpha) -> float {
                if (tick == T) return x0 + 0.5f * alpha;
                if (tick == T + 1) return x0 + 0.5f + 0.5f * alpha;
                if (tick == T + 2 || tick == T + 3) return x0 + 1.0f;
                if (tick == T + 4) return x0 + 1.0f + 0.5f * alpha;
                if (tick == T + 5) return x0 + 1.5f + 0.5f * alpha;
                return x0 + 2.0f;
            };

            float prevVisualX = x0;
            bool  firstSample = true;
            for (int64_t step = 0; step <= 8; ++step) {
                int64_t const tick = T + step;
                if (step == 0) tracker.recordPush(actorRuntimeId, pistonA, {0.5f, 0.0f, 0.0f}, true, tick, tick);
                if (step == 1) tracker.recordPush(actorRuntimeId, pistonA, {0.5f, 0.0f, 0.0f}, false, tick, tick);
                if (step == 4) tracker.recordPush(actorRuntimeId, pistonB, {0.5f, 0.0f, 0.0f}, true, tick, tick);
                if (step == 5) tracker.recordPush(actorRuntimeId, pistonB, {0.5f, 0.0f, 0.0f}, false, tick, tick);

                int const maxQuarter = (step == 8) ? 0 : 3;
                for (int q = 0; q <= maxQuarter; ++q) {
                    float const alpha    = 0.25f * static_cast<float>(q);
                    float const basePose = backToBackBasePoseX(tick, alpha);
                    auto const off = tracker.visualOffset(actorRuntimeId, tick, alpha, visualTime(tick, alpha), lookup);
                    float const visualX  = basePose + off.x;
                    float const expected = x0 + (static_cast<float>(step) + alpha) / 4.0f;
                    CHECK(visualX == doctest::Approx(expected));
                    if (firstSample) {
                        CHECK(visualX == doctest::Approx(x0));
                        firstSample = false;
                    } else {
                        CHECK(visualX - prevVisualX == doctest::Approx(0.0625f));
                    }
                    prevVisualX = visualX;
                }
            }
            CHECK(tracker.empty());
        }

        // Overlapping: Piston A [T..T+4], Piston B [T+2..T+6].
        {
            EntityPushTracker  tracker;
            PistonMotionInfo   infoA{10, makeSegment(T - 1, 0.0f, 1.0f, 4.0f), true};
            PistonMotionInfo   infoB{12, makeSegment(T + 1, 0.0f, 1.0f, 4.0f), true};
            PistonMotionLookup lookup = [&](BlockPos3i const& pos) -> std::optional<PistonMotionInfo> {
                if (pos == pistonA) return infoA;
                if (pos == pistonB) return infoB;
                return std::nullopt;
            };

            auto const overlapBasePoseX = [&](int64_t tick, float alpha) -> float {
                if (tick == T) return x0 + 0.5f * alpha;
                if (tick == T + 1) return x0 + 0.5f + 0.5f * alpha;
                if (tick == T + 2) return x0 + 1.0f + 0.5f * alpha;
                if (tick == T + 3) return x0 + 1.5f + 0.5f * alpha;
                return x0 + 2.0f;
            };

            float prevVisualX = x0;
            bool  firstSample = true;
            for (int64_t step = 0; step <= 6; ++step) {
                int64_t const tick = T + step;
                if (step == 0) tracker.recordPush(actorRuntimeId, pistonA, {0.5f, 0.0f, 0.0f}, true, tick, tick);
                if (step == 1) tracker.recordPush(actorRuntimeId, pistonA, {0.5f, 0.0f, 0.0f}, false, tick, tick);
                if (step == 2) tracker.recordPush(actorRuntimeId, pistonB, {0.5f, 0.0f, 0.0f}, true, tick, tick);
                if (step == 3) tracker.recordPush(actorRuntimeId, pistonB, {0.5f, 0.0f, 0.0f}, false, tick, tick);

                int const maxQuarter = (step == 6) ? 0 : 3;
                for (int q = 0; q <= maxQuarter; ++q) {
                    float const alpha    = 0.25f * static_cast<float>(q);
                    float const basePose = overlapBasePoseX(tick, alpha);
                    auto const off = tracker.visualOffset(actorRuntimeId, tick, alpha, visualTime(tick, alpha), lookup);
                    float const visualX = basePose + off.x;
                    float const tRel    = static_cast<float>(step) + alpha;
                    float const uA      = std::clamp(tRel / 4.0f, 0.0f, 1.0f);
                    float const uB      = std::clamp((tRel - 2.0f) / 4.0f, 0.0f, 1.0f);
                    CHECK(visualX == doctest::Approx(x0 + uA + uB));
                    if (firstSample) {
                        CHECK(visualX == doctest::Approx(x0));
                        firstSample = false;
                    } else {
                        float const delta = visualX - prevVisualX;
                        CHECK(delta > 0.05f);
                        CHECK(delta < 0.13f);
                    }
                    prevVisualX = visualX;
                }
            }
            CHECK(tracker.empty());
        }
    }

    SUBCASE("single-tick second-half push curve (full, near-full, and small)") {
        // 1. Single-tick full-block push (firstHalf = false, delta = {1.0, 0, 0}, duration = 4gt).
        {
            EntityPushTracker  tracker;
            PistonMotionInfo   infoA{10, makeSegment(T - 1, 0.0f, 1.0f, 4.0f), true};
            PistonMotionLookup lookup = [&](BlockPos3i const& pos) -> std::optional<PistonMotionInfo> {
                return pos == pistonA ? std::optional<PistonMotionInfo>{infoA} : std::nullopt;
            };

            auto const singleTickFullBasePoseX = [&](int64_t tick, float alpha) -> float {
                if (tick == T) return x0 + 1.0f * alpha;
                return x0 + 1.0f;
            };

            tracker.recordPush(actorRuntimeId, pistonA, {1.0f, 0.0f, 0.0f}, false, T, T);

            for (int64_t step = 0; step <= 4; ++step) {
                int64_t const tick       = T + step;
                int const     maxQuarter = (step == 4) ? 0 : 3;
                for (int q = 0; q <= maxQuarter; ++q) {
                    float const alpha    = 0.25f * static_cast<float>(q);
                    float const basePose = singleTickFullBasePoseX(tick, alpha);
                    auto const off = tracker.visualOffset(actorRuntimeId, tick, alpha, visualTime(tick, alpha), lookup);
                    float const expectedX = x0 + (static_cast<float>(step) + alpha) / 4.0f;
                    CHECK(basePose + off.x == doctest::Approx(expectedX));
                    CHECK(off.y == doctest::Approx(0.0f));
                    CHECK(off.z == doctest::Approx(0.0f));
                }
            }
            CHECK(tracker.empty());

            // End-of-tick (alpha = 1.0f) samples at T, T+1, T+2, T+3.
            EntityPushTracker trackerEot;
            trackerEot.recordPush(actorRuntimeId, pistonA, {1.0f, 0.0f, 0.0f}, false, T, T);
            float const expectedEotOffsets[4] = {-0.75f, -0.50f, -0.25f, 0.00f};
            for (int64_t step = 0; step < 4; ++step) {
                int64_t const tick = T + step;
                auto const    off = trackerEot.visualOffset(actorRuntimeId, tick, 1.0f, visualTime(tick, 1.0f), lookup);
                CHECK(off.x == doctest::Approx(expectedEotOffsets[step]));
                CHECK(off.y == doctest::Approx(0.0f));
                CHECK(off.z == doctest::Approx(0.0f));
            }
        }

        // 2. Single-tick near-full push (firstHalf = false, delta = {0.95, 0, 0}, duration = 4gt).
        {
            EntityPushTracker  tracker;
            PistonMotionInfo   infoA{10, makeSegment(T - 1, 0.0f, 1.0f, 4.0f), true};
            PistonMotionLookup lookup = [&](BlockPos3i const& pos) -> std::optional<PistonMotionInfo> {
                return pos == pistonA ? std::optional<PistonMotionInfo>{infoA} : std::nullopt;
            };

            tracker.recordPush(actorRuntimeId, pistonA, {0.95f, 0.0f, 0.0f}, false, T, T);

            // u = 0.05 (T + 0.20): contact point -> smoothPush = 0.0, nativePush = 0.95 * 0.20 = 0.19.
            auto const offContact = tracker.visualOffset(actorRuntimeId, T, 0.2f, visualTime(T, 0.2f), lookup);
            CHECK(0.95f * 0.2f + offContact.x == doctest::Approx(0.0f));

            // u = 0.525 (T + 2.10): midpoint of [0.05, 1.0] -> smoothPush = 0.475, nativePush = 0.95.
            auto const offMid = tracker.visualOffset(actorRuntimeId, T + 2, 0.1f, visualTime(T + 2, 0.1f), lookup);
            CHECK(0.95f + offMid.x == doctest::Approx(0.475f));

            // u = 1.0 (T + 4.00): end of stroke -> smoothPush = 0.95, nativePush = 0.95.
            auto const offEnd = tracker.visualOffset(actorRuntimeId, T + 4, 0.0f, visualTime(T + 4, 0.0f), lookup);
            CHECK(0.95f + offEnd.x == doctest::Approx(0.95f));
            CHECK(tracker.empty());
        }

        // 3. Single-tick small 2nd-half push (firstHalf = false, delta = {0.3, 0, 0}, duration = 4gt).
        {
            EntityPushTracker  tracker;
            PistonMotionInfo   infoA{10, makeSegment(T - 1, 0.0f, 1.0f, 4.0f), true};
            PistonMotionLookup lookup = [&](BlockPos3i const& pos) -> std::optional<PistonMotionInfo> {
                return pos == pistonA ? std::optional<PistonMotionInfo>{infoA} : std::nullopt;
            };

            tracker.recordPush(actorRuntimeId, pistonA, {0.3f, 0.0f, 0.0f}, false, T, T);

            // uContact = clamp(1.0 - 0.3, 0.0, 0.99) = 0.7 -> u <= 0.7 stays smoothPush = 0.0.
            auto const offHalf = tracker.visualOffset(actorRuntimeId, T + 2, 0.0f, visualTime(T + 2, 0.0f), lookup);
            CHECK(0.3f + offHalf.x == doctest::Approx(0.0f));
            auto const offContact = tracker.visualOffset(actorRuntimeId, T + 2, 0.8f, visualTime(T + 2, 0.8f), lookup);
            CHECK(0.3f + offContact.x == doctest::Approx(0.0f));

            // u = 0.85 (T + 3.40 -> vis T + 2.40) -> smoothPush = 0.15.
            auto const offMid = tracker.visualOffset(actorRuntimeId, T + 3, 0.4f, visualTime(T + 3, 0.4f), lookup);
            CHECK(0.3f + offMid.x == doctest::Approx(0.15f));

            // u = 1.0 -> smoothPush = 0.30.
            auto const offEnd = tracker.visualOffset(actorRuntimeId, T + 4, 0.0f, visualTime(T + 4, 0.0f), lookup);
            CHECK(0.3f + offEnd.x == doctest::Approx(0.30f));
            CHECK(tracker.empty());
        }
    }

    SUBCASE("single-tick second-half small graze and large bounce launch curves") {
        // Small graze (delta = {0.1, 0, 0}, !firstHalf) -> uContact = 0.9.
        {
            EntityPushTracker  tracker;
            PistonMotionInfo   infoA{10, makeSegment(T - 1, 0.0f, 1.0f, 4.0f), true};
            PistonMotionLookup lookup = [&](BlockPos3i const& pos) -> std::optional<PistonMotionInfo> {
                return pos == pistonA ? std::optional<PistonMotionInfo>{infoA} : std::nullopt;
            };

            tracker.recordPush(actorRuntimeId, pistonA, {0.1f, 0.0f, 0.0f}, false, T, T);

            auto const offHalf = tracker.visualOffset(actorRuntimeId, T + 2, 0.0f, visualTime(T + 2, 0.0f), lookup);
            CHECK(0.1f + offHalf.x == doctest::Approx(0.0f));
            auto const offQ3 = tracker.visualOffset(actorRuntimeId, T + 3, 0.0f, visualTime(T + 3, 0.0f), lookup);
            CHECK(0.1f + offQ3.x == doctest::Approx(0.0f));
            auto const offContact = tracker.visualOffset(actorRuntimeId, T + 3, 0.6f, visualTime(T + 3, 0.6f), lookup);
            CHECK(0.1f + offContact.x == doctest::Approx(0.0f));

            // u = 0.95 -> smoothPush = 0.05.
            auto const offMid = tracker.visualOffset(actorRuntimeId, T + 3, 0.8f, visualTime(T + 3, 0.8f), lookup);
            CHECK(0.1f + offMid.x == doctest::Approx(0.05f));

            // u = 1.0 -> smoothPush = 0.10.
            auto const offEnd = tracker.visualOffset(actorRuntimeId, T + 4, 0.0f, visualTime(T + 4, 0.0f), lookup);
            CHECK(0.1f + offEnd.x == doctest::Approx(0.10f));
            CHECK(tracker.empty());
        }

        // Large bounce launch (delta = {1.5, 0, 0}, !firstHalf) -> len > 1.05 -> uContact = 0.5.
        {
            EntityPushTracker  tracker;
            PistonMotionInfo   infoA{10, makeSegment(T - 1, 0.0f, 1.0f, 4.0f), true};
            PistonMotionLookup lookup = [&](BlockPos3i const& pos) -> std::optional<PistonMotionInfo> {
                return pos == pistonA ? std::optional<PistonMotionInfo>{infoA} : std::nullopt;
            };

            tracker.recordPush(actorRuntimeId, pistonA, {1.5f, 0.0f, 0.0f}, false, T, T);

            auto const offQ1 = tracker.visualOffset(actorRuntimeId, T + 1, 0.0f, visualTime(T + 1, 0.0f), lookup);
            CHECK(1.5f + offQ1.x == doctest::Approx(0.0f));
            auto const offHalf = tracker.visualOffset(actorRuntimeId, T + 2, 0.0f, visualTime(T + 2, 0.0f), lookup);
            CHECK(1.5f + offHalf.x == doctest::Approx(0.0f));

            // u = 0.75 -> smoothPush = 0.75.
            auto const offQ3 = tracker.visualOffset(actorRuntimeId, T + 3, 0.0f, visualTime(T + 3, 0.0f), lookup);
            CHECK(1.5f + offQ3.x == doctest::Approx(0.75f));

            // u = 1.0 -> smoothPush = 1.50.
            auto const offEnd = tracker.visualOffset(actorRuntimeId, T + 4, 0.0f, visualTime(T + 4, 0.0f), lookup);
            CHECK(1.5f + offEnd.x == doctest::Approx(1.50f));
            CHECK(tracker.empty());
        }
    }

    SUBCASE("opposite-stroke push on same piston does not merge into a zero-sum leg") {
        EntityPushTracker tracker;
        PistonMotionInfo  infoExtend{10, makeSegment(T, 0.0f, 1.0f, 4.0f), true};
        PistonMotionInfo  infoRetract{11, makeSegment(T + 2, 1.0f, 0.0f, 4.0f), false};
        bool              retractActive = false;

        PistonMotionLookup lookup = [&](BlockPos3i const& pos) -> std::optional<PistonMotionInfo> {
            if (pos != pistonA) return std::nullopt;
            return retractActive ? std::optional<PistonMotionInfo>{infoRetract}
                                 : std::optional<PistonMotionInfo>{infoExtend};
        };

        tracker.recordPush(actorRuntimeId, pistonA, {0.5f, 0.0f, 0.0f}, true, T, T);
        auto const firstOff = tracker.visualOffset(actorRuntimeId, T, 0.0f, static_cast<double>(T), lookup);
        CHECK(firstOff.x == doctest::Approx(0.0f));

        retractActive = true;
        tracker.recordPush(actorRuntimeId, pistonA, {-0.5f, 0.0f, 0.0f}, false, T + 2, T + 2);

        // At T + 4: extend leg finishes and expires; opposite retract leg is still at u = 0.5 (offset = +0.5).
        auto const atT4 = tracker.visualOffset(actorRuntimeId, T + 4, 0.0f, static_cast<double>(T) + 4.0, lookup);
        CHECK(atT4.x == doctest::Approx(0.5f));
        CHECK_FALSE(tracker.empty());

        // At T + 5: retract leg reaches u = 0.75 -> smoothPush = -0.25, nativePush = -0.5 -> offset = +0.25.
        auto const atT5 = tracker.visualOffset(actorRuntimeId, T + 5, 0.0f, static_cast<double>(T) + 5.0, lookup);
        CHECK(atT5.x == doctest::Approx(0.25f));
        CHECK_FALSE(tracker.empty());

        // At T + 6: retract leg finishes cleanly.
        auto const atT6 = tracker.visualOffset(actorRuntimeId, T + 6, 0.0f, static_cast<double>(T) + 6.0, lookup);
        CHECK(atT6.x == doctest::Approx(0.0f));
        CHECK(tracker.empty());
    }

    SUBCASE("ultra slow-mo keeps push alive across 200+ client ticks") {
        EntityPushTracker  tracker;
        PistonMotionInfo   infoA{10, makeSegment(100, 0.0f, 1.0f, 4.0f), true};
        PistonMotionLookup lookup = [&](BlockPos3i const& pos) -> std::optional<PistonMotionInfo> {
            return pos == pistonA ? std::optional<PistonMotionInfo>{infoA} : std::nullopt;
        };

        tracker.recordPush(actorRuntimeId, pistonA, {1.0f, 0.0f, 0.0f}, false, 1000, 100);

        // 200 client ticks later (nativeTick = 1200) while visualTime is only halfway through (102.0 -> u = 0.5).
        auto const midOff = tracker.visualOffset(actorRuntimeId, 1200, 0.0f, 102.0, lookup);
        CHECK(midOff.x == doctest::Approx(-0.5f));
        CHECK(midOff.y == doctest::Approx(0.0f));
        CHECK(midOff.z == doctest::Approx(0.0f));
        CHECK_FALSE(tracker.empty());

        // Visual-tick pruning at 102 also keeps the leg alive.
        tracker.prune(102);
        auto const stillAliveOff = tracker.visualOffset(actorRuntimeId, 1200, 0.0f, 102.0, lookup);
        CHECK(stillAliveOff.x == doctest::Approx(-0.5f));
        CHECK_FALSE(tracker.empty());

        // Completes cleanly at visualTime = 104.0 (400 client ticks later).
        auto const endOff = tracker.visualOffset(actorRuntimeId, 1400, 0.0f, 104.0, lookup);
        CHECK(endOff.x == doctest::Approx(0.0f));
        CHECK(tracker.empty());
    }

    SUBCASE("legacy paused Playback fallback stays constant across 200 frozen frames") {
        EntityPushTracker  tracker;
        PistonMotionInfo   infoA{10, makeSegment(T - 1, 0.0f, 1.0f, 4.0f), true};
        PistonMotionLookup lookup = [&](BlockPos3i const& pos) -> std::optional<PistonMotionInfo> {
            return pos == pistonA ? std::optional<PistonMotionInfo>{infoA} : std::nullopt;
        };

        tracker.recordPush(actorRuntimeId, pistonA, {1.0f, 0.0f, 0.0f}, false, T, T);

        double const frozenVis = visualTime(T, 0.5f);
        for (int frame = 0; frame < 200; ++frame) {
            auto const off = tracker.visualOffset(actorRuntimeId, T, 0.5f, frozenVis, lookup);
            CHECK(off.x == doctest::Approx(-0.375f));
            CHECK(off.y == doctest::Approx(0.0f));
            CHECK(off.z == doctest::Approx(0.0f));
            CHECK_FALSE(tracker.empty());
        }
    }
}
