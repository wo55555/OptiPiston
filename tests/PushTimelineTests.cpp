#include <doctest/doctest.h>

#include "core/PushTimeline.h"
#include "core/Segment.h"

#include <cmath>
#include <optional>

using namespace optipiston::core;

namespace {

// Drives one pushed cell frame by frame against a model of the chunk mesh and checks the single-drawer rule.
struct Scene {
    PushTimeline timeline;
    Segment      segment{};
    bool         carriesActor{};

    double   dt{0.25};     // visual ticks per frame
    double   latency{0.3}; // request to commit, in visual ticks
    double   time{};       // visual time of the current frame
    int64_t  tick{};
    uint64_t frame{1};

    bool                    landed{}; // the real block exists in the cell
    bool                    visible{true};
    std::optional<double>   commitAt; // when the pending build goes live
    std::optional<uint64_t> commitFrame; // the frame the mesh with the block went on screen
    int                     promoteFrames{-1}; // frames from commit to the game showing it; -1 shows it at once
    std::optional<uint64_t> showAt;
    std::optional<uint64_t> actorFrom; // the landed cell's own actor draws from this frame on

    int zeroFrames{};
    int mismatches{};
    int proxyFrames{};
    int meshFrames{};

    Scene(int64_t startTick, float duration, bool actor) : carriesActor(actor) {
        segment = makeSegment(startTick, 0.0f, 1.0f, duration);
        timeline.start(1, segment, actor);
        time = static_cast<double>(startTick) - 1.0;
        tick = startTick;
    }

    [[nodiscard]] bool   meshShows() const { return commitFrame && frame > *commitFrame; }
    [[nodiscard]] double offset() const { return segmentValue(segment, time) - segment.to; }

    void requestRemesh(bool accepted) {
        if (accepted) commitAt = time + latency;
    }

    void land() {
        landed = true;
        timeline.blockLanded();
    }

    void check() {
        auto const drawer = timeline.drawer(frame);
        bool const proxy  = drawer == PushDrawer::Proxy;
        bool const mesh   = drawer == PushDrawer::Mesh;
        bool const game   = drawer == PushDrawer::Vanilla;
        if (visible && drawer == PushDrawer::None) ++zeroFrames;
        if (visible && !proxy && !mesh && !game) ++mismatches;
        // The mesh may only be the drawer once it really shows the block.
        if (mesh && !meshShows()) ++mismatches;
        // The game only draws a cell whose real block has not been suppressed.
        if (game && timeline.meshSuppressed()) ++mismatches;
        // Two drawers at once must agree on the position.
        if (proxy && meshShows() && std::abs(offset()) > 0.2) ++mismatches;
        // The suppressed mesh never shows the block.
        if (timeline.meshSuppressed() && meshShows()) ++mismatches;
        if (proxy) ++proxyFrames;
        if (mesh) ++meshFrames;
    }

    // One rendered frame; events are applied in the order the hooks run.
    void step() {
        time           += dt;
        auto const now  = static_cast<int64_t>(std::floor(time)) + 1;
        if (now != tick) {
            tick = now;
            requestRemesh(timeline.tick(tick, time));
        }
        if (timeline.shouldRequestRemesh(time, latency + dt)) requestRemesh(timeline.remeshRequested(time));
        if (commitAt && time >= *commitAt && timeline.awaitingMesh()) {
            if (promoteFrames < 0) {
                timeline.meshCommitted(frame);
                commitFrame = frame;
            } else {
                timeline.meshCommitted(frame, false);
                showAt = frame + static_cast<uint64_t>(promoteFrames);
            }
            commitAt.reset();
        }
        if (showAt && frame >= *showAt) {
            timeline.meshShown(frame);
            commitFrame = frame;
            showAt.reset();
        }
        if (actorFrom && frame >= *actorFrom) timeline.landedActorSeen(frame);
        check();
        ++frame;
        timeline.frameAdvanced(frame);
    }

    void run(int frames) {
        for (int i = 0; i < frames; ++i) step();
    }

    void runUntilTick(int64_t until) {
        while (tick < until) step();
    }
};

} // namespace

TEST_CASE("a plain push has one drawer per frame and ends on the mesh") {
    for (float duration : {2.0f, 3.0f, 4.0f}) {
        Scene scene(100, duration, false);
        scene.runUntilTick(101);
        scene.land();
        scene.runUntilTick(110);
        CHECK(scene.zeroFrames == 0);
        CHECK(scene.mismatches == 0);
        CHECK(scene.proxyFrames > 0);
        CHECK(scene.meshFrames > 0);
        CHECK(scene.timeline.state() == PushState::Done);
        CHECK(scene.timeline.drawer(scene.frame) == PushDrawer::Mesh);
    }
}

TEST_CASE("the proxy keeps drawing until the mesh with the block is on screen") {
    Scene scene(50, 4.0f, false);
    scene.latency = 1.6; // slow build
    scene.runUntilTick(51);
    scene.land();
    scene.runUntilTick(58);
    CHECK(scene.mismatches == 0);
    CHECK(scene.zeroFrames == 0);
    CHECK(scene.timeline.state() == PushState::Done);
}

TEST_CASE("a committed mesh hands over only once the game shows it") {
    for (bool actor : {false, true}) {
        Scene quick(50, 4.0f, actor);
        quick.runUntilTick(51);
        quick.land();
        quick.actorFrom = quick.frame + 30;
        quick.runUntilTick(62);

        Scene scene(50, 4.0f, actor);
        scene.promoteFrames = 8;
        scene.runUntilTick(51);
        scene.land();
        scene.actorFrom = scene.frame + 30;
        scene.runUntilTick(54);
        CHECK_FALSE(scene.timeline.awaitingMesh());
        scene.runUntilTick(62);
        CHECK(scene.zeroFrames == 0);
        CHECK(scene.mismatches == 0);
        CHECK(scene.timeline.state() == PushState::Done);
        CHECK(scene.timeline.drawer(scene.frame) == PushDrawer::Mesh);
        if (!actor) CHECK(scene.proxyFrames >= quick.proxyFrames + 8);
    }
}

TEST_CASE("the mesh is suppressed only between landing and the re-mesh request") {
    Scene scene(10, 4.0f, false);
    CHECK_FALSE(scene.timeline.meshSuppressed());
    scene.land();
    CHECK(scene.timeline.meshSuppressed());
    scene.runUntilTick(16);
    CHECK_FALSE(scene.timeline.meshSuppressed());
    CHECK(scene.timeline.state() != PushState::Animating);
}

TEST_CASE("a block that has not landed when the visual ends stays on the proxy for a while") {
    Scene scene(20, 2.0f, false);
    scene.runUntilTick(20 + 4 + 5);
    CHECK(scene.timeline.state() == PushState::Animating);
    CHECK(scene.timeline.drawer(scene.frame) == PushDrawer::Proxy);
    CHECK_FALSE(scene.timeline.meshSuppressed());
    CHECK(scene.offset() == doctest::Approx(0.0));
    CHECK(scene.mismatches == 0);
}

TEST_CASE("a block that lands during the overrun re-meshes and ends on the mesh") {
    for (bool actor : {false, true}) {
        Scene scene(20, 2.0f, actor);
        scene.runUntilTick(20 + 4 + 5);
        scene.land();
        CHECK(scene.timeline.meshSuppressed());
        scene.actorFrom = scene.frame + 8;
        scene.runUntilTick(20 + 4 + 5 + 10);
        CHECK(scene.timeline.state() == PushState::Done);
        CHECK(scene.timeline.drawer(scene.frame) == PushDrawer::Mesh);
        CHECK(scene.mismatches == 0);
        CHECK(scene.zeroFrames == 0);
    }
}

TEST_CASE("a block that never lands goes to the game after the overrun") {
    Scene scene(20, 2.0f, false);
    scene.runUntilTick(20 + 4 + DefaultOverrunTicks - 1);
    CHECK(scene.timeline.state() == PushState::Animating);
    scene.runUntilTick(20 + 4 + DefaultOverrunTicks + 1);
    CHECK(scene.timeline.state() == PushState::Done);
    CHECK(scene.timeline.drawer(scene.frame) == PushDrawer::Vanilla);
    CHECK_FALSE(scene.timeline.meshSuppressed());
    CHECK(scene.mismatches == 0);
}


TEST_CASE("only an expired, unlanded cell awaits its landing") {
    PushTimeline timeline;
    timeline.start(1, makeSegment(100, 0.0f, 1.0f, 4.0f), false);
    CHECK_FALSE(timeline.awaitsLanding(102));
    CHECK(timeline.awaitsLanding(106));
    timeline.blockLanded();
    CHECK_FALSE(timeline.awaitsLanding(106));
}

TEST_CASE("a clock that jumps back does not hold an unlanded cell") {
    PushTimeline timeline;
    timeline.start(1, makeSegment(500, 0.0f, 1.0f, 4.0f), false);
    CHECK_FALSE(timeline.tick(3, 2.0));
    CHECK(timeline.state() == PushState::Done);
}

TEST_CASE("a carried actor stays on the proxy until the landed actor is drawn") {
    Scene scene(100, 3.0f, true);
    scene.runUntilTick(101);
    scene.land();
    CHECK(scene.timeline.coversLandedActor());
    // No early re-mesh for a cell with an actor: the request only comes when the visual is over.
    scene.runUntilTick(103);
    CHECK(scene.timeline.state() == PushState::Animating);
    scene.actorFrom = scene.frame + 16;
    scene.runUntilTick(105);
    CHECK_FALSE(scene.timeline.coversLandedActor());
    scene.run(200);
    CHECK(scene.timeline.state() == PushState::Done);
    CHECK(scene.timeline.handoverEnd() == HandoverEnd::ActorSeen);
    CHECK(scene.zeroFrames == 0);
    CHECK(scene.mismatches == 0);
}

TEST_CASE("a carried actor that never shows is dropped by the deadline") {
    Scene scene(100, 4.0f, true);
    scene.runUntilTick(101);
    scene.land();
    scene.runUntilTick(125);
    CHECK(scene.timeline.state() == PushState::Done);
    CHECK(scene.timeline.handoverEnd() == HandoverEnd::Timeout);
    CHECK(scene.zeroFrames == 0);
    CHECK(scene.mismatches == 0);
}

TEST_CASE("a handover ends at once when the landed actor was already drawing") {
    Scene scene(100, 4.0f, true);
    scene.actorFrom = 1;
    scene.runUntilTick(101);
    scene.land();
    scene.runUntilTick(112);
    CHECK(scene.timeline.state() == PushState::Done);
    CHECK(scene.timeline.handoverEnd() == HandoverEnd::ActorSeen);
    CHECK(scene.mismatches == 0);
}

TEST_CASE("a landed block keeps its proxy until its mesh is live, however long that takes") {
    for (bool actor : {false, true}) {
        Scene scene(100, 3.0f, actor);
        scene.latency = 1.0e6;
        scene.runUntilTick(101);
        scene.land();
        scene.runUntilTick(2000);
        CHECK(scene.timeline.state() == PushState::Landing);
        CHECK(scene.timeline.drawer(scene.frame) == PushDrawer::Proxy);
        scene.timeline.meshCommitted(scene.frame);
        scene.actorFrom = scene.frame + 1;
        scene.run(200);
        CHECK(scene.timeline.state() == PushState::Done);
        CHECK(scene.timeline.drawer(scene.frame) == PushDrawer::Mesh);
        CHECK(scene.zeroFrames == 0);
    }
}

TEST_CASE("a commit before the request does not count") {
    Scene scene(100, 4.0f, false);
    scene.runUntilTick(101);
    scene.land();
    // A build that started before the release goes live while the block is still suppressed.
    scene.timeline.meshCommitted(scene.frame);
    scene.run(4);
    CHECK(scene.timeline.drawer(scene.frame) == PushDrawer::Proxy);
    CHECK(scene.timeline.state() == PushState::Animating);
    scene.runUntilTick(112);
    CHECK(scene.timeline.state() == PushState::Done);
    CHECK(scene.mismatches == 0);
    CHECK(scene.zeroFrames == 0);
}

TEST_CASE("only the first commit after the request counts") {
    Scene scene(100, 4.0f, false);
    scene.latency = 100.0; // the scene never commits by itself
    scene.runUntilTick(101);
    scene.land();
    while (scene.timeline.state() == PushState::Animating) scene.step();
    REQUIRE(scene.timeline.state() == PushState::Landing);
    auto const now = scene.frame;
    scene.timeline.meshCommitted(now + 40);
    scene.timeline.meshCommitted(now + 1); // a second commit must not move the live frame earlier
    CHECK(scene.timeline.drawer(now + 1) == PushDrawer::Proxy);
    CHECK(scene.timeline.drawer(now + 40) == PushDrawer::Proxy);
    CHECK(scene.timeline.drawer(now + 41) == PushDrawer::Mesh);
}

TEST_CASE("a block picked up before landing goes to the newer cell") {
    Scene first(100, 4.0f, false);
    first.runUntilTick(101);
    first.timeline.supersededBy(2);
    first.visible = false; // the newer cell's proxy carries it on
    CHECK(first.timeline.drawer(first.frame) == PushDrawer::None);
    CHECK_FALSE(first.timeline.meshSuppressed());
    first.run(8);
    CHECK(first.timeline.drawer(first.frame) == PushDrawer::None);

    // The successor starts mid-flight and draws through to its own landing.
    Scene second(102, 4.0f, false);
    second.runUntilTick(104);
    second.land();
    second.runUntilTick(114);
    CHECK(second.zeroFrames == 0);
    CHECK(second.mismatches == 0);
    CHECK(second.timeline.state() == PushState::Done);
}

TEST_CASE("a landed block picked up again stops drawing from the old cell") {
    Scene scene(100, 4.0f, false);
    scene.runUntilTick(101);
    scene.land();
    scene.runUntilTick(104);
    scene.timeline.supersededBy(9);
    CHECK(scene.timeline.drawer(scene.frame) == PushDrawer::None);
    CHECK_FALSE(scene.timeline.meshSuppressed());
    CHECK_FALSE(scene.timeline.awaitingMesh());
}

TEST_CASE("clearing mid-animation hands the cell back to the game") {
    Scene scene(100, 4.0f, true);
    scene.runUntilTick(101);
    scene.land();
    scene.run(3);
    scene.timeline.cleared();
    CHECK(scene.timeline.state() == PushState::Done);
    CHECK(scene.timeline.drawer(scene.frame) == PushDrawer::Vanilla);
    CHECK_FALSE(scene.timeline.meshSuppressed());
    CHECK_FALSE(scene.timeline.coversLandedActor());
}

TEST_CASE("an action cut short lands the block at once or gives it to the game") {
    Scene landed(100, 4.0f, false);
    landed.runUntilTick(101);
    landed.land();
    CHECK(landed.timeline.visualEnded(landed.time));
    CHECK(landed.timeline.state() == PushState::Landing);

    Scene flying(100, 4.0f, false);
    flying.runUntilTick(101);
    CHECK_FALSE(flying.timeline.visualEnded(flying.time));
    CHECK(flying.timeline.state() == PushState::Animating);
    CHECK(flying.timeline.drawer(flying.frame) == PushDrawer::Proxy);
}

TEST_CASE("early re-mesh only when the block landed, has no actor and little visual time is left") {
    PushTimeline plain;
    plain.start(1, makeSegment(100, 0.0f, 1.0f, 4.0f), false);
    CHECK_FALSE(plain.shouldRequestRemesh(103.9, 0.5));
    plain.blockLanded();
    CHECK_FALSE(plain.shouldRequestRemesh(102.0, 0.5));
    CHECK(plain.shouldRequestRemesh(103.6, 0.5));
    CHECK(plain.remeshRequested(103.6));
    CHECK_FALSE(plain.shouldRequestRemesh(103.9, 0.5));

    PushTimeline chest;
    chest.start(2, makeSegment(100, 0.0f, 1.0f, 4.0f), true);
    chest.blockLanded();
    CHECK_FALSE(chest.shouldRequestRemesh(103.9, 0.5));
    CHECK(chest.coversLandedActor());

    PushTimeline unlanded;
    unlanded.start(3, makeSegment(100, 0.0f, 1.0f, 4.0f), false);
    CHECK_FALSE(unlanded.remeshRequested(103.9));

    auto delayed     = makeSegment(100, 0.0f, 1.0f, 4.0f);
    delayed.length  += 1.0;
    delayed.lifetime = std::max(delayed.lifetime, delayed.length);
    PushTimeline corner;
    corner.start(4, delayed, false);
    corner.blockLanded();
    CHECK_FALSE(corner.shouldRequestRemesh(103.9, 0.5));
    CHECK_FALSE(corner.tick(105, 104.2));
    CHECK(corner.shouldRequestRemesh(104.6, 0.5));
    CHECK(corner.remeshRequested(104.6));
}

TEST_CASE("interrupting a landed animation enters landing and completes cleanly") {
    for (bool actor : {false, true}) {
        Scene scene(100, 4.0f, actor);
        scene.runUntilTick(101);
        scene.land();
        int64_t const cutTick = scene.tick;
        scene.timeline.interruptVisual(cutTick);
        scene.segment = scene.timeline.segment();
        CHECK(scene.timeline.segment().from == doctest::Approx(scene.timeline.segment().to));
        CHECK(scene.timeline.segment().length == 0.0);
        CHECK(scene.timeline.segment().lifetime == doctest::Approx(1.0));
        if (!actor) CHECK(scene.timeline.shouldRequestRemesh(scene.time, scene.latency + scene.dt));

        scene.step();
        if (!actor) CHECK(scene.timeline.state() == PushState::Landing);

        scene.actorFrom = scene.frame + 6;
        scene.runUntilTick(110);
        CHECK(scene.timeline.state() == PushState::Done);
        CHECK(scene.timeline.drawer(scene.frame) == PushDrawer::Mesh);
        CHECK(scene.zeroFrames == 0);
        CHECK(scene.mismatches == 0);
    }

    // Without early re-mesh, advancing past the clamped lifetime immediately triggers remesh on tick().
    PushTimeline actorTimeline;
    actorTimeline.start(1, makeSegment(100, 0.0f, 1.0f, 4.0f), true);
    actorTimeline.blockLanded();
    actorTimeline.interruptVisual(101);
    CHECK(actorTimeline.segment().length == 0.0);
    CHECK(actorTimeline.segment().lifetime == doctest::Approx(1.0));
    CHECK_FALSE(actorTimeline.tick(101, 100.5));
    CHECK(actorTimeline.tick(102, 101.0));
    CHECK(actorTimeline.state() == PushState::Landing);
}

TEST_CASE("interrupting an unlanded animation holds end pose until landing then requests remesh") {
    Scene scene(100, 4.0f, false);
    scene.runUntilTick(101);
    scene.timeline.interruptVisual(scene.tick);
    scene.segment = scene.timeline.segment();
    CHECK(scene.timeline.segment().from == doctest::Approx(scene.timeline.segment().to));
    CHECK(scene.timeline.segment().length == 0.0);
    CHECK(scene.timeline.segment().lifetime == doctest::Approx(1.0));

    scene.runUntilTick(103);
    CHECK(scene.timeline.state() == PushState::Animating);
    CHECK(scene.timeline.drawer(scene.frame) == PushDrawer::Proxy);
    CHECK(scene.timeline.awaitsLanding(scene.tick));
    CHECK(scene.offset() == doctest::Approx(0.0));
    CHECK_FALSE(scene.timeline.meshSuppressed());

    scene.land();
    CHECK(scene.timeline.meshSuppressed());
    CHECK(scene.timeline.shouldRequestRemesh(scene.time, scene.latency + scene.dt));
    scene.step();
    CHECK(scene.timeline.state() == PushState::Landing);

    scene.runUntilTick(110);
    CHECK(scene.timeline.state() == PushState::Done);
    CHECK(scene.timeline.drawer(scene.frame) == PushDrawer::Mesh);
    CHECK(scene.zeroFrames == 0);
    CHECK(scene.mismatches == 0);

    // Direct tick() after blockLanded() once the clamped lifetime has elapsed requests remesh immediately.
    PushTimeline unlanded;
    unlanded.start(2, makeSegment(100, 0.0f, 1.0f, 4.0f), false);
    unlanded.interruptVisual(101);
    CHECK_FALSE(unlanded.tick(102, 101.0));
    CHECK(unlanded.awaitsLanding(102));
    unlanded.blockLanded();
    CHECK(unlanded.tick(103, 102.0));
    CHECK(unlanded.state() == PushState::Landing);
}

TEST_CASE("interruptVisual is a no-op outside Animating") {
    auto const checkUnchanged = [](Segment const& a, Segment const& b) {
        CHECK(a.startTick == b.startTick);
        CHECK(a.from == b.from);
        CHECK(a.to == b.to);
        CHECK(a.length == b.length);
        CHECK(a.lifetime == b.lifetime);
    };

    // Landing
    PushTimeline landing;
    landing.start(1, makeSegment(100, 0.0f, 1.0f, 4.0f), true);
    landing.blockLanded();
    REQUIRE(landing.remeshRequested(103.5));
    REQUIRE(landing.state() == PushState::Landing);
    auto const landingSeg = landing.segment();
    landing.interruptVisual(101);
    CHECK(landing.state() == PushState::Landing);
    checkUnchanged(landing.segment(), landingSeg);

    // Handover
    PushTimeline handover;
    handover.start(2, makeSegment(100, 0.0f, 1.0f, 4.0f), true);
    handover.blockLanded();
    REQUIRE(handover.remeshRequested(103.5));
    handover.meshCommitted(1, true);
    handover.frameAdvanced(2);
    REQUIRE(handover.state() == PushState::Handover);
    auto const handoverSeg = handover.segment();
    handover.interruptVisual(101);
    CHECK(handover.state() == PushState::Handover);
    checkUnchanged(handover.segment(), handoverSeg);

    // Done
    PushTimeline done;
    REQUIRE(done.state() == PushState::Done);
    auto const doneSeg = done.segment();
    done.interruptVisual(101);
    CHECK(done.state() == PushState::Done);
    checkUnchanged(done.segment(), doneSeg);
}

TEST_CASE("interrupting a landed actor cell and requesting remesh enters landing immediately") {
    Scene scene(100, 4.0f, true);
    scene.runUntilTick(101);
    scene.land();
    REQUIRE(scene.timeline.state() == PushState::Animating);
    REQUIRE(scene.timeline.landed());
    REQUIRE(scene.timeline.meshSuppressed());
    REQUIRE_FALSE(scene.timeline.wantsActorSeen());

    scene.timeline.interruptVisual(scene.tick);
    scene.segment = scene.timeline.segment();
    bool const requested = scene.timeline.remeshRequested(scene.time);
    CHECK(requested);
    scene.requestRemesh(requested);

    // No 1-tick stall in Animating: mesh unsuppresses and actor handover begins on the same frame.
    CHECK(scene.timeline.state() == PushState::Landing);
    CHECK(scene.timeline.wantsActorSeen());
    CHECK_FALSE(scene.timeline.meshSuppressed());
    CHECK(scene.timeline.awaitingMesh());

    scene.actorFrom = scene.frame + 6;
    scene.runUntilTick(110);
    CHECK(scene.timeline.state() == PushState::Done);
    CHECK(scene.timeline.handoverEnd() == HandoverEnd::ActorSeen);
    CHECK(scene.timeline.drawer(scene.frame) == PushDrawer::Mesh);
    CHECK(scene.zeroFrames == 0);
    CHECK(scene.mismatches == 0);
}
