#pragma once

#include <JuceHeader.h>

#include "UI/Theme.h"
#include "UI/Controls.h"
#include "UI/FaderColumn.h"
#include "UI/SpectrumDisplay.h"
#include "UI/ModulePanels.h"
#include "UI/EqPanel.h"

class SubadderAudioProcessor;

class SubadderAudioEditor final : public juce::AudioProcessorEditor,
                                  public subui::ValueBubbleHost,
                                  private juce::Timer
{
public:
    explicit SubadderAudioEditor (SubadderAudioProcessor&);
    ~SubadderAudioEditor() override;

    void paint (juce::Graphics& g) override;
    void resized() override;

    // 0 = SPECTRUM，1 = SUB 1 EQ，2 = SUB 2 EQ，3 = SPECTRUM + BUS FX
    void showLowerPanel (int mode);

    void showValueBubbleText (const juce::String& text, juce::Component* source) override;
    void hideValueBubble() override;

private:
    void timerCallback() override;
    void applyScale (float newScale, bool resizeWindow);
    void refreshPresetUi();
    void setFocusIndex (int idx, bool writeParam);
    void openSavePresetDialog();
    void openLoadPresetDialog();
    void openGlobalMenu();

    class Canvas final : public juce::Component
    {
    public:
        void paint (juce::Graphics& g) override;
        void resized() override;

        std::function<void()> onLayout;
        juce::Image cache;
        bool showingFx = false;
    };

    SubadderAudioProcessor& proc;
    subui::LookAndFeel laf;

    // 硬件贴图的共享持有者：声明在 canvas 与所有会画这些图的子控件之前，
    // 于是它比它们活得久；最后一个编辑器销毁时释放，GPU 资源不会留到 DLL 卸载阶段。
    const subui::hardware::SharedImages hardwareImages;

    Canvas canvas;

    // 顶栏：SUB ADDER + PRESET 导航 + FX + 菜单
    juce::TextButton prevPresetBtn { juce::String::fromUTF8 ("◀") };
    juce::ComboBox   presetBox;
    juce::TextButton nextPresetBtn { juce::String::fromUTF8 ("▶") };
    juce::TextButton fxBtn { "FX" };
    juce::TextButton menuBtn { "MENU" };

    // 仪表窗：SPECTRUM / EQ + 常驻 IN/OUT 电平
    subui::SpectrumDisplay spectrum;
    subui::SubEqPanel      sub1Eq { "v1_", subui::Theme::amber };
    subui::SubEqPanel      sub2Eq { "v2_", subui::Theme::sub2 };
    subui::BusStrip        busStrip;
    subui::MeterPair       meters;
    juce::ComponentAnimator lowerPanelAnimator;
    bool lowerPanelInitialised = false;

    // 下半区：SUB 1 / SUB 2 / I-O
    subui::Sub1Card   sub1Card;
    subui::Sub2Card   sub2Card;
    subui::RightColumn rightCol;

    std::unique_ptr<juce::FileChooser> fileChooser;
    bool updatingPresetBox = false;
    int  lowerPanel        = 0;
    subui::ValueBubble valueBubble;
    subui::SpectrumDisplay::Snapshot specSnap;
    int  focusIndex        = 0;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (SubadderAudioEditor)
};
