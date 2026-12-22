#include "platform/Features.h"

#include "core/Clock.h"
#include "core/EntityMovement.h"
#include "core/Limits.h"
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
#include "mc/legacy/ActorRuntimeID.h"
#include "mc/legacy/ActorUniqueID.h"
#include "mc/network/packet/PlayerAuthInputPacket.h"
#include "mc/world/actor/Actor.h"
#include "mc/world/actor/ActorType.h"
#include "mc/world/actor/player/Player.h"
#include "mc/world/level/BlockPos.h"
#include "mc/world/level/Level.h"
#include "mc/world/level/Tick.h"
#include "mc/world/level/block/actor/PistonBlockActor.h"

#include <playback_sdk.hpp>

#include <atomic>
#include <cmath>
#include <cstdint>
#include <memory>
#include <mutex>
#include <optional>
#include <vector>

namespace optipiston::platform {

namespace {

std::atomic_bool        gInstalled{false};
std::atomic_bool        gMovementHooked{false};
std::atomic_bool        gHasActivePushes{false};
std::atomic<int64_t>    gLastPruneTick{0};
std::mutex              gPushMutex;
core::EntityPushTracker gPushTracker;
core::ClockTracker      gClientClockTracker;
::Level const*          gPushLevel{};

struct PistonPushRecord {
    int32_t pistonX{};
    int32_t pistonY{};
    int32_t pistonZ{};
    float   dx{};
    float   dy{};
    float   dz{};
    uint8_t firstHalf{};
};

std::mutex                                                     gPushChannelMutex;
std::unique_ptr<playback::sdk::EventChannel<PistonPushRecord>> gPushChannel;
std::mutex                                                     gReplayPushMutex;
core::EntityPushTracker                                        gReplayPushTracker;
std::atomic_bool                                               gHasReplayPushes{false};
std::atomic_bool                                               gReplayChannelSeen{false};
std::atomic<int64_t>                                           gLastReplayPruneTick{0};

std::mutex               gSpeedMutex;
core::EntitySpeedTracker gSpeedTracker;
std::atomic<int64_t>     gLatestClientTick{0};
std::atomic<int64_t>     gLocalPlayerVehicleId{0};
std::atomic_bool         gSpeedSyncActive{false};

std::mutex              gServerPushMutex;
core::EntityPushTracker gServerPushTracker;
::Level const*          gServerPushLevel{};
double                  gLastServerVisualTime{0.0};
bool                    gHasLastServerVisualTime{false};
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

void updateLatestEntityVisualTime(double vTime, bool forceReset = false) {
    if (forceReset || !gHasEntityVisualTime.load(std::memory_order_acquire)) {
        gLatestEntityVisualTime.store(vTime, std::memory_order_relaxed);
        gHasEntityVisualTime.store(true, std::memory_order_release);
        return;
    }
    double current = gLatestEntityVisualTime.load(std::memory_order_relaxed);
    while (vTime >= current || current - vTime > 2.0) {
        if (gLatestEntityVisualTime
                .compare_exchange_weak(current, vTime, std::memory_order_relaxed, std::memory_order_relaxed)) {
            break;
        }
    }
}

void clearPushState() {
    std::lock_guard const guard(gPushMutex);
    gPushTracker.clear();
    gClientClockTracker.reset();
    gPushLevel = nullptr;
    gHasActivePushes.store(false, std::memory_order_relaxed);
    gLastPruneTick.store(0, std::memory_order_relaxed);
}

void clearReplayPushState(bool resetChannelSeen = true) {
    std::lock_guard const guard(gReplayPushMutex);
    gReplayPushTracker.clear();
    gHasReplayPushes.store(false, std::memory_order_relaxed);
    if (resetChannelSeen) gReplayChannelSeen.store(false, std::memory_order_relaxed);
    gLastReplayPruneTick.store(0, std::memory_order_relaxed);
}

void clearSpeedState() {
    std::lock_guard const guard(gSpeedMutex);
    gSpeedTracker.clear();
    gSpeedSyncActive.store(false, std::memory_order_relaxed);
}

void clearServerPushState() {
    std::lock_guard const guard(gServerPushMutex);
    gServerPushTracker.clear();
    gServerPushLevel         = nullptr;
    gLastServerVisualTime    = 0.0;
    gHasLastServerVisualTime = false;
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
    clearReplayPushState(true);
    clearServerPushState();
    clearSpeedState();
    clearCorrectionState();
    gHasEntityVisualTime.store(false, std::memory_order_release);
    gLatestEntityVisualTime.store(0.0, std::memory_order_relaxed);
    gLocalPlayerVehicleId.store(0, std::memory_order_relaxed);
    gLatestClientTick.store(0, std::memory_order_relaxed);
}

// Caller holds gPushChannelMutex.
bool ensurePushChannelRegisteredLocked() {
    if (!gPushChannel) {
        if (!playback::sdk::available() && !playback::sdk::state().has_value()) return false;
        playback::sdk::EventChannelOptions<PistonPushRecord> options{};
        options.deliverCatchUp = true;
        options.retainHistory  = false;
        options.onEvent        = [](playback::sdk::Record<PistonPushRecord> const& event) {
            gReplayChannelSeen.store(true, std::memory_order_relaxed);
            if (!core::pistonSettings().enabled.load(std::memory_order_relaxed)
                || !core::pistonSettings().pushEntities.load(std::memory_order_relaxed)) {
                return;
            }
            auto const&           v = event.value;
            std::lock_guard const guard(gReplayPushMutex);
            gReplayPushTracker.recordPush(
                event.actorRuntimeId,
                core::BlockPos3i{v.pistonX, v.pistonY, v.pistonZ},
                core::Vec3f{v.dx, v.dy, v.dz},
                v.firstHalf != 0,
                event.tick,
                event.tick
            );
            auto const last = gLastReplayPruneTick.load(std::memory_order_relaxed);
            if (event.tick < last || event.tick - last >= 20) {
                gReplayPushTracker.prune(event.tick);
                gLastReplayPruneTick.store(event.tick, std::memory_order_relaxed);
            }
            gHasReplayPushes.store(!gReplayPushTracker.empty(), std::memory_order_relaxed);
        };
        options.onReset = []() {
            clearReplayPushState(false);
            clearPushState();
        };
        gPushChannel = std::make_unique<playback::sdk::EventChannel<PistonPushRecord>>(
            "optipiston:entity_push",
            1,
            [](playback::sdk::Writer& w, PistonPushRecord const& r) {
                w.i32(r.pistonX);
                w.i32(r.pistonY);
                w.i32(r.pistonZ);
                w.f32(r.dx);
                w.f32(r.dy);
                w.f32(r.dz);
                w.u8(r.firstHalf);
            },
            [](playback::sdk::Reader& r, PistonPushRecord& out) {
                out.pistonX   = r.i32();
                out.pistonY   = r.i32();
                out.pistonZ   = r.i32();
                out.dx        = r.f32();
                out.dy        = r.f32();
                out.dz        = r.f32();
                out.firstHalf = r.u8();
                return r.ok();
            },
            std::move(options)
        );
    }
    return gPushChannel->ensureRegistered();
}

bool ensurePushChannelRegistered() {
    std::lock_guard const guard(gPushChannelMutex);
    return ensurePushChannelRegisteredLocked();
}

void writePushChannelRecord(int64_t actorRuntimeId, PistonPushRecord const& record) {
    std::lock_guard const guard(gPushChannelMutex);
    if (ensurePushChannelRegisteredLocked() && gPushChannel) {
        gPushChannel->write(actorRuntimeId, record);
    }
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
        || !core::pistonSettings().pushEntities.load(std::memory_order_relaxed)) {
        origin(entity, delta);
        return;
    }

    bool const            isClient = entity.getLevel().isClientSide();
    bool const            isPlayer = entity.isPlayer();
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
        auto const detachedTime   = latestDetachedVisualTime();
        bool const isFallingBlock = entity.getEntityTypeId() == ::ActorType::FallingBlock;
        if (isFallingBlock) {
            bool const serverSandPush =
                core::worldSpeedSettings().fallingBlocks.load(std::memory_order_relaxed)
                    == core::FallingBlockMode::Server
                && (detachedTime.has_value() || gHasEntityVisualTime.load(std::memory_order_acquire));
            if (!serverSandPush) {
                origin(entity, delta);
                return;
            }
            serverVisualTime = detachedTime.value_or(gLatestEntityVisualTime.load(std::memory_order_relaxed));
        } else {
            if (!core::worldSpeedSettings().syncEntities.load(std::memory_order_relaxed) || !detachedTime) {
                origin(entity, delta);
                return;
            }
            serverVisualTime = detachedTime;
        }
    }

    auto const pb = isClient ? playback::sdk::state() : std::nullopt;
    if (pb && pb->isCatchingUp()) {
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
    bool const        firstHalf  = std::fabs(progress - 0.5f) < 0.25f;
    auto const        nativeTick = static_cast<int64_t>(entity.getLevel().getCurrentTick().tickID);
    int64_t const     actorId    = entity.getOrCreateUniqueID().rawID;
    auto const&       pos        = this->mPosition.get();
    core::Vec3f const actualDelta{postPos.x - prePos->x, postPos.y - prePos->y, postPos.z - prePos->z};

    if (isClient) {
        if (pb && pb->isRecording() && !pb->isRecordingPaused()) {
            float const d2 =
                actualDelta.x * actualDelta.x + actualDelta.y * actualDelta.y + actualDelta.z * actualDelta.z;
            if (std::isfinite(actualDelta.x) && std::isfinite(actualDelta.y) && std::isfinite(actualDelta.z)
                && d2 >= 1e-8f && d2 <= 16.0f) {
                writePushChannelRecord(
                    static_cast<int64_t>(entity.getRuntimeID().rawID),
                    PistonPushRecord{
                        pos.x,
                        pos.y,
                        pos.z,
                        actualDelta.x,
                        actualDelta.y,
                        actualDelta.z,
                        firstHalf ? uint8_t{1} : uint8_t{0},
                    }
                );
            }
        }
        if (pb && pb->isReplaying() && gReplayChannelSeen.load(std::memory_order_relaxed)) {
            return;
        }
        if (int const maxRange = core::pistonSettings().range.load(std::memory_order_relaxed); maxRange > 0) {
            auto  client = ll::service::getClientInstance();
            auto* player = client ? client->getLocalPlayer() : nullptr;
            if (!player) return;
            auto const& p = player->getPosition();
            if (!core::withinPistonRange(p.x, p.y, p.z, pos.x, pos.y, pos.z, maxRange)) return;
        }

        auto const clock = pistonVisualClock();
        if (!clock) return;
        int64_t const visualTick     = clock->tick;
        int64_t const pushNativeTick = clock->external ? clock->tick : nativeTick;

        std::lock_guard const guard(gPushMutex);
        auto const*           level = &entity.getLevel();
        if (gPushLevel != level || gClientClockTracker.invalidated(*clock)) {
            gPushTracker.clear();
            gPushLevel = level;
            gHasActivePushes.store(false, std::memory_order_relaxed);
        }
        gPushTracker.recordPush(
            actorId,
            core::BlockPos3i{pos.x, pos.y, pos.z},
            actualDelta,
            firstHalf,
            pushNativeTick,
            visualTick
        );
        if (!gPushTracker.empty()) gHasActivePushes.store(true, std::memory_order_relaxed);
    } else {
        double const svTime     = *serverVisualTime;
        auto const   visualTick = static_cast<int64_t>(std::floor(svTime)) + 1;

        std::lock_guard const guard(gServerPushMutex);
        auto const*           level = &entity.getLevel();
        if (gServerPushLevel != level || (gHasLastServerVisualTime && svTime + 2.0 < gLastServerVisualTime)) {
            gServerPushTracker.clear();
            gServerPushLevel = level;
            gHasServerPushes.store(false, std::memory_order_relaxed);
        }
        gLastServerVisualTime    = svTime;
        gHasLastServerVisualTime = true;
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
        || !core::pistonSettings().pushEntities.load(std::memory_order_relaxed)) {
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

    auto const& world          = core::worldSpeedSettings();
    auto const  fallingMode    = world.fallingBlocks.load(std::memory_order_relaxed);
    bool const  isFallingBlock = this->getEntityTypeId() == ::ActorType::FallingBlock;
    bool const  serverSand = isFallingBlock && fallingMode == core::FallingBlockMode::Server && isLocalServerTicking()
                         && !core::isPlaybackClockActive();
    auto const detachedTime      = latestDetachedVisualTime();
    bool const isDetachedGeneral = detachedTime.has_value() && world.syncEntities.load(std::memory_order_relaxed)
                                && !this->isPlayer() && !isFallingBlock;

    if (isDetachedGeneral || serverSand) {
        int64_t const actorId        = this->getOrCreateUniqueID().rawID;
        auto const    vehicleId      = gLocalPlayerVehicleId.load(std::memory_order_relaxed);
        bool const    isLocalVehicle = vehicleId != 0 && actorId == vehicleId;
        if (serverSand || !isLocalVehicle) {
            auto clock = pistonVisualClock();
            if (!clock && serverSand) clock = worldVisualClock(this->getLevel());
            if (clock && (serverSand || clock->partial.has_value())) {
                double const vTime = core::visualTime(clock->tick, clock->partial.value_or(a));
                updateLatestEntityVisualTime(vTime);
                bool const paused = world.paused.load(std::memory_order_relaxed)
                                 || world.applied.load(std::memory_order_relaxed) <= 0.0f;
                auto const clientTick = static_cast<int64_t>(this->getLevel().getCurrentTick().tickID);
                gLatestClientTick.store(clientTick, std::memory_order_relaxed);

                std::optional<core::EntitySpeedResult> sampled;
                {
                    std::lock_guard const guard(gSpeedMutex);
                    gSpeedTracker.observeClient(actorId, {pos.x, pos.y, pos.z}, clientTick, isFallingBlock);
                    gSpeedSyncActive.store(true, std::memory_order_relaxed);
                    sampled = gSpeedTracker.samplePosition(actorId, vTime, paused);
                }

                if (sampled) {
                    pos = ::Vec3{sampled->pos.x, sampled->pos.y, sampled->pos.z};
                    if (gHasServerPushes.load(std::memory_order_relaxed)
                        && core::pistonSettings().enabled.load(std::memory_order_relaxed)
                        && core::pistonSettings().pushEntities.load(std::memory_order_relaxed)) {
                        core::Vec3f offset{};
                        {
                            std::lock_guard const guard(gServerPushMutex);
                            if (!gHasLastServerVisualTime || vTime + 2.0 >= gLastServerVisualTime) {
                                offset = gServerPushTracker.visualOffset(
                                    actorId,
                                    sampled->serverTick,
                                    sampled->alpha,
                                    vTime,
                                    queryPistonMotion
                                );
                                if (gServerPushTracker.empty())
                                    gHasServerPushes.store(false, std::memory_order_relaxed);
                            }
                        }
                        pos.x += offset.x;
                        pos.y += offset.y;
                        pos.z += offset.z;
                    }
                    return pos;
                }
            }
            if (isDetachedGeneral && !isLocalVehicle) {
                return pos;
            }
        }
    }

    if ((!gHasActivePushes.load(std::memory_order_relaxed) && !gHasReplayPushes.load(std::memory_order_relaxed))
        || !core::pistonSettings().enabled.load(std::memory_order_relaxed)
        || !core::pistonSettings().pushEntities.load(std::memory_order_relaxed)) {
        return pos;
    }

    auto const clock = pistonVisualClock();
    if (!clock) return pos;

    auto const pb = playback::sdk::state();
    if (clock->external) {
        if (pb && pb->isCatchingUp()) {
            std::lock_guard const guard(gPushMutex);
            if (gClientClockTracker.invalidated(*clock) || !gPushTracker.empty()) {
                gPushTracker.clear();
                gHasActivePushes.store(false, std::memory_order_relaxed);
            }
            return pos;
        }

        float const  replayAlpha = clock->partial.value_or(a);
        double const vTime       = core::visualTime(clock->tick, replayAlpha);
        if (gHasReplayPushes.load(std::memory_order_relaxed)) {
            auto const  runtimeId = static_cast<int64_t>(this->getRuntimeID().rawID);
            core::Vec3f offset{};
            {
                std::lock_guard const guard(gReplayPushMutex);
                offset = gReplayPushTracker.visualOffset(runtimeId, clock->tick, replayAlpha, vTime, queryPistonMotion);
                if (gReplayPushTracker.empty()) gHasReplayPushes.store(false, std::memory_order_relaxed);
            }
            if (offset.x != 0.0f || offset.y != 0.0f || offset.z != 0.0f
                || gReplayChannelSeen.load(std::memory_order_relaxed)) {
                pos.x += offset.x;
                pos.y += offset.y;
                pos.z += offset.z;
                return pos;
            }
        }
        if (gReplayChannelSeen.load(std::memory_order_relaxed)) return pos;
    }

    if (!gHasActivePushes.load(std::memory_order_relaxed)) return pos;

    float const  nativeAlpha = clock->external
                                 ? clock->partial.value_or(a)
                                 : (isFallingBlock ? fallingBlockVisualAlpha(this->getLevel(), a).value_or(a) : a);
    double const vTime       = core::visualTime(clock->tick, clock->partial.value_or(a));
    if (!clock->external) {
        updateLatestEntityVisualTime(vTime);
    }
    int64_t const nativeTick =
        clock->external ? clock->tick : static_cast<int64_t>(this->getLevel().getCurrentTick().tickID);
    int64_t const actorId = this->getOrCreateUniqueID().rawID;

    core::Vec3f offset{};
    {
        std::lock_guard const guard(gPushMutex);
        if (gClientClockTracker.invalidated(*clock) || (pb && pb->isCatchingUp())) {
            gPushTracker.clear();
            gHasActivePushes.store(false, std::memory_order_relaxed);
            return pos;
        }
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

        auto const pb = playback::sdk::state();
        if (playback::sdk::available() || pb.has_value()) {
            ensurePushChannelRegistered();
        }
        if (!pb || !pb->isReplaying()) {
            gReplayChannelSeen.store(false, std::memory_order_relaxed);
        }

        auto const fallingMode = core::worldSpeedSettings().fallingBlocks.load(std::memory_order_relaxed);
        auto const clock       = pistonVisualClock();
        if (clock) {
            if (clock->partial.has_value() || clock->external || fallingMode == core::FallingBlockMode::Server) {
                updateLatestEntityVisualTime(core::visualTime(clock->tick, clock->partial.value_or(0.0f)));
            }

            std::lock_guard const guard(gPushMutex);
            if (gClientClockTracker.invalidated(*clock) || (pb && pb->isCatchingUp())) {
                gPushTracker.clear();
                gHasActivePushes.store(false, std::memory_order_relaxed);
            }
        }

        if (!latestDetachedVisualTime().has_value()) {
            if (fallingMode == core::FallingBlockMode::Server) {
                if (gSpeedSyncActive.load(std::memory_order_relaxed)) {
                    std::lock_guard const guard(gSpeedMutex);
                    gSpeedTracker.clearNonFalling();
                    if (gSpeedTracker.empty()) gSpeedSyncActive.store(false, std::memory_order_relaxed);
                }
            } else {
                if (gSpeedSyncActive.load(std::memory_order_relaxed)) clearSpeedState();
                if (gHasServerPushes.load(std::memory_order_relaxed)) clearServerPushState();
            }
        }

        if (!clock || !gHasActivePushes.load(std::memory_order_relaxed)) return;
        int64_t const visualTick = clock->tick;
        auto const    last       = gLastPruneTick.load(std::memory_order_relaxed);
        if (visualTick >= last && visualTick - last < 20) return;

        std::lock_guard const guard(gPushMutex);
        if (gPushLevel != &event.level()) return;
        gPushTracker.prune(visualTick);
        gLastPruneTick.store(visualTick, std::memory_order_relaxed);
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
            core::worldSpeedSettings().syncEntities.load(std::memory_order_relaxed) && detachedTime.has_value();
        bool const allowServerSand =
            core::worldSpeedSettings().fallingBlocks.load(std::memory_order_relaxed) == core::FallingBlockMode::Server
            && (detachedTime.has_value() || gHasEntityVisualTime.load(std::memory_order_acquire));
        if (gSpeedSyncActive.load(std::memory_order_relaxed) && (allowDetached || allowServerSand)) {
            double const vTime       = detachedTime.value_or(gLatestEntityVisualTime.load(std::memory_order_relaxed));
            auto const   clientTick  = gLatestClientTick.load(std::memory_order_relaxed);
            bool const   fallingOnly = !allowDetached;

            std::vector<int64_t> ids;
            {
                std::lock_guard const guard(gSpeedMutex);
                ids = gSpeedTracker.activeObservedIds(clientTick, fallingOnly);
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
            std::optional<double> svTime = detachedTime;
            if (!svTime && gHasEntityVisualTime.load(std::memory_order_acquire)) {
                svTime = gLatestEntityVisualTime.load(std::memory_order_relaxed);
            }
            if (svTime) {
                auto const            serverVisualTick = static_cast<int64_t>(std::floor(*svTime)) + 1;
                std::lock_guard const guard(gServerPushMutex);
                if (gServerPushLevel != &level || (gHasLastServerVisualTime && *svTime + 2.0 < gLastServerVisualTime)) {
                    gServerPushTracker.clear();
                    gServerPushLevel         = &level;
                    gLastServerVisualTime    = *svTime;
                    gHasLastServerVisualTime = true;
                    gLastServerPruneTick.store(serverVisualTick, std::memory_order_relaxed);
                    gHasServerPushes.store(false, std::memory_order_relaxed);
                } else {
                    gLastServerVisualTime    = *svTime;
                    gHasLastServerVisualTime = true;
                    auto const last          = gLastServerPruneTick.load(std::memory_order_relaxed);
                    if (serverVisualTick < last || serverVisualTick - last >= 20) {
                        gServerPushTracker.prune(serverVisualTick);
                        gLastServerPruneTick.store(serverVisualTick, std::memory_order_relaxed);
                        if (gServerPushTracker.empty()) gHasServerPushes.store(false, std::memory_order_relaxed);
                    }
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

bool isEntityMovementHooked() noexcept { return gMovementHooked.load(std::memory_order_acquire); }

void onEntityMovementConfigChanged() {
    auto const& piston = core::pistonSettings();
    if (!piston.enabled.load(std::memory_order_relaxed) || !piston.pushEntities.load(std::memory_order_relaxed)) {
        clearPushState();
        clearReplayPushState(false);
        clearServerPushState();
        clearCorrectionState();
    }

    auto const& world        = core::worldSpeedSettings();
    auto const  fallingMode  = world.fallingBlocks.load(std::memory_order_relaxed);
    bool const  syncEntities = world.syncEntities.load(std::memory_order_relaxed);
    if (!syncEntities) {
        if (fallingMode == core::FallingBlockMode::Server) {
            std::lock_guard const guard(gSpeedMutex);
            gSpeedTracker.clearNonFalling();
            if (gSpeedTracker.empty()) gSpeedSyncActive.store(false, std::memory_order_relaxed);
        } else {
            clearSpeedState();
            clearServerPushState();
        }
    } else if (fallingMode != core::FallingBlockMode::Server) {
        if (!latestDetachedVisualTime().has_value()) {
            clearSpeedState();
            clearServerPushState();
        } else {
            std::lock_guard const guard(gSpeedMutex);
            gSpeedTracker.clearFalling();
            if (gSpeedTracker.empty()) gSpeedSyncActive.store(false, std::memory_order_relaxed);
        }
    }
}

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
        if (playback::sdk::available() || playback::sdk::state().has_value()) {
            ensurePushChannelRegistered();
        }
        gMovementHooked.store(true, std::memory_order_release);
        gInstalled.store(true, std::memory_order_release);
        return true;
    }
    if (!gInstalled.load(std::memory_order_acquire)) return true;
    gMovementHooked.store(false, std::memory_order_release);
    unlisten();
    if (gCorrectionHooked) {
        OptiPistonServerCorrectionHook::unhook();
        gCorrectionHooked = false;
    }
    OptiPistonEntityInterpHook::unhook();
    OptiPistonEntityPushHook::unhook();
    {
        std::lock_guard const guard(gPushChannelMutex);
        if (gPushChannel) {
            gPushChannel->unregister();
            gPushChannel.reset();
        }
    }
    clearAllState();
    gInstalled.store(false, std::memory_order_release);
    return true;
}

} // namespace optipiston::platform
