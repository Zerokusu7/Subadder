#pragma once

#include <JuceHeader.h>
#include "Theme.h"
#include "Controls.h"
#include "EqPanel.h"
#include "CompHistoryView.h"
#include "FaderColumn.h"
#include "HardwareArt.h"

#include <functional>

namespace subui
{

namespace panelDetail
{
constexpr int sectionRuleThickness = 2;
constexpr float focusedRuleAlpha = 0.85f;
constexpr int upperControlY = 44;
constexpr int frequencyControlHeight = 196;
// RotaryKnob leaves a 22 px label above and 2 px below its working area.
constexpr int frequencyAxisY = upperControlY + frequencyControlHeight / 2 + (22 - 2) / 2;
constexpr int middleControlY = 137;
constexpr int lowerLeverY = 252;
constexpr int lowerLeverHeight = 60;
constexpr int lowerLeverWidth = 78;
constexpr int lowerLeverSpacing = 106;
constexpr int sub1LevelColumn = 263;
constexpr int lowerControlCentreY = lowerLeverY + lowerLeverHeight / 2 - 2;

inline void drawSectionHeader (juce::Graphics& g, juce::Rectangle<int> area,
                               const juce::String& title, bool focused, bool enabled)
{
    auto r = area.reduced (12, 0);
    const auto font = Theme::font (28.0f, true);
    const int width = juce::roundToInt (juce::GlyphArrangement::getStringWidth (font, title));
    drawSilkText (g, title, r.removeFromLeft (width + 3), 28.0f,
                  enabled ? Theme::silk : Theme::silkDim, juce::Justification::centredLeft);
    r.removeFromLeft (10);
    const auto rule = r.withSizeKeepingCentre (r.getWidth(), sectionRuleThickness);
    g.setColour (Theme::silk.withAlpha (focused ? focusedRuleAlpha : 0.62f));
    g.fillRect (rule);
}

inline void drawToggleLabel (juce::Graphics& g, juce::Rectangle<int> toggle, const juce::String& text)
{
    drawSilkText (g, text, toggle.withY (toggle.getY() - 15).withHeight (18), 18.0f,
                  Theme::silk, juce::Justification::centred);
}

// A round momentary key opens each output EQ. A smooth cap distinguishes it
// from the adjacent continuous level control.
class EqKey : public juce::TextButton
{
public:
    void paintButton (juce::Graphics& g, bool hovered, bool down) override
    {
        const auto b = getLocalBounds();
        const bool pressed = down || getToggleState();
        drawSilkText (g, "EQ", b.withHeight (22), 17.0f, pressed ? Theme::amber : Theme::silk);
        const auto cap = juce::Rectangle<int> (48, 48).withCentre ({ b.getCentreX(), 58 + (pressed ? 2 : 0) });
        const auto rim = cap.toFloat();
        const auto foot = rim.getCentre().translated (1.8f, pressed ? 1.2f : 2.7f);
        juce::ColourGradient shade (juce::Colour (0xa0000000), foot.x, foot.y,
                                    juce::Colours::transparentBlack, foot.x + 27.5f, foot.y, true);
        shade.addColour (0.85, juce::Colour (0x88000000));
        g.setGradientFill (shade);
        g.fillEllipse (rim.withCentre (foot).expanded (3.5f));
        g.setGradientFill (juce::ColourGradient (juce::Colour (0xff535250), rim.getX(), rim.getY(),
                                                 juce::Colour (0xff131311), rim.getRight(), rim.getBottom(), false));
        g.fillEllipse (rim);
        const auto face = rim.reduced (3.2f);
        juce::ColourGradient matte (juce::Colour (0xff484b4c), face.getX() + 5.0f, face.getY() + 4.0f,
                                    juce::Colour (0xff161819), face.getRight(), face.getBottom(), false);
        matte.addColour (0.40, juce::Colour (0xff2a2b2c));
        g.setGradientFill (matte);
        g.fillEllipse (face);
        juce::Random grain (112);
        for (int i = 0; i < 450; ++i)
        {
            const auto pt = face.getPosition() + juce::Point<float> (grain.nextFloat() * face.getWidth(),
                                                                    grain.nextFloat() * face.getHeight());
            if (pt.getDistanceFrom (face.getCentre()) >= face.getWidth() * 0.48f) continue;
            g.setColour ((i % 2 == 0 ? juce::Colours::white : juce::Colours::black).withAlpha (0.06f));
            g.fillRect (pt.x, pt.y, 0.8f, 0.8f);
        }
        g.setColour (pressed ? Theme::amber.withAlpha (0.85f) : Theme::metalDark);
        g.drawEllipse (face, 1.0f);
        if (hovered || hasKeyboardFocus (true))
        {
            g.setColour (Theme::silkDim);
            g.drawEllipse (rim, 1.0f);
        }
    }
};

} // namespace panelDetail

// ============================================================================
// SUB 1 / SINE
// ============================================================================
class Sub1Card : public juce::Component
{
public:
    Sub1Card()
        : power (Theme::amber),
          solo (Theme::silk),
          freq ("FREQUENCY", Theme::amber, " Hz", 0, false),
          attack ("ATTACK", Theme::amber, " ms", 1),
          decay ("DECAY", Theme::amber, " ms", 0),
          level ("LEVEL", Theme::amber, " dB", 1),
          snapSwitch (juce::StringArray { "NOTE" }, Theme::amber)
    {
        juce::Component* comps[] = { &power, &solo, &freq, &attack, &decay,
                                     &level, &snapSwitch, &eqBtn, &freqPlate };
        for (auto* c : comps)
            addAndMakeVisible (*c);

        power.setComponentID ("sub1.power");
        solo.setComponentID ("sub1.solo");
        freq.setComponentID ("sub1.freq");
        snapSwitch.setComponentID ("sub1.snap");
        attack.setComponentID ("sub1.attack");
        decay.setComponentID ("sub1.decay");
        level.setComponentID ("sub1.level");
        eqBtn.setComponentID ("sub1.eq");

        freq.setKnobDiameter (164);
        freq.setScale ({ { 20, "20" }, { 140, "140" }, { 260, "260" }, { 380, "380" }, { 500, "500" } });
        attack.setScale ({ { 0.5, "0.5" }, { 100, "100" }, { 200, "200" } });
        decay.setScale ({ { 20, "20" }, { 1000, "1k" }, { 2000, "2k" } });
        level.setScale ({ { -60, "-60" }, { -18, "-18" }, { 0, "0" }, { 24, "+24" } });
        freq.setLabelBelow (false);
        freq.setValueOnDemand (true);
        freq.setDragBubbleVisible (false);
        freq.setDragSensitivity (300.0);
        freq.setDisplayFormatter ([] (float hz) { return juce::String ((int) std::lround (hz)) + " Hz"; });

        for (auto* k : { &attack, &decay })
        {
            k->setKnobDiameter (74);
            k->setValueOnDemand (true);
            k->setLabelBelow (false);
        }

        level.setKnobDiameter (74);
        level.setValueOnDemand (true);
        level.setLabelBelow (false);


        freqPlate.setTextSize (27.0f);
        freqPlate.setFixedFields ("Hz", 3, false);
        freq.onValueChanged = [this] (float hz) { refreshFrequency (hz); };
        snapSwitch.onChange = [this] (int) { refreshFrequency ((float) freq.getSlider().getValue()); };

        eqBtn.setButtonText ("EQ");
        eqBtn.setColour (juce::TextButton::textColourOffId, Theme::silk);
        eqBtn.onClick = [this] { if (onOpenEq) onOpenEq(); };

        snapSwitch.onUserInteraction = [this] { if (onSelect) onSelect(); };

        auto focusSelf = [this] { if (onSelect) onSelect(); };
        freq.onUserInteraction = focusSelf;
        attack.onUserInteraction = focusSelf;
        decay.onUserInteraction = focusSelf;
        level.onUserInteraction = focusSelf;

        power.onToggle = [this] (bool on, bool) {
            enabledState = on;
            repaint();
        };
    }

    void bind (juce::AudioProcessorValueTreeState& apvts)
    {
        state = &apvts;
        power.bind (apvts, "v1_enabled");
        solo.bind (apvts, "solo1", "solo2");
        freq.bind (apvts, "v1_freq");
        attack.bind (apvts, "v1_attack");
        decay.bind (apvts, "v1_decay");
        level.bind (apvts, "v1_level");
        snapSwitch.bind (apvts, "v1_snap");
        refreshFrequency ((float) freq.getSlider().getValue());
    }

    void setFocused (bool f) { if (focused != f) { focused = f; repaint(); } }
    void setEqOpen (bool open)
    {
        eqBtn.setToggleState (open, juce::dontSendNotification);
        eqBtn.setButtonText (open ? "EQ  EDIT" : "EQ");
        eqBtn.setColour (juce::TextButton::textColourOffId, open ? Theme::amber : Theme::silk);
    }

    std::function<void()> onSelect;
    std::function<void()> onOpenEq;

    void mouseDown (const juce::MouseEvent&) override { if (onSelect) onSelect(); }

    void resized() override
    {
        auto b = getLocalBounds();
        headerRect = b.removeFromTop (34);

        using namespace panelDetail;
        constexpr int levelColumn = sub1LevelColumn, eqColumn = levelColumn + lowerLeverSpacing;
        constexpr int freqCentre = 95, readoutWidth = 124, noteWidth = 46;
        constexpr int readoutX = freqCentre - readoutWidth / 2;

        freq.setBounds (freqCentre - 92, upperControlY, 184, frequencyControlHeight);
        freqPlate.setBounds (readoutX, lowerControlCentreY - 20, readoutWidth, 41);
        snapSwitch.setBounds (readoutX + readoutWidth + 6, lowerControlCentreY - 20, noteWidth, 40);

        attack.setBounds (levelColumn - 48, upperControlY, 96, 100);
        decay.setBounds (eqColumn - 48, upperControlY, 96, 100);
        level.setBounds (levelColumn - 48, middleControlY, 96, 100);
        eqBtn.setBounds (eqColumn - 52, middleControlY, 104, 100);
        power.setBounds (levelColumn - lowerLeverWidth / 2, lowerLeverY, lowerLeverWidth, lowerLeverHeight);
        solo.setBounds (eqColumn - lowerLeverWidth / 2, lowerLeverY, lowerLeverWidth, lowerLeverHeight);
    }

    void paint (juce::Graphics& g) override
    {
        panelDetail::drawSectionHeader (g, headerRect, "SUB 1 / SINE", focused, enabledState);

        panelDetail::drawToggleLabel (g, power.getBounds(), "ON");
        panelDetail::drawToggleLabel (g, solo.getBounds(), "SOLO");

    }

private:
    PowerPill power;
    SoloButton solo;
    RotaryKnob freq, attack, decay, level;
    ValuePlate freqPlate;
    SegmentedSwitch snapSwitch;
    panelDetail::EqKey eqBtn;
    juce::Rectangle<int> headerRect;
    juce::AudioProcessorValueTreeState* state = nullptr;

    bool enabledState = true;
    bool focused = true;
    void refreshFrequency (float hz)
    {
        if (hz <= 0.0f) return;
        if (snapSwitch.getSelectedIndex() == 1)
        {
            const int midi = subadder::nearestMidi ((double) hz);
            freqPlate.setNote (juce::String (subadder::noteNameOf (midi)), midi / 12 - 1);
        }
        else
            freqPlate.setText (Theme::hzText (hz));
    }
};

// ============================================================================
// SUB 2 / HARMONIC
// ============================================================================
class Sub2Card : public juce::Component
{
public:
    explicit Sub2Card (int onColumn)
        : power (Theme::amber),
          solo (Theme::silk),
          shift ("SHIFT", Theme::amber, " st", 2, true),
          voices ("VOICES", Theme::amber, "", 0),
          smooth ("SMOOTH", Theme::amber, " ms", 0),
          level ("LEVEL", Theme::amber, " dB", 1),
          onLeverColumn (onColumn)
    {
        juce::Component* comps[] = { &power, &solo, &octave, &shift, &voices, &smooth,
                                     &level, &eqBtn, &shiftPlate };
        for (auto* c : comps)
            addAndMakeVisible (*c);

        power.setComponentID ("sub2.power");
        solo.setComponentID ("sub2.solo");
        octave.setComponentID ("sub2.oct");
        shift.setComponentID ("sub2.shift");
        voices.setComponentID ("sub2.voices");
        smooth.setComponentID ("sub2.smooth");
        level.setComponentID ("sub2.level");
        eqBtn.setComponentID ("sub2.eq");

        for (auto* k : { &voices, &smooth })
        {
            k->setKnobDiameter (74);
            k->setValueOnDemand (true);
            k->setLabelBelow (false);
        }
        level.setKnobDiameter (74);
        level.setValueOnDemand (true);
        level.setLabelBelow (false);

        shift.setKnobDiameter (88);
        shift.useGripCap();
        shift.setScale ({ { -1200, "-12" }, { -600, "-6" }, { 0, "0" }, { 600, "+6" }, { 1200, "+12" } });
        voices.setScale ({ { 1, "1" }, { 4, "4" }, { 8, "8" }, { 12, "12" }, { 16, "16" } });
        smooth.setScale ({ { 5, "5" }, { 100, "100" }, { 200, "200" } });
        level.setScale ({ { -60, "-60" }, { -18, "-18" }, { 0, "0" }, { 24, "+24" } });
        shift.setLabelBelow (false);
        shift.setValueOnDemand (true);
        shift.setDragBubbleVisible (false);
        shift.setDisplayFormatter ([] (float cents) {
            return (cents > 0.0f ? "+" : "") + juce::String (cents / 100.0f, 2) + " st";
        });


        shiftPlate.setTextSize (20.0f);
        shiftPlate.setFixedFields ("st", 5, true);
        shift.onValueChanged = [this] (float cents) { refreshShift (cents); };

        eqBtn.setButtonText ("EQ");
        eqBtn.setColour (juce::TextButton::textColourOffId, Theme::silk);
        eqBtn.onClick = [this] { if (onOpenEq) onOpenEq(); };

        power.onToggle = [this] (bool on, bool) {
            enabledState = on;
            repaint();
        };

        auto focusSelf = [this] { if (onSelect) onSelect(); };
        octave.onUserInteraction = focusSelf;
        shift.onUserInteraction = focusSelf;
        voices.onUserInteraction = focusSelf;
        smooth.onUserInteraction = focusSelf;
        level.onUserInteraction = focusSelf;
    }

    void bind (juce::AudioProcessorValueTreeState& apvts)
    {
        state = &apvts;
        power.bind (apvts, "v2_enabled");
        solo.bind (apvts, "solo2", "solo1");
        octave.bind (apvts);
        shift.bind (apvts, "v2_shift");
        voices.setTickCount (16);
        voices.bind (apvts, "v2_voices");
        smooth.bind (apvts, "v2_smooth");
        level.bind (apvts, "v2_level");
        refreshShift ((float) shift.getSlider().getValue());
    }

    void setFocused (bool f) { if (focused != f) { focused = f; repaint(); } }
    void setEqOpen (bool open)
    {
        eqBtn.setToggleState (open, juce::dontSendNotification);
        eqBtn.setButtonText (open ? "EQ  EDIT" : "EQ");
        eqBtn.setColour (juce::TextButton::textColourOffId, open ? Theme::amber : Theme::silk);
    }

    std::function<void()> onSelect;
    std::function<void()> onOpenEq;

    void mouseDown (const juce::MouseEvent&) override { if (onSelect) onSelect(); }

    void resized() override
    {
        auto b = getLocalBounds();
        headerRect = b.removeFromTop (34);

        using namespace panelDetail;
        constexpr int shiftColumn = 220, voicesColumn = 323, smoothColumn = 426;
        constexpr int octaveHeight = 142, shiftPlateHeight = 37;
        octave.setBounds (23, frequencyAxisY - octaveHeight / 2, 126, octaveHeight);

        shift.setBounds (shiftColumn - 59, upperControlY, 118, 133);
        shiftPlate.setBounds (shiftColumn - 55, octave.getBottom() - shiftPlateHeight, 110, shiftPlateHeight);

        voices.setBounds (voicesColumn - 44, upperControlY, 88, 100);
        smooth.setBounds (smoothColumn - 44, upperControlY, 88, 100);
        level.setBounds (voicesColumn - 44, middleControlY, 88, 100);
        eqBtn.setBounds (smoothColumn - 52, middleControlY, 104, 100);

        constexpr int sub2LeverSpacing = 103;
        const int soloColumn = onLeverColumn + sub2LeverSpacing;
        power.setBounds (onLeverColumn - lowerLeverWidth / 2, lowerLeverY, lowerLeverWidth, lowerLeverHeight);
        solo.setBounds (soloColumn - lowerLeverWidth / 2, lowerLeverY, lowerLeverWidth, lowerLeverHeight);
    }

    void paint (juce::Graphics& g) override
    {
        panelDetail::drawSectionHeader (g, headerRect, "SUB 2 / HARMONIC", focused, enabledState);
        panelDetail::drawToggleLabel (g, power.getBounds(), "ON");
        panelDetail::drawToggleLabel (g, solo.getBounds(), "SOLO");
        drawSilkText (g, "OCTAVE", juce::Rectangle<int> (23, panelDetail::upperControlY, 126, 22), 19.0f,
                      Theme::silk, juce::Justification::centred);

        // SUB 2 右下空区保持留白：原先的 COPY MACHINE 字标与 AC 铭牌都已移除，不放任何元素。
    }

private:
    PowerPill power;
    SoloButton solo;
    OctaveSelector octave;
    RotaryKnob shift, voices, smooth, level;
    ValuePlate shiftPlate;
    panelDetail::EqKey eqBtn;
    const int onLeverColumn;
    juce::Rectangle<int> headerRect;

    void refreshShift (float cents)
    {
        shiftPlate.setText ((cents > 0.0f ? "+" : "") + juce::String (cents / 100.0f, 2) + " st");
    }
    juce::AudioProcessorValueTreeState* state = nullptr;
    bool enabledState = false;
    bool focused = false;
};

// ============================================================================
// 右侧 INPUT / OUTPUT / CLIP
// ============================================================================
class RightColumn : public juce::Component
{
public:
    RightColumn()
        : input ("INPUT", Theme::amber, " dB", 1),
          output ("OUTPUT", Theme::amber, " dB", 1)
    {
        addAndMakeVisible (input);
        addAndMakeVisible (output);
        input.setKnobDiameter (102);
        input.setValueOnDemand (true);
        input.setLabelBelow (false);
        output.setKnobDiameter (102);
        output.setValueOnDemand (true);
        output.setLabelBelow (false);
        for (auto* gain : { &input, &output })
            gain->setScale ({ { -24, "-24" }, { -12, "-12" }, { 0, "0" }, { 12, "+12" }, { 24, "+24" } });
        input.setComponentID ("right.input");
        output.setComponentID ("right.output");
        addAndMakeVisible (clip);
    }

    void bind (juce::AudioProcessorValueTreeState& apvts)
    {
        input.bind (apvts, "inputGain");
        output.bind (apvts, "masterGain");
        clip.onReset = [this] { if (onResetClip) onResetClip(); };
    }

    void setClipAmount (float db) { clip.setAmountDb (db); }

    std::function<void()> onResetClip;

    void resized() override
    {
        input.setBounds (10, 8, 116, 128);
        output.setBounds (10, 133, 116, 128);
        clip.setBounds (30, 258, 102, 48);
    }

private:
    class ClipLamp : public juce::Component
    {
    public:
        void setAmountDb (float db)
        {
            if (std::abs (amount - db) > 0.02f)
            {
                amount = db;
                repaint();
            }
        }

        std::function<void()> onReset;
        void mouseDown (const juce::MouseEvent&) override { if (onReset) onReset(); }

        void paint (juce::Graphics& g) override
        {
            const bool on = amount > 0.05f;
            auto r = getLocalBounds().toFloat();
            auto lamp = r.removeFromLeft (30.0f).withSizeKeepingCentre (17.0f, 17.0f);

            const auto centre = lamp.getCentre();
            auto bloom = [&] (juce::Point<float> point, float radius, juce::Colour tint)
            {
                g.setGradientFill (juce::ColourGradient (tint, point.x, point.y, tint.withAlpha (0.0f),
                                                         point.x + radius, point.y, true));
                g.fillEllipse (juce::Rectangle<float> (radius * 2.0f, radius * 2.0f).withCentre (point));
            };
            if (on) bloom (centre, 16.0f, juce::Colour (0x5cff300b));

            const auto bezel = lamp.expanded (2.6f);
            g.setColour (juce::Colour (0xb3060708));
            g.fillEllipse (bezel.translated (0.8f, 1.6f));
            juce::ColourGradient metal (juce::Colour (0xffb1a8a0), bezel.getX(), bezel.getY(),
                                        juce::Colour (0xff252222), bezel.getRight(), bezel.getBottom(), false);
            metal.addColour (0.40, juce::Colour (0xff545455));
            metal.addColour (0.68, juce::Colour (0xff26262a));
            g.setGradientFill (metal);
            g.fillEllipse (bezel);
            g.setColour (juce::Colour (0xff160d11));
            g.fillEllipse (lamp.expanded (0.6f));

            const auto die = centre.translated (-0.7f, -0.5f);
            juce::ColourGradient lens (on ? juce::Colour (0xffffe4b0) : juce::Colour (0xff843f43), die.x, die.y,
                                       on ? juce::Colour (0xff8c0c04) : juce::Colour (0xff200911),
                                       die.x + 8.5f, die.y + 2.0f, true);
            lens.addColour (0.32, on ? juce::Colour (0xffff4e1b) : juce::Colour (0xff492024));
            lens.addColour (0.72, on ? juce::Colour (0xffc91404) : juce::Colour (0xff36161e));
            g.setGradientFill (lens);
            g.fillEllipse (lamp);
            if (on)
            {
                bloom (centre, 8.4f, juce::Colour (0x77ff4210));
                bloom (die, 5.7f, juce::Colour (0xffffb44f));
                g.setColour (juce::Colour (0xfffffbe6));
                g.fillEllipse (juce::Rectangle<float> (3.8f, 2.7f).withCentre (die));
            }
            else
            {
                g.setColour (juce::Colour (0x43ffe2da));
                g.fillEllipse (lamp.getX() + 3.7f, lamp.getY() + 2.9f, 5.0f, 2.1f);
            }

            g.setFont (Theme::font (15.0f, true));
            g.setColour (Theme::silk);
            g.drawText ("CLIP", r.withTrimmedLeft (4.0f), juce::Justification::centredLeft, false);

        }

    private:
        float amount = 0.0f;
    };

    RotaryKnob input, output;
    ClipLamp clip;
};

// ============================================================================
// 总线 FX：NOISE → TUBE → CLIPPER → COMP
// ============================================================================
class FxModeDial : public RotaryKnob
{
public:
    explicit FxModeDial (std::initializer_list<ScaleMark> marks)
        : RotaryKnob ("MODE", Theme::amber, {}, 0)
    {
        setKnobDiameter (60);
        setLabelBelow (false);
        setValueOnDemand (true);
        setDragBubbleVisible (false);
        setScale (marks, true);
        getSlider().setRange (0.0, (double) (marks.size() - 1), 1.0);
        getSlider().onRightClick = [] {};
        setDragSensitivity (125.0);
    }

    void setIndex (int i) { getSlider().setValue ((double) i, juce::dontSendNotification); repaint(); }
};

class BusStrip : public juce::Component
{
public:
    BusStrip()
        : noisePower (Theme::amber), drivePower (Theme::amber), clipPower (Theme::amber),
          noiseDial ({ { 0, "WHITE" }, { 1, "PINK" }, { 2, "BROWN" } }),
          driveDial ({ { 0, "TUBE" }, { 1, "TAPE" }, { 2, "DIODE" }, { 3, "CONSOLE" }, { 4, "FOLD" } }),
          noiseLevel ("LEVEL", Theme::amber, " dB", 1),
          tubeDrive ("DRIVE", Theme::amber, " dB", 1),
          clipCeiling ("CEILING", Theme::amber, " dB", 1),
          clipModeSwitch (juce::StringArray { "HARD" }, Theme::amber),
          compPower (Theme::amber),
          compModeDial ({ { 0, "SUB" }, { 1, "DRY" }, { 2, "BOTH" } }),
          compThresh ("THRESH", Theme::amber, " dB", 1),
          compRatio ("RATIO", Theme::amber, ":1", 1),
          compAtk ("ATTACK", Theme::amber, " ms", 0),
          compRel ("RELEASE", Theme::amber, " ms", 0),
          busLpKey (juce::StringArray { "LP" }, Theme::amber),
          busLpFreq ("BUS LP", Theme::amber, " Hz", 0)
    {
        juce::Component* comps[] = { &noisePower, &drivePower, &clipPower, &noiseDial, &driveDial, &noiseLevel, &tubeDrive,
                                     &clipCeiling, &clipModeSwitch,
                                     &compPower, &compModeDial, &compThresh, &compRatio, &compAtk, &compRel,
                                     &busLpKey, &busLpFreq };
        for (auto* c : comps)
            addAndMakeVisible (*c);

        for (auto* k : { &noiseLevel, &tubeDrive, &compThresh, &compRatio, &compAtk, &compRel, &clipCeiling, &busLpFreq })
        {
            k->setLabelBelow (false);
            k->setValueOnDemand (true);
            k->showBubbleOnlyWhileMoving();
        }

        for (auto* k : { &noiseLevel, &tubeDrive, &clipCeiling })
        {
            k->setKnobDiameter (86);
            k->useGripCap();
        }
        for (auto* k : { &compThresh, &compRatio, &compAtk, &compRel, &busLpFreq })
            k->setKnobDiameter (60);

        noiseLevel.setScale ({ { -60, "-60" }, { -45, "-45" }, { -30, "-30" }, { -15, "-15" }, { 0, "0" } });
        tubeDrive.setScale ({ { 0, "0" }, { 6, "6" }, { 12, "12" }, { 18, "18" }, { 24, "24" } });
        clipCeiling.setScale ({ { -6, "-6" }, { -4.5, "-4.5" }, { -3, "-3" }, { -1.5, "-1.5" }, { 0, "0" } });
        compThresh.setScale ({ { -60, "-60" }, { -45, "-45" }, { -30, "-30" }, { -15, "-15" }, { 0, "0" } });
        compRatio.setScale ({ { 0.5, "SOFT" }, { 2, "2" }, { 4, "4" }, { 6, "6" }, { 10, "10" }, { 20, "LIM" } }, true);
        compAtk.setScale ({ { 1, "1" }, { 25, "25" }, { 50, "50" }, { 75, "75" }, { 100, "100" } }, true);
        compAtk.getSlider().setUserDetents ({ 1, 25, 50, 75, 100 });
        compRel.setScale ({ { 20, "20" }, { 125, "125" }, { 250, "250" }, { 375, "375" }, { 500, "500" } }, true);
        compRel.getSlider().setUserDetents ({ 20, 125, 250, 375, 500 });
        const auto milliseconds = [] (float ms) -> juce::String {
            return juce::String (ms, std::abs (ms - std::round (ms)) < 0.01f ? 0 : 1) + " ms";
        };
        compAtk.setDisplayFormatter (milliseconds);
        compRel.setDisplayFormatter (milliseconds);
        busLpFreq.setScale ({ { 30, "30" }, { 2000, "2k" }, { 4000, "4k" }, { 6000, "6k" }, { 8000, "8k" } });

        clipModeSwitch.setComponentID ("fx.hard");
        compRatio.setComponentID ("fx.compRatio");
        compRatio.getSlider().setUserDetents ({ 0.5, 2.0, 4.0, 6.0, 10.0, 20.0 });
        compRatio.setDisplayFormatter ([] (float ratio) -> juce::String {
            if (ratio >= 19.95f) return "LIM (20:1)";
            if (ratio <= 0.55f) return "SOFT (0.5:1)";
            return juce::String (ratio, std::abs (ratio - std::round (ratio)) < 0.01f ? 0 : 1) + ":1";
        });
        noiseLevel.setComponentID ("fx.noiseLevel");
        busLpFreq.setComponentID ("fx.lpFreq");

        noisePower.setComponentID ("fx.noisePower");
        drivePower.setComponentID ("fx.drivePower");
        clipPower.setComponentID ("fx.clipPower");
        compPower.setComponentID ("fx.compPower");
        busLpKey.setComponentID ("fx.lpKey");
        compModeDial.setComponentID ("fx.compMode");
        compModeDial.setLabelVisible (false);
        compAtk.setComponentID ("fx.attack");
        compRel.setComponentID ("fx.release");
        noiseDial.setComponentID ("fx.noiseDial");
        driveDial.setComponentID ("fx.driveDial");
        drivePower.onToggle = [this] (bool, bool) { repaint(); };
        clipPower.onToggle = [this] (bool, bool) { repaint(); };

        compPower.onToggle = [this] (bool, bool) { repaint(); };
        busLpFreq.setLabelBelow (false);
        busLpFreq.setLabelVisible (false);
    }

    void bind (juce::AudioProcessorValueTreeState& apvts)
    {
        drivePower.bind (apvts, "driveEnabled");
        clipPower.bind (apvts, "clipEnabled");
        if (auto* p = apvts.getParameter ("noiseMode"))
            noiseChoice = std::make_unique<juce::ParameterAttachment> (*p, [this] (float value) {
                noiseIndex = juce::roundToInt (value);
                noiseDial.setIndex (juce::jmax (0, noiseIndex - 1));
                refreshNoisePower();
            });
        if (auto* p = apvts.getParameter ("noiseEnabled"))
            noiseGate = std::make_unique<juce::ParameterAttachment> (*p, [this] (float value) {
                noiseGateOn = value >= 0.5f;
                refreshNoisePower();
            });
        if (auto* p = apvts.getParameter ("driveMode"))
            driveChoice = std::make_unique<juce::ParameterAttachment> (*p, [this] (float value) {
                driveDial.setIndex (juce::roundToInt (value));
            });
        if (noiseChoice && noiseGate)
        {
            noiseGate->sendInitialUpdate();
            noiseChoice->sendInitialUpdate();
            noisePower.onRequest = [this] (bool up) {
                if (up && noiseIndex == 0) noiseChoice->setValueAsCompleteGesture (1.0f);
                noiseGate->setValueAsCompleteGesture (up ? 1.0f : 0.0f);
            };
            noiseDial.onValueChanged = [this] (float index) {
                if (noiseIndex == 0) noiseGate->setValueAsCompleteGesture (0.0f);
                noiseChoice->setValueAsCompleteGesture (index + 1.0f);
            };
        }
        if (driveChoice)
        {
            driveChoice->sendInitialUpdate();
            driveDial.onValueChanged = [this] (float index) { driveChoice->setValueAsCompleteGesture (index); };
        }
        noiseLevel.bind (apvts, "noiseLevel");
        tubeDrive.bind (apvts, "harmDrive");
        clipCeiling.bind (apvts, "ceiling");
        clipModeSwitch.bind (apvts, "clipMode");

        compPower.bind (apvts, "compOn");
        compModeDial.bind (apvts, "compMode");
        compThresh.bind (apvts, "compThresh");
        compRatio.bind (apvts, "compRatio");
        compAtk.bind (apvts, "compAttack");
        compRel.bind (apvts, "compRelease");

        busLpKey.bind (apvts, "masterLPOn");
        busLpFreq.bind (apvts, "masterLPHZ");

    }

    void setCompGrDb (float grDb)
    {
        if (std::abs (currentGrDb - grDb) > 0.05f)
        {
            currentGrDb = grDb;
            repaint (compRect);
        }
    }

    void resized() override
    {
        auto b = getLocalBounds();
        headerRect = b.removeFromTop (34);

        constexpr int laneWidth = 147;
        noiseRect = b.removeFromLeft (laneWidth);
        tubeRect  = b.removeFromLeft (laneWidth);
        clipRect  = b.removeFromRight (laneWidth);
        compRect  = b;

        auto alignLane = [] (juce::Rectangle<int> lane, PowerPill& power, RotaryKnob& knob)
        {
            const int cx = lane.getCentreX();
            power.setBounds (cx - 34, 55, 68, 52);
            knob.setBounds (cx - 67, 107, 134, 118);
        };
        alignLane (noiseRect, noisePower, noiseLevel);
        alignLane (tubeRect, drivePower, tubeDrive);
        alignLane (clipRect, clipPower, clipCeiling);
        constexpr int trimRowY = 226, trimRowHeight = 105, keySize = 44;
        noiseDial.setBounds (noiseRect.getX(), trimRowY, laneWidth, trimRowHeight);
        driveDial.setBounds (tubeRect.getX(), trimRowY, laneWidth, trimRowHeight);
        const int keyY = trimRowY + noiseDial.getSlider().getBounds().getCentreY() - keySize / 2;
        clipModeSwitch.setBounds (clipRect.getCentreX() - keySize / 2, keyY, keySize, keySize);
        {
            const int x = compRect.getX(), w = compRect.getWidth();
            compPower.setBounds (x + 19, 55, 68, 52);
            meterRect = { x + 108, 41, w - 127, 91 };

            const int cell = (w - 38) / 4;
            const int bankX = x + (w - cell * 4) / 2;
            const auto placeKnob = [&] (RotaryKnob& knob, int col) {
                knob.setBounds (bankX + cell * col, 141, cell, 92);
            };
            placeKnob (compThresh, 0);
            placeKnob (compRatio, 1);
            placeKnob (compAtk, 2);
            placeKnob (compRel, 3);

            const int modeX = compRatio.getBounds().getCentreX();
            compModeDial.setBounds (modeX - 63, trimRowY, 126, trimRowHeight);
            busLpKey.setBounds (compAtk.getBounds().getCentreX() - keySize / 2, keyY, keySize, keySize);
            busLpFreq.setBounds (compRel.getBounds().getCentreX() - 56, trimRowY, 113, trimRowHeight);
        }
    }

    void paint (juce::Graphics& g) override
    {
        panelDetail::drawSectionHeader (g, headerRect, "BUS FX", true, true);

        auto section = [&] (juce::Rectangle<int> r, const juce::String& title, bool active, bool divider = true)
        {
            if (divider)
            {
                g.setColour (Theme::silk.withAlpha (panelDetail::focusedRuleAlpha));
                g.fillRect (r.getX(), r.getY() + 8, panelDetail::sectionRuleThickness, r.getHeight() - 20);
            }
            if (title.isNotEmpty())
                drawSilkText (g, title, r.removeFromTop (27), 18.0f,
                              active ? Theme::silk : Theme::silkDim, juce::Justification::centred);
        };

        section (noiseRect, "NOISE", noisePower.getState(), false);
        section (tubeRect, "DRIVE", drivePower.getState());
        section (clipRect, "CLIPPER", clipPower.getState());
        section (compRect, {}, false);

        panelDetail::drawToggleLabel (g, compPower.getBounds(), "COMP");
        const int modeAxisY = compModeDial.getY() + compModeDial.getSlider().getBounds().getCentreY();
        const auto modeLabel = juce::Rectangle<int> (72, 22)
                                   .withCentre ({ compThresh.getBounds().getCentreX(), modeAxisY });
        drawSilkText (g, "MODE", modeLabel, 17.0f, Theme::silk);
        drawGrMeter (g);
    }

private:
    void refreshNoisePower()
    {
        noisePower.setState (noiseGateOn && noiseIndex > 0);
        repaint();
    }

    void drawGrMeter (juce::Graphics& g)
    {
        if (meterRect.isEmpty()) return;
        const auto rim = meterRect.toFloat();
        for (int depth = 3; depth > 0; --depth)
        {
            g.setColour (juce::Colours::black.withAlpha (0.20f));
            g.fillRoundedRectangle (rim.translated (0.9f, 1.25f + (float) depth).expanded ((float) depth * 0.45f), 21.0f);
        }
        juce::ColourGradient frame (juce::Colour (0xff686b67), rim.getX(), rim.getY(),
                                    juce::Colour (0xff121413), rim.getX(), rim.getBottom(), false);
        frame.addColour (0.20, juce::Colour (0xff3b3e3c));
        frame.addColour (0.67, juce::Colour (0xff1d1f1e));
        g.setGradientFill (frame);
        g.fillRoundedRectangle (rim, 20.0f);
        g.setColour (juce::Colour (0xff090b0c));
        g.fillRoundedRectangle (rim.reduced (1.5f, 1.7f), 18.0f);
        g.setColour (juce::Colour (0x77656960));
        g.drawRoundedRectangle (rim.reduced (3.6f, 3.8f), 16.0f, 0.8f);

        const auto face = rim.reduced (5.4f, 5.2f);
        juce::Path lens;
        lens.addRoundedRectangle (face, 15.0f);
        juce::Graphics::ScopedSaveState save (g);
        g.reduceClipRegion (lens);

        // The cream printed card is lit from inside the meter, behind the needle.
        const auto bulb = juce::Point<float> (face.getCentreX() - 12.0f, face.getBottom() + 5.0f);
        juce::ColourGradient paper (juce::Colour (0xffecd29c), bulb.x, bulb.y,
                                    juce::Colour (0xff927754), bulb.x + face.getWidth() * 0.59f, bulb.y, true);
        paper.addColour (0.32, juce::Colour (0xffe4c794));
        paper.addColour (0.70, juce::Colour (0xffc2a379));
        g.setGradientFill (paper);
        g.fillRect (face);
        const auto colourWash = juce::Colour (0x2bfff3d0);
        g.setGradientFill (juce::ColourGradient (colourWash, face.getCentreX(), face.getCentreY(),
                                                 colourWash.withAlpha (0.0f), face.getCentreX(), face.getY(), true));
        g.fillRect (face);
        // A fixed translucent fibre tile is shared by every meter reading.
        static const auto fibres = []
        {
            juce::Image tile (juce::Image::ARGB, 128, 128, true, juce::SoftwareImageType());
            juce::Image::BitmapData pixels (tile, juce::Image::BitmapData::writeOnly);
            juce::Random grain (601);
            for (int y = 0; y < pixels.height; ++y)
                for (int x = 0; x < pixels.width; ++x)
                {
                    const int n = grain.nextInt (23) - 11;
                    pixels.setPixelColour (x, y, (n < 0 ? juce::Colour (0xff483220) : juce::Colour (0xfffff4d6))
                                                       .withAlpha ((juce::uint8) std::abs (n)));
                }
            return tile;
        }();
        g.setTiledImageFill (fibres, meterRect.getX(), meterRect.getY(), 1.0f);
        g.fillRect (face);
        // The upper return of the housing shades the paper behind the glass.
        juce::ColourGradient reveal (juce::Colour (0xb2162025), face.getX(), face.getY(),
                                     juce::Colour (0x00162025), face.getX(), face.getY() + 7.5f, false);
        reveal.addColour (0.33, juce::Colour (0x54192225));
        g.setGradientFill (reveal);
        g.fillRect (face);

        // Derive the circle from the available chord and its sagitta. The spindle
        // lies below the aperture; the digits, needle and shroud share its centre.
        const float halfSpan = face.getWidth() * 0.40f;
        const float crownY = face.getY() + 25.0f;
        const float sag = face.getBottom() - 28.0f - crownY;
        const float radius = (halfSpan * halfSpan + sag * sag) / (2.0f * sag);
        const float sweep = std::asin (halfSpan / radius);
        const juce::Point<float> pivot { face.getCentreX(), crownY + radius };
        const auto axisAt = [] (float theta) -> juce::Point<float> { return { std::sin (theta), -std::cos (theta) }; };
        const auto scalePoint = [&] (float theta, float inset) { return pivot + axisAt (theta) * (radius - inset); };
        const auto angleOf = [sweep] (float amount) { return sweep * (amount / 10.0f - 1.0f); };
        const auto printArc = [&] (int first, int last, juce::Colour ink) {
            juce::Path line;
            for (int i = first; i <= last; ++i)
            {
                const auto p = scalePoint (angleOf ((float) i * 0.25f), 0.0f);
                if (i == first) line.startNewSubPath (p); else line.lineTo (p);
            }
            g.setColour (ink);
            g.strokePath (line, juce::PathStrokeType (1.8f, juce::PathStrokeType::curved));
        };
        printArc (0, 64, juce::Colour (0xff382a21));
        printArc (64, 80, juce::Colour (0xff8a3129));
        for (int i = 0; i <= 20; ++i)
        {
            const float theta = angleOf ((float) i);
            const bool major = (i % 4 == 0);
            const auto ink = juce::Colour (i >= 16 ? 0xff73291e : 0xff372820);
            g.setColour (ink.withAlpha (major ? 1.0f : 0.63f));
            g.drawLine ({ scalePoint (theta, major ? -6.0f : -3.5f), scalePoint (theta, 0.4f) }, major ? 1.35f : 0.8f);
            if (major)
            {
                const auto p = scalePoint (theta, -12.5f);
                g.setColour (ink);
                g.setFont (Theme::font (10.5f, true, false));
                g.drawText (juce::String (i), juce::Rectangle<float> (20.0f, 12.0f).withCentre (p),
                            juce::Justification::centred);
            }
        }
        const float gr = juce::jlimit (0.0f, 20.0f, -currentGrDb);
        const auto axis = axisAt (angleOf (gr));
        const juce::Point<float> across { -axis.y, axis.x };
        const float needleLength = radius + 1.2f;
        const auto tip = pivot + axis * needleLength;
        const juce::Point<float> shadowOffset { 1.3f, 1.0f };
        g.setColour (juce::Colour (0x561b0c06));
        g.drawLine ({ pivot + shadowOffset, tip + shadowOffset }, 2.2f);
        juce::Path needle;
        const auto shoulder = tip - axis * 2.2f;
        needle.addQuadrilateral ((pivot - across * 1.35f).x, (pivot - across * 1.35f).y,
                                 (pivot + across * 1.35f).x, (pivot + across * 1.35f).y,
                                 (shoulder + across * 0.48f).x, (shoulder + across * 0.48f).y,
                                 (shoulder - across * 0.48f).x, (shoulder - across * 0.48f).y);
        needle.addTriangle ((shoulder - across * 0.48f).x, (shoulder - across * 0.48f).y,
                            (shoulder + across * 0.48f).x, (shoulder + across * 0.48f).y, tip.x, tip.y);
        g.setColour (juce::Colour (0xff862b24));
        g.fillPath (needle);
        g.setColour (juce::Colour (0x89eb7b57));
        g.drawLine ({ pivot - across * 0.58f, shoulder - across * 0.23f }, 0.55f);

        // A concentric lower shroud hides the spindle and exposes the same
        // length of the blade at both ends and in the middle of its travel.
        const float shroudRadius = needleLength - 24.0f;
        juce::Path shroud;
        const float baseY = pivot.y - shroudRadius;
        for (int i = 0; i <= 96; ++i)
        {
            const float bladeX = face.getX() + (float) i / 96.0f * face.getWidth();
            const float dx = bladeX - pivot.x;
            const float edgeY = pivot.y - std::sqrt (juce::jmax (0.0f, shroudRadius * shroudRadius - dx * dx));
            const float y = juce::jmin (face.getBottom() + 1.0f, edgeY);
            if (i == 0) shroud.startNewSubPath (bladeX, y); else shroud.lineTo (bladeX, y);
        }
        shroud.lineTo (face.getRight(), face.getBottom() + 2.0f);
        shroud.lineTo (face.getX(), face.getBottom() + 2.0f);
        shroud.closeSubPath();
        g.setGradientFill (juce::ColourGradient (juce::Colour (0xff312a23), face.getCentreX(), baseY,
                                                 juce::Colour (0xff131412), face.getCentreX(), face.getBottom(), false));
        g.fillPath (shroud);
        g.setColour (juce::Colour (0x6f63513a));
        g.strokePath (shroud, juce::PathStrokeType (0.7f));
        const auto legend = face.withTrimmedTop (face.getHeight() - 24.0f).withHeight (13.0f);
        g.setColour (juce::Colour (0xffcbb381));
        g.setFont (Theme::font (12.5f, true, false));
        g.drawText ("GR   dB", legend, juce::Justification::centred);

        g.setGradientFill (juce::ColourGradient (juce::Colour (0x59151818), face.getCentreX(), face.getY(),
                                                 juce::Colours::transparentBlack, face.getCentreX(), face.getY() + 16.0f, false));
        g.fillRect (face);
        // The lower curved glass reflects the studio strip across the shroud.
        // Its footprint is fixed to the aperture at every needle position.
        const auto glassPoint = [&face] (float u, float v) {
            return juce::Point<float> { face.getX() + u * face.getWidth(), face.getY() + v * face.getHeight() };
        };
        juce::Path reflection;
        reflection.startNewSubPath (glassPoint (0.31f, 1.04f));
        reflection.cubicTo (glassPoint (0.53f, 0.87f), glassPoint (0.81f, 0.88f), glassPoint (1.02f, 0.42f));
        reflection.lineTo (glassPoint (1.02f, 0.59f));
        reflection.cubicTo (glassPoint (0.85f, 0.91f), glassPoint (0.66f, 0.96f), glassPoint (0.44f, 1.04f));
        reflection.closeSubPath();
        const auto sheen = glassPoint (0.74f, 0.84f);
        juce::ColourGradient reflectedStrip (juce::Colour (0x0bb6c8d1), sheen.x, sheen.y,
                                             juce::Colour (0x00b6c8d1), sheen.x + face.getWidth() * 0.34f, sheen.y, true);
        g.setGradientFill (reflectedStrip);
        for (float offset : { -1.5f, -0.5f, 0.5f, 1.5f })
            g.fillPath (reflection, juce::AffineTransform::translation (0.0f, offset));

        // A grazing reflection follows the bevel and fades into the glass.
        const auto glint = face.reduced (2.1f, 1.4f);
        g.setGradientFill (juce::ColourGradient (juce::Colour (0x60f9e8c9), glint.getX(), glint.getY(),
                                                 juce::Colour (0x00f9e8c9), glint.getX() + 110.0f, glint.getY() + 19.0f, false));
        g.drawRoundedRectangle (glint, 13.5f, 0.9f);
        g.setGradientFill (juce::ColourGradient (juce::Colour (0x00151817), face.getX(), face.getBottom() - 5.0f,
                                                 juce::Colour (0x38cec6b2), face.getX(), face.getBottom(), false));
        g.fillRect (face.withTrimmedTop (face.getHeight() - 5.0f));
        g.setColour (juce::Colour (0x990f1010));
        g.drawRoundedRectangle (face.reduced (0.55f), 14.5f, 1.4f);
    }

    juce::Rectangle<int> headerRect, noiseRect, tubeRect, clipRect, compRect, meterRect;

    PowerPill noisePower, drivePower, clipPower;
    FxModeDial noiseDial, driveDial;
    RotaryKnob noiseLevel, tubeDrive;
    RotaryKnob clipCeiling;
    SegmentedSwitch clipModeSwitch;

    PowerPill compPower;
    FxModeDial compModeDial;
    RotaryKnob compThresh, compRatio, compAtk, compRel;

    SegmentedSwitch busLpKey;
    RotaryKnob busLpFreq;

    int noiseIndex = 0;
    bool noiseGateOn = true;
    std::unique_ptr<juce::ParameterAttachment> noiseGate, noiseChoice, driveChoice;
    float currentGrDb = 0.0f;
};

} // namespace subui
