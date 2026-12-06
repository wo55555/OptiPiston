#pragma once

#include "core/Segment.h"

#include <cstdint>
#include <functional>
#include <optional>
#include <unordered_map>
#include <vector>

namespace optipiston::core {

struct Vec3f {
    float x{};
    float y{};
    float z{};
};

struct BlockPos3i {
    int  x{};
    int  y{};
    int  z{};
    bool operator==(BlockPos3i const&) const noexcept = default;
};

struct PistonMotionInfo {
    uint64_t action{};
    Segment  segment{};
    bool     extending{true};
};

using PistonMotionLookup = std::function<std::optional<PistonMotionInfo>(BlockPos3i const&)>;

// Tracks per-entity piston push displacements and computes the visual residual
// relative to Bedrock's native 2gt entity push steps.
class EntityPushTracker {
public:
    void recordPush(
        int64_t           actorId,
        BlockPos3i const& pistonPos,
        Vec3f const&      actualDelta,
        bool              firstHalf,
        int64_t           nativeTick,
        int64_t           visualTick
    );

    [[nodiscard]] Vec3f visualOffset(
        int64_t                   actorId,
        int64_t                   nativeTick,
        float                     nativeAlpha,
        double                    visualTime,
        PistonMotionLookup const& lookup
    );

    void               prune(int64_t nativeTick);
    void               clear();
    [[nodiscard]] bool empty() const noexcept;

private:
    struct Leg {
        BlockPos3i pistonPos{};
        uint64_t   boundAction{0};
        bool       hasSegment{false};
        Segment    segment{};
        Vec3f      firstHalfDelta{};
        Vec3f      secondHalfDelta{};
        Vec3f      prevNativePush{};
        Vec3f      currNativePush{};
        int64_t    recordVisualTick{};
        int64_t    lastPushNativeTick{};
        bool       gotFirstHalf{false};
        bool       gotSecondHalf{false};
    };

    std::unordered_map<int64_t, std::vector<Leg>> mActors;
};

} // namespace optipiston::core
