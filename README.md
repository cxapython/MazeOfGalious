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

iOS 左侧是半透明的四向十字键：上、下用于爬梯和菜单导航。右侧有加大的圆形攻击键和金色 `JMP` 独立跳跃键，可以和方向键同时按。两组按键叠在游戏画面两侧，不贴屏幕边缘。桌面键盘操作不变。

iOS 的默认房间画面等比例放大，顶部状态栏相应缩紧；仍能看到整个房间，触控布局不受影响。

`SUB` 使用副武器，不是普通挥剑。先取得副武器，用 `ITM` 打开道具栏确认已选中，并确保画面上方的箭矢计数不为零。开局没有副武器和弹药，按 `SUB` 不会出招。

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
