#pragma once

#ifndef PLAYBACK_SDK_HPP
#include "playback.hpp"
#endif

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <map>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace playback::sdk::testing {

struct CapturedWrite {
    std::string channel;
    uint32_t kind = PLAYBACK_CHANNEL_STATE;
    int64_t tick = 0;
    int64_t actor = 0;
    uint32_t channelVersion = 0;
    std::vector<uint8_t> bytes;
};

struct StateBaselineEntry {
    std::string channel;
    int64_t actor = 0;
    uint32_t channelVersion = 0;
    std::vector<uint8_t> bytes;
};

struct ChunkSnapshot {
    int64_t startTick = 0;
    size_t writeStartIndex = 0;
    std::vector<StateBaselineEntry> baselines;
};

// In-process fake implementing PlaybackApiV1 via detail::setApiOverride (RAII).
class FakePlayback {
public:
    FakePlayback() noexcept {
        state_.apiVersion = PLAYBACK_API_VERSION;
        prevInstance_ = activeInstance();
        prevOverride_ = detail::apiOverride();
        activeInstance() = this;
        refreshApi();
        detail::setApiOverride(&api_);
        prevHooks_ = detail::runtimeHooksOverride();
        hooks_ = {&cShutdownInProgress, &cPlaybackLoaded};
        detail::setRuntimeHooksOverride(&hooks_);
    }

    ~FakePlayback() noexcept {
        detail::setRuntimeHooksOverride(prevHooks_);
        detail::setApiOverride(prevOverride_);
        activeInstance() = prevInstance_;
    }

    FakePlayback(FakePlayback const&) = delete;
    FakePlayback& operator=(FakePlayback const&) = delete;
    FakePlayback(FakePlayback&&) = delete;
    FakePlayback& operator=(FakePlayback&&) = delete;

    State& state() noexcept { return state_; }
    State const& state() const noexcept { return state_; }

    void setState(State const& s) noexcept {
        state_ = s;
        if (state_.apiVersion == 0) {
            state_.apiVersion = PLAYBACK_API_VERSION;
        }
    }

    void setFlag(uint32_t flag, bool enabled) noexcept {
        if (enabled) {
            state_.flags |= flag;
        } else {
            state_.flags &= ~flag;
        }
    }

    void setRecording(bool active, bool paused = false) noexcept {
        setFlag(PLAYBACK_STATE_RECORDING, active);
        setFlag(PLAYBACK_STATE_RECORDING_PAUSED, paused);
    }

    void setReplay(bool active, bool paused = false) noexcept {
        setFlag(PLAYBACK_STATE_REPLAY_ACTIVE, active);
        setFlag(PLAYBACK_STATE_REPLAY_PAUSED, paused);
        if (!active) {
            activeReplayState_.clear();
        }
    }

    void setExporting(bool exporting) noexcept { setFlag(PLAYBACK_STATE_EXPORTING, exporting); }
    void setPreviewing(bool previewing) noexcept { setFlag(PLAYBACK_STATE_PREVIEWING, previewing); }
    void setCatchingUp(bool catchingUp) noexcept { setFlag(PLAYBACK_STATE_CATCHING_UP, catchingUp); }
    void setShowModHud(bool show) noexcept { setFlag(PLAYBACK_STATE_SHOW_MOD_HUD, show); }
    void setHudHidden(bool hidden) noexcept { setFlag(PLAYBACK_STATE_HIDE_HUD_ACTIVE, hidden); }
    void setCameraMode(CameraMode mode) noexcept { state_.cameraMode = mode; }
    void setFollowedActor(int64_t actorRuntimeId) noexcept { state_.followedActorRuntimeId = actorRuntimeId; }
    void setReplaySpeed(float speed) noexcept { state_.replaySpeed = speed; }
    void setReplayTimeSeconds(double seconds) noexcept { state_.replayTimeSeconds = seconds; }
    void bumpSeekGeneration() noexcept { ++state_.seekGeneration; }

    /// Sets both `currentTick` and `playheadTick` on the simulated state.
    void setCurrentTick(int64_t tick) noexcept {
        state_.currentTick = tick;
        state_.playheadTick = static_cast<int32_t>(tick);
    }

    void setTickAlpha(std::optional<float> alpha) noexcept {
        setFlag(PLAYBACK_STATE_HAS_TICK_ALPHA, alpha.has_value());
        state_.tickAlpha = alpha.value_or(0.0f);
    }

    // Simulates a Playback reporting only the first `size` bytes of PlaybackState; nullopt restores full size.
    void setReportedStateSize(std::optional<uint32_t> size) noexcept { reportedStateSize_ = size; }

    // Simulate process exit or an unloaded playback library; channels skip unregistering.
    void setShutdownInProgress(bool shuttingDown) noexcept { shutdownInProgress_ = shuttingDown; }
    void setPlaybackModuleLoaded(bool loaded) noexcept { playbackModuleLoaded_ = loaded; }

    // Captures writes made with the live player's id under the replay player's id.
    void setLocalPlayer(int64_t liveRuntimeId, int64_t replayRuntimeId) noexcept {
        localPlayer_ = LocalPlayer{liveRuntimeId, replayRuntimeId};
        state_.recordedPlayerRuntimeId = replayRuntimeId;
    }

    void setLoaded(bool loaded) noexcept {
        loaded_ = loaded;
        refreshApi();
    }

    void setSupported(bool supported) noexcept {
        supported_ = supported;
        refreshApi();
    }

    void setRejectRegistrations(bool reject) noexcept { rejectRegistrations_ = reject; }

    /// Snapshots the latest state payload per (`StateChannel`, actor) at `state().currentTick` as a replay chunk boundary.
    /// Returns the 0-based index of the captured chunk snapshot.
    size_t captureChunkBaseline() {
        ChunkSnapshot snap{};
        snap.startTick = state_.currentTick;
        snap.writeStartIndex = writes_.size();
        for (auto const& [channelName, actors] : recordingLatestState_) {
            for (auto const& [actorId, entry] : actors) {
                snap.baselines.push_back(StateBaselineEntry{
                    channelName,
                    actorId,
                    entry.channelVersion,
                    entry.bytes,
                });
            }
        }
        chunks_.push_back(std::move(snap));
        return chunks_.size() - 1;
    }

    size_t chunkCount() const noexcept { return chunks_.size(); }
    std::vector<ChunkSnapshot> const& chunks() const noexcept { return chunks_; }

    /// Resets all registered channels, delivers chunk baselines with `PLAYBACK_RECORD_BASELINE | PLAYBACK_RECORD_CATCH_UP`,
    /// then replays chunk delta records.
    /// When `targetTick` is omitted, replays all delta records in that chunk with `PLAYBACK_RECORD_CATCH_UP`.
    /// When `targetTick` is specified, replays records up to `targetTick` (`tick < targetTick` as catch-up; `tick == targetTick` normal).
    bool seekToChunk(size_t chunkIndex, std::optional<int64_t> targetTick = std::nullopt) {
        if (chunkIndex >= chunks_.size()) {
            return false;
        }
        auto const& chunk = chunks_[chunkIndex];
        reset();
        setCurrentTick(chunk.startTick);

        {
            CatchUpGuard guard(deliveringCatchUp_, true);
            for (auto const& entry : chunk.baselines) {
                recordActiveReplayState(
                    entry.channel,
                    chunk.startTick,
                    entry.actor,
                    entry.channelVersion,
                    entry.bytes
                );
                deliverInternal(
                    entry.channel,
                    chunk.startTick,
                    entry.actor,
                    entry.channelVersion,
                    entry.bytes,
                    PLAYBACK_RECORD_BASELINE | PLAYBACK_RECORD_CATCH_UP
                );
            }
        }

        size_t const chunkEnd = (chunkIndex + 1 < chunks_.size()) ? chunks_[chunkIndex + 1].writeStartIndex : writes_.size();
        size_t const limit = targetTick.has_value() ? writes_.size() : chunkEnd;

        for (size_t i = chunk.writeStartIndex; i < limit; ++i) {
            auto const& w = writes_[i];
            if (targetTick.has_value() && w.tick > *targetTick) {
                continue;
            }
            bool const isCatchUp = !targetTick.has_value() || w.tick < *targetTick;
            uint32_t const flags = isCatchUp ? PLAYBACK_RECORD_CATCH_UP : PLAYBACK_RECORD_NONE;
            if (w.kind == PLAYBACK_CHANNEL_STATE) {
                recordActiveReplayState(w.channel, w.tick, w.actor, w.channelVersion, w.bytes);
            }
            CatchUpGuard guard(deliveringCatchUp_, isCatchUp);
            deliverInternal(w.channel, w.tick, w.actor, w.channelVersion, w.bytes, flags);
        }

        if (targetTick.has_value()) {
            setCurrentTick(*targetTick);
        }
        return true;
    }

    bool deliver(
        std::string_view channelName,
        int64_t tick,
        int64_t actorRuntimeId,
        uint32_t channelVersion,
        std::span<uint8_t const> bytes,
        uint32_t flags = PLAYBACK_RECORD_NONE
    ) {
        auto const* ch = findChannel(channelName);
        if (!ch || ch->desc.kind == PLAYBACK_CHANNEL_STATE) {
            recordActiveReplayState(channelName, tick, actorRuntimeId, channelVersion, bytes);
        }
        CatchUpGuard guard(deliveringCatchUp_, (flags & PLAYBACK_RECORD_CATCH_UP) != 0);
        return deliverInternal(channelName, tick, actorRuntimeId, channelVersion, bytes, flags);
    }

    bool deliver(
        std::string_view channelName,
        int64_t tick,
        int64_t actorRuntimeId,
        std::span<uint8_t const> bytes,
        uint32_t flags = PLAYBACK_RECORD_NONE
    ) {
        auto const* ch = findChannel(channelName);
        uint32_t const version = ch ? ch->desc.version : 1u;
        return deliver(channelName, tick, actorRuntimeId, version, bytes, flags);
    }

    bool deliverRaw(std::string_view channelName, PlaybackRecord const& raw) const {
        auto const* ch = findChannel(channelName);
        if (!ch || !ch->desc.onRecord) {
            return false;
        }
        CatchUpGuard guard(deliveringCatchUp_, (raw.flags & PLAYBACK_RECORD_CATCH_UP) != 0);
        ch->desc.onRecord(ch->desc.userData, &raw);
        return true;
    }

    /// Delivers all captured writes at `tick` and sets `currentTick`/`playheadTick` to `tick`.
    void deliverTick(int64_t tick, bool catchUp = false) {
        setCurrentTick(tick);
        uint32_t const flags = catchUp ? PLAYBACK_RECORD_CATCH_UP : PLAYBACK_RECORD_NONE;
        CatchUpGuard guard(deliveringCatchUp_, catchUp);
        for (auto const& w : writes_) {
            if (w.tick == tick) {
                if (w.kind == PLAYBACK_CHANNEL_STATE) {
                    recordActiveReplayState(w.channel, w.tick, w.actor, w.channelVersion, w.bytes);
                }
                deliverInternal(w.channel, w.tick, w.actor, w.channelVersion, w.bytes, flags);
            }
        }
    }

    /// Advances `currentTick` by 1 and delivers all captured writes at the new `currentTick`.
    void advanceTick(bool catchUp = false) { deliverTick(state_.currentTick + 1, catchUp); }

    void replayAll(bool catchUp = false) {
        uint32_t const flags = catchUp ? PLAYBACK_RECORD_CATCH_UP : PLAYBACK_RECORD_NONE;
        CatchUpGuard guard(deliveringCatchUp_, catchUp);
        for (auto const& w : writes_) {
            if (w.kind == PLAYBACK_CHANNEL_STATE) {
                recordActiveReplayState(w.channel, w.tick, w.actor, w.channelVersion, w.bytes);
            }
            deliverInternal(w.channel, w.tick, w.actor, w.channelVersion, w.bytes, flags);
        }
    }

    void reset() {
        ++state_.seekGeneration;
        activeReplayState_.clear();
        for (auto const& ch : channels_) {
            if (ch.desc.onReset) {
                ch.desc.onReset(ch.desc.userData);
            }
        }
    }

    void clearWrites() noexcept {
        writes_.clear();
        chunks_.clear();
        recordingLatestState_.clear();
    }

    std::vector<CapturedWrite> const& writes() const noexcept { return writes_; }

    bool isChannelRegistered(std::string_view name) const noexcept { return findChannel(name) != nullptr; }

    size_t registeredChannelCount() const noexcept { return channels_.size(); }

private:
    struct RegisteredChannel {
        uint32_t handle = 0;
        std::string name;
        PlaybackChannelDesc desc{};
    };

    struct LocalPlayer {
        int64_t liveRuntimeId = 0;
        int64_t replayRuntimeId = 0;
    };

    struct ActiveStateValue {
        int64_t tick = 0;
        uint32_t channelVersion = 0;
        std::vector<uint8_t> bytes;
    };

    struct CatchUpGuard {
        bool& slot;
        bool previous;
        CatchUpGuard(bool& s, bool active) noexcept
            : slot(s)
            , previous(s) {
            if (active) {
                slot = true;
            }
        }
        ~CatchUpGuard() noexcept { slot = previous; }
    };

    static FakePlayback*& activeInstance() noexcept {
        static FakePlayback* inst = nullptr;
        return inst;
    }

    static bool cShutdownInProgress() noexcept {
        auto const* self = activeInstance();
        return self ? self->shutdownInProgress_ : false;
    }

    static bool cPlaybackLoaded() noexcept {
        auto const* self = activeInstance();
        return self ? (self->loaded_ && self->playbackModuleLoaded_) : false;
    }

    void refreshApi() noexcept {
        if (!loaded_) {
            api_ = {};
        } else if (!supported_) {
            api_ = {};
            api_.structSize = static_cast<uint32_t>(sizeof(PlaybackApiV1));
            api_.apiVersion = PLAYBACK_API_VERSION + 1u;
        } else {
            api_.structSize = static_cast<uint32_t>(sizeof(PlaybackApiV1));
            api_.apiVersion = PLAYBACK_API_VERSION;
            api_.getState = &cGetState;
            api_.registerChannel = &cRegisterChannel;
            api_.unregisterChannel = &cUnregisterChannel;
            api_.writeRecord = &cWriteRecord;
        }
        detail::setApiOverride(&api_);
    }

    RegisteredChannel const* findChannel(std::string_view name) const noexcept {
        for (auto const& ch : channels_) {
            if (ch.name == name) {
                return &ch;
            }
        }
        return nullptr;
    }

    RegisteredChannel const* findChannelByHandle(uint32_t handle) const noexcept {
        for (auto const& ch : channels_) {
            if (ch.handle == handle) {
                return &ch;
            }
        }
        return nullptr;
    }

    void recordActiveReplayState(
        std::string_view channelName,
        int64_t tick,
        int64_t actorRuntimeId,
        uint32_t channelVersion,
        std::span<uint8_t const> bytes
    ) {
        auto& entry = activeReplayState_[std::string(channelName)][actorRuntimeId];
        entry.tick = tick;
        entry.channelVersion = channelVersion;
        entry.bytes.assign(bytes.begin(), bytes.end());
    }

    bool deliverInternal(
        std::string_view channelName,
        int64_t tick,
        int64_t actorRuntimeId,
        uint32_t channelVersion,
        std::span<uint8_t const> bytes,
        uint32_t flags
    ) const {
        auto const* ch = findChannel(channelName);
        if (!ch || !ch->desc.onRecord) {
            return false;
        }
        PlaybackRecord rec{};
        rec.structSize = static_cast<uint32_t>(sizeof(PlaybackRecord));
        rec.flags = flags;
        rec.tick = tick;
        rec.actorRuntimeId = actorRuntimeId;
        rec.channelVersion = channelVersion;
        rec.size = static_cast<uint32_t>(bytes.size());
        rec.data = bytes.empty() ? nullptr : bytes.data();
        ch->desc.onRecord(ch->desc.userData, &rec);
        return true;
    }

    static bool cGetState(PlaybackState* out) {
        auto const* self = activeInstance();
        if (!self || !self->loaded_ || !self->supported_ || !out) {
            return false;
        }
        uint32_t const callerSize = out->structSize == 0 ? static_cast<uint32_t>(sizeof(PlaybackState)) : out->structSize;
        if (callerSize < offsetof(PlaybackState, apiVersion) + sizeof(uint32_t)) {
            return false;
        }

        PlaybackState full{};
        full.apiVersion = self->state_.apiVersion;
        full.flags = self->state_.flags | (self->deliveringCatchUp_ ? PLAYBACK_STATE_CATCHING_UP : 0u);
        full.cameraMode = static_cast<uint32_t>(self->state_.cameraMode);
        full.playheadTick = self->state_.playheadTick;
        full.totalTicks = self->state_.totalTicks;
        full.replaySpeed = self->state_.replaySpeed;
        full.tickAlpha = self->state_.tickAlpha;
        full.replayTimeSeconds = self->state_.replayTimeSeconds;
        full.currentTick = self->state_.currentTick;
        full.followedActorRuntimeId = self->state_.followedActorRuntimeId;
        full.recordedPlayerRuntimeId = self->state_.recordedPlayerRuntimeId;
        full.seekGeneration = self->state_.seekGeneration;

        size_t const supported = self->reportedStateSize_.value_or(sizeof(PlaybackState));
        size_t const copySize = (std::min)({static_cast<size_t>(callerSize), sizeof(PlaybackState), supported});
        full.structSize = static_cast<uint32_t>(copySize);
        std::memcpy(out, &full, copySize);
        return true;
    }

    static uint32_t cRegisterChannel(PlaybackChannelDesc const* desc) {
        auto* self = activeInstance();
        if (!self || !self->loaded_ || !self->supported_ || self->rejectRegistrations_ || !desc) {
            return 0;
        }
        if (desc->structSize < sizeof(PlaybackChannelDesc) || desc->reserved0 != 0) {
            return 0;
        }
        if (desc->kind != PLAYBACK_CHANNEL_STATE && desc->kind != PLAYBACK_CHANNEL_EVENT) {
            return 0;
        }
        if (!desc->name || desc->name[0] == '\0') {
            return 0;
        }
        size_t const len = std::strlen(desc->name);
        if (len > PLAYBACK_MOD_DATA_MAX_NAME_LENGTH) {
            return 0;
        }
        std::string_view const nameView(desc->name, len);
        if (self->findChannel(nameView) != nullptr) {
            return 0;
        }

        uint32_t const handle = ++self->nextHandle_;
        PlaybackChannelDesc storedDesc = *desc;
        std::string nameStr(nameView);
        self->channels_.push_back(RegisteredChannel{handle, nameStr, storedDesc});

        // Late-join catch-up: immediately deliver active state entries for StateChannel registrations.
        if (storedDesc.kind == PLAYBACK_CHANNEL_STATE && storedDesc.onRecord) {
            if (auto const it = self->activeReplayState_.find(nameStr); it != self->activeReplayState_.end()) {
                CatchUpGuard guard(self->deliveringCatchUp_, true);
                for (auto const& [actorId, entry] : it->second) {
                    PlaybackRecord rec{};
                    rec.structSize = static_cast<uint32_t>(sizeof(PlaybackRecord));
                    rec.flags = PLAYBACK_RECORD_BASELINE | PLAYBACK_RECORD_CATCH_UP;
                    rec.tick = entry.tick;
                    rec.actorRuntimeId = actorId;
                    rec.channelVersion = entry.channelVersion;
                    rec.size = static_cast<uint32_t>(entry.bytes.size());
                    rec.data = entry.bytes.empty() ? nullptr : entry.bytes.data();
                    storedDesc.onRecord(storedDesc.userData, &rec);
                }
            }
        }

        return handle;
    }

    static void cUnregisterChannel(uint32_t handle) {
        auto* self = activeInstance();
        if (!self || handle == 0) {
            return;
        }
        std::erase_if(self->channels_, [handle](RegisteredChannel const& ch) { return ch.handle == handle; });
    }

    static bool cWriteRecord(uint32_t handle, int64_t actorRuntimeId, void const* data, uint32_t size) {
        auto* self = activeInstance();
        if (!self || !self->loaded_ || !self->supported_) {
            return false;
        }
        if (!self->state_.isRecording() || self->state_.isRecordingPaused()) {
            return false;
        }
        if (size > PLAYBACK_MOD_DATA_MAX_RECORD_SIZE || (size > 0 && !data)) {
            return false;
        }
        auto const* ch = self->findChannelByHandle(handle);
        if (!ch) {
            return false;
        }
        std::vector<uint8_t> bytes;
        if (size > 0) {
            auto const* ptr = static_cast<uint8_t const*>(data);
            bytes.assign(ptr, ptr + size);
        }
        int64_t const remappedActor = (self->localPlayer_ && actorRuntimeId == self->localPlayer_->liveRuntimeId)
            ? self->localPlayer_->replayRuntimeId
            : actorRuntimeId;

        if (ch->desc.kind == PLAYBACK_CHANNEL_STATE) {
            auto& entry = self->recordingLatestState_[ch->name][remappedActor];
            entry.tick = self->state_.currentTick;
            entry.channelVersion = ch->desc.version;
            entry.bytes = bytes;
        }

        self->writes_.push_back(CapturedWrite{
            ch->name,
            ch->desc.kind,
            self->state_.currentTick,
            remappedActor,
            ch->desc.version,
            std::move(bytes),
        });
        return true;
    }

    FakePlayback* prevInstance_ = nullptr;
    PlaybackApiV1 const* prevOverride_ = nullptr;
    PlaybackApiV1 api_{};
    detail::RuntimeHooks const* prevHooks_ = nullptr;
    detail::RuntimeHooks hooks_{};
    bool shutdownInProgress_ = false;
    bool playbackModuleLoaded_ = true;

    State state_{};
    std::optional<LocalPlayer> localPlayer_{};
    std::optional<uint32_t> reportedStateSize_{};
    mutable bool deliveringCatchUp_ = false;
    bool loaded_ = true;
    bool supported_ = true;
    bool rejectRegistrations_ = false;
    uint32_t nextHandle_ = 0;
    std::vector<RegisteredChannel> channels_{};
    std::vector<CapturedWrite> writes_{};
    std::vector<ChunkSnapshot> chunks_{};
    std::map<std::string, std::map<int64_t, ActiveStateValue>> recordingLatestState_{};
    std::map<std::string, std::map<int64_t, ActiveStateValue>> activeReplayState_{};
};

} // namespace playback::sdk::testing
