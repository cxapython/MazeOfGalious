# Maze of Galious（加利乌斯迷宫）macOS 版

经典游戏《Knightmare II: The Maze of Galious》（魔城传说 II：加利乌斯迷宫，Konami 1987 MSX）的免费重制版 v0.63，本仓库在原作者 Santi Ontañón Villar 与 Kreeblah 的工作基础上，适配现代 macOS（Apple Silicon arm64）构建打包。

## 构建（macOS）

```bash
brew bundle        # 安装依赖（SDL2、sdl12-compat 及 SDL 1.2 扩展、cmake、dylibbundler）
cmake .
make               # 生成 arm64 的 Maze of Galious.app
```

打包 DMG：用 `dylibbundler` 将动态库收进 `.app` 自包含，再用 `hdiutil` 制作 DMG。产物免 Homebrew 依赖，可直接分发到同架构 Mac 运行。

## iOS 真机 IPA

推送到 `mac-arm64-zh` 后，GitHub Actions 的 **Build iOS IPA** 会构建 arm64 真机包。构建成功后，在运行详情的 **Artifacts** 下载 `MazeOfGalious-ios-arm64-unsigned`，里面包含 IPA 和 SHA-256 校验文件。IPA 未做分发签名，安装前需另行签名。

本地有完整 Xcode 和 iPhoneOS SDK 时，可运行 `bash build/ios/build-ipa.sh`，产物在 `dist/`。

如果已单独准备 iPhoneOS SDK，也可以用 Xcode 命令行工具和 CMake 交叉编译，无需更改 `xcode-select`：

```bash
IPHONEOS_SDK_PATH=work/sdk/iPhoneOS18.4.sdk bash build/ios/build-ipa.sh
```

iOS 触控按钮使用无模糊的透明描边，只有按下时才会轻微高亮。左侧方向键用于移动、爬梯和菜单导航；右侧攻击键和 `JMP` 独立跳跃键可以和方向键同时按。菜单、状态栏和提示文字用系统字体单独绘制，角色和房间保留像素风。桌面操作和外观不变。

iOS 的默认房间画面等比例放大，顶部状态栏相应缩紧；仍能看到整个房间，触控布局不受影响。

`SUB` 使用副武器，不是普通挥剑。先取得副武器，用 `ITM` 打开道具栏确认已选中，并确保画面上方的箭矢计数不为零。开局没有副武器和弹药，按 `SUB` 不会出招。

游戏内顶部仅保留左上角的齿轮。存档、咒语、暂停和返回标题都在设置菜单；**设置 → 声音** 可分别调节音乐、音效，或一键静音。音量与静音偏好会保存，关闭静音时恢复所设的音量。

### iOS 存档

- 在房间里点左上角齿轮 → **存档列表**，游戏会暂停；点 **新建存档** 保存当前房间，每次都会新增一份，不会覆盖旧档。新手动档显示房间截图、世界坐标和本地保存时间，截图不包含触控按钮。
- 从标题点 **LOAD**，也可以在游戏内打开齿轮里的 **存档列表**，点选任意一份后确认载入。标题 **AUTO** 快速读取最近自动档。自动档仍在正常探索换房间、约每 10 秒和退到后台时更新；不会覆盖任何手动档。Boss 战、过场和死亡状态不会覆盖上一份可用进度。
- 旧版的 `manual.sav`、`auto.sav` 原样保留并列出；没有历史截图的记录显示「无截图」。新手动档在 `Checkpoints/`，新自动档在 `latest.sav`，都位于应用数据容器的 `Library/Application Support/MazeOfGalious/`。用 LiveContainer 更新 IPA 时，继续使用原数据容器。
- 如果读档后困在世界 1 A6 金门左侧且没有小钥匙，点 **齿轮 → 脱困：返回城堡 → 返回城堡** 可返回 D13，保留人物、血量和道具，不改动已有手动档。

### iOS 游戏密码与咒语

- 标题画面点 **CODE（输入密码）**，输入或粘贴原版 45 位密码，再点「载入」。可以保留分组空格、换行或连字符。原版密码恢复道具、数量和进度，从城堡起始房间进入；要恢复存档时的具体房间和位置，使用 **AUTO** 或 **LOAD**。
- 游戏中点左上角齿轮 → **输入咒语** 输入英文咒语。触发地点、道具和进度等条件照原版执行。

## 按键

| 键 | 功能 |
|---|---|
| Q | 上 / 跳跃 |
| A | 下 |
| O / P | 左 / 右移动 |
| 空格 | 挥剑 |
| M | 使用副武器 |
| F1 | 物品栏 |
| F2 | 暂停 |
| F10 | 切换图形集 |
| F11 | 切换音效集 |
| PGUP / PGDN | 缩放画面 |
| ESC | 返回标题画面 |
| F12 | 退出游戏 |
| L | 标题画面输入密码 |
| ⌘Q（Alt+Enter） | 退出（切换全屏/窗口） |

## 分支说明

- `main`：上游 Kreeblah 的原始代码
- `mac-arm64-zh`：macOS arm64 构建修复 + 简体中文汉化（文字部分）

## 许可

重制版源码遵循 GNU GPL v2（见 `LICENSE`）。图形与音乐素材的授权以原作者发布说明为准。
