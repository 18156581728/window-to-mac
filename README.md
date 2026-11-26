# Windows 四指手势能力层

本项目实现开发文档中的 Windows Precision Touchpad 四指手势能力层。

当前阶段：M0 核心验证完成，M1 驱动原型等待真机测试签名。

已实现：

- C++20 工程与可重复构建脚本；
- Windows Precision Touchpad HID 报告描述符解析；
- PTP 输入报告到标准化触点帧的解码；
- 四指候选、稳定、方向锁定、反向和松手命令状态机；
- 整屏 `PageSlide` 几何模型，固定 1:1 缩放和零页面间隙；
- 基于公开 Win32/DWM API 的当前虚拟桌面窗口目录；
- KMDF Precision Touchpad 下过滤驱动；
- 四指会话检测、原生触点抑制和 FramePacket 待决读取接口；
- 驱动心跳、Drain 和用户态 Probe；
- 不依赖第三方测试框架的自动测试。

尚未完成：

- Broker、Agent 和覆盖层；
- 真机 PTP 报告采集与 G0 门禁验证。

Visual Studio Build Tools、Windows SDK 26100 和 WDK 26100 已安装。驱动已经完成 InfVerif、目录生成和测试签名。

## 构建

在 PowerShell 中运行：

```powershell
./scripts/build.ps1
```

脚本会查找本项目使用的用户级 LLVM-MinGW、CMake 和 Ninja，并生成 `build/dev`。

构建后可以运行窗口目录探测：

```powershell
./build/dev/gesture_agent_inventory.exe
```

该工具输出鼠标所在显示器的窗口数量、App 身份、进程 ID 和边界，不输出窗口标题。

PTP 能力探测：

```powershell
./build/dev/gesture_ptp_descriptor_probe.exe
```

驱动构建：

```powershell
./scripts/build-driver.ps1 -Configuration Debug
```

真机测试签名和安装流程见 [DRIVER_G0.md](docs/DRIVER_G0.md)。测试签名要求关闭 Secure Boot 并重启，脚本不会自动重启。

整屏动画预览：

```powershell
./build/dev/gesture_page_preview.exe
```

推开预览窗口后，按住鼠标左键左右拖动，可以验证 `PageSlide` 的整屏 1:1 滑动、边界回弹和松手吸附。按 `Esc` 退出。

## 文档

- [需求调研](../需求调研报告-macOS式三指手势.md)
- [开发文档](../开发文档-Windows四指手势能力层.md)
- [M0 开发状态](docs/M0_STATUS.md)
- [驱动 G0 验证](docs/DRIVER_G0.md)
- [新对话交接文档](docs/HANDOFF.md)
- [开发依赖记录](docs/DEVELOPMENT_DEPENDENCIES.md)

