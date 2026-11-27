<div align="center">
  <img src="assets/readme-cover.svg" alt="Window to Mac：Windows 四指手势" width="100%">

  <p><strong>给 Windows Precision Touchpad 加上 macOS 式四指桌面操作。</strong></p>
  <p>整屏切页 · 全部窗口总览 · 当前应用 Exposé</p>

  [![Windows 10/11](https://img.shields.io/badge/Windows-10%20%7C%2011-0078D4?logo=windows&logoColor=white)](#兼容性)
  [![C++20](https://img.shields.io/badge/C%2B%2B-20-00599C?logo=c%2B%2B&logoColor=white)](#从源码构建)
  [![Apache-2.0](https://img.shields.io/badge/license-Apache--2.0-blue.svg)](LICENSE)
  [![Early Preview](https://img.shields.io/badge/status-early%20preview-f2b84b)](#项目状态)
  [![GitHub stars](https://img.shields.io/github/stars/18156581728/window-to-mac?style=social)](https://github.com/18156581728/window-to-mac/stargazers)
</div>

**Window to Mac** 让你用四根手指直接操作 Windows 桌面：左右滑，在最大化/全屏应用之间做 1:1 整屏切换；上滑，打开全部窗口总览；下滑，只查看当前应用的所有窗口。

它不依赖云服务，当前主链路不需要内核驱动，也不会把你的工作内容发往任何地方。项目已开源，代码和实现细节都可以审查。

## 效果预览

![四指左右滑：整屏页面切换](assets/page-slide-demo.svg)

![四指上滑：全部窗口总览；四指下滑：当前应用窗口](assets/window-overview-demo.svg)

## 为什么值得一试

- **不是虚拟桌面切换。** 左右切页直接移动当前桌面里的应用窗口，页面保持整屏 1:1 尺寸，不缩成卡片。
- **找回 Mission Control 的感觉。** 上滑查看当前桌面的全部窗口，下滑只看当前应用，单击缩略图即可返回。
- **不遮挡任务栏。** 切页和工作区严格限制在桌面工作区内，缩略图保持原始宽高比。
- **用户态实现。** 通过 Windows Raw Input 读取 Precision Touchpad 触点，当前主链路无需管理员权限、无需关闭 Secure Boot。
- **可配置、可退出。** 支持托盘、设置窗口、登录自启、暂停手势和单功能测试。

> 左右切页只纳入当前显示器、当前虚拟桌面中的最大化或全屏窗口，每个应用保留一个页面。普通窗口仍会出现在窗口总览中。

## 快速开始

目前还没有正式代码签名的安装包，首次使用需要从源码构建。整个过程约 5–10 分钟。

### 1. 环境要求

- Windows 10 或 Windows 11
- 支持 **Windows Precision Touchpad** 的触摸板
- PowerShell 和 [winget](https://learn.microsoft.com/windows/package-manager/winget/)
- 安装 `gesture_agent` 本身不需要管理员权限

### 2. 安装构建工具

打开 PowerShell，执行：

```powershell
winget install --id MartinStorsjo.LLVM-MinGW.UCRT -e --scope user
winget install --id Kitware.CMake -e --scope user
winget install --id Ninja-build.Ninja -e --scope user
```

### 3. 获取、构建并安装

```powershell
git clone https://github.com/18156581728/window-to-mac.git
cd window-to-mac
.\scripts\build.ps1 -Configuration Release
.\scripts\install-agent.ps1
```

构建脚本会自动运行测试，并把程序安装到：

```text
%LOCALAPPDATA%\PtpGestureAgent
```

如果 PowerShell 阻止脚本运行，可以仅对当前窗口临时放开策略：

```powershell
Set-ExecutionPolicy -Scope Process Bypass
```

### 4. 关闭 Windows 原生四指手势

打开 **设置 > 蓝牙和设备 > 触摸板 > 三指和四指手势**，把四指手势设为 **“无”**。

Raw Input 可以读取触点，但不能代替 Windows 取消原生手势。如果不关闭系统四指手势，同一个动作可能被系统重复响应。

### 5. 开始使用

从开始菜单搜索并打开 **“PTP 四指手势”**，确认“启用四指手势”已勾选。也可以先在设置窗口点击“测试整屏切页”和“测试窗口总览”确认效果。

关闭设置窗口只会隐藏界面，后台手势和托盘图标会继续运行。完全退出请右键托盘图标并选择“退出”。

## 手势速查

| 手势 | 动作 |
| --- | --- |
| 四指左滑 / 右滑 | 切换到上一个 / 下一个应用页面 |
| 四指上滑 | 打开当前桌面的全部窗口总览 |
| 四指下滑 | 打开当前应用自己的窗口总览 |
| 单击窗口缩略图 | 切回对应窗口 |
| `Esc` 或单击空白处 | 关闭总览 |

支持按住四指并连续拖动，切页动画会跟随手势进度移动；松手后吸附到目标页面。

## 设置与日常使用

`gesture_agent.exe` 同时提供后台手势服务和设置窗口：

- 开启或暂停四指手势；
- 分别开启整屏切页和窗口总览；
- 设置登录 Windows 后自动启动；
- 测试整屏切页和窗口总览；
- 直接打开 Windows 触摸板设置。

以下任一方式都可打开设置：

- 开始菜单搜索 **“PTP 四指手势”**；
- 双击系统托盘里的程序图标；
- 再次运行已安装的 `gesture_agent.exe`。

再次启动不会产生第二个后台服务，而是通知已有实例打开设置窗口。

### 卸载

```powershell
.\scripts\uninstall-agent.ps1
```

脚本会停止后台进程、删除开始菜单入口、移除登录自启，并清理 `%LOCALAPPDATA%\PtpGestureAgent`。

## 常见问题

**关闭设置窗口后手势失效？**

如果直接从 `build` 目录运行，某些开发、沙箱或打包工作区可能给生成文件附加低完整性级别标记。建议运行 `.\scripts\install-agent.ps1`，从普通用户目录启动。安装脚本会部署到 `%LOCALAPPDATA%\PtpGestureAgent`。

**手势没有反应？**

依次检查：

1. 触摸板是否支持 Windows Precision Touchpad；
2. 设置窗口里“启用四指手势”是否已勾选；
3. Windows 原生四指手势是否已设为“无”；
4. 托盘进程是否仍在运行；
5. 左右切页至少需要两个符合条件的最大化/全屏应用。

**为什么还能触发 Windows 自己的四指手势？**

当前版本尚未实现原生四指手势抑制。请手动关闭系统四指手势，这是目前最重要的一步配置。

**支持几根手指？**

当前桌面动作使用四指触发。底层 Raw Input 和 PTP 解析已经能接收 1–5 指触点，五指的桌面动作尚未开放。

**它会接管键盘或记录我的内容吗？**

主程序只解析 Precision Touchpad 的触点报告，不读取键盘输入，也不包含联网上报逻辑。窗口总览会使用 DWM 缩略图显示当前桌面中的窗口。

**支持多虚拟桌面吗？**

当前只读取正在使用的虚拟桌面，不会跨虚拟桌面汇总窗口。

## 兼容性与已知限制

| 项目 | 当前情况 |
| --- | --- |
| Windows 版本 | Windows 10 / 11 |
| 输入设备 | Windows Precision Touchpad，已验证 Synaptics PTP 设备 |
| 安装权限 | 安装手势 Agent 无需管理员权限 |
| 内核驱动 | 当前主链路不需要；实验驱动已归档 |
| 原生手势抑制 | 尚未完成，需要手动关闭 Windows 四指手势 |
| 虚拟桌面 | 仅当前虚拟桌面 |
| 多显示器 | 切页作用于目标显示器；跨屏行为仍在完善 |
| 受保护窗口 / 远程桌面 | 尚未提供完整降级支持 |
| 连续跨多页、边界回弹 | 仍在打磨，详见 [交互问题记录](docs/PAGESLIDE_INTERACTION_ISSUES.md) |
| 安装包与签名 | 尚未提供正式签名的 MSI 或一键安装包 |

## 从源码构建

构建脚本会优先使用 `PATH` 中的工具，也会自动查找由 winget 安装的 LLVM-MinGW、CMake 和 Ninja：

```powershell
.\scripts\build.ps1 -Configuration Release
```

直接运行开发版本：

```powershell
.\build\dev\gesture_agent.exe
```

只启动后台服务：

```powershell
.\build\dev\gesture_agent.exe --background
```

限时诊断并写入日志：

```powershell
.\build\dev\gesture_agent.exe --background --diagnostic --seconds 45 --log .\build\agent.log
```

开发依赖和驱动工具链的完整说明见 [DEVELOPMENT_DEPENDENCIES.md](docs/DEVELOPMENT_DEPENDENCIES.md)。

## 工作原理

![从 Precision Touchpad 到桌面动作的输入链路](assets/architecture.svg)

当前主链路分为四层：

1. **Precision Touchpad** 上报标准 PTP 触点；
2. **Windows Raw Input** 在用户态后台接收触点帧；
3. **Gesture Engine** 完成触点稳定、方向锁定、1:1 进度和松手判定；
4. **Desktop Actions** 驱动 PageSlide、全部窗口总览和当前应用窗口总览。

自动测试覆盖 PTP 描述符与报告解析、四指状态机、页面几何、窗口目录和协议布局。核心实现位于：

| 路径 | 用途 |
| --- | --- |
| [`tools/gesture-agent`](tools/gesture-agent) | 正式 Agent、设置窗口、托盘和桌面动作 |
| [`src/common`](src/common) | 四指检测、PageSlide 几何和公共类型 |
| [`src/ptp`](src/ptp) | Precision Touchpad 报告与描述符解析 |
| [`src/agent`](src/agent) | 窗口目录、覆盖层和设置持久化 |
| [`tools/raw-input-probe`](tools/raw-input-probe) | 枚举设备并输出 Raw Input 触点 |
| [`tools/raw-input-agent`](tools/raw-input-agent) | 只识别手势，不执行桌面动作 |
| [`tools/page-preview`](tools/page-preview) | 用鼠标预览 PageSlide 动画 |
| [`tests`](tests) | 核心与 Windows 窗口目录测试 |

深入阅读：

- [Raw Input 主链路](docs/RAW_INPUT.md)
- [开发状态与 M0 验收项](docs/M0_STATUS.md)
- [新会话交接与关键命令](docs/HANDOFF.md)
- [驱动协议与实验记录](docs/DRIVER_PROTOCOL.md)

## 项目状态

这是一个已经可以在真机上工作的早期版本，主要能力已经打通：

- 四指横向切页和 Windows 桌面动画；
- 全部窗口总览与当前应用窗口总览；
- 设置窗口、托盘、自启和安装/卸载脚本；
- PTP 解析、状态机、窗口目录和几何测试。

仍在推进的工作包括原生四指手势抑制、连续跨页与边界回弹体验、正式代码签名和安装包。

## 参与贡献

欢迎提交 Issue 和 Pull Request。反馈触摸板失效时，请附上：

- Windows 版本；
- 触摸板型号和驱动信息；
- `gesture_raw_input_probe.exe --list` 的输出；
- 设置窗口中是否能触发“测试整屏切页”和“测试窗口总览”。

如果你希望这个项目继续完善，欢迎点一个 **Star**，也欢迎把它分享给使用 Windows 触摸板的朋友。

## English

**Window to Mac** brings macOS-like four-finger gestures to Windows Precision Touchpads. Swipe horizontally to slide between maximized/full-screen app pages, swipe up for a Mission Control-style window overview, and swipe down to reveal windows from the current app. The main input path runs in user mode through Windows Raw Input and does not require a kernel driver.

Keywords: `Windows`, `Precision Touchpad`, `trackpad gestures`, `Mission Control`, `Exposé`, `window overview`, `C++20`, `Win32`, `Raw Input`, `productivity`.

## License

[Apache License 2.0](LICENSE)
