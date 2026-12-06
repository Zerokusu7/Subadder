# Subadder

**Subadder** 是一个低频增强插件（VST3 / Standalone）：从素材里取出低频，叠加一条**同相位、可跟踪的 sub**，再走 Tube 染色、低频压缩与削波。

本仓库是 **classic 分支**：界面为硬件机架风，不含后续加入的 HI OCT 与 Unity 功能。它已修复 FL Studio 移除插件时卡死的问题（详见下文）。

> This is the **classic** branch of Subadder (no HI OCT / Unity). It includes the fix for the FL Studio hang when removing the plug-in.

![界面](docs/screenshot.png)

## 功能

- **SUB 1**：固定频率（或按音高跟踪）的正弦 sub，带门限、Attack/Decay、三段输出 EQ
- **SUB 2**：从输入频谱做次谐波重合成（可下移 1 / 2 个八度或不变），手动分析带、音分偏移、峰数、平滑
- **总线**：低频噪声（白/粉/棕）→ Tube 谐波（8× 过采样）→ 低频压缩（SUB / DRY / BOTH）→ 削波（软/硬 + 天花板）
- 干路逐位透明：两条 sub 关闭、染色为 0 时，输出等于输入（仅整体延迟，宿主自动补偿）
- 界面 75% / 100% / 125% / 150% 等比缩放

## 构建

依赖：

- CMake ≥ 3.22，Visual Studio 2022/2026（MSVC x64）
- JUCE 8（本仓库不附带；`CMakeLists.txt` 里 `SUBBADER_JUCE_DIR` 指向本地 JUCE）

```powershell
# 1) 配置（构建目录必须是不含中文/空格的 ASCII 路径）
cmake -S . -B F:\SubadderBuild -G "Visual Studio 18 2026" -A x64 -DSUBBADER_JUCE_DIR=D:/path/to/JUCE
# 2) 编译
cmake --build F:\SubadderBuild --config Release --target Subadder_VST3
```

或用仓库里的脚本（自动探测 CMake / JUCE）：

```powershell
powershell -ExecutionPolicy Bypass -File .\build.ps1 -Target Subadder_VST3 -Build F:\SubadderBuild -Juce D:\path\to\JUCE
```

产物：

- VST3：`<build>\Subadder_artefacts\Release\VST3\Subadder.vst3`
- 独立版：`<build>\Subadder_artefacts\Release\Standalone\Subadder.exe`
- UI 预览器（不开宿主调界面）：`<build>\SubadderUIPreview_artefacts\Release\SubadderUIPreview.exe`

## 测试

```powershell
cmake --build <build> --config Release --target SubadderTests SubadderSmoke
<build>\Release\SubadderTests.exe                     # 离线 DSP 判据
<build>\SubadderSmoke_artefacts\Release\SubadderSmoke.exe   # 处理器 + 组件回归
```

前者是纯 C++ 离线判据（频率、电平、透明性、EQ、压缩等），后者会实例化处理器与编辑器，覆盖旁路延迟、重置、独听路由、预设校验、图像寿命等。

## 安装

把 `Subadder.vst3` 放到系统 VST3 目录（Windows）：

```
C:\Program Files\Common Files\VST3\CopyMachine\Subadder.vst3
```

然后让宿主重新扫描插件。

## FL Studio 卸载卡死的修复

旧构建把硬件贴图放在函数内 `static`（DLL 全寿命）里，JUCE 的原生图像在 Windows 上可能持有 Direct3D 资源。移除插件时 `FreeLibrary` 会触发静态析构，此时 Windows 持有加载器锁，线程卡在等待显卡驱动退出。

修复方式：贴图由 `juce::SharedResourcePointer<ImageAssets>` 持有——只由**存活的编辑器**共享，最后一个编辑器关闭时释放，DLL 卸载阶段不再触碰 GPU。见 `Source/UI/HardwareArt.h` 与 `Source/PluginEditor.h`（`hardwareImages` 成员声明在画布与所有子控件之前）。回归在 `Tests/ProcessorSmoke.cpp` 的 `hardware-image-lifetime`。

## 目录

```
Source/            插件源码（Dsp / UI / 处理器）
Tests/             离线判据与处理器回归
Assets/Hardware/   界面贴图（构建时经 juce_add_binary_data 编进二进制）
tools/             UI 预览器入口与素材渲染脚本
CMakeLists.txt     构建定义
build.ps1          Windows 一键构建脚本
```

## 许可

本仓库（源码与二进制）以 **AGPL-3.0** 发布，见 `LICENSE`。

JUCE 采用双授权：**AGPLv3 或商业 JUCE 授权**。本仓库按 AGPLv3 使用 JUCE 模块；这两条路是二选一，不能叠加：

- 用 **JUCE 商业授权**（Starter / Indie / Pro）构建时，JUCE 8 EULA 第 2.3 条禁止让 JUCE 受制于"要求开源、要求允许衍生、要求可免费再分发"的许可证。因此**商业授权 + AGPL 不能同时适用于同一份构建**。
- 用 **AGPLv3** 使用 JUCE 时，整个组合作品（包括本仓库代码）按 AGPL-3.0 分发，不再受 JUCE 商业授权的收入门槛约束。

作者保留对自己所写代码的再授权权利；外部贡献默认按 AGPL-3.0 提供，如需并入闭源版本，请先与作者签署贡献者协议（CLA）。

界面贴图由本项目自制/生成；第三方字体与图片的来源见 `Assets/Hardware/README.md`（若存在）。

## 免责

音频插件会改变输出电平，请自行控制响度与削波。作者不对使用造成的任何损失负责。
