#include "platform/Features.h"

#include "core/Clock.h"
#include "core/EntityMovement.h"
#include "core/Segment.h"
#include "core/Settings.h"

#include "ll/api/event/EventBus.h"
#include "ll/api/event/ListenerBase.h"
#include "ll/api/event/client/ClientExitLevelEvent.h"
#include "ll/api/event/server/ServerStoppingEvent.h"
#include "ll/api/event/world/ClientLevelTickEvent.h"
#include "ll/api/event/world/ServerLevelTickEvent.h"
#include "ll/api/io/Logger.h"
#include "ll/api/memory/Hook.h"
#include "ll/api/mod/NativeMod.h"
#include "ll/api/service/TargetedBedrock.h"

#include "mc/client/game/ClientInstance.h"
#include "mc/client/player/LocalPlayer.h"
#include "mc/deps/core/math/Vec3.h"
#include "mc/deps/ecs/gamerefs_entity/EntityContext.h"
#include "mc/deps/ecs/gamerefs_entity/GameRefsEntity.h"
#include "mc/deps/vanilla_components/StateVectorComponent.h"
#include "mc/entity/components/CorrectionMethod.h"
#include "mc/entity/components/MovementCorrection.h"
#include "mc/entity/components/ServerCorrectionPolicy.h"
#include "mc/legacy/ActorUniqueID.h"
#include "mc/network/packet/PlayerAuthInputPacket.h"
#include "mc/world/actor/Actor.h"
#include "mc/world/actor/ActorType.h"
#include "mc/world/actor/player/Player.h"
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

std::mutex               gSpeedMutex;
core::EntitySpeedTracker gSpeedTracker;
std::atomic<int64_t>     gLatestClientTick{0};
std::atomic<int64_t>     gLocalPlayerVehicleId{0};
std::atomic_bool         gSpeedSyncActive{false};

std::mutex              gServerPushMutex;
core::EntityPushTracker gServerPushTracker;
::Level const*          gServerPushLevel{};
std::atomic_bool        gHasServerPushes{false};
std::atomic<int64_t>    gLastServerPruneTick{0};

std::atomic<double> gLatestEntityVisualTime{0.0};
std::atomic_bool    gHasEntityVisualTime{false};

std::mutex                   gCorrectionMutex;
core::PistonCorrectionWindow gCorrectionWindow;
::Level const*               gCorrectionLevel{};
std::atomic_bool             gHasPlayerPushes{false};
std::atomic<int64_t>         gLastCorrectionPruneTick{0};
bool                         gCorrectionHooked{false};

std::vector<ll::event::ListenerPtr> gListeners;

void clearPushState() {
    std::lock_guard const guard(gPushMutex);
    gPushTracker.clear();
    gPushLevel = nullptr;
    gHasActivePushes.store(false, std::memory_order_relaxed);
    gLastPruneTick.store(0, std::memory_order_relaxed);
}

void clearSpeedState() {
    std::lock_guard const guard(gSpeedMutex);
    gSpeedTracker.clear();
    gSpeedSyncActive.store(false, std::memory_order_relaxed);
}

void clearServerPushState() {
    std::lock_guard const guard(gServerPushMutex);
    gServerPushTracker.clear();
    gServerPushLevel = nullptr;
    gHasServerPushes.store(false, std::memory_order_relaxed);
    gLastServerPruneTick.store(0, std::memory_order_relaxed);
}

void clearCorrectionState() {
    std::lock_guard const guard(gCorrectionMutex);
    gCorrectionWindow.clear();
    gCorrectionLevel = nullptr;
    gHasPlayerPushes.store(false, std::memory_order_relaxed);
    gLastCorrectionPruneTick.store(0, std::memory_order_relaxed);
}

void clearAllState() {
    clearPushState();
    clearServerPushState();
    clearSpeedState();
    clearCorrectionState();
    gHasEntityVisualTime.store(false, std::memory_order_release);
    gLatestEntityVisualTime.store(0.0, std::memory_order_relaxed);
    gLocalPlayerVehicleId.store(0, std::memory_order_relaxed);
    gLatestClientTick.store(0, std::memory_order_relaxed);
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
    if (!entity.mLevel || !core::pistonSettings().enabled.load(std::memory_order_relaxed)
        || !core::entitySettings().pistonPush.load(std::memory_order_relaxed)) {
        origin(entity, delta);
        return;
    }

    bool const isClient = entity.getLevel().isClientSide();
    bool const isPlayer = entity.isPlayer();
    bool const serverSandPush =
        !isClient && entity.getEntityTypeId() == ::ActorType::FallingBlock
        && core::entitySettings().sandMode.load(std::memory_order_relaxed) == core::SandSyncMode::Server
        && gHasEntityVisualTime.load(std::memory_order_acquire);
    std::optional<double> serverVisualTime;
    if (!isClient) {
        if (isPlayer) {
            origin(entity, delta);
            if (!entity.mRemoved) {
                auto const            serverTick = static_cast<int64_t>(entity.getLevel().getCurrentTick().tickID);
                auto const            playerId   = entity.getOrCreateUniqueID().rawID;
                std::lock_guard const guard(gCorrectionMutex);
                if (gCorrectionLevel != &entity.getLevel()) {
                    gCorrectionWindow.clear();
                    gCorrectionLevel = &entity.getLevel();
                }
                gCorrectionWindow.recordPlayerPush(playerId, serverTick);
                gHasPlayerPushes.store(true, std::memory_order_relaxed);
            }
            return;
        }
        if (serverSandPush) {
            serverVisualTime =
                latestDetachedVisualTime().value_or(gLatestEntityVisualTime.load(std::memory_order_relaxed));
        } else {
            if (!core::entitySettings().worldSpeedSync.load(std::memory_order_relaxed)) {
                origin(entity, delta);
                return;
            }
            serverVisualTime = latestDetachedVisualTime();
            if (!serverVisualTime) {
                origin(entity, delta);
                return;
            }
        }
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
    bool const        firstHalf  = std::fabs(progress - 0.5f) < 0.25f;
    auto const        nativeTick = static_cast<int64_t>(entity.getLevel().getCurrentTick().tickID);
    int64_t const     actorId    = entity.getOrCreateUniqueID().rawID;
    auto const&       pos        = this->mPosition.get();
    core::Vec3f const actualDelta{postPos.x - prePos->x, postPos.y - prePos->y, postPos.z - prePos->z};

    if (isClient) {
        auto const clock = pistonVisualClock();
        if (!clock) return;
        int64_t const visualTick = clock->tick;

        std::lock_guard const guard(gPushMutex);
        auto const*           level = &entity.getLevel();
        if (gPushLevel != level) {
            gPushTracker.clear();
            gPushLevel = level;
        }
        gPushTracker
            .recordPush(actorId, core::BlockPos3i{pos.x, pos.y, pos.z}, actualDelta, firstHalf, nativeTick, visualTick);
        if (!gPushTracker.empty()) gHasActivePushes.store(true, std::memory_order_relaxed);
    } else {
        auto const visualTick = static_cast<int64_t>(std::floor(*serverVisualTime));

        std::lock_guard const guard(gServerPushMutex);
        auto const*           level = &entity.getLevel();
        if (gServerPushLevel != level) {
            gServerPushTracker.clear();
            gServerPushLevel = level;
        }
        gServerPushTracker
            .recordPush(actorId, core::BlockPos3i{pos.x, pos.y, pos.z}, actualDelta, firstHalf, nativeTick, visualTick);
        if (!gServerPushTracker.empty()) gHasServerPushes.store(true, std::memory_order_relaxed);
    }
}

LL_TYPE_INSTANCE_HOOK(
    OptiPistonServerCorrectionHook,
    ll::memory::HookPriority::Normal,
    ::ServerCorrectionPolicy,
    &::ServerCorrectionPolicy::$shouldCorrectMovement,
    ::MovementCorrection,
    ::EntityContext&               entity,
    ::PlayerAuthInputPacket const& packet,
    uint64                         frame,
    uchar const                    currentCounter,
    bool                           isStrictMovement
) {
    auto result = origin(entity, packet, frame, currentCounter, isStrictMovement);
    if (!gHasPlayerPushes.load(std::memory_order_relaxed) || result.mMethod != ::CorrectionMethod::CorrectClient
        || !core::pistonSettings().enabled.load(std::memory_order_relaxed)
        || !core::entitySettings().pistonPush.load(std::memory_order_relaxed)) {
        return result;
    }

    ::Actor* actor = ::Actor::tryGetFromEntity(entity, false);
    if (!actor || !actor->mLevel || actor->getLevel().isClientSide() || !actor->isPlayer()) {
        return result;
    }

    auto const& sPos       = actor->getPosition();
    auto const& cPos       = packet.mPos.get();
    auto const  serverTick = static_cast<int64_t>(actor->getLevel().getCurrentTick().tickID);
    auto const  playerId   = actor->getOrCreateUniqueID().rawID;

    std::lock_guard const guard(gCorrectionMutex);
    if (gCorrectionLevel != &actor->getLevel()) {
        return result;
    }
    if (gCorrectionWindow.shouldSuppressCorrection(
            playerId,
            serverTick,
            core::Vec3f{sPos.x, sPos.y, sPos.z},
            core::Vec3f{cPos.x, cPos.y, cPos.z}
        )) {
        result.mMethod               = ::CorrectionMethod::None;
        result.mNewDivergenceCounter = 0;
    }
    return result;
}

LL_TYPE_INSTANCE_HOOK(
    OptiPistonEntityInterpHook,
    ll::memory::HookPriority::High,
    ::Actor,
    &::Actor::getInterpolatedPosition,
    ::Vec3,
    float a
) {
    ::Vec3     pos      = origin(a);
    bool const isClient = this->mLevel && this->getLevel().isClientSide();
    if (!isClient) return pos;

    auto const sandMode          = core::entitySettings().sandMode.load(std::memory_order_relaxed);
    bool const isFallingBlock    = this->getEntityTypeId() == ::ActorType::FallingBlock;
    bool const serverSand        = isFallingBlock && sandMode == core::SandSyncMode::Server && isLocalServerTicking();
    bool const detachedSpeedSync = core::entitySettings().worldSpeedSync.load(std::memory_order_relaxed)
                                && latestDetachedVisualTime().has_value() && !this->isPlayer() && !isFallingBlock;

    if (detachedSpeedSync || serverSand) {
        int64_t const actorId = this->getOrCreateUniqueID().rawID;
        if (serverSand || actorId != gLocalPlayerVehicleId.load(std::memory_order_relaxed)) {
            auto clock = pistonVisualClock();
            if (!clock && serverSand) clock = worldVisualClock(this->getLevel());
            if (clock && (serverSand || clock->partial.has_value())) {
                double const vTime = core::visualTime(clock->tick, clock->partial.value_or(a));
                gLatestEntityVisualTime.store(vTime, std::memory_order_relaxed);
                gHasEntityVisualTime.store(true, std::memory_order_release);
                bool const paused = core::worldSpeedSettings().paused.load(std::memory_order_relaxed)
                                 || core::worldSpeedSettings().applied.load(std::memory_order_relaxed) <= 0.0f;
                auto const clientTick = static_cast<int64_t>(this->getLevel().getCurrentTick().tickID);
                gLatestClientTick.store(clientTick, std::memory_order_relaxed);

                std::optional<core::EntitySpeedResult> sampled;
                {
                    std::lock_guard const guard(gSpeedMutex);
                    gSpeedTracker.observeClient(actorId, {pos.x, pos.y, pos.z}, clientTick);
                    gSpeedSyncActive.store(true, std::memory_order_relaxed);
                    sampled = gSpeedTracker.samplePosition(actorId, vTime, paused);
                }

                if (sampled) {
                    pos = ::Vec3{sampled->pos.x, sampled->pos.y, sampled->pos.z};
                    if (gHasServerPushes.load(std::memory_order_relaxed)
                        && core::pistonSettings().enabled.load(std::memory_order_relaxed)
                        && core::entitySettings().pistonPush.load(std::memory_order_relaxed)) {
                        core::Vec3f offset{};
                        {
                            std::lock_guard const guard(gServerPushMutex);
                            offset = gServerPushTracker.visualOffset(
                                actorId,
                                sampled->serverTick,
                                sampled->alpha,
                                vTime,
                                queryPistonMotion
                            );
                            if (gServerPushTracker.empty()) gHasServerPushes.store(false, std::memory_order_relaxed);
                        }
                        pos.x += offset.x;
                        pos.y += offset.y;
                        pos.z += offset.z;
                    }
                    return pos;
                }
            }
        }
    }

    if (!gHasActivePushes.load(std::memory_order_relaxed)
        || !core::pistonSettings().enabled.load(std::memory_order_relaxed)
        || !core::entitySettings().pistonPush.load(std::memory_order_relaxed)) {
        return pos;
    }

    auto const clock = pistonVisualClock();
    if (!clock) return pos;

    double const vTime = core::visualTime(clock->tick, clock->partial.value_or(a));
    gLatestEntityVisualTime.store(vTime, std::memory_order_relaxed);
    gHasEntityVisualTime.store(true, std::memory_order_release);
    auto const  nativeTick = static_cast<int64_t>(this->getLevel().getCurrentTick().tickID);
    float const nativeAlpha =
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
    gListeners.push_back(bus.emplaceListener<ll::event::ClientExitLevelEvent>([](auto&&) { clearAllState(); }));
    gListeners.push_back(bus.emplaceListener<ll::event::ServerStoppingEvent>([](auto&&) { clearAllState(); }));
    gListeners.push_back(bus.emplaceListener<ll::event::ClientLevelTickEvent>([](auto& event) {
        auto const clientTick = static_cast<int64_t>(event.level().getCurrentTick().tickID);
        gLatestClientTick.store(clientTick, std::memory_order_relaxed);

        int64_t vehicleId = 0;
        if (auto client = ll::service::getClientInstance()) {
            if (auto* player = client->getLocalPlayer()) {
                if (auto* vehicle = player->getVehicle()) {
                    vehicleId = vehicle->getOrCreateUniqueID().rawID;
                }
            }
        }
        gLocalPlayerVehicleId.store(vehicleId, std::memory_order_relaxed);

        if (auto const clock = pistonVisualClock()) {
            gLatestEntityVisualTime.store(
                core::visualTime(clock->tick, clock->partial.value_or(0.0f)),
                std::memory_order_relaxed
            );
            gHasEntityVisualTime.store(true, std::memory_order_release);
        }

        auto const sandMode = core::entitySettings().sandMode.load(std::memory_order_relaxed);
        if (!latestDetachedVisualTime().has_value() && gSpeedSyncActive.load(std::memory_order_relaxed)
            && sandMode != core::SandSyncMode::Server) {
            clearSpeedState();
            clearServerPushState();
        }

        if (!gHasActivePushes.load(std::memory_order_relaxed)) return;
        auto const last = gLastPruneTick.load(std::memory_order_relaxed);
        if (clientTick >= last && clientTick - last < 20) return;

        std::lock_guard const guard(gPushMutex);
        if (gPushLevel != &event.level()) return;
        gPushTracker.prune(clientTick);
        gLastPruneTick.store(clientTick, std::memory_order_relaxed);
        if (gPushTracker.empty()) gHasActivePushes.store(false, std::memory_order_relaxed);
    }));
    gListeners.push_back(bus.emplaceListener<ll::event::ServerLevelTickEvent>([](auto& event) {
        auto&      level      = event.level();
        auto const serverTick = static_cast<int64_t>(level.getCurrentTick().tickID);

        if (gHasPlayerPushes.load(std::memory_order_relaxed)) {
            auto const last = gLastCorrectionPruneTick.load(std::memory_order_relaxed);
            if (serverTick < last || serverTick - last >= 20) {
                std::lock_guard const guard(gCorrectionMutex);
                if (gCorrectionLevel == &level) {
                    gCorrectionWindow.prune(serverTick);
                    gLastCorrectionPruneTick.store(serverTick, std::memory_order_relaxed);
                    if (gCorrectionWindow.empty()) gHasPlayerPushes.store(false, std::memory_order_relaxed);
                }
            }
        }

        auto const detachedTime = latestDetachedVisualTime();
        bool const allowDetached =
            core::entitySettings().worldSpeedSync.load(std::memory_order_relaxed) && detachedTime.has_value();
        bool const allowServerSand =
            core::entitySettings().sandMode.load(std::memory_order_relaxed) == core::SandSyncMode::Server
            && gHasEntityVisualTime.load(std::memory_order_acquire);
        if (gSpeedSyncActive.load(std::memory_order_relaxed) && (allowDetached || allowServerSand)) {
            double const vTime      = detachedTime.value_or(gLatestEntityVisualTime.load(std::memory_order_relaxed));
            auto const   clientTick = gLatestClientTick.load(std::memory_order_relaxed);

            std::vector<int64_t> ids;
            {
                std::lock_guard const guard(gSpeedMutex);
                ids = gSpeedTracker.activeObservedIds(clientTick);
                if (ids.empty() && gSpeedTracker.empty()) {
                    gSpeedSyncActive.store(false, std::memory_order_relaxed);
                }
            }

            if (!ids.empty()) {
                struct SampledActor {
                    int64_t     id{};
                    core::Vec3f pos{};
                    core::Vec3f prevPos{};
                    bool        removed{};
                };
                std::vector<SampledActor> batch;
                batch.reserve(ids.size());

                for (int64_t const id : ids) {
                    ::Actor* actor = level.fetchEntity(::ActorUniqueID{id}, false);
                    if (!actor || actor->mRemoved) {
                        batch.push_back(SampledActor{id, {}, {}, true});
                        continue;
                    }
                    core::Vec3f curPos{};
                    core::Vec3f prevPos{};
                    if (auto state = actor->getEntityContext().tryGetComponent<::StateVectorComponent>()) {
                        auto const& p  = state->mPos.get();
                        auto const& pp = state->mPosPrev.get();
                        curPos         = {p.x, p.y, p.z};
                        prevPos        = {pp.x, pp.y, pp.z};
                    } else {
                        auto const& p = actor->getPosition();
                        curPos        = {p.x, p.y, p.z};
                        prevPos       = curPos;
                    }
                    batch.push_back(SampledActor{id, curPos, prevPos, false});
                }

                std::lock_guard const guard(gSpeedMutex);
                if (gSpeedSyncActive.load(std::memory_order_relaxed)) {
                    for (auto const& item : batch) {
                        if (item.removed) {
                            gSpeedTracker.removeActor(item.id);
                        } else {
                            gSpeedTracker.recordServerSample(item.id, item.pos, item.prevPos, serverTick, vTime);
                        }
                    }
                }
            }
        }

        if (gHasServerPushes.load(std::memory_order_relaxed)) {
            auto const last = gLastServerPruneTick.load(std::memory_order_relaxed);
            if (serverTick < last || serverTick - last >= 20) {
                std::lock_guard const guard(gServerPushMutex);
                if (gServerPushLevel == &level) {
                    gServerPushTracker.prune(serverTick);
                    gLastServerPruneTick.store(serverTick, std::memory_order_relaxed);
                    if (gServerPushTracker.empty()) gHasServerPushes.store(false, std::memory_order_relaxed);
                }
            }
        }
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
        if (OptiPistonServerCorrectionHook::hook() == 0) {
            gCorrectionHooked = true;
        } else {
            ll::mod::NativeMod::current()->getLogger().warn(
                "ServerCorrectionPolicy hook unavailable; piston player anti-rubber-band disabled"
            );
        }
        listen();
        gInstalled.store(true, std::memory_order_release);
        return true;
    }
    if (!gInstalled.load(std::memory_order_acquire)) return true;
    unlisten();
    if (gCorrectionHooked) {
        OptiPistonServerCorrectionHook::unhook();
        gCorrectionHooked = false;
    }
    OptiPistonEntityInterpHook::unhook();
    OptiPistonEntityPushHook::unhook();
    clearAllState();
    gInstalled.store(false, std::memory_order_release);
    return true;
}

} // namespace optipiston::platform
