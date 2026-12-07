#include "mod/command/Command.h"

#include "core/Limits.h"
#include "core/Settings.h"
#include "mod/OptiPiston.h"
#include "platform/Features.h"

#include "ll/api/command/CommandHandle.h"
#include "ll/api/command/CommandRegistrar.h"
#include "ll/api/i18n/I18n.h"
#include "mc/server/commands/CommandOrigin.h"
#include "mc/server/commands/CommandOutput.h"

namespace optipiston::command {

// Command params need external linkage for boost::pfr reflection.
struct DurationParams {
    float ticks{};
};

struct RangeParams {
    int blocks{};
};

struct SpeedParams {
    float value{};
};

namespace {

using namespace ll::i18n_literals;

std::string onOff(bool value) { return value ? "optipiston.command.on"_tr() : "optipiston.command.off"_tr(); }

std::string translate(char const* key) {
    return std::string{ll::i18n::getInstance().get(key, ll::i18n::getDefaultLocaleCode())};
}

void reportWorldSpeed(CommandOutput& output) {
    auto const& world = core::worldSpeedSettings();
    platform::refreshWorldSpeed();
    if (world.paused.load()) output.success("optipiston.command.speed.pause"_tr(world.requested.load()));
    else output.success("optipiston.command.speed.set"_tr(world.requested.load()));
    if (auto const* blocker = platform::worldSpeedBlocker())
        output.error("optipiston.command.speed.blocked"_tr(translate(blocker)));
}

bool allowWorldSpeed(CommandOutput& output) {
    platform::refreshWorldSpeed();
    if (auto const* blocker = platform::worldSpeedBlocker()) {
        output.error("optipiston.command.speed.blocked"_tr(translate(blocker)));
        return false;
    }
    return true;
}

void setWorldSpeed(CommandOutput& output, float value) {
    if (!allowWorldSpeed(output)) return;
    auto& world = core::worldSpeedSettings();
    world.requested.store(core::clampWorldSpeed(value));
    world.paused.store(false);
    reportWorldSpeed(output);
}

void setPistonEnabled(CommandOutput& output, bool enabled) {
    OptiPiston::getInstance().updateConfig([enabled](auto& config) { config.piston.enabled = enabled; });
    output.success("optipiston.command.piston.enabled"_tr(onOff(enabled)));
}

std::string repushName(core::RepushMode mode) {
    switch (mode) {
    case core::RepushMode::InterruptBatch:
        return "optipiston.command.repush.interruptBatch"_tr();
    case core::RepushMode::InterruptBlock:
        return "optipiston.command.repush.interruptBlock"_tr();
    case core::RepushMode::Diagonal:
        return "optipiston.command.repush.diagonal"_tr();
    }
    return "optipiston.command.repush.interruptBatch"_tr();
}

void setRepushMode(CommandOutput& output, core::RepushMode mode) {
    OptiPiston::getInstance().updateConfig([mode](auto& config) { config.piston.repush = mode; });
    output.success("optipiston.command.piston.repush"_tr(repushName(mode)));
}

void setPistonLighting(CommandOutput& output, bool enabled) {
    OptiPiston::getInstance().updateConfig([enabled](auto& config) { config.piston.lighting = enabled; });
    output.success("optipiston.command.piston.lighting"_tr(onOff(enabled)));
}

std::string rangeText(int blocks) {
    return blocks <= 0 ? "optipiston.command.piston.rangeUnlimited"_tr()
                       : "optipiston.command.piston.rangeBlocks"_tr(blocks);
}

void setPistonRange(CommandOutput& output, int blocks) {
    OptiPiston::getInstance().updateConfig([blocks](auto& config) { config.piston.range = blocks; });
    output.success("optipiston.command.piston.range"_tr(rangeText(blocks)));
}

void setPistonEntities(CommandOutput& output, bool enabled) {
    OptiPiston::getInstance().updateConfig([enabled](auto& config) { config.piston.pushEntities = enabled; });
    output.success("optipiston.command.piston.entities"_tr(onOff(enabled)));
}

std::string playerModeName(bool keepPlayerSpeed) {
    return keepPlayerSpeed ? "optipiston.command.speed.playerNormal"_tr()
                           : "optipiston.command.speed.playerScaled"_tr();
}

void setWorldSpeedKeepPlayerSpeed(CommandOutput& output, bool keepPlayerSpeed) {
    OptiPiston::getInstance().updateConfig([keepPlayerSpeed](auto& config) {
        config.worldSpeed.keepPlayerSpeed = keepPlayerSpeed;
    });
    output.success("optipiston.command.speed.player"_tr(playerModeName(keepPlayerSpeed)));
}

void setWorldSpeedSyncEntities(CommandOutput& output, bool enabled) {
    OptiPiston::getInstance().updateConfig([enabled](auto& config) { config.worldSpeed.syncEntities = enabled; });
    output.success("optipiston.command.speed.entities"_tr(onOff(enabled)));
}

std::string fallingBlockModeName(core::FallingBlockMode mode) {
    switch (mode) {
    case core::FallingBlockMode::Auto:
        return "optipiston.command.speed.sandAuto"_tr();
    case core::FallingBlockMode::Server:
        return "optipiston.command.speed.sandServer"_tr();
    case core::FallingBlockMode::Off:
        return "optipiston.command.speed.sandOff"_tr();
    }
    return "optipiston.command.speed.sandAuto"_tr();
}

void setWorldSpeedFallingBlocks(CommandOutput& output, core::FallingBlockMode mode) {
    OptiPiston::getInstance().updateConfig([mode](auto& config) { config.worldSpeed.fallingBlocks = mode; });
    output.success("optipiston.command.speed.sand"_tr(fallingBlockModeName(mode)));
}

void setWorldSpeedAudio(CommandOutput& output, bool enabled) {
    OptiPiston::getInstance().updateConfig([enabled](auto& config) { config.worldSpeed.audio = enabled; });
    output.success("optipiston.command.speed.audio"_tr(onOff(enabled)));
}

void setWorldSpeedParticles(CommandOutput& output, bool enabled) {
    OptiPiston::getInstance().updateConfig([enabled](auto& config) { config.worldSpeed.particles = enabled; });
    output.success("optipiston.command.speed.particles"_tr(onOff(enabled)));
}

} // namespace

void registerCommands(std::string const& name) {
    auto& command = ll::command::CommandRegistrar::getClientInstance().getOrCreateCommand(
        name,
        "optipiston.command.description"_tr()
    );

    command.overload().text("piston").text("on").execute([](CommandOrigin const&, CommandOutput& output) {
        setPistonEnabled(output, true);
    });
    command.overload().text("piston").text("off").execute([](CommandOrigin const&, CommandOutput& output) {
        setPistonEnabled(output, false);
    });
    command.overload<DurationParams>()
        .text("piston")
        .text("duration")
        .required("ticks")
        .execute([](CommandOrigin const&, CommandOutput& output, DurationParams const& params) {
            if (!(params.ticks >= core::MinDurationTicks && params.ticks <= core::MaxDurationTicks)) {
                output.error(
                    "optipiston.command.piston.durationRange"_tr(core::MinDurationTicks, core::MaxDurationTicks)
                );
                return;
            }
            OptiPiston::getInstance().updateConfig([&](auto& config) { config.piston.duration = params.ticks; });
            output.success("optipiston.command.piston.duration"_tr(params.ticks));
        });
    command.overload().text("piston").text("repush").text("batch").execute(
        [](CommandOrigin const&, CommandOutput& output) { setRepushMode(output, core::RepushMode::InterruptBatch); }
    );
    command.overload().text("piston").text("repush").text("block").execute(
        [](CommandOrigin const&, CommandOutput& output) { setRepushMode(output, core::RepushMode::InterruptBlock); }
    );
    command.overload()
        .text("piston")
        .text("repush")
        .text("diagonal")
        .execute([](CommandOrigin const&, CommandOutput& output) {
            setRepushMode(output, core::RepushMode::Diagonal);
        });
    command.overload()
        .text("piston")
        .text("lighting")
        .text("on")
        .execute([](CommandOrigin const&, CommandOutput& output) { setPistonLighting(output, true); });
    command.overload()
        .text("piston")
        .text("lighting")
        .text("off")
        .execute([](CommandOrigin const&, CommandOutput& output) { setPistonLighting(output, false); });
    command.overload<RangeParams>().text("piston").text("range").required("blocks").execute(
        [](CommandOrigin const&, CommandOutput& output, RangeParams const& params) {
            if (params.blocks < core::MinPistonRange || params.blocks > core::MaxPistonRange) {
                output.error("optipiston.command.piston.rangeLimit"_tr(core::MinPistonRange, core::MaxPistonRange));
                return;
            }
            setPistonRange(output, params.blocks);
        }
    );
    command.overload()
        .text("piston")
        .text("entities")
        .text("on")
        .execute([](CommandOrigin const&, CommandOutput& output) { setPistonEntities(output, true); });
    command.overload()
        .text("piston")
        .text("entities")
        .text("off")
        .execute([](CommandOrigin const&, CommandOutput& output) { setPistonEntities(output, false); });

    command.overload<SpeedParams>().text("speed").required("value").execute(
        [](CommandOrigin const&, CommandOutput& output, SpeedParams const& params) {
            if (!(params.value >= core::MinWorldSpeed && params.value <= core::MaxWorldSpeed)) {
                output.error("optipiston.command.speed.range"_tr(core::MinWorldSpeed, core::MaxWorldSpeed));
                return;
            }
            setWorldSpeed(output, params.value);
        }
    );
    command.overload().text("speed").text("reset").execute([](CommandOrigin const&, CommandOutput& output) {
        setWorldSpeed(output, 1.0f);
    });
    command.overload().text("speed").text("next").execute([](CommandOrigin const&, CommandOutput& output) {
        auto const presets = OptiPiston::getInstance().getConfig().worldSpeed.presets;
        setWorldSpeed(output, core::nextPreset(presets, core::worldSpeedSettings().requested.load()));
    });
    command.overload().text("speed").text("prev").execute([](CommandOrigin const&, CommandOutput& output) {
        auto const presets = OptiPiston::getInstance().getConfig().worldSpeed.presets;
        setWorldSpeed(output, core::previousPreset(presets, core::worldSpeedSettings().requested.load()));
    });
    command.overload().text("speed").text("pause").execute([](CommandOrigin const&, CommandOutput& output) {
        if (!allowWorldSpeed(output)) return;
        core::worldSpeedSettings().paused.store(true);
        reportWorldSpeed(output);
    });
    command.overload().text("speed").text("resume").execute([](CommandOrigin const&, CommandOutput& output) {
        if (!allowWorldSpeed(output)) return;
        core::worldSpeedSettings().paused.store(false);
        reportWorldSpeed(output);
    });
    command.overload().text("speed").text("player").text("normal").execute(
        [](CommandOrigin const&, CommandOutput& output) { setWorldSpeedKeepPlayerSpeed(output, true); }
    );
    command.overload().text("speed").text("player").text("scaled").execute(
        [](CommandOrigin const&, CommandOutput& output) { setWorldSpeedKeepPlayerSpeed(output, false); }
    );
    command.overload()
        .text("speed")
        .text("entities")
        .text("on")
        .execute([](CommandOrigin const&, CommandOutput& output) { setWorldSpeedSyncEntities(output, true); });
    command.overload()
        .text("speed")
        .text("entities")
        .text("off")
        .execute([](CommandOrigin const&, CommandOutput& output) { setWorldSpeedSyncEntities(output, false); });
    command.overload().text("speed").text("sand").text("auto").execute([](CommandOrigin const&, CommandOutput& output) {
        setWorldSpeedFallingBlocks(output, core::FallingBlockMode::Auto);
    });
    command.overload().text("speed").text("sand").text("server").execute([](CommandOrigin const&,
                                                                            CommandOutput& output) {
        setWorldSpeedFallingBlocks(output, core::FallingBlockMode::Server);
    });
    command.overload().text("speed").text("sand").text("off").execute([](CommandOrigin const&, CommandOutput& output) {
        setWorldSpeedFallingBlocks(output, core::FallingBlockMode::Off);
    });
    command.overload().text("speed").text("audio").text("on").execute([](CommandOrigin const&, CommandOutput& output) {
        setWorldSpeedAudio(output, true);
    });
    command.overload().text("speed").text("audio").text("off").execute([](CommandOrigin const&, CommandOutput& output) {
        setWorldSpeedAudio(output, false);
    });
    command.overload()
        .text("speed")
        .text("particles")
        .text("on")
        .execute([](CommandOrigin const&, CommandOutput& output) { setWorldSpeedParticles(output, true); });
    command.overload()
        .text("speed")
        .text("particles")
        .text("off")
        .execute([](CommandOrigin const&, CommandOutput& output) { setWorldSpeedParticles(output, false); });

    command.overload().text("status").execute([](CommandOrigin const&, CommandOutput& output) {
        platform::refreshWorldSpeed();
        auto const& piston  = core::pistonSettings();
        auto const& world   = core::worldSpeedSettings();
        auto const* blocker = platform::worldSpeedBlocker();
        if (piston.enabled.load()) {
            output.success(
                "optipiston.command.status.piston"_tr(
                    piston.duration.load(),
                    repushName(piston.repush.load()),
                    onOff(piston.lighting.load()),
                    rangeText(piston.range.load()),
                    onOff(piston.pushEntities.load())
                )
            );
        } else {
            output.success(
                "optipiston.command.status.pistonInactive"_tr(
                    piston.duration.load(),
                    repushName(piston.repush.load()),
                    onOff(piston.lighting.load()),
                    rangeText(piston.range.load()),
                    onOff(piston.pushEntities.load())
                )
            );
        }
        auto const stateText = blocker ? translate(blocker) : "optipiston.command.status.active"_tr();
        if (world.paused.load()) {
            output.success(
                "optipiston.command.status.worldPaused"_tr(world.requested.load(), world.applied.load(), stateText)
            );
        } else {
            output.success(
                "optipiston.command.status.world"_tr(world.requested.load(), world.applied.load(), stateText)
            );
        }
        output.success(
            "optipiston.command.status.worldOptions"_tr(
                playerModeName(world.keepPlayerSpeed.load()),
                onOff(world.syncEntities.load()),
                fallingBlockModeName(world.fallingBlocks.load()),
                onOff(world.audio.load()),
                onOff(world.particles.load())
            )
        );
    });
}

} // namespace optipiston::command
