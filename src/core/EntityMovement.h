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

    void               prune(int64_t currentVisualTick);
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

struct EntitySpeedResult {
    Vec3f   pos{};
    int64_t serverTick{};
    float   alpha{};
};

// Smoothly interpolates general entity positions across server ticks when world speed
// detaches visual time from client ticks.
class EntitySpeedTracker {
public:
    void observeClient(int64_t actorId, Vec3f const& fallbackPos, int64_t clientTick, bool fallingBlock = false);
    [[nodiscard]] std::vector<int64_t> activeObservedIds(int64_t latestClientTick, bool fallingOnly = false);
    void                               recordServerSample(
                                      int64_t      actorId,
                                      Vec3f const& serverPos,
                                      Vec3f const& serverPrevPos,
                                      int64_t      serverTick,
                                      double       visualTime
                                  );
    void removeActor(int64_t actorId);
    [[nodiscard]] std::optional<EntitySpeedResult>
                       samplePosition(int64_t actorId, double visualTime, bool paused) const;
    void               clearNonFalling();
    void               clearFalling();
    void               clear();
    [[nodiscard]] bool empty() const noexcept;

private:
    struct Entry {
        Vec3f   prevPos{};
        Vec3f   currPos{};
        Vec3f   fallbackPos{};
        int64_t lastClientTick{};
        int64_t serverTick{};
        double  tickStartVisualTime{0.0};
        double  tickDurationVisual{1.0};
        bool    hasServerSample{false};
        bool    fallingBlock{false};
    };

    std::unordered_map<int64_t, Entry> mActors;
};

// Tracks recent piston-pushed players so small position corrections from the server
// do not rubber-band smooth client piston pushing.
class PistonCorrectionWindow {
public:
    void               recordPlayerPush(int64_t playerId, int64_t serverTick);
    [[nodiscard]] bool shouldSuppressCorrection(
        int64_t      playerId,
        int64_t      serverTick,
        Vec3f const& serverPos,
        Vec3f const& clientPos
    ) const;
    void               prune(int64_t serverTick);
    void               clear();
    [[nodiscard]] bool empty() const noexcept;

private:
    std::unordered_map<int64_t, int64_t> mLastPushTick;
};

} // namespace optipiston::core
