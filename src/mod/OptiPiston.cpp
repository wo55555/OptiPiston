#include "mod/OptiPiston.h"

#include "core/Limits.h"
#include "core/Settings.h"
#include "mod/command/Command.h"
#include "platform/Features.h"

#include "ll/api/Config.h"
#include "ll/api/event/EventBus.h"
#include "ll/api/event/ListenerBase.h"
#include "ll/api/event/client/ClientExitLevelEvent.h"
#include "ll/api/event/client/ClientJoinLevelEvent.h"
#include "ll/api/event/command/ClientCommandRegisterEvent.h"
#include "ll/api/event/world/ClientLevelTickEvent.h"
#include "ll/api/i18n/I18n.h"
#include "ll/api/io/LogLevel.h"
#include "ll/api/io/Logger.h"
#include "ll/api/mod/RegisterHelper.h"

#include <algorithm>
#include <exception>
#include <mutex>
#include <set>

namespace optipiston {

struct OptiPiston::Impl {
    configuration::Config            mConfig;
    std::mutex                       mConfigMutex;
    std::set<ll::event::ListenerPtr> mListeners;
    bool                             mPistonInstalled{};
    bool                             mWorldSpeedInstalled{};
    bool                             mEntityMovementInstalled{};
};

OptiPiston::OptiPiston() : impl(std::make_unique<Impl>()), mSelf(*ll::mod::NativeMod::current()) {}
OptiPiston::~OptiPiston() = default;

OptiPiston& OptiPiston::getInstance() {
    static OptiPiston instance;
    return instance;
}

configuration::Config OptiPiston::getConfig() {
    std::lock_guard const guard(impl->mConfigMutex);
    return impl->mConfig;
}

namespace {

void sanitize(configuration::Config& config) {
    config.piston.duration = core::clampDuration(config.piston.duration);
    config.piston.range    = core::clampPistonRange(config.piston.range);
    auto& presets          = config.worldSpeed.presets;
    for (auto& value : presets) value = core::clampWorldSpeed(value);
    std::sort(presets.begin(), presets.end());
    presets.erase(std::unique(presets.begin(), presets.end()), presets.end());
    // 1x must stay reachable through next/prev.
    if (!std::binary_search(presets.begin(), presets.end(), 1.0f))
        presets.insert(std::lower_bound(presets.begin(), presets.end(), 1.0f), 1.0f);
    if (config.command.name.empty()) config.command.name = "optipiston";
}

} // namespace

void OptiPiston::applyConfig() {
    auto const& config = impl->mConfig;
    auto&       piston = core::pistonSettings();
    piston.enabled.store(config.piston.enabled);
    piston.duration.store(config.piston.duration);
    piston.repush.store(config.piston.repush);
    piston.lighting.store(config.piston.lighting);
    piston.range.store(config.piston.range);
    piston.pushEntities.store(config.piston.pushEntities);
    auto& world = core::worldSpeedSettings();
    world.keepPlayerSpeed.store(config.worldSpeed.keepPlayerSpeed);
    world.syncEntities.store(config.worldSpeed.syncEntities);
    world.fallingBlocks.store(config.worldSpeed.fallingBlocks);
    world.audio.store(config.worldSpeed.audio);
    world.particles.store(config.worldSpeed.particles);
    platform::onEntityMovementConfigChanged();
    platform::onWorldSpeedConfigChanged();
}

void OptiPiston::updateConfig(std::function<void(configuration::Config&)> const& edit) {
    std::lock_guard const guard(impl->mConfigMutex);
    edit(impl->mConfig);
    sanitize(impl->mConfig);
    applyConfig();
    try {
        if (!ll::config::saveConfig(impl->mConfig, getSelf().getConfigDir() / "config.json"))
            getSelf().getLogger().error("Unable to save OptiPiston configuration");
    } catch (std::exception const& error) {
        getSelf().getLogger().error("Unable to save OptiPiston configuration: {}", error.what());
    }
}

bool OptiPiston::load() {
#ifdef DEBUG
    getSelf().getLogger().setLevel(ll::io::LogLevel::Debug);
#endif
    auto& logger = getSelf().getLogger();
    {
        std::lock_guard const guard(impl->mConfigMutex);
        auto const            configPath = getSelf().getConfigDir() / "config.json";
        try {
            auto config = impl->mConfig;
            if (!ll::config::loadConfig(config, configPath))
                logger.warn("OptiPiston configuration required migration; the original file was preserved");
            impl->mConfig = std::move(config);
        } catch (std::exception const& error) {
            impl->mConfig = configuration::Config{};
            sanitize(impl->mConfig);
            logger.warn("Incompatible OptiPiston configuration; resetting config.json to defaults: {}", error.what());
            if (!ll::config::saveConfig(impl->mConfig, configPath))
                logger.warn("Unable to write default OptiPiston configuration");
        }
        sanitize(impl->mConfig);
        applyConfig();
    }

    if (auto result = ll::i18n::getInstance().load(getSelf().getLangDir()); !result) {
        logger.error("Failed to load I18n");
        result.error().log(logger);
    }
    return true;
}

bool OptiPiston::enable() {
    auto& logger           = getSelf().getLogger();
    impl->mPistonInstalled = platform::hookPistonRender(true);
    if (!impl->mPistonInstalled) logger.warn("Unable to install piston render hooks; piston animations stay native");
    impl->mWorldSpeedInstalled = platform::hookWorldSpeed(true);
    if (!impl->mWorldSpeedInstalled) logger.warn("Unable to install world speed hooks; world speed is unavailable");
    impl->mEntityMovementInstalled = platform::hookEntityMovement(true);
    if (!impl->mEntityMovementInstalled)
        logger.warn("Unable to install entity movement hooks; piston entity pushing stays native");

    auto& bus = ll::event::EventBus::getInstance();
    impl->mListeners.emplace(bus.emplaceListener<ll::event::ClientCommandRegisterEvent>([this](auto&&) {
        auto const config = getConfig();
        if (config.command.enabled) command::registerCommands(config.command.name);
    }));
    // World speed is per session: every world starts at 1x.
    impl->mListeners.emplace(bus.emplaceListener<ll::event::ClientJoinLevelEvent>([](auto&&) {
        core::worldSpeedSettings().requested.store(1.0f);
        core::worldSpeedSettings().paused.store(false);
    }));
    impl->mListeners.emplace(bus.emplaceListener<ll::event::ClientExitLevelEvent>([](auto&&) {
        core::worldSpeedSettings().requested.store(1.0f);
        core::worldSpeedSettings().paused.store(false);
    }));
    impl->mListeners.emplace(bus.emplaceListener<ll::event::ClientLevelTickEvent>([](auto&&) {
        platform::refreshWorldSpeed();
    }));
    return true;
}

bool OptiPiston::disable() {
    auto& logger = getSelf().getLogger();
    auto& bus    = ll::event::EventBus::getInstance();
    for (auto const& listener : impl->mListeners) bus.removeListener(listener);
    impl->mListeners.clear();

    core::worldSpeedSettings().requested.store(1.0f);
    core::worldSpeedSettings().paused.store(false);
    platform::refreshWorldSpeed();
    bool ok = true;
    if (impl->mEntityMovementInstalled) {
        if (!platform::hookEntityMovement(false)) {
            logger.error("Unable to remove entity movement hooks");
            ok = false;
        } else {
            impl->mEntityMovementInstalled = false;
        }
    }
    if (impl->mWorldSpeedInstalled) {
        if (!platform::hookWorldSpeed(false)) {
            logger.error("Unable to remove world speed hooks");
            ok = false;
        } else {
            impl->mWorldSpeedInstalled = false;
        }
    }
    if (impl->mPistonInstalled) {
        if (!platform::hookPistonRender(false)) {
            logger.error("Unable to remove piston render hooks");
            ok = false;
        } else {
            impl->mPistonInstalled = false;
        }
    }
    return ok;
}

} // namespace optipiston

LL_REGISTER_MOD(optipiston::OptiPiston, optipiston::OptiPiston::getInstance());
