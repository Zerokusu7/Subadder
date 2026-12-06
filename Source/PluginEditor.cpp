#include "PluginEditor.h"
#include "PluginProcessor.h"

namespace
{
constexpr int kHeaderControlsX = 616;
constexpr int kHeaderControlsH = 34;
// 左上角字标位置按用户标注图定：画布 (51, 15)，208x34；细丝印线从 296 起
constexpr int kLogoX = 51;
constexpr int kLogoY = 15;
constexpr int kLogoRuleX = 296;
constexpr int kWinX   = 16;
constexpr int kWinY   = 56;
constexpr int kWinW   = 1068;
constexpr int kWinH   = 270;
constexpr int kLowerY = 335;
constexpr int kLowerH = 335;
constexpr int kCol1X  = 24;
constexpr int kCol1W  = 430;
constexpr int kCol2X  = 463;
constexpr int kCol2W  = 478;
constexpr int kSubDividerX = kCol2X - 2;
// The reference mockup uses the SUB 1 lever spacing as its scale reference.
constexpr int kSub2OnFromDivider = 63;
constexpr int kCol3X  = 948;
constexpr int kCol3W  = 134;
} // namespace

void SubadderAudioEditor::Canvas::paint (juce::Graphics& g)
{
    if (! cache.isValid() || cache.getWidth() != getWidth() || cache.getHeight() != getHeight())
    {
        cache = juce::Image (juce::Image::ARGB, getWidth(), getHeight(), true);
        juce::Graphics cg (cache);

        subui::fillMetal (cg, getLocalBounds());

        // 左上角改为用户提供的 SUBADDER 字标（画在缓存之外，见 paint，按设备像素 1:1 贴合）
        cg.setColour (subui::Theme::silk.withAlpha (0.76f));
        cg.fillRect (kLogoRuleX, 38, kHeaderControlsX - 69 - kLogoRuleX, 2);

        subui::drawSilkText (cg, "PRESET", juce::Rectangle<int> (kHeaderControlsX - 90, 12, 83, 27), 17.0f,
                             subui::Theme::silk, juce::Justification::centredRight);

        // 仪表窗
        subui::drawGlassWindow (cg, juce::Rectangle<int> (kWinX, kWinY, kWinW, kWinH));

        // 下半区两道路之间的细丝印线
        cg.setColour (subui::Theme::silk.withAlpha (0.67f));
        cg.fillRect (kCol3X - 3, kLowerY + 14, 2, kLowerH - 25);

        // 四角埋头螺丝
        for (float screwX : { 21.0f, (float) getWidth() - 21.0f })
            for (float screwY : { 21.0f, (float) getHeight() - 18.0f })
                subui::drawScrew (cg, screwX, screwY, 13.0f);
    }

    g.drawImageAt (cache, 0, 0);
    subui::hardware::drawSubadderLogo (g, *this, { kLogoX, kLogoY });
    if (! showingFx)
    {
        g.setColour (subui::Theme::silk.withAlpha (0.67f));
        g.fillRect (kSubDividerX - 1, kLowerY + 14, 2, kLowerH - 25);
    }
}

void SubadderAudioEditor::Canvas::resized()
{
    cache = {};
    if (onLayout) onLayout();
}

SubadderAudioEditor::SubadderAudioEditor (SubadderAudioProcessor& p)
    : AudioProcessorEditor (&p), proc (p), sub2Card (kSubDividerX + kSub2OnFromDivider - kCol2X)
{
    setLookAndFeel (&laf);
    canvas.setLookAndFeel (&laf);
    addAndMakeVisible (canvas);

    juce::Component* topComps[] = { &prevPresetBtn, &presetBox, &nextPresetBtn, &fxBtn, &menuBtn };
    for (auto* c : topComps)
        canvas.addAndMakeVisible (*c);

    juce::Component* mainComps[] = { &sub1Card, &sub2Card, &rightCol,
                                     &spectrum, &sub1Eq, &sub2Eq, &busStrip,
                                     &meters };
    for (auto* c : mainComps)
        canvas.addAndMakeVisible (*c);

    sub1Eq.setTitle ("SUB 1 OUT EQ");
    sub2Eq.setTitle ("SUB 2 OUT EQ");

    sub1Card.setComponentID ("sub1.card");
    sub2Card.setComponentID ("sub2.card");
    spectrum.setComponentID ("lower.spectrum");
    sub1Eq.setComponentID ("lower.eq1");
    sub2Eq.setComponentID ("lower.eq2");
    busStrip.setComponentID ("lower.bus");
    meters.setComponentID ("window.meters");
    rightCol.setComponentID ("right.col");
    fxBtn.setComponentID ("top.fx");
    presetBox.setComponentID ("top.preset");
    prevPresetBtn.setComponentID ("top.preset.prev");
    nextPresetBtn.setComponentID ("top.preset.next");
    menuBtn.setComponentID ("top.menu");

    fxBtn.setColour (juce::TextButton::buttonColourId, subui::Theme::glass);
    fxBtn.setColour (juce::TextButton::textColourOffId, subui::Theme::silk);

    spectrum.setState (&proc.apvts);
    sub1Card.bind (proc.apvts);
    sub2Card.bind (proc.apvts);
    sub1Eq.setState (&proc.apvts);
    sub2Eq.setState (&proc.apvts);
    busStrip.bind (proc.apvts);
    rightCol.bind (proc.apvts);

    rightCol.onResetClip = [this] { proc.resetClipHold(); };

    sub1Card.onSelect = [this] { setFocusIndex (0, true); };
    sub2Card.onSelect = [this] { setFocusIndex (1, true); };
    spectrum.onFocusChanged = [this] (int idx) { setFocusIndex (idx, true); };

    sub1Card.onOpenEq = [this] { showLowerPanel (lowerPanel == 1 ? 0 : 1); };
    sub2Card.onOpenEq = [this] { showLowerPanel (lowerPanel == 2 ? 0 : 2); };

    fxBtn.onClick = [this] { showLowerPanel (lowerPanel == 3 ? 0 : 3); };

    if (auto* ep = proc.apvts.getRawParameterValue ("editFocus"))
        setFocusIndex ((int) std::lround (ep->load()), false);
    else
        setFocusIndex (0, false);

    prevPresetBtn.onClick = [this] { proc.prevPreset(); refreshPresetUi(); };
    nextPresetBtn.onClick = [this] { proc.nextPreset(); refreshPresetUi(); };
    presetBox.onChange = [this] {
        if (updatingPresetBox) return;
        const int idx = presetBox.getSelectedItemIndex();
        if (idx >= 0)
        {
            proc.selectPreset (idx);
            refreshPresetUi();
        }
    };
    refreshPresetUi();

    menuBtn.onClick = [this] { openGlobalMenu(); };

    canvas.onLayout = [this] {
        // 顶栏右侧：预设 + FX + 菜单
        auto header = juce::Rectangle<int> (kHeaderControlsX, 8, 1062 - kHeaderControlsX, kHeaderControlsH);
        prevPresetBtn.setBounds (header.removeFromLeft (32));
        header.removeFromLeft (4);
        presetBox.setBounds (header.removeFromLeft (208));
        header.removeFromLeft (4);
        nextPresetBtn.setBounds (header.removeFromLeft (32));
        header.removeFromLeft (10);
        fxBtn.setBounds (header.removeFromLeft (76));
        header.removeFromLeft (4);
        menuBtn.setBounds (header);

        // 仪表窗：内容区 + 常驻 IN/OUT 电平
        auto win = juce::Rectangle<int> (kWinX, kWinY, kWinW, kWinH).reduced (24, 20);
        auto meterCol = win.removeFromRight (126);
        win.removeFromRight (8);
        auto content = win;

        meters.setBounds (meterCol.withTrimmedTop (4).withTrimmedBottom (20));
        spectrum.setBounds (content);
        sub1Eq.setBounds (content);
        sub2Eq.setBounds (content);

        sub1Card.setBounds (kCol1X, kLowerY, kCol1W, kLowerH);
        sub2Card.setBounds (kCol2X, kLowerY, kCol2W, kLowerH);
        busStrip.setBounds (kCol1X, kLowerY, kCol2X + kCol2W - kCol1X, kLowerH);
        rightCol.setBounds (kCol3X, kLowerY, kCol3W, kLowerH);
    };

    addChildComponent (valueBubble);

    canvas.setBounds (0, 0, subui::Theme::kCanvasW, subui::Theme::kCanvasH);

    setResizable (true, true);
    if (auto* c = getConstrainer())
    {
        c->setFixedAspectRatio ((double) subui::Theme::kCanvasW / (double) subui::Theme::kCanvasH);
        c->setSizeLimits ((int) std::lround (subui::Theme::kCanvasW * 0.75),
                          (int) std::lround (subui::Theme::kCanvasH * 0.75),
                          (int) std::lround (subui::Theme::kCanvasW * 1.50),
                          (int) std::lround (subui::Theme::kCanvasH * 1.50));
    }

    showLowerPanel (0);
    applyScale (proc.getUiScale(), true);
    startTimerHz (60);
}

SubadderAudioEditor::~SubadderAudioEditor()
{
    stopTimer();
    canvas.setLookAndFeel (nullptr);
    setLookAndFeel (nullptr);
}

void SubadderAudioEditor::showLowerPanel (int mode)
{
    lowerPanel = juce::jlimit (0, 3, mode);

    const bool showingFx = lowerPanel == 3;
    juce::Component* screens[] { &spectrum, &sub1Eq, &sub2Eq };
    const int activeScreen = showingFx ? 0 : lowerPanel;
    for (int i = 0; i < 3; ++i)
    {
        auto& screen = *screens[i];
        lowerPanelAnimator.cancelAnimation (&screen, false);
        const bool active = i == activeScreen;
        screen.setInterceptsMouseClicks (active, active);
        if (! lowerPanelInitialised)
        {
            screen.setAlpha (active ? 1.0f : 0.0f);
            screen.setVisible (active);
        }
        else if (active || screen.isVisible())
        {
            if (! screen.isVisible())
            {
                screen.setAlpha (0.0f);
                screen.setVisible (true);
            }
            lowerPanelAnimator.animateComponent (&screen, screen.getBounds(), active ? 1.0f : 0.0f,
                                                 170, false, 1.0, 1.0);
        }
    }
    screens[activeScreen]->toFront (false);
    lowerPanelInitialised = true;
    busStrip.setVisible (showingFx);
    sub1Card.setVisible (! showingFx);
    sub2Card.setVisible (! showingFx);
    canvas.showingFx = showingFx;
    canvas.repaint (0, kLowerY, kCol3X, kLowerH);
    hideValueBubble();

    sub1Card.setEqOpen (lowerPanel == 1);
    sub2Card.setEqOpen (lowerPanel == 2);
    fxBtn.setToggleState (showingFx, juce::dontSendNotification);
    fxBtn.repaint();

    if (lowerPanel == 1) setFocusIndex (0, true);
    if (lowerPanel == 2) setFocusIndex (1, true);

}

void SubadderAudioEditor::showValueBubbleText (const juce::String& text, juce::Component* source)
{
    if (text.isEmpty() || source == nullptr || ! source->isShowing())
    {
        valueBubble.hideBubble();
        return;
    }

    valueBubble.showText (text, getLocalArea (source, source->getLocalBounds()));
}

void SubadderAudioEditor::hideValueBubble()
{
    valueBubble.hideBubble();
}

void SubadderAudioEditor::paint (juce::Graphics& g)
{
    g.fillAll (subui::Theme::bg);
}

void SubadderAudioEditor::resized()
{
    const float sx = (float) getWidth()  / (float) subui::Theme::kCanvasW;
    const float sy = (float) getHeight() / (float) subui::Theme::kCanvasH;
    const float raw = juce::jmin (sx, sy);
    const float scale = juce::jlimit (0.75f, 1.50f, raw);

    if (std::abs (raw - scale) > 0.0005f)
    {
        setSize ((int) std::lround ((float) subui::Theme::kCanvasW * scale),
                 (int) std::lround ((float) subui::Theme::kCanvasH * scale));
        return;
    }

    canvas.setBounds (0, 0, subui::Theme::kCanvasW, subui::Theme::kCanvasH);
    canvas.setTransform (juce::AffineTransform::scale (scale));
    proc.setUiScale (scale);
}

void SubadderAudioEditor::applyScale (float newScale, bool resizeWindow)
{
    const float s = juce::jlimit (0.75f, 1.50f, newScale);
    proc.setUiScale (s);

    if (resizeWindow)
    {
        setSize ((int) std::lround ((float) subui::Theme::kCanvasW * s),
                 (int) std::lround ((float) subui::Theme::kCanvasH * s));
    }
    else
    {
        resized();
    }
}

void SubadderAudioEditor::setFocusIndex (int idx, bool writeParam)
{
    focusIndex = (idx == 1) ? 1 : 0;
    sub1Card.setFocused (focusIndex == 0);
    sub2Card.setFocused (focusIndex == 1);
    spectrum.setFocus (focusIndex);

    if (writeParam)
    {
        if (auto* p = proc.apvts.getParameter ("editFocus"))
            p->setValueNotifyingHost (p->convertTo0to1 ((float) focusIndex));
    }
}

void SubadderAudioEditor::refreshPresetUi()
{
    updatingPresetBox = true;
    presetBox.clear (juce::dontSendNotification);
    const auto names = proc.getPresetNames();
    for (int i = 0; i < names.size(); ++i)
        presetBox.addItem (names[i], i + 1);

    const int cur = proc.getCurrentPresetIndex();
    if (cur >= 0 && cur < names.size())
        presetBox.setSelectedItemIndex (cur, juce::dontSendNotification);
    else
        presetBox.setText (proc.getCurrentPresetName(), juce::dontSendNotification);
    updatingPresetBox = false;
}

void SubadderAudioEditor::openSavePresetDialog()
{
    auto dir = proc.getPresetDirectory();
    fileChooser = std::make_unique<juce::FileChooser> ("Save Subadder Preset", dir.getChildFile ("MyPreset.subadder"), "*.subadder");
    const auto chooserFlags = juce::FileBrowserComponent::saveMode
                            | juce::FileBrowserComponent::canSelectFiles
                            | juce::FileBrowserComponent::warnAboutOverwriting;
    fileChooser->launchAsync (chooserFlags, [this] (const juce::FileChooser& fc) {
        auto f = fc.getResult();
        if (f == juce::File{})
            return;

        if (! proc.savePresetToFile (f))
        {
            juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::WarningIcon,
                                                    "Subadder",
                                                    "Could not write preset:\n" + f.getFullPathName());
            return;
        }

        refreshPresetUi();
    });
}

void SubadderAudioEditor::openLoadPresetDialog()
{
    auto dir = proc.getPresetDirectory();
    fileChooser = std::make_unique<juce::FileChooser> ("Load Subadder Preset", dir, "*.subadder;*.xml");
    const auto chooserFlags = juce::FileBrowserComponent::openMode
                            | juce::FileBrowserComponent::canSelectFiles;
    fileChooser->launchAsync (chooserFlags, [this] (const juce::FileChooser& fc) {
        auto f = fc.getResult();
        if (! f.existsAsFile())
            return;

        if (! proc.loadPresetFromFile (f))
        {
            juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::WarningIcon,
                                                    "Subadder",
                                                    "\"" + f.getFileName() + "\" is not a Subadder preset.");
            return;
        }

        refreshPresetUi();
    });
}

void SubadderAudioEditor::openGlobalMenu()
{
    juce::PopupMenu scaleMenu;
    const float curScale = proc.getUiScale();
    auto nearPct = [curScale] (float pct) { return std::abs (curScale * 100.0f - pct) <= 2.0f; };
    scaleMenu.addItem (20, "75%",  true, nearPct (75.0f));
    scaleMenu.addItem (21, "100%", true, nearPct (100.0f));
    scaleMenu.addItem (22, "125%", true, nearPct (125.0f));
    scaleMenu.addItem (23, "150%", true, nearPct (150.0f));

    juce::PopupMenu m;
    m.addItem (1, "Save Preset...");
    m.addItem (2, "Load Preset...");
    m.addSeparator();
    m.addSubMenu ("UI Scale", scaleMenu);
    m.addSeparator();
    m.addItem (3, "Reset All to Default");
    m.addItem (4, "Open Presets Folder");
    m.addSeparator();
    m.addItem (5, "Subadder v0.1.0  (Copy Machine)", false, false);

    m.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (&menuBtn), [this] (int id) {
        if (id == 1)
        {
            openSavePresetDialog();
        }
        else if (id == 2)
        {
            openLoadPresetDialog();
        }
        else if (id == 3)
        {
            proc.resetToDefault();
            refreshPresetUi();
        }
        else if (id == 4)
        {
            proc.getPresetDirectory().revealToUser();
        }
        else if (id >= 20 && id <= 23)
        {
            static const float kScales[4] = { 0.75f, 1.0f, 1.25f, 1.50f };
            applyScale (kScales[id - 20], true);
        }
    });
}

void SubadderAudioEditor::timerCallback()
{
    juce::Component* screens[] { &spectrum, &sub1Eq, &sub2Eq };
    const int activeScreen = lowerPanel == 3 ? 0 : lowerPanel;
    for (int i = 0; i < 3; ++i)
        if (i != activeScreen && screens[i]->isVisible() && ! lowerPanelAnimator.isAnimating (screens[i]))
            screens[i]->setVisible (false);

    const auto disp = proc.getDisplay();

    constexpr int nb = SubadderAudioProcessor::kSpectrumBins;

    if ((int) specSnap.inputBins.size() != nb)
    {
        specSnap.inputBins.assign ((size_t) nb, -100.0f);
        specSnap.subBins[0].assign ((size_t) nb, -100.0f);
        specSnap.subBins[1].assign ((size_t) nb, -100.0f);
    }

    const bool freshSpectrum = proc.readSpectrum (specSnap.inputBins.data(),
                                                 specSnap.subBins[0].data(),
                                                 specSnap.subBins[1].data());

    specSnap.sub1FreqHz = disp.subFreq[0];
    specSnap.subOn[0]   = disp.subOn[0];
    specSnap.subOn[1]   = disp.subOn[1];

    if (freshSpectrum)
        spectrum.setSnapshot (specSnap);

    spectrum.setBandOverride (proc.getEffectiveBandLo(), proc.getEffectiveBandHi());


    sub1Eq.setBandRange (proc.getEffectiveBandLo(), proc.getEffectiveBandHi());
    sub2Eq.setBandRange (proc.getEffectiveBandLo(), proc.getEffectiveBandHi());
    sub1Eq.updateLive (specSnap.subBins[0]);
    sub2Eq.updateLive (specSnap.subBins[1]);

    if (auto* ep = proc.apvts.getRawParameterValue ("editFocus"))
    {
        const int f = (int) std::lround (ep->load());
        if (f != focusIndex)
            setFocusIndex (f, false);
    }

    if (lowerPanel == 3)
        busStrip.setCompGrDb (disp.compGrDb);

    meters.setLive (disp.inPeakDb, disp.outPeakDb);
    rightCol.setClipAmount (disp.clipAmountDb);
}
