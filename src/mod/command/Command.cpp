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
    if (world.paused.load()) output.success("optipiston.command.speed.pause"_tr());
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

std::string redirectName(core::RedirectType type) {
    return type == core::RedirectType::Corner ? "optipiston.command.redirect.corner"_tr()
                                              : "optipiston.command.redirect.diagonal"_tr();
}

void setRedirectType(CommandOutput& output, core::RedirectType type) {
    OptiPiston::getInstance().updateConfig([type](auto& config) { config.piston.redirectType = type; });
    output.success("optipiston.command.piston.redirect"_tr(redirectName(type)));
}

std::string interruptModeName(core::InterruptMode mode) {
    return mode == core::InterruptMode::Batch ? "optipiston.command.interrupt.batch"_tr()
                                              : "optipiston.command.interrupt.block"_tr();
}

void setInterruptMode(CommandOutput& output, core::InterruptMode mode) {
    OptiPiston::getInstance().updateConfig([mode](auto& config) { config.piston.interruptMode = mode; });
    output.success("optipiston.command.piston.interrupt"_tr(interruptModeName(mode)));
}

void setMovingBlockLighting(CommandOutput& output, bool enabled) {
    OptiPiston::getInstance().updateConfig([enabled](auto& config) { config.piston.movingBlockLighting = enabled; });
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

void setEntityPistonPush(CommandOutput& output, bool enabled) {
    OptiPiston::getInstance().updateConfig([enabled](auto& config) {
        if (!config.entity) config.entity.emplace();
        config.entity->pistonPush = enabled;
    });
    output.success("optipiston.command.entity.piston"_tr(onOff(enabled)));
}

void setEntityWorldSpeedSync(CommandOutput& output, bool enabled) {
    OptiPiston::getInstance().updateConfig([enabled](auto& config) {
        if (!config.entity) config.entity.emplace();
        config.entity->worldSpeedSync = enabled;
    });
    output.success("optipiston.command.entity.speed"_tr(onOff(enabled)));
}

std::string sandModeName(core::SandSyncMode mode) {
    switch (mode) {
    case core::SandSyncMode::Off:
        return "optipiston.command.sand.off"_tr();
    case core::SandSyncMode::Predict:
        return "optipiston.command.sand.predict"_tr();
    case core::SandSyncMode::Server:
        return "optipiston.command.sand.server"_tr();
    }
    return "optipiston.command.sand.predict"_tr();
}

void setEntitySandMode(CommandOutput& output, core::SandSyncMode mode) {
    OptiPiston::getInstance().updateConfig([mode](auto& config) {
        if (!config.entity) config.entity.emplace();
        config.entity->sandMode = mode;
    });
    output.success("optipiston.command.entity.sand"_tr(sandModeName(mode)));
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
            OptiPiston::getInstance().updateConfig([&](auto& config) { config.piston.durationTicks = params.ticks; });
            output.success("optipiston.command.piston.duration"_tr(params.ticks));
        });
    command.overload()
        .text("piston")
        .text("redirect")
        .text("diagonal")
        .execute([](CommandOrigin const&, CommandOutput& output) {
            setRedirectType(output, core::RedirectType::Diagonal);
        });
    command.overload()
        .text("piston")
        .text("redirect")
        .text("corner")
        .execute([](CommandOrigin const&, CommandOutput& output) {
            setRedirectType(output, core::RedirectType::Corner);
        });
    command.overload()
        .text("piston")
        .text("interrupt")
        .text("batch")
        .execute([](CommandOrigin const&, CommandOutput& output) {
            setInterruptMode(output, core::InterruptMode::Batch);
        });
    command.overload()
        .text("piston")
        .text("interrupt")
        .text("block")
        .execute([](CommandOrigin const&, CommandOutput& output) {
            setInterruptMode(output, core::InterruptMode::Block);
        });
    command.overload()
        .text("piston")
        .text("lighting")
        .text("on")
        .execute([](CommandOrigin const&, CommandOutput& output) { setMovingBlockLighting(output, true); });
    command.overload()
        .text("piston")
        .text("lighting")
        .text("off")
        .execute([](CommandOrigin const&, CommandOutput& output) { setMovingBlockLighting(output, false); });
    command.overload<RangeParams>().text("piston").text("range").required("blocks").execute(
        [](CommandOrigin const&, CommandOutput& output, RangeParams const& params) {
            if (params.blocks < core::MinPistonRange || params.blocks > core::MaxPistonRange) {
                output.error("optipiston.command.piston.rangeLimit"_tr(core::MinPistonRange, core::MaxPistonRange));
                return;
            }
            setPistonRange(output, params.blocks);
        }
    );

    command.overload().text("entity").text("piston").text("on").execute(
        [](CommandOrigin const&, CommandOutput& output) { setEntityPistonPush(output, true); }
    );
    command.overload().text("entity").text("piston").text("off").execute(
        [](CommandOrigin const&, CommandOutput& output) { setEntityPistonPush(output, false); }
    );
    command.overload().text("entity").text("speed").text("on").execute([](CommandOrigin const&, CommandOutput& output) {
        setEntityWorldSpeedSync(output, true);
    });
    command.overload().text("entity").text("speed").text("off").execute(
        [](CommandOrigin const&, CommandOutput& output) { setEntityWorldSpeedSync(output, false); }
    );
    command.overload().text("entity").text("sand").text("off").execute([](CommandOrigin const&, CommandOutput& output) {
        setEntitySandMode(output, core::SandSyncMode::Off);
    });
    command.overload().text("entity").text("sand").text("predict").execute(
        [](CommandOrigin const&, CommandOutput& output) { setEntitySandMode(output, core::SandSyncMode::Predict); }
    );
    command.overload().text("entity").text("sand").text("server").execute(
        [](CommandOrigin const&, CommandOutput& output) { setEntitySandMode(output, core::SandSyncMode::Server); }
    );

    command.overload<SpeedParams>().text("speed").required("value").execute(
        [](CommandOrigin const&, CommandOutput& output, SpeedParams const& params) {
            if (params.value < core::MinWorldSpeed || params.value > core::MaxWorldSpeed) {
                output.error("optipiston.command.speed.range"_tr(core::MinWorldSpeed, core::MaxWorldSpeed));
                return;
            }
            setWorldSpeed(output, params.value);
        }
    );
    command.overload().text("speed").text("reset").execute([](CommandOrigin const&, CommandOutput& output) {
        setWorldSpeed(output, 1.0f);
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
    command.overload().text("speed").text("next").execute([](CommandOrigin const&, CommandOutput& output) {
        auto const presets = OptiPiston::getInstance().getConfig().worldSpeed.presets;
        setWorldSpeed(output, core::nextPreset(presets, core::worldSpeedSettings().requested.load()));
    });
    command.overload().text("speed").text("prev").execute([](CommandOrigin const&, CommandOutput& output) {
        auto const presets = OptiPiston::getInstance().getConfig().worldSpeed.presets;
        setWorldSpeed(output, core::previousPreset(presets, core::worldSpeedSettings().requested.load()));
    });

    command.overload().text("status").execute([](CommandOrigin const&, CommandOutput& output) {
        platform::refreshWorldSpeed();
        auto const& piston  = core::pistonSettings();
        auto const& entity  = core::entitySettings();
        auto const& world   = core::worldSpeedSettings();
        auto const* blocker = platform::worldSpeedBlocker();
        output.success(
            "optipiston.command.status.piston"_tr(
                onOff(piston.enabled.load()),
                piston.durationTicks.load(),
                redirectName(piston.redirectType.load()),
                interruptModeName(piston.interruptMode.load()),
                onOff(piston.movingBlockLighting.load()),
                rangeText(piston.range.load())
            )
        );
        output.success(
            "optipiston.command.status.entity"_tr(
                onOff(entity.pistonPush.load()),
                onOff(entity.worldSpeedSync.load()),
                sandModeName(entity.sandMode.load())
            )
        );
        output.success(
            "optipiston.command.status.world"_tr(
                world.paused.load() ? 0.0f : world.requested.load(),
                world.applied.load(),
                blocker ? translate(blocker) : "optipiston.command.status.active"_tr()
            )
        );
    });
}

} // namespace optipiston::command
