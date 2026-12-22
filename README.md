<div align="center">
  <img src="assets/icon.png" alt="OptiPiston icon" width="160">
  <h1>OptiPiston</h1>
  <p><strong>Smooth pistons, adjustable time.</strong></p>
  <p>A client-only LeviLamina mod for Minecraft Bedrock on Windows that smooths piston animation and adds singleplayer world speed control.</p>

  <p>
    <img src="https://img.shields.io/badge/version-v0.5.1-4c8bf5?style=flat-square" alt="OptiPiston v0.5.1">
    <img src="https://img.shields.io/badge/Minecraft%20Bedrock-Windows%20x64-62b47a?style=flat-square" alt="Minecraft Bedrock for Windows x64">
    <img src="https://img.shields.io/badge/LeviLamina-26.10%E2%80%9326.60-7b68ee?style=flat-square" alt="LeviLamina 26.10 to 26.60">
    <a href="LICENSE"><img src="https://img.shields.io/badge/license-AGPL--3.0-blue?style=flat-square" alt="AGPL-3.0 license"></a>
  </p>

  <p>
    <a href="#quick-start">Get started</a>
    ·
    <a href="https://github.com/wo55555/OptiPiston/releases">Releases</a>
    ·
    <a href="CHANGELOG.md">Changelog</a>
    ·
    <a href="https://github.com/wo55555/OptiPiston/issues">Report an issue</a>
    ·
    <a href="README_ZH.md">简体中文</a>
  </p>
</div>

> [!WARNING]
> OptiPiston is in early development. Configuration and API details may still change between releases.

OptiPiston redraws piston arms and the blocks they push on a smooth, configurable timeline. It only changes what the client renders: native piston progress, block states, and redstone timing stay untouched. In singleplayer it can also speed up or slow down the whole world, including sounds and particles.

## Quick Start

> [!IMPORTANT]
> Use a clean LeviLamina client instance when possible. Broad compatibility with other mods is not currently guaranteed.

### Install with LeviLauncher (recommended)

1. In LeviLauncher, select **Download**, find a Minecraft version listed in [Compatibility](#compatibility), and install it as an instance with the **LeviLamina** loader.
2. Select **Launch**, choose that instance, then select **lip** under **Content Download**.
3. Search for **OptiPiston** and open the package published by `wo55555`.
4. Choose the latest version and the variant for your instance's Minecraft line from [Compatibility](#compatibility) (for example `client_mc26_20`), then select **Install**. Lip does not pick a variant from the installed LeviLamina version.
5. Launch the game and open a world. Piston animation is on by default; use `/optipiston status` to check the current state.

### Install with the Lip CLI

Run this from the instance root, with `<variant>` taken from your instance's Minecraft line in [Compatibility](#compatibility):

```powershell
lip install github.com/wo55555/OptiPiston#<variant>@<version>

# Example: Minecraft 26.20 / LeviLamina 26.20.*
lip install github.com/wo55555/OptiPiston#client_mc26_20@<version>
```

The variant is required. Installs from `0.1.2` or earlier used `#client`; uninstall that first with `lip uninstall github.com/wo55555/OptiPiston#client`, then install the new variant.

### Manual Installation

Download `OptiPiston-mc<line>-windows-x64.zip` for your line (for example `OptiPiston-mc26.20-windows-x64.zip`) from the latest release, extract its `OptiPiston` directory into the instance's `mods` directory, and restart the client.

## Features

- **Smooth piston animation**: Arms and pushed blocks move over 2–4 game ticks, fractions included. Rendering only; game logic keeps its native timing.
- **Smooth entity pushing** (`piston.pushEntities`): Smoothly moves non-player entities and local players alongside animated pistons, including chained pushes.
- **Clean hand-off**: A pushed block stays drawn until its real block has been re-meshed, which avoids gaps, ghost copies, and overlap where it lands.
- **Stable heads**: Each cell draws exactly one piston head, and a piston that is itself being pushed follows its moving body.
- **World speed**: Pauses a singleplayer world or runs it at 0.01x–100x, with optional fixed player movement speed, sound pitch and particle scaling.
- **Entity & falling-block world-speed sync** (`worldSpeed.syncEntities`, `worldSpeed.fallingBlocks`): Syncs non-player entity interpolation and falling blocks (`Auto`, `Server`, or `Off`) to the singleplayer visual clock.
- **Playback integration**: Automatically syncs piston animations and entity pushes with [Playback](https://github.com/wo55555/Playback) replay clocks via [playback-sdk](https://github.com/wo55555/playback-sdk), keeping pause, seek, speed changes, and exports in sync.
- **Bilingual**: English and Simplified Chinese command output.

## Commands

| Command                                   | Description                                                                                                |
| ----------------------------------------- | ---------------------------------------------------------------------------------------------------------- |
| `/optipiston status`                      | Show piston animation state, world speed status, and world speed options.                                  |
| `/optipiston piston on`                   | Turn piston animation on (default).                                                                        |
| `/optipiston piston off`                  | Turn piston animation off.                                                                                 |
| `/optipiston piston duration <ticks>`     | Set the animation length, from `2` to `4` game ticks.                                                      |
| `/optipiston piston repush batch`         | Interrupt an unfinished push as a whole when pushed again mid-push (default).                              |
| `/optipiston piston repush block`         | Interrupt only the re-pushed block's earlier animation when pushed again mid-push.                         |
| `/optipiston piston repush diagonal`      | A block pushed again mid-push moves diagonally.                                                            |
| `/optipiston piston lighting on`          | Light a moving block like the block it carries across Simple, Fancy, Vibrant Visuals, and RTX (default).   |
| `/optipiston piston lighting off`         | Leave a moving block's light to the game.                                                                  |
| `/optipiston piston range <blocks>`       | Set the optimization range in blocks (`0`–`1024`, `0` for unlimited; default `128`).                       |
| `/optipiston piston entities on`          | Smoothly push non-player entities and local players with pistons (default).                                |
| `/optipiston piston entities off`         | Leave entity piston pushing to the game.                                                                   |
| `/optipiston speed <value>`               | Set runtime world speed, from `0.01` to `100`.                                                             |
| `/optipiston speed next`                  | Switch to the next world speed preset.                                                                     |
| `/optipiston speed prev`                  | Switch to the previous world speed preset.                                                                 |
| `/optipiston speed reset`                 | Return to normal speed (`1x`).                                                                             |
| `/optipiston speed pause`                 | Pause world simulation.                                                                                    |
| `/optipiston speed resume`                | Resume at the speed used before pausing.                                                                   |
| `/optipiston speed player normal`         | Keep local player movement at normal speed when world speed changes or is paused (default).                |
| `/optipiston speed player scaled`         | Scale local player movement together with world speed.                                                     |
| `/optipiston speed entities on`           | Sync non-player entity interpolation when `keepPlayerSpeed` is enabled and world speed is not `1x` (default). |
| `/optipiston speed entities off`          | Keep game default entity interpolation across world speed changes.                                         |
| `/optipiston speed sand auto`             | Smooth local prediction at `1x` (and in remote worlds or Playback replays) and visual-clock sync under singleplayer world speed (default). |
| `/optipiston speed sand server`           | Server-authoritative falling block sync in singleplayer local worlds (falls back to native handling remotely or in Playback replays). |
| `/optipiston speed sand off`              | Leave falling block entities to the game.                                                                  |
| `/optipiston speed audio on`              | Scale sound playback with world speed (default).                                                           |
| `/optipiston speed audio off`             | Keep sound playback at normal speed.                                                                       |
| `/optipiston speed particles on`          | Scale particles with world speed (default).                                                                |
| `/optipiston speed particles off`         | Keep particle speed at normal speed.                                                                       |

All `piston` settings (`on`/`off`, `duration`, `repush`, `lighting`, `range`, `entities`) and world speed option settings (`speed player`, `speed entities`, `speed sand`, `speed audio`, `speed particles`) are saved to `config.json`. The active speed and pause commands (`speed <value>`, `speed next`, `speed prev`, `speed reset`, `speed pause`, `speed resume`) are runtime-only and reset to `1x` (unpaused) when joining or leaving a world or restarting.

With `batch` or `block`, when a block is pushed again before its earlier push finishes, the earlier animation is interrupted so the new push starts immediately (`batch` ends the entire interrupted push as a whole; `block` ends only the re-pushed block's earlier animation). World speed applies only in a local world with no other players connected and while no other mod drives the clock; `/optipiston status` shows the reason when it is not applied.

## Configuration

The configuration lives at `mods/OptiPiston/config/config.json` and is kept across Lip updates.

```json
{
    "version": 1,
    "piston": {
        "enabled": true,
        "duration": 4.0,
        "repush": "InterruptBatch",
        "lighting": true,
        "range": 128,
        "pushEntities": true
    },
    "worldSpeed": {
        "presets": [0.01, 0.05, 0.1, 0.25, 0.5, 1.0, 2.0, 4.0, 10.0, 20.0, 50.0, 100.0],
        "keepPlayerSpeed": true,
        "syncEntities": true,
        "fallingBlocks": "Auto",
        "audio": true,
        "particles": true
    },
    "command": {
        "enabled": true,
        "name": "optipiston"
    }
}
```

| Key                          | Description                                                                                                |
| ---------------------------- | ---------------------------------------------------------------------------------------------------------- |
| `version`                    | Configuration schema version (currently `1`).                                                              |
| `piston.enabled`             | Turn piston animation on or off.                                                                           |
| `piston.duration`            | Animation length in game ticks, from `2` to `4`.                                                           |
| `piston.repush`              | Behavior when a block is pushed again mid-push: `InterruptBatch` (interrupt the whole earlier push and start the new push; default), `InterruptBlock` (interrupt only the re-pushed block's earlier animation), or `Diagonal` (blend diagonally). |
| `piston.lighting`            | Light a moving block like the block it carries across Simple, Fancy, Vibrant Visuals, and RTX.             |
| `piston.range`               | Max distance from the player in blocks for piston animation fixes (`0` for unlimited, default `128`).      |
| `piston.pushEntities`        | Smoothly push non-player entities and local players alongside piston animations.                           |
| `worldSpeed.presets`         | Speeds cycled by `speed next` / `speed prev` (`1.0` is always kept).                                       |
| `worldSpeed.keepPlayerSpeed` | Keep local player movement at normal speed when world speed changes or is paused.                          |
| `worldSpeed.syncEntities`    | Applies when `keepPlayerSpeed` is enabled and world speed is not `1x`, syncing non-player entity interpolation with world speed (excluding falling blocks and the local player's vehicle). |
| `worldSpeed.fallingBlocks`   | Falling block synchronization mode: `Auto` (default: smooth local prediction at `1x`, remote worlds, or Playback replays, and visual-clock sync under singleplayer world speed), `Server` (server-authoritative sync in singleplayer local worlds; falls back to native handling remotely or in Playback replays), or `Off` (leave falling blocks to the game). |
| `worldSpeed.audio`           | Scale sound playback with world speed.                                                                     |
| `worldSpeed.particles`       | Scale particles with world speed.                                                                        |
| `command.enabled`            | Enable or disable registering the client command.                                                          |
| `command.name`               | Name of the client command (default `optipiston`).                                                         |

## Compatibility

| Minecraft line | LeviLamina | Lip variant      | Status                                   |
| -------------- | ---------- | ---------------- | ---------------------------------------- |
| 26.10          | `26.10.*`  | `client_mc26_10` | Prerelease; built and unit-tested on `0.5.1` (tested in game on `0.5.0`) |
| 26.20          | `26.20.*`  | `client_mc26_20` | Prerelease; built and unit-tested on `0.5.1` (tested in game on `0.5.0`) |
| 26.30          | `26.32.*`  | `client_mc26_30` | Prerelease; built and unit-tested on `0.5.1` (tested in game on `0.5.0`) |
| 26.40          | `26.40.*`  | `client_mc26_40` | Prerelease; built and unit-tested on `0.5.1` (tested in game on `0.5.0`) |
| 26.50          | `26.51.*`  | `client_mc26_50` | Prerelease; tested in game on `0.5.1`    |
| 26.60          | `26.60.*`  | `client_mc26_60` | Prerelease; tested in game on `0.5.1`    |

`0.5.1` has the same features on every line, including the arm lighting fix (no black arm or head after retracting with a block); in `0.3.0` that fix is active on 26.50 only. One step is specific to 26.50 and 26.60: there the game shows a rebuilt chunk a few frames after building it, and the animation waits for that handover. The older lines showed no such gap in testing.

Every line ships in the same release, [`v0.5.1`](https://github.com/wo55555/OptiPiston/releases/tag/v0.5.1), as its own asset `OptiPiston-mc<line>-windows-x64.zip`; each build only loads on the listed LeviLamina version. All currently published releases are prereleases. OptiPiston targets Minecraft Bedrock for Windows x64 and is distributed as a client-only mod.

## Build From Source

OptiPiston builds on Windows x64 with xmake, LLVM (clang-cl, CI uses LLVM 22), and Git. `--mc` selects the release line from [Compatibility](#compatibility): `26.10`, `26.20`, `26.30`, `26.40`, `26.50`, or `26.60`. The `26.10` build uses MSVC (Visual Studio 2022) instead, because the rapidjson bundled with LeviLamina 26.10 does not compile under current clang.

```powershell
xmake f -c -y -p windows -a x64 -m release --target_type=client --mc=<line>
xmake -y
xmake build optipiston-tests
xmake run optipiston-tests
```

For example, `--mc=26.20` builds the MC 26.20 / LeviLamina 26.20 line. The mod is written to `bin/OptiPiston/`; switching `--mc` needs a fresh configure (`-c`) and overwrites the previous build there.

### Packaging a Release

The package version is `optipiston_version` in `xmake.lua`; the mod manifest adds the line, for example `0.5.1-mc26.20`. `tooth.json` has one variant per line. Configuring syncs its version and fails if any variant's LeviLamina range or asset name does not match `xmake.lua`. Lip installs from the `tooth.json` at the release tag, so commit it before publishing. The **Publish** workflow releases every line under one tag:

1. Bump `optipiston_version` in `xmake.lua`, run `xmake f` to sync `tooth.json`, add a `## [<version>]` section to `CHANGELOG.md`, and push to `main`.
2. Run the workflow:

   ```powershell
   gh workflow run publish.yml
   ```

3. It tags `main` as `v<version>` (for example `v0.5.1`), builds and tests every line in `tooth.json`, and publishes one prerelease with its notes from `CHANGELOG.md` and an `OptiPiston-mc<line>-windows-x64.zip` per line. Nothing is published unless every line builds.

## Known Limitations

- The lines reach the same steps through different entry points. Outside 26.20 the frame counter follows `LevelRenderer::renderLevel` and the arm's visual progress applies only while the arm is drawn; 26.10 intercepts both piston renderers where the game dispatches them. These paths may differ slightly at the start or end of a move.
- Tested in local worlds and Playback replays; multiplayer servers are not yet verified.
- World speed is singleplayer-only; its options persist in `config.json`, while the active speed and pause state reset on world change or restart.

[Open an issue](https://github.com/wo55555/OptiPiston/issues) with logs and version details to report a reproducible problem.

## Acknowledgements

Special thanks to the [LeviLamina](https://github.com/LiteLDev/LeviLamina) maintainers and community for the native modding platform and tooling that make OptiPiston possible. OptiPiston grew out of the piston rendering work in [Playback](https://github.com/wo55555/Playback), and its core tests use [doctest](https://github.com/doctest/doctest).

## License

Copyright (C) 2026 [wo555](https://github.com/wo55555)

OptiPiston is released under the [GNU Affero General Public License v3.0](LICENSE). Distributed modifications must remain under AGPL-3.0 and provide their corresponding source code. Third-party components retain their own licenses.
