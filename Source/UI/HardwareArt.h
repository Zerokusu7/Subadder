#pragma once

#include <JuceHeader.h>
#include <SubadderHardwareData.h>

namespace subui::hardware
{
// JUCE 的原生图像在 Windows 上可能持有 Direct3D 资源。这些图只能由"活着的编辑器"共同持有：
// 如果放在函数内 static（DLL 全寿命），释放会发生在 FreeLibrary 期间——此时 Windows
// 持有加载器锁，驱动线程退出要等它，宿主就卡在"移除插件"上（FL Studio 实测）。
// SharedImages 是 SharedResourcePointer：最后一个编辑器销毁时一起释放，DLL 卸载阶段不再碰 GPU。
struct ImageAssets
{
    const juce::Image grip = juce::ImageFileFormat::loadFrom (SubadderHardwareData::knobgrip_png, SubadderHardwareData::knobgrip_pngSize);
    const juce::Image paddle = juce::ImageFileFormat::loadFrom (SubadderHardwareData::knobpaddle_png, SubadderHardwareData::knobpaddle_pngSize);
    const juce::Image up = juce::ImageFileFormat::loadFrom (SubadderHardwareData::toggleup_png, SubadderHardwareData::toggleup_pngSize);
    const juce::Image down = juce::ImageFileFormat::loadFrom (SubadderHardwareData::toggledown_png, SubadderHardwareData::toggledown_pngSize);
    const juce::Image rail = juce::ImageFileFormat::loadFrom (SubadderHardwareData::octaverail_png, SubadderHardwareData::octaverail_pngSize);
    const juce::Image instrument = juce::ImageFileFormat::loadFrom (SubadderHardwareData::instrument_jpg, SubadderHardwareData::instrument_jpgSize);
    const juce::Image logo075 = juce::ImageFileFormat::loadFrom (SubadderHardwareData::subadderlogos075_png, SubadderHardwareData::subadderlogos075_pngSize);
    const juce::Image logo100 = juce::ImageFileFormat::loadFrom (SubadderHardwareData::subadderlogos100_png, SubadderHardwareData::subadderlogos100_pngSize);
    const juce::Image logo150 = juce::ImageFileFormat::loadFrom (SubadderHardwareData::subadderlogos150_png, SubadderHardwareData::subadderlogos150_pngSize);
};

using SharedImages = juce::SharedResourcePointer<ImageAssets>;

inline void drawKnob (juce::Graphics& g, juce::Rectangle<float> destination, float proportion, bool fullGrip)
{
    constexpr int columns = 12, frames = 145;
    const int frameSize = fullGrip ? 144 : 112;
    const int frame = juce::roundToInt (juce::jlimit (0.0f, 1.0f, proportion) * (float) (frames - 1));
    const auto cell = juce::Rectangle<int> ((frame % columns) * frameSize, (frame / columns) * frameSize,
                                           frameSize, frameSize);
    const SharedImages assets;
    const auto& image = fullGrip ? assets->grip : assets->paddle;
    g.drawImage (image.getClippedImage (cell), destination, juce::RectanglePlacement::stretchToFit);
}

inline juce::Image toggle (bool down)
{
    const SharedImages assets;
    return down ? assets->down : assets->up;
}

inline void drawOctaveRail (juce::Graphics& g, juce::Rectangle<float> destination, float row)
{
    constexpr int width = 48, height = 240, columns = 9, frames = 65;
    const SharedImages assets;
    const auto& atlas = assets->rail;
    const int frame = juce::roundToInt (row * (frames - 1) * 0.5f);
    const auto cell = juce::Rectangle<int> ((frame % columns) * width, (frame / columns) * height, width, height);
    g.drawImage (atlas.getClippedImage (cell), destination, juce::RectanglePlacement::stretchToFit);
}

// The supplied front elevation supplies the fixed hardware surfaces. Every legend,
// value, range, and control position is painted separately by its component.
inline juce::Image instrument()
{
    const SharedImages assets;
    return assets->instrument;
}

inline void drawDetail (juce::Graphics& g, juce::Rectangle<int> source, juce::Rectangle<int> target)
{
    g.drawImage (instrument(), target.getX(), target.getY(), target.getWidth(), target.getHeight(),
                 source.getX(), source.getY(), source.getWidth(), source.getHeight());
}

// 左上角 SUBADDER 字标，源图 667x109，同一套预缩管线。
constexpr int kLogoLogicalW = 208;
constexpr int kLogoLogicalH = 34;

inline juce::Image subadderLogo (float uiScale)
{
    const SharedImages assets;
    if (uiScale < 0.866f) return assets->logo075;
    if (uiScale < 1.225f) return assets->logo100;
    return assets->logo150;
}

// 按当前 UI 缩放画一块预缩素材：尺寸只跟逻辑常量走（跨档位不跳尺寸），
// 位置先在根组件（= 渲染像素空间）取整到整数像素再换算回局部坐标。
// 卡片在画布上的位置 × 缩放常落在半像素上（例如 (335+239)*1.5），
// 不对齐会被插值再糊一次，实测边缘过渡从 1.4px 变宽到 2.4px。
template <typename ImagePicker>
inline void drawScaledMark (juce::Graphics& g, const juce::Component& owner, juce::Point<int> origin,
                            int logicalW, int logicalH, ImagePicker&& pick)
{
    auto* root = owner.getParentComponent();
    if (root == nullptr)
    {
        g.drawImage (pick (1.0f),
                     juce::Rectangle<float> ((float) origin.x, (float) origin.y,
                                             (float) logicalW, (float) logicalH),
                     juce::RectanglePlacement::stretchToFit);
        return;
    }
    while (auto* up = root->getParentComponent())
        root = up;

    const auto originPoint = origin.toFloat();
    const auto rootOrigin = root->getLocalPoint (&owner, originPoint);
    const auto rootUnitPoint = root->getLocalPoint (&owner, originPoint + juce::Point<float> (1.0f, 1.0f));
    const float scale = juce::jmax (0.01f, rootUnitPoint.x - rootOrigin.x);

    const auto& image = pick (scale);
    if (! image.isValid())
        return;

    const juce::Point<float> topLeft ((float) juce::roundToInt (rootOrigin.x),
                                      (float) juce::roundToInt (rootOrigin.y));
    const juce::Point<float> bottomRight = topLeft + juce::Point<float> ((float) juce::roundToInt ((float) logicalW * scale),
                                                                        (float) juce::roundToInt ((float) logicalH * scale));
    const auto destination = juce::Rectangle<float> (owner.getLocalPoint (root, topLeft),
                                                     owner.getLocalPoint (root, bottomRight));
    g.drawImage (image, destination, juce::RectanglePlacement::stretchToFit);
}

inline void drawSubadderLogo (juce::Graphics& g, const juce::Component& owner, juce::Point<int> origin)
{
    drawScaledMark (g, owner, origin, kLogoLogicalW, kLogoLogicalH,
                    [] (float s) { return subadderLogo (s); });
}
}
