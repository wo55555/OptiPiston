#include "platform/Features.h"

#include "core/Clock.h"
#include "core/EntityMovement.h"
#include "core/Segment.h"
#include "core/Settings.h"

#include "ll/api/event/EventBus.h"
#include "ll/api/event/ListenerBase.h"
#include "ll/api/event/client/ClientExitLevelEvent.h"
#include "ll/api/event/world/ClientLevelTickEvent.h"
#include "ll/api/memory/Hook.h"

#include "mc/deps/core/math/Vec3.h"
#include "mc/deps/ecs/gamerefs_entity/EntityContext.h"
#include "mc/deps/vanilla_components/StateVectorComponent.h"
#include "mc/legacy/ActorUniqueID.h"
#include "mc/world/actor/Actor.h"
#include "mc/world/actor/ActorType.h"
#include "mc/world/level/BlockPos.h"
#include "mc/world/level/Level.h"
#include "mc/world/level/Tick.h"
#include "mc/world/level/block/actor/PistonBlockActor.h"

#include <atomic>
#include <cmath>
#include <cstdint>
#include <mutex>
#include <optional>
#include <vector>

namespace optipiston::platform {

namespace {

std::atomic_bool        gInstalled{false};
std::atomic_bool        gHasActivePushes{false};
std::atomic<int64_t>    gLastPruneTick{0};
std::mutex              gPushMutex;
core::EntityPushTracker gPushTracker;
::Level const*          gPushLevel{};

std::vector<ll::event::ListenerPtr> gListeners;

void clearPushState() {
    std::lock_guard const guard(gPushMutex);
    gPushTracker.clear();
    gPushLevel = nullptr;
    gHasActivePushes.store(false, std::memory_order_relaxed);
    gLastPruneTick.store(0, std::memory_order_relaxed);
}

#if defined(__clang__)
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wunused-variable"
#endif

LL_TYPE_INSTANCE_HOOK(
    OptiPistonEntityPushHook,
    ll::memory::HookPriority::Normal,
    ::PistonBlockActor,
    &::PistonBlockActor::moveEntityLastProgress,
    void,
    ::Actor& entity,
    ::Vec3   delta
) {
    if (!entity.mLevel || !entity.getLevel().isClientSide()
        || !core::pistonSettings().enabled.load(std::memory_order_relaxed)
        || !core::entitySettings().pistonPush.load(std::memory_order_relaxed)) {
        origin(entity, delta);
        return;
    }

    std::optional<::Vec3> prePos;
    if (auto state = entity.getEntityContext().tryGetComponent<::StateVectorComponent>()) {
        prePos = state->mPos.get();
    }
    float const progress = this->mProgress;

    origin(entity, delta);

    if (!prePos || entity.mRemoved) return;
    auto postState = entity.getEntityContext().tryGetComponent<::StateVectorComponent>();
    if (!postState) return;

    ::Vec3 const postPos = postState->mPos.get();
    // Covers both Extending (0 -> 0.5 -> 1) and Retracting (1 -> 0.5 -> 0).
    bool const firstHalf  = std::fabs(progress - 0.5f) < 0.25f;
    auto const nativeTick = static_cast<int64_t>(entity.getLevel().getCurrentTick().tickID);
    auto const clock      = pistonVisualClock();
    if (!clock) return;
    int64_t const visualTick = clock->tick;
    int64_t const actorId    = entity.getOrCreateUniqueID().rawID;
    auto const&   pos        = this->mPosition.get();

    std::lock_guard const guard(gPushMutex);
    auto const*           level = &entity.getLevel();
    if (gPushLevel != level) {
        gPushTracker.clear();
        gPushLevel = level;
    }
    gPushTracker.recordPush(
        actorId,
        core::BlockPos3i{pos.x, pos.y, pos.z},
        core::Vec3f{postPos.x - prePos->x, postPos.y - prePos->y, postPos.z - prePos->z},
        firstHalf,
        nativeTick,
        visualTick
    );
    if (!gPushTracker.empty()) gHasActivePushes.store(true, std::memory_order_relaxed);
}

LL_TYPE_INSTANCE_HOOK(
    OptiPistonEntityInterpHook,
    ll::memory::HookPriority::High,
    ::Actor,
    &::Actor::getInterpolatedPosition,
    ::Vec3,
    float a
) {
    ::Vec3 pos = origin(a);
    if (!gHasActivePushes.load(std::memory_order_relaxed) || !this->mLevel || !this->getLevel().isClientSide()
        || !core::pistonSettings().enabled.load(std::memory_order_relaxed)
        || !core::entitySettings().pistonPush.load(std::memory_order_relaxed)) {
        return pos;
    }

    auto const clock = pistonVisualClock();
    if (!clock) return pos;

    double const vTime      = core::visualTime(clock->tick, clock->partial.value_or(a));
    auto const   nativeTick = static_cast<int64_t>(this->getLevel().getCurrentTick().tickID);
    float const  nativeAlpha =
        (this->getEntityTypeId() == ::ActorType::FallingBlock && clock->partial) ? *clock->partial : a;
    int64_t const actorId = this->getOrCreateUniqueID().rawID;

    core::Vec3f offset{};
    {
        std::lock_guard const guard(gPushMutex);
        if (gPushLevel != &this->getLevel()) return pos;
        offset = gPushTracker.visualOffset(actorId, nativeTick, nativeAlpha, vTime, queryPistonMotion);
        if (gPushTracker.empty()) gHasActivePushes.store(false, std::memory_order_relaxed);
    }
    pos.x += offset.x;
    pos.y += offset.y;
    pos.z += offset.z;
    return pos;
}

#if defined(__clang__)
#pragma clang diagnostic pop
#endif

void listen() {
    auto& bus = ll::event::EventBus::getInstance();
    gListeners.push_back(bus.emplaceListener<ll::event::ClientExitLevelEvent>([](auto&&) { clearPushState(); }));
    gListeners.push_back(bus.emplaceListener<ll::event::ClientLevelTickEvent>([](auto& event) {
        if (!gHasActivePushes.load(std::memory_order_relaxed)) return;
        auto const nativeTick = static_cast<int64_t>(event.level().getCurrentTick().tickID);
        auto const last       = gLastPruneTick.load(std::memory_order_relaxed);
        if (nativeTick >= last && nativeTick - last < 20) return;

        std::lock_guard const guard(gPushMutex);
        if (gPushLevel != &event.level()) return;
        gPushTracker.prune(nativeTick);
        gLastPruneTick.store(nativeTick, std::memory_order_relaxed);
        if (gPushTracker.empty()) gHasActivePushes.store(false, std::memory_order_relaxed);
    }));
}

void unlisten() {
    auto& bus = ll::event::EventBus::getInstance();
    for (auto const& listener : gListeners) bus.removeListener(listener);
    gListeners.clear();
}

} // namespace

bool hookEntityMovement(bool enable) {
    if (enable) {
        if (gInstalled.load(std::memory_order_acquire)) return true;
        if (OptiPistonEntityPushHook::hook() != 0) return false;
        if (OptiPistonEntityInterpHook::hook() != 0) {
            OptiPistonEntityPushHook::unhook();
            return false;
        }
        listen();
        gInstalled.store(true, std::memory_order_release);
        return true;
    }
    if (!gInstalled.load(std::memory_order_acquire)) return true;
    unlisten();
    OptiPistonEntityInterpHook::unhook();
    OptiPistonEntityPushHook::unhook();
    clearPushState();
    gInstalled.store(false, std::memory_order_release);
    return true;
}

} // namespace optipiston::platform
