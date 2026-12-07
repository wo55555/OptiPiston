#include "core/EntityMovement.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>

namespace optipiston::core {

namespace {

constexpr size_t  kMaxLegsPerActor   = 4;
constexpr float   kMinDeltaLenSq     = 1e-8f;
constexpr float   kMaxDeltaLenSq     = 16.0f;
constexpr int64_t kMaxStrokeTickGap  = 2;
constexpr int64_t kMaxBindVisualGap  = 2;
constexpr double  kMaxUnboundWaitVis = 2.0;
constexpr double  kMaxLegAgeVisual   = 60.0;
constexpr int64_t kMaxLegAgeTicks    = 60;

constexpr size_t  kMaxTrackedSpeedActors    = 2048;
constexpr int64_t kMaxClientObserveAgeTicks = 40;
constexpr float   kTeleportGuardDistSq      = 100.0f;
constexpr double  kMinTickDurationVisual    = 0.05;

constexpr size_t  kMaxCorrectionPlayers  = 256;
constexpr int64_t kMaxCorrectionTickGap  = 3;
constexpr int64_t kMaxCorrectionPruneAge = 20;
constexpr float   kMaxCorrectionDistSq   = 2.25f;

bool isFiniteVec3(Vec3f const& v) noexcept { return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z); }

float distSq(Vec3f const& a, Vec3f const& b) noexcept {
    float const dx = a.x - b.x;
    float const dy = a.y - b.y;
    float const dz = a.z - b.z;
    return dx * dx + dy * dy + dz * dz;
}

Vec3f add(Vec3f const& a, Vec3f const& b) noexcept { return {a.x + b.x, a.y + b.y, a.z + b.z}; }

Vec3f sub(Vec3f const& a, Vec3f const& b) noexcept { return {a.x - b.x, a.y - b.y, a.z - b.z}; }

Vec3f scale(Vec3f const& v, float s) noexcept { return {v.x * s, v.y * s, v.z * s}; }

float dot(Vec3f const& a, Vec3f const& b) noexcept { return a.x * b.x + a.y * b.y + a.z * b.z; }

Vec3f lerp(Vec3f const& a, Vec3f const& b, float t) noexcept {
    return {a.x + (b.x - a.x) * t, a.y + (b.y - a.y) * t, a.z + (b.z - a.z) * t};
}

bool isLegStaleVisual(
    double  visualTime,
    int64_t recordVisualTick,
    int64_t nativeTick,
    int64_t lastPushNativeTick
) noexcept {
    if (!std::isfinite(visualTime)) return true;
    if (std::fabs(visualTime - static_cast<double>(recordVisualTick)) > kMaxLegAgeVisual) return true;
    // Guard against backward native tick jumps (world/level switch) without pruning slow-mo legs.
    return lastPushNativeTick > nativeTick + kMaxLegAgeTicks;
}

} // namespace

void EntityPushTracker::recordPush(
    int64_t           actorId,
    BlockPos3i const& pistonPos,
    Vec3f const&      actualDelta,
    bool              firstHalf,
    int64_t           nativeTick,
    int64_t           visualTick
) {
    float const lenSq = actualDelta.x * actualDelta.x + actualDelta.y * actualDelta.y + actualDelta.z * actualDelta.z;
    if (!std::isfinite(lenSq) || lenSq < kMinDeltaLenSq || lenSq > kMaxDeltaLenSq) return;

    auto& legs = mActors[actorId];

    for (auto it = legs.rbegin(); it != legs.rend(); ++it) {
        auto& leg = *it;
        if (leg.pistonPos != pistonPos) continue;
        if (nativeTick < leg.lastPushNativeTick || nativeTick - leg.lastPushNativeTick > kMaxStrokeTickGap) continue;

        if (nativeTick == leg.lastPushNativeTick) {
            if (firstHalf) {
                leg.firstHalfDelta = add(leg.firstHalfDelta, actualDelta);
                leg.gotFirstHalf   = true;
            } else {
                leg.secondHalfDelta = add(leg.secondHalfDelta, actualDelta);
                leg.gotSecondHalf   = true;
            }
            leg.currNativePush = add(leg.currNativePush, actualDelta);
            return;
        }

        if (!firstHalf && !leg.gotSecondHalf) {
            // Avoid merging an opposite-direction stroke from the same piston.
            if (leg.gotFirstHalf && dot(leg.firstHalfDelta, actualDelta) <= 0.0f) continue;
            leg.prevNativePush     = leg.currNativePush;
            leg.secondHalfDelta    = add(leg.secondHalfDelta, actualDelta);
            leg.currNativePush     = add(leg.currNativePush, actualDelta);
            leg.gotSecondHalf      = true;
            leg.lastPushNativeTick = nativeTick;
            return;
        }
    }

    Leg leg{};
    leg.pistonPos          = pistonPos;
    leg.currNativePush     = actualDelta;
    leg.firstHalfDelta     = firstHalf ? actualDelta : Vec3f{};
    leg.secondHalfDelta    = firstHalf ? Vec3f{} : actualDelta;
    leg.recordVisualTick   = visualTick;
    leg.lastPushNativeTick = nativeTick;
    leg.gotFirstHalf       = firstHalf;
    leg.gotSecondHalf      = !firstHalf;

    legs.push_back(leg);
    while (legs.size() > kMaxLegsPerActor) {
        legs.erase(legs.begin());
    }
}

Vec3f EntityPushTracker::visualOffset(
    int64_t                   actorId,
    int64_t                   nativeTick,
    float                     nativeAlpha,
    double                    visualTime,
    PistonMotionLookup const& lookup
) {
    auto actorIt = mActors.find(actorId);
    if (actorIt == mActors.end()) return {};

    float const alpha = std::isfinite(nativeAlpha) ? std::clamp(nativeAlpha, 0.0f, 1.0f) : 0.0f;
    Vec3f       totalOffset{};
    auto&       legs = actorIt->second;

    for (auto it = legs.begin(); it != legs.end();) {
        auto& leg = *it;

        if (lookup) {
            if (auto const info = lookup(leg.pistonPos)) {
                if (leg.boundAction == 0) {
                    if (info->action != 0
                        && std::abs(info->segment.startTick - leg.recordVisualTick) <= kMaxBindVisualGap) {
                        leg.boundAction = info->action;
                        leg.segment     = info->segment;
                        leg.hasSegment  = true;
                    }
                } else if (info->action == leg.boundAction) {
                    leg.segment = info->segment;
                }
            }
        }

        if (!leg.hasSegment) {
            if (visualTime > static_cast<double>(leg.recordVisualTick) + kMaxUnboundWaitVis
                || visualTime + kMaxLegAgeVisual < static_cast<double>(leg.recordVisualTick)
                || leg.lastPushNativeTick > nativeTick + kMaxLegAgeTicks) {
                it = legs.erase(it);
                continue;
            }
            ++it;
            continue;
        }

        if (isLegStaleVisual(visualTime, leg.recordVisualTick, nativeTick, leg.lastPushNativeTick)) {
            it = legs.erase(it);
            continue;
        }

        float const span = leg.segment.to - leg.segment.from;
        float       u    = 1.0f;
        if (std::fabs(span) >= 1e-5f) {
            u = std::clamp((segmentValue(leg.segment, visualTime) - leg.segment.from) / span, 0.0f, 1.0f);
        }

        Vec3f nativePush{};
        if (nativeTick == leg.lastPushNativeTick) {
            nativePush = lerp(leg.prevNativePush, leg.currNativePush, alpha);
        } else if (nativeTick > leg.lastPushNativeTick) {
            nativePush = leg.currNativePush;
        } else {
            nativePush = leg.prevNativePush;
        }

        Vec3f smoothPush{};
        if (!leg.gotFirstHalf && leg.gotSecondHalf) {
            float const len = std::sqrt(
                leg.secondHalfDelta.x * leg.secondHalfDelta.x + leg.secondHalfDelta.y * leg.secondHalfDelta.y
                + leg.secondHalfDelta.z * leg.secondHalfDelta.z
            );
            // For pushes up to ~1 block, contact occurs at u = 1 - len along the 1-block stroke.
            // For larger deltas (e.g. bounce launches > 1.05 blocks), keep contact at the second-half start (0.5).
            float const uContact = len > 1.05f ? 0.5f : std::clamp(1.0f - len, 0.0f, 0.99f);
            float const spanU    = 1.0f - uContact;
            float const s = (u <= uContact || spanU <= 1e-5f) ? 0.0f : std::clamp((u - uContact) / spanU, 0.0f, 1.0f);
            smoothPush    = scale(leg.secondHalfDelta, s);
        } else {
            smoothPush = u <= 0.5f ? scale(leg.firstHalfDelta, u * 2.0f)
                                   : add(leg.firstHalfDelta, scale(leg.secondHalfDelta, (u - 0.5f) * 2.0f));
        }

        totalOffset = add(totalOffset, sub(smoothPush, nativePush));

        bool const finished =
            (u >= 1.0f || visualTime >= segmentVisualEnd(leg.segment)) && nativeTick > leg.lastPushNativeTick;
        if (finished) {
            it = legs.erase(it);
        } else {
            ++it;
        }
    }

    if (legs.empty()) {
        mActors.erase(actorIt);
    }
    return totalOffset;
}

void EntityPushTracker::prune(int64_t currentVisualTick) {
    for (auto actorIt = mActors.begin(); actorIt != mActors.end();) {
        auto& legs = actorIt->second;
        for (auto it = legs.begin(); it != legs.end();) {
            if (std::abs(currentVisualTick - it->recordVisualTick) > kMaxLegAgeTicks) {
                it = legs.erase(it);
            } else {
                ++it;
            }
        }
        if (legs.empty()) {
            actorIt = mActors.erase(actorIt);
        } else {
            ++actorIt;
        }
    }
}

void EntityPushTracker::clear() { mActors.clear(); }

bool EntityPushTracker::empty() const noexcept { return mActors.empty(); }

void EntitySpeedTracker::observeClient(
    int64_t      actorId,
    Vec3f const& fallbackPos,
    int64_t      clientTick,
    bool         fallingBlock
) {
    auto it = mActors.find(actorId);
    if (it != mActors.end()) {
        it->second.lastClientTick = clientTick;
        if (fallingBlock) it->second.fallingBlock = true;
        return;
    }
    if (!isFiniteVec3(fallbackPos)) return;
    if (mActors.size() >= kMaxTrackedSpeedActors) {
        auto oldest = std::min_element(mActors.begin(), mActors.end(), [](auto const& a, auto const& b) {
            return a.second.lastClientTick < b.second.lastClientTick;
        });
        if (oldest != mActors.end()) mActors.erase(oldest);
    }
    Entry entry{};
    entry.fallbackPos     = fallbackPos;
    entry.lastClientTick  = clientTick;
    entry.hasServerSample = false;
    entry.fallingBlock    = fallingBlock;
    mActors.emplace(actorId, entry);
}

std::vector<int64_t> EntitySpeedTracker::activeObservedIds(int64_t latestClientTick, bool fallingOnly) {
    std::vector<int64_t> ids;
    ids.reserve(mActors.size());
    for (auto it = mActors.begin(); it != mActors.end();) {
        int64_t const last = it->second.lastClientTick;
        if (latestClientTick > last + kMaxClientObserveAgeTicks
            || last > latestClientTick + kMaxClientObserveAgeTicks) {
            it = mActors.erase(it);
        } else {
            if (!fallingOnly || it->second.fallingBlock) {
                ids.push_back(it->first);
            }
            ++it;
        }
    }
    return ids;
}

void EntitySpeedTracker::recordServerSample(
    int64_t      actorId,
    Vec3f const& serverPos,
    Vec3f const& serverPrevPos,
    int64_t      serverTick,
    double       visualTime
) {
    if (!isFiniteVec3(serverPos) || !std::isfinite(visualTime)) return;
    auto it = mActors.find(actorId);
    if (it == mActors.end()) return;

    auto& entry = it->second;
    if (!entry.hasServerSample) {
        entry.prevPos    = (isFiniteVec3(serverPrevPos) && distSq(serverPrevPos, serverPos) <= kTeleportGuardDistSq)
                             ? serverPrevPos
                             : serverPos;
        entry.currPos    = serverPos;
        entry.serverTick = serverTick;
        entry.tickStartVisualTime = visualTime;
        entry.tickDurationVisual  = 1.0;
        entry.hasServerSample     = true;
        return;
    }

    if (serverTick > entry.serverTick) {
        entry.prevPos          = distSq(entry.currPos, serverPos) > kTeleportGuardDistSq ? serverPos : entry.currPos;
        double const  dt       = visualTime - entry.tickStartVisualTime;
        int64_t const tickSpan = serverTick - entry.serverTick;
        if (dt > kMinTickDurationVisual && tickSpan > 0) {
            double const perTick     = dt / static_cast<double>(tickSpan);
            entry.tickDurationVisual = std::clamp(perTick, 0.5, 2.0);
        } else {
            entry.tickDurationVisual = 1.0;
        }
        entry.currPos             = serverPos;
        entry.serverTick          = serverTick;
        entry.tickStartVisualTime = visualTime;
    } else if (serverTick == entry.serverTick) {
        entry.currPos = serverPos;
    }
}

void EntitySpeedTracker::removeActor(int64_t actorId) { mActors.erase(actorId); }

std::optional<EntitySpeedResult>
EntitySpeedTracker::samplePosition(int64_t actorId, double visualTime, bool paused) const {
    auto it = mActors.find(actorId);
    if (it == mActors.end()) return std::nullopt;

    auto const& entry = it->second;
    if (!entry.hasServerSample) {
        if (paused) return EntitySpeedResult{entry.fallbackPos, 0, 1.0f};
        return std::nullopt;
    }

    double const dur   = entry.tickDurationVisual > kMinTickDurationVisual ? entry.tickDurationVisual : 1.0;
    float const  alpha = std::isfinite(visualTime)
                           ? std::clamp(static_cast<float>((visualTime - entry.tickStartVisualTime) / dur), 0.0f, 1.0f)
                           : 1.0f;
    return EntitySpeedResult{lerp(entry.prevPos, entry.currPos, alpha), entry.serverTick, alpha};
}

void EntitySpeedTracker::clearNonFalling() {
    for (auto it = mActors.begin(); it != mActors.end();) {
        if (!it->second.fallingBlock) {
            it = mActors.erase(it);
        } else {
            ++it;
        }
    }
}

void EntitySpeedTracker::clearFalling() {
    for (auto it = mActors.begin(); it != mActors.end();) {
        if (it->second.fallingBlock) {
            it = mActors.erase(it);
        } else {
            ++it;
        }
    }
}

void EntitySpeedTracker::clear() { mActors.clear(); }

bool EntitySpeedTracker::empty() const noexcept { return mActors.empty(); }

void PistonCorrectionWindow::recordPlayerPush(int64_t playerId, int64_t serverTick) {
    auto it = mLastPushTick.find(playerId);
    if (it != mLastPushTick.end()) {
        it->second = serverTick;
        return;
    }
    if (mLastPushTick.size() >= kMaxCorrectionPlayers) {
        auto oldest = std::min_element(mLastPushTick.begin(), mLastPushTick.end(), [](auto const& a, auto const& b) {
            return a.second < b.second;
        });
        if (oldest != mLastPushTick.end()) mLastPushTick.erase(oldest);
    }
    mLastPushTick.emplace(playerId, serverTick);
}

bool PistonCorrectionWindow::shouldSuppressCorrection(
    int64_t      playerId,
    int64_t      serverTick,
    Vec3f const& serverPos,
    Vec3f const& clientPos
) const {
    auto const it = mLastPushTick.find(playerId);
    if (it == mLastPushTick.end()) return false;

    int64_t const lastPushTick = it->second;
    if (serverTick < lastPushTick || serverTick - lastPushTick > kMaxCorrectionTickGap) return false;
    if (!isFiniteVec3(serverPos) || !isFiniteVec3(clientPos)) return false;

    return distSq(serverPos, clientPos) <= kMaxCorrectionDistSq;
}

void PistonCorrectionWindow::prune(int64_t serverTick) {
    for (auto it = mLastPushTick.begin(); it != mLastPushTick.end();) {
        int64_t const lastPushTick = it->second;
        if (serverTick - lastPushTick > kMaxCorrectionPruneAge || lastPushTick - serverTick > kMaxCorrectionPruneAge) {
            it = mLastPushTick.erase(it);
        } else {
            ++it;
        }
    }
}

void PistonCorrectionWindow::clear() { mLastPushTick.clear(); }

bool PistonCorrectionWindow::empty() const noexcept { return mLastPushTick.empty(); }

} // namespace optipiston::core
