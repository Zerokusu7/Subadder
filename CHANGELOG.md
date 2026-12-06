# 变更记录

## 0.1.0-classic — 2026-12-06

首个开源版本（classic 分支，不含 HI OCT / Unity）。

**修复**

- FL Studio 移除 VST3 时卡死：硬件贴图原先由函数内 `static` 持有（DLL 全寿命），
  JUCE 原生图像持有的 Direct3D 资源会在 `FreeLibrary` 阶段释放，与加载器锁互相等待。
  改为 `juce::SharedResourcePointer<ImageAssets>`，只由存活的编辑器共享，最后一个
  编辑器关闭即释放（`Source/UI/HardwareArt.h`、`Source/PluginEditor.h`）。
- 新增回归 `hardware-image-lifetime`：验证九张贴图在编辑器打开时有效、关掉其中一个
  仍有效、关掉最后一个后共享对象消失。

**验证**

- `SubadderTests`：离线判据 0 条失败。
- `SubadderSmoke`：处理器与组件回归全部通过（含 `hardware-image-lifetime`）。
- `pluginval --strictness-level 5 --skip-gui-tests`：SUCCESS。
- 未做：FL Studio 真机卸载复测；pluginval 的 GUI 测试在本机未跑通。
