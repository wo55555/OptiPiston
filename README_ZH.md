<div align="center">
  <img src="assets/icon.png" alt="OptiPiston 图标" width="160">
  <h1>OptiPiston</h1>
  <p><strong>活塞更顺滑，时间可调节。</strong></p>
  <p>面向 Windows LeviLamina 的 Minecraft 基岩版纯客户端模组，提供平滑活塞动画和单人世界变速。</p>

  <p>
    <img src="https://img.shields.io/badge/version-v0.5.1-4c8bf5?style=flat-square" alt="OptiPiston v0.5.1">
    <img src="https://img.shields.io/badge/Minecraft%20Bedrock-Windows%20x64-62b47a?style=flat-square" alt="Windows x64 Minecraft 基岩版">
    <img src="https://img.shields.io/badge/LeviLamina-26.10%E2%80%9326.60-7b68ee?style=flat-square" alt="LeviLamina 26.10 至 26.60">
    <a href="LICENSE"><img src="https://img.shields.io/badge/license-AGPL--3.0-blue?style=flat-square" alt="AGPL-3.0 许可证"></a>
  </p>

  <p>
    <a href="#快速开始">开始使用</a>
    ·
    <a href="https://github.com/wo55555/OptiPiston/releases">发行版本</a>
    ·
    <a href="CHANGELOG.md">更新日志</a>
    ·
    <a href="https://github.com/wo55555/OptiPiston/issues">问题反馈</a>
    ·
    <a href="README.md">English</a>
  </p>
</div>

> [!WARNING]
> OptiPiston 目前处于早期开发阶段，配置和 API 细节在版本之间仍可能变化。

OptiPiston 按可配置的平滑时间线重新绘制活塞臂及其推动的方块。它只改变客户端的渲染结果，原生活塞进度、方块状态和红石时序都保持不变。在单人世界中，它还能整体加快或放慢世界运行速度，声音和粒子会随之变化。

## 快速开始

> [!IMPORTANT]
> 建议尽量使用干净的 LeviLamina 客户端实例；目前不保证与其他模组广泛兼容。

### 使用 LeviLauncher 安装（推荐）

1. 在 LeviLauncher 左侧边栏选择 **Download（下载）**，找到[兼容性](#兼容性)中所列的 Minecraft 版本，创建使用 **LeviLamina** 加载器的实例。
2. 选择 **Launch（启动）**，选中该实例，然后在**内容下载**区域选择 **lip**。
3. 搜索 **OptiPiston**，打开由 `wo55555` 发布的软件包。
4. 选择最新版本，并按[兼容性](#兼容性)选择与实例 Minecraft 版本线对应的变体（例如 `client_mc26_20`），然后点击**安装**。Lip 不会根据已安装的 LeviLamina 版本自动选择变体。
5. 启动游戏并进入世界。活塞动画默认开启，可用 `/optipiston status` 查看当前状态。

### 使用 Lip 命令行安装

在实例根目录运行下面的命令，`<variant>` 取自[兼容性](#兼容性)中与实例版本线对应的变体：

```powershell
lip install github.com/wo55555/OptiPiston#<variant>@<version>

# 示例：Minecraft 26.20 / LeviLamina 26.20.*
lip install github.com/wo55555/OptiPiston#client_mc26_20@<version>
```

必须带上变体。`0.1.2` 及更早版本使用 `#client` 安装；请先运行 `lip uninstall github.com/wo55555/OptiPiston#client` 卸载，再安装新变体。

### 手动安装

从最新发行版本下载对应版本线的 `OptiPiston-mc<版本线>-windows-x64.zip`（例如 `OptiPiston-mc26.20-windows-x64.zip`），将其中的 `OptiPiston` 目录解压到实例的 `mods` 目录，然后重启客户端。

## 功能

- **平滑活塞动画**：活塞臂和被推方块在 2–4 游戏刻内完成移动，支持小数。仅影响渲染，游戏逻辑保持原生时序。
- **平滑活塞推实体**（`piston.pushEntities`）：使非玩家实体与本地玩家随平滑活塞动画一起同步移动，支持连锁推动。
- **平滑衔接**：被推方块在真实方块完成重新建网格前持续绘制，避免落位时出现空洞、重影或重叠。
- **稳定的活塞头**：每格只绘制一个活塞头；被推动的活塞会随其移动中的机身一起绘制。
- **世界变速**：可暂停单人世界，或以 0.01x–100x 运行。可选保持玩家移动速度不变，以及同步缩放声音音调和粒子。
- **世界变速实体与下落方块同步**（`worldSpeed.syncEntities`、`worldSpeed.fallingBlocks`）：在单人世界变速下将非玩家实体插值和下落方块（`Auto`、`Server` 或 `Off` 模式）同步到视觉时钟。
- **Playback 联动**：通过 [playback-sdk](https://github.com/wo55555/playback-sdk) 自动同步 [Playback](https://github.com/wo55555/Playback) 的回放时钟，使活塞动画、实体推动以及暂停、跳转、倍速与导出保持同步。
- **双语**：命令输出提供英文和简体中文。

## 命令

| 命令                                       | 说明                                                                                                     |
| ------------------------------------------ | -------------------------------------------------------------------------------------------------------- |
| `/optipiston status`                       | 显示活塞动画状态、世界变速状态以及世界变速选项。                                                         |
| `/optipiston piston on`                    | 开启活塞动画（默认）。                                                                                   |
| `/optipiston piston off`                   | 关闭活塞动画。                                                                                           |
| `/optipiston piston duration <ticks>`      | 设置动画时长，范围 `2` 到 `4` 游戏刻。                                                                   |
| `/optipiston piston repush batch`          | 推动中被再次推动时，整批结束未完成的旧推送并立即开始新的推动（默认）。                                   |
| `/optipiston piston repush block`          | 推动中被再次推动时，仅结束被再次推动方块的旧动画并立即开始新的推动。                                     |
| `/optipiston piston repush diagonal`       | 推动中被再次推动的方块斜向移动。                                                                         |
| `/optipiston piston lighting on`           | 移动中的方块按它搬运的方块计算光照，支持简洁、高品质、Vibrant Visuals 与 RTX 光线追踪（默认）。          |
| `/optipiston piston lighting off`          | 移动中的方块光照交给游戏原生处理。                                                                       |
| `/optipiston piston range <blocks>`        | 设置活塞优化范围（`0`–`1024` 格，`0` 为不限，默认 `128`）。                                              |
| `/optipiston piston entities on`           | 开启平滑活塞推动非玩家实体与本地玩家（默认）。                                                           |
| `/optipiston piston entities off`          | 活塞推动实体交由游戏原生处理。                                                                           |
| `/optipiston speed <value>`                | 设置运行时世界速度，范围 `0.01` 到 `100`。                                                               |
| `/optipiston speed next`                   | 切换到下一个世界速度预设。                                                                               |
| `/optipiston speed prev`                   | 切换到上一个世界速度预设。                                                                               |
| `/optipiston speed reset`                  | 恢复正常速度（`1x`）。                                                                                   |
| `/optipiston speed pause`                  | 暂停世界模拟。                                                                                           |
| `/optipiston speed resume`                 | 恢复暂停前的速度。                                                                                       |
| `/optipiston speed player normal`          | 世界变速或暂停时保持本地玩家的正常移动速度（默认）。                                                     |
| `/optipiston speed player scaled`          | 本地玩家移动速度随世界速度一起缩放。                                                                     |
| `/optipiston speed entities on`            | 当开启 `keepPlayerSpeed` 且世界速度不为 `1x` 时，同步非玩家实体的平滑插值（默认）。                      |
| `/optipiston speed entities off`           | 在世界变速下保持游戏原生实体插值。                                                                       |
| `/optipiston speed sand auto`              | 在 `1x`（以及联机或 Playback 回放）下使用平滑本地预测，在单人世界变速下与视觉时钟同步（默认）。       |
| `/optipiston speed sand server`            | 在单人本地世界中使用服务端权威下落方块同步（联机或 Playback 回放时回退为原生处理）。                   |
| `/optipiston speed sand off`               | 下落方块实体交由游戏原生处理。                                                                           |
| `/optipiston speed audio on`               | 声音播放随世界速度缩放（默认）。                                                                         |
| `/optipiston speed audio off`              | 声音保持正常播放速度。                                                                                   |
| `/optipiston speed particles on`           | 粒子随世界速度缩放（默认）。                                                                             |
| `/optipiston speed particles off`          | 粒子保持正常速度。                                                                                       |

所有 `piston` 设置（`on`/`off`、`duration`、`repush`、`lighting`、`range`、`entities`）以及世界变速选项（`speed player`、`speed entities`、`speed sand`、`speed audio`、`speed particles`）都会写入 `config.json`。用于控制当前倍速与暂停的命令（`speed <value>`、`speed next`、`speed prev`、`speed reset`、`speed pause`、`speed resume`）仅在运行时生效，在进入或退出世界以及重启后会重置为 `1x`（未暂停）。

使用 `batch` 或 `block` 时，方块在第一次推动结束前被再次推动，会打断旧动画并立即开始新的推动（`batch` 会整批结束被打断的旧推送，`block` 仅结束被再次推动方块的旧动画）。世界变速仅在本地世界、没有其他玩家连接且没有其他模组驱动时钟时生效；未生效时 `/optipiston status` 会显示原因。

## 配置

配置文件位于 `mods/OptiPiston/config/config.json`，通过 Lip 更新时会保留。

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

| 键                           | 说明                                                                                                     |
| ---------------------------- | -------------------------------------------------------------------------------------------------------- |
| `version`                    | 配置文件结构版本号（当前为 `1`）。                                                                       |
| `piston.enabled`             | 开启或关闭活塞动画。                                                                                     |
| `piston.duration`            | 动画时长（游戏刻），范围 `2` 到 `4`。                                                                    |
| `piston.repush`              | 推动中被再次推动时的行为：`InterruptBatch`（整批打断旧推动并开始新推动，默认）、`InterruptBlock`（仅打断被再次推动方块的旧动画）或 `Diagonal`（斜向混合）。 |
| `piston.lighting`            | 移动中的方块按它搬运的方块计算光照（支持简洁、高品质、Vibrant Visuals 与 RTX 光线追踪）。              |
| `piston.range`               | 活塞动画修复的最大距离（格，`0` 为不限，默认 `128`）。                                                   |
| `piston.pushEntities`        | 使非玩家实体与本地玩家随平滑活塞动画一起平滑推动。                                                       |
| `worldSpeed.presets`         | `speed next` / `speed prev` 循环的速度（始终保留 `1.0`）。                                               |
| `worldSpeed.keepPlayerSpeed` | 世界暂停或变速时保持本地玩家的正常移动速度。                                                             |
| `worldSpeed.syncEntities`    | 在开启 `keepPlayerSpeed` 且世界速度不为 `1x` 时生效，使非玩家实体的平滑插值随世界速度同步（不含下落方块及本地玩家所乘骑的载具）。 |
| `worldSpeed.fallingBlocks`   | 下落方块同步模式：`Auto`（默认：`1x`、联机或 Playback 回放时使用平滑本地预测，单人世界变速时与视觉时钟同步）、`Server`（单人本地世界使用服务端权威同步，联机或 Playback 回放时回退为原生处理）或 `Off`（交由游戏原生处理）。 |
| `worldSpeed.audio`           | 声音播放随世界速度缩放。                                                                                 |
| `worldSpeed.particles`       | 粒子随世界速度缩放。                                                                                     |
| `command.enabled`            | 是否注册客户端命令。                                                                                     |
| `command.name`               | 客户端命令名（默认 `optipiston`）。                                                                      |

## 兼容性

| Minecraft 版本线 | LeviLamina | Lip 变体         | 状态                                      |
| ---------------- | ---------- | ---------------- | ----------------------------------------- |
| 26.10            | `26.10.*`  | `client_mc26_10` | 预发布，已在 `0.5.1` 上通过构建与单元测试（`0.5.0` 已实机测试） |
| 26.20            | `26.20.*`  | `client_mc26_20` | 预发布，已在 `0.5.1` 上通过构建与单元测试（`0.5.0` 已实机测试） |
| 26.30            | `26.32.*`  | `client_mc26_30` | 预发布，已在 `0.5.1` 上通过构建与单元测试（`0.5.0` 已实机测试） |
| 26.40            | `26.40.*`  | `client_mc26_40` | 预发布，已在 `0.5.1` 上通过构建与单元测试（`0.5.0` 已实机测试） |
| 26.50            | `26.51.*`  | `client_mc26_50` | 预发布，已在 `0.5.1` 上实机测试           |
| 26.60            | `26.60.*`  | `client_mc26_60` | 预发布，已在 `0.5.1` 上实机测试           |

`0.5.1` 在所有版本线上功能一致，包括回缩带方块后活塞臂和活塞头发黑的光照修复；在 `0.3.0` 中该修复只在 26.50 上启用。只有一步是 26.50 和 26.60 特有的：这两个版本的游戏会在区块重建完成几帧之后才显示它，动画会等到这次交接完成。更早的版本线在测试中没有出现这种间隔。

OptiPiston 面向 Windows x64 平台的 Minecraft 基岩版，以纯客户端模组形式发布。所有版本线都在同一个发行版 [`v0.5.1`](https://github.com/wo55555/OptiPiston/releases/tag/v0.5.1) 中发布，每条版本线一个资产 `OptiPiston-mc<版本线>-windows-x64.zip`，各自只能在所列 LeviLamina 版本上加载。目前已发布的都是预发布版本。

## 从源码构建

OptiPiston 使用 xmake、LLVM（clang-cl，CI 使用 LLVM 22）和 Git 在 Windows x64 上构建。`--mc` 选择[兼容性](#兼容性)中的版本线：`26.10`、`26.20`、`26.30`、`26.40`、`26.50` 或 `26.60`。`26.10` 改用 MSVC（Visual Studio 2022）构建，因为 LeviLamina 26.10 自带的 rapidjson 无法在当前 clang 下编译。

```powershell
xmake f -c -y -p windows -a x64 -m release --target_type=client --mc=<版本线>
xmake -y
xmake build optipiston-tests
xmake run optipiston-tests
```

例如 `--mc=26.20` 构建 MC 26.20 / LeviLamina 26.20 版本线。构建产物输出到 `bin/OptiPiston/`；切换 `--mc` 需要重新配置（`-c`），并会覆盖该目录中之前的构建。

### 打包发布

包版本是 `xmake.lua` 中的 `optipiston_version`；模组清单中的版本会再加上版本线，例如 `0.5.1-mc26.20`。`tooth.json` 为每条版本线提供一个变体。配置时会同步其中的版本号，并在任一变体的 LeviLamina 版本范围或资产名与 `xmake.lua` 不一致时报错。Lip 按发布标签处的 `tooth.json` 安装，因此发布前要先提交它。**Publish** 工作流用同一个标签发布所有版本线：

1. 修改 `xmake.lua` 中的 `optipiston_version`，运行 `xmake f` 同步 `tooth.json`，在 `CHANGELOG.md` 中添加 `## [<版本>]` 章节，并推送到 `main`。
2. 运行工作流：

   ```powershell
   gh workflow run publish.yml
   ```

3. 工作流为 `main` 打 `v<版本>` 标签（例如 `v0.5.1`），构建并测试 `tooth.json` 中的每条版本线，然后发布一个预发布版本，附带 `CHANGELOG.md` 中的说明和每条版本线各自的 `OptiPiston-mc<版本线>-windows-x64.zip`。任一版本线构建失败都不会发布。

## 已知限制

- 各版本线通过不同的入口完成相同的步骤。在 26.20 以外的版本上，帧计数跟随 `LevelRenderer::renderLevel`，活塞臂的视觉进度只在绘制期间生效；26.10 在游戏分发渲染的位置拦截两个活塞渲染器。这些路径在移动开始或结束时可能有细微差异。
- 已在本地世界和 Playback 回放中测试；多人服务器尚未验证。
- 世界变速仅限单人世界；变速选项会保存在 `config.json` 中，而当前倍速与暂停状态在切换世界或重启后会重置。

如需报告可复现问题，请附带日志和版本信息[创建 Issue](https://github.com/wo55555/OptiPiston/issues)。

## 致谢

特别感谢 [LeviLamina](https://github.com/LiteLDev/LeviLamina) 的维护者与社区提供原生模组开发平台和工具，使 OptiPiston 得以实现。OptiPiston 源自 [Playback](https://github.com/wo55555/Playback) 的活塞渲染工作，核心测试使用 [doctest](https://github.com/doctest/doctest)。

## 许可证

Copyright (C) 2026 [wo555](https://github.com/wo55555)

OptiPiston 采用 [GNU Affero 通用公共许可证 v3.0](LICENSE) 发布。分发修改版本时必须继续使用 AGPL-3.0，并提供对应源代码。第三方组件保留各自许可证。
