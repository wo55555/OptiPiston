#include "core/EntityMovement.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>

namespace optipiston::core {

namespace {

constexpr size_t  kMaxLegsPerActor    = 4;
constexpr float   kMinDeltaLenSq      = 1e-8f;
constexpr float   kMaxDeltaLenSq      = 16.0f;
constexpr int64_t kMaxStrokeTickGap   = 2;
constexpr int64_t kMaxBindVisualGap   = 2;
constexpr double  kMaxUnboundWaitVis  = 2.0;
constexpr int64_t kMaxUnboundWaitTick = 3;
constexpr int64_t kMaxLegAgeTicks     = 60;

Vec3f add(Vec3f const& a, Vec3f const& b) noexcept { return {a.x + b.x, a.y + b.y, a.z + b.z}; }

Vec3f sub(Vec3f const& a, Vec3f const& b) noexcept { return {a.x - b.x, a.y - b.y, a.z - b.z}; }

Vec3f scale(Vec3f const& v, float s) noexcept { return {v.x * s, v.y * s, v.z * s}; }

Vec3f lerp(Vec3f const& a, Vec3f const& b, float t) noexcept {
    return {a.x + (b.x - a.x) * t, a.y + (b.y - a.y) * t, a.z + (b.z - a.z) * t};
}

bool isLegStale(int64_t nativeTick, int64_t lastPushNativeTick) noexcept {
    return nativeTick > lastPushNativeTick + kMaxLegAgeTicks || lastPushNativeTick > nativeTick + kMaxLegAgeTicks;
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
                || nativeTick > leg.lastPushNativeTick + kMaxUnboundWaitTick
                || leg.lastPushNativeTick > nativeTick + kMaxLegAgeTicks) {
                it = legs.erase(it);
                continue;
            }
            ++it;
            continue;
        }

        if (isLegStale(nativeTick, leg.lastPushNativeTick)) {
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

        Vec3f const smoothPush = u <= 0.5f ? scale(leg.firstHalfDelta, u * 2.0f)
                                           : add(leg.firstHalfDelta, scale(leg.secondHalfDelta, (u - 0.5f) * 2.0f));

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

void EntityPushTracker::prune(int64_t nativeTick) {
    for (auto actorIt = mActors.begin(); actorIt != mActors.end();) {
        auto& legs = actorIt->second;
        for (auto it = legs.begin(); it != legs.end();) {
            if (isLegStale(nativeTick, it->lastPushNativeTick)) {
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

} // namespace optipiston::core
