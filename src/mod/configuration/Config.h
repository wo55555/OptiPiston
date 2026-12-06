#pragma once

#include "core/Settings.h"

#include <optional>
#include <string>
#include <vector>

namespace optipiston::configuration {

struct PistonConfig {
    bool                               enabled             = true;
    float                              durationTicks       = 4.0f;
    core::RedirectType                 redirectType        = core::RedirectType::Corner;
    std::optional<core::InterruptMode> interruptMode       = core::InterruptMode::Batch;
    bool                               movingBlockLighting = true;
    std::optional<int>                 range               = core::DefaultPistonRange;
};

struct EntityConfig {
    std::optional<bool>               pistonPush     = true;
    std::optional<bool>               worldSpeedSync = true;
    std::optional<core::SandSyncMode> sandMode       = core::SandSyncMode::Predict;
};

struct WorldSpeedConfig {
    std::vector<float>  presets   = {0.01f, 0.05f, 0.1f, 0.25f, 0.5f, 1.0f, 2.0f, 4.0f, 10.0f, 20.0f, 50.0f, 100.0f};
    bool                audio     = true;
    bool                particles = true;
    std::optional<bool> normalMovement = true;
};

struct CommandConfig {
    bool        enabled = true;
    std::string command = "optipiston";
};

struct Config {
    int                         version    = 1;
    std::string                 locateName = "zh_CN";
    PistonConfig                piston;
    std::optional<EntityConfig> entity = EntityConfig{};
    WorldSpeedConfig            worldSpeed;
    CommandConfig               command;
};

} // namespace optipiston::configuration
