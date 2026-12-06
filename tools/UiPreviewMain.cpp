#include <JuceHeader.h>
#include "../Source/PluginProcessor.h"
#include "../Source/PluginEditor.h"

#include <atomic>
#include <cmath>

namespace
{

juce::Component* findByComponentID (juce::Component& root, const juce::String& id)
{
    if (root.getComponentID() == id)
        return &root;

    for (int i = 0; i < root.getNumChildComponents(); ++i)
        if (auto* found = findByComponentID (*root.getChildComponent (i), id))
            return found;

    return nullptr;
}

void syntheticClick (juce::Component* c)
{
    if (c == nullptr) return;
    const auto pos = c->getLocalBounds().getCentre().toFloat();
    const auto now = juce::Time::getCurrentTime();
    juce::MouseEvent e (juce::Desktop::getInstance().getMainMouseSource(),
                        pos, juce::ModifierKeys (juce::ModifierKeys::leftButtonModifier), 1.0f, 0.0f, 0.0f, 0.0f, 0.0f,
                        c, c, now, pos, now, 1, false);
    c->mouseDown (e);
    c->mouseUp (e);
}

void syntheticMouse (juce::Component* c, juce::Point<float> pos, bool down, bool drag)
{
    if (c == nullptr) return;
    const auto now = juce::Time::getCurrentTime();
    juce::MouseEvent e (juce::Desktop::getInstance().getMainMouseSource(),
                        pos, juce::ModifierKeys (down || drag ? juce::ModifierKeys::leftButtonModifier : 0), 1.0f, 0.0f, 0.0f, 0.0f, 0.0f,
                        c, c, now, pos, now, 1, drag);
    if (down)
        c->mouseDown (e);
    else if (drag)
        c->mouseDrag (e);
    else
        c->mouseUp (e);
}

void syntheticLever (juce::Component* c, float deltaY)
{
    const auto centre = c->getLocalBounds().getCentre().toFloat();
    syntheticMouse (c, centre, true, false);
    syntheticMouse (c, centre.translated (0.0f, deltaY), false, true);
    syntheticMouse (c, centre.translated (0.0f, deltaY), false, false);
}

// 布局 / 点击区自检：不依赖人眼看截图，直接量每个控件的屏幕尺寸与面板切换副作用
juce::String runLayoutAudit (juce::Component& content, SubadderAudioEditor& editor,
                             SubadderAudioProcessor& proc, float scale)
{
    juce::StringArray out;
    bool ok = true;

    auto check = [&] (bool cond, const juce::String& what)
    {
        out.add ((cond ? "ok    " : "FAIL  ") + what);
        if (! cond) ok = false;
    };

    check (std::abs ((float) content.getWidth() - 1100.0f * scale) <= 2.0f,
           "editor width " + juce::String (content.getWidth()) + " @ " + juce::String (scale));
    check (std::abs ((float) content.getHeight() - 680.0f * scale) <= 2.0f,
           "editor height " + juce::String (content.getHeight()) + " @ " + juce::String (scale));

    struct Target { const char* id; float w; float h; };
    static const Target targets[] = {
        { "sub1.power", 56, 30 }, { "sub1.solo", 56, 30 }, { "sub1.freq", 184, 196 },
        { "sub1.snap", 44, 39 }, { "sub1.level", 80, 96 },
        { "sub1.eq", 104, 30 },
        { "sub2.power", 56, 30 }, { "sub2.solo", 56, 30 }, { "sub2.oct", 126, 139 },
        { "sub2.shift", 92, 104 }, { "sub2.level", 80, 96 },
        { "sub2.eq", 104, 30 },
        { "right.input", 110, 110 }, { "right.output", 110, 110 },
        { "top.preset.prev", 32, 34 }, { "top.preset", 208, 34 }, { "top.preset.next", 32, 34 },
        { "top.fx", 76, 34 }, { "top.menu", 76, 34 }
    };

    for (const auto& t : targets)
    {
        auto* c = findByComponentID (content, t.id);
        if (c == nullptr)
        {
            check (false, juce::String ("missing ") + t.id);
            continue;
        }

        const auto b = c->getScreenBounds();
        const bool bigEnough = (float) b.getWidth()  >= t.w * scale - 2.0f
                            && (float) b.getHeight() >= t.h * scale - 2.0f;
        check (bigEnough, juce::String (t.id) + " hit area " + juce::String (b.getWidth())
                              + "x" + juce::String (b.getHeight()));
    }

    auto* s1 = findByComponentID (content, "sub1.card");
    auto* s2 = findByComponentID (content, "sub2.card");
    auto* spec = findByComponentID (content, "lower.spectrum");
    auto* eq1 = findByComponentID (content, "lower.eq1");
    auto* eq2 = findByComponentID (content, "lower.eq2");
    auto* bus = findByComponentID (content, "lower.bus");
    auto* meters = findByComponentID (content, "window.meters");
    auto* back = findByComponentID (content, "lower.back");

    check (s1 != nullptr && s2 != nullptr && spec != nullptr && eq1 != nullptr
           && eq2 != nullptr && bus != nullptr && meters != nullptr,
           "main components exist");

    if (s1 != nullptr && s2 != nullptr && spec != nullptr && meters != nullptr
        && eq1 != nullptr && eq2 != nullptr && bus != nullptr)
    {
        check (spec->getBottom() <= s1->getY(), "meter window stays above cards");
        check (meters->getBottom() <= s1->getY(), "IN/OUT meters stay above cards");
        check (s1->getY() == s2->getY(), "SUB1/SUB2 aligned");
        const auto* sub1On = findByComponentID (*s1, "sub1.power");
        const auto* sub1Solo = findByComponentID (*s1, "sub1.solo");
        const auto* sub2On = findByComponentID (*s2, "sub2.power");
        const auto* sub2Solo = findByComponentID (*s2, "sub2.solo");
        check (sub1On != nullptr && sub1Solo != nullptr && sub2On != nullptr && sub2Solo != nullptr,
               "SUB lever pairs exist");
        if (sub1On != nullptr && sub1Solo != nullptr && sub2On != nullptr && sub2Solo != nullptr)
        {
            check (sub1Solo->getX() - sub1On->getX() == 106,
                   "SUB1 lever spacing stays at 106 px");
            check (sub2On->getBounds().getCentreX() + 2 == 63
                       && sub2Solo->getX() - sub2On->getX() == 103,
                   "SUB2 lever centres match the reference layout");
        }
        check (eq1->getBounds() == spec->getBounds() && eq2->getBounds() == spec->getBounds(),
               "EQ shares spectrum window");
        check (bus->getBounds() == (s1->getBounds().getUnion (s2->getBounds())),
               "FX spans both SUB panels");
        check (meters->getBounds().getX() > spec->getBounds().getRight(), "meters sit right of plot");
    }

    auto focus = [&] {
        if (auto* p = proc.apvts.getParameter ("editFocus"))
            return (int) std::lround (p->convertFrom0to1 (p->getValue()));
        return -1;
    };

    auto rawOn = [&] (const char* id) {
        if (auto* p = proc.apvts.getRawParameterValue (id))
            return p->load() > 0.5f;
        return false;
    };

    auto rawValue = [&] (const char* id) {
        if (auto* p = proc.apvts.getRawParameterValue (id))
            return p->load();
        return -1.0f;
    };

    if (auto* note = dynamic_cast<subui::SegmentedSwitch*> (findByComponentID (content, "sub1.snap")))
    {
        auto* param = proc.apvts.getParameter ("v1_snap");
        const auto before = param->getValue();
        param->setValueNotifyingHost (0.0f);
        syntheticClick (note);
        check (rawValue ("v1_snap") == 1.0f && note->getSelectedIndex() == 1, "NOTE pressed selects note mode");
        syntheticClick (note);
        check (rawValue ("v1_snap") == 0.0f && note->getSelectedIndex() == 0, "NOTE released selects frequency mode");
        param->setValueNotifyingHost (before);
    }
    else check (false, "SUB1 single NOTE key exists");

    subui::ValueBubble* bubble = nullptr;
    for (auto* child : editor.getChildren())
        if (auto* candidate = dynamic_cast<subui::ValueBubble*> (child))
            bubble = candidate;

    for (const auto* id : { "sub1.freq", "sub2.shift", "sub1.level" })
    {
        auto* knob = dynamic_cast<subui::RotaryKnob*> (findByComponentID (content, id));
        if (knob == nullptr || bubble == nullptr)
        {
            check (false, juce::String (id) + " drag bubble audit targets exist");
            continue;
        }
        auto& slider = knob->getSlider();
        const auto original = slider.getValue();
        const auto start = slider.getLocalBounds().getCentre().toFloat();
        const auto end = start.translated (0.0f, -10.0f);
        syntheticMouse (&slider, start, true, false);
        syntheticMouse (&slider, end, false, true);
        const bool showBubble = juce::String (id) == "sub1.level";
        check (bubble->isVisible() == showBubble && slider.getValue() != original,
               juce::String (id) + (showBubble ? " drag shows value bubble" : " drag updates value without bubble"));
        syntheticMouse (&slider, end, false, false);
        slider.setValue (original);
    }

    for (auto [id, param] : { std::pair { "sub1.power", "v1_enabled" }, std::pair { "sub2.power", "v2_enabled" } })
    {
        auto* lever = findByComponentID (content, id);
        if (lever == nullptr) continue;
        const bool original = rawOn (param);
        const float direction = original ? 9.0f : -9.0f;
        syntheticClick (lever);
        syntheticLever (lever, direction / 4.0f);
        check (rawOn (param) == original, juce::String (id) + " ignores click and small jitter");
        syntheticLever (lever, direction);
        check (rawOn (param) != original, juce::String (id) + " follows drag direction");
        syntheticLever (lever, -direction);
        check (rawOn (param) == original, juce::String (id) + " opposite drag restores state");
    }

    if (auto* s1btn = findByComponentID (content, "sub1.solo"))
    {
        if (auto* s2btn = findByComponentID (content, "sub2.solo"))
        {
            syntheticLever (s2btn, -9.0f);
            check (rawOn ("solo2") && ! rawOn ("solo1"), "SUB2 solo lever isolates solo2");
            syntheticLever (s1btn, -9.0f);
            check (rawOn ("solo1") && ! rawOn ("solo2"), "SUB1 solo lever isolates solo1");
            syntheticLever (s1btn, 9.0f);
            check (! rawOn ("solo1") && ! rawOn ("solo2"), "drag solo down clears both");
        }
    }

    if (auto* eqBtn = dynamic_cast<juce::Button*> (findByComponentID (content, "sub1.eq")))
    {
        eqBtn->onClick();
        check (eq1 != nullptr && eq1->isVisible() && spec != nullptr && ! spec->hitTest (spec->getWidth() / 2, spec->getHeight() / 2),
               "SUB1 EQ button opens lower EQ");
        eqBtn->onClick();
        check (spec != nullptr && spec->isVisible(), "SUB1 EQ button returns to spectrum");
    }

    if (auto* eq2Btn = dynamic_cast<juce::Button*> (findByComponentID (content, "sub2.eq")))
    {
        eq2Btn->onClick();
        check (eq2 != nullptr && eq2->isVisible() && focus() == 1,
               "SUB2 EQ button opens lower EQ and focuses SUB2");
        eq2Btn->onClick();
        check (spec != nullptr && spec->isVisible(), "SUB2 EQ button returns to spectrum");
    }

    if (auto* busBtn = dynamic_cast<juce::Button*> (findByComponentID (content, "top.fx")))
    {
        busBtn->onClick();
        check (bus != nullptr && bus->isVisible() && s1 != nullptr && ! s1->isVisible()
               && s2 != nullptr && ! s2->isVisible() && spec != nullptr && spec->isVisible(),
               "FX key replaces cards and keeps spectrum visible");
        busBtn->onClick();
        check (bus != nullptr && ! bus->isVisible() && s1 != nullptr && s1->isVisible()
               && s2 != nullptr && s2->isVisible(), "FX key restores both SUB cards");
    }

    // Exercise physical drum travel, host gesture boundaries and automation without a DAW.
    if (auto* oct = dynamic_cast<subui::OctaveSelector*> (findByComponentID (content, "sub2.oct")))
    {
        struct Listener : juce::AudioProcessorParameter::Listener
        {
            int begins = 0, ends = 0, writes = 0;
            bool discrete = true;
            void parameterValueChanged (int, float v) override
            { ++writes; discrete = discrete && std::abs (v * 2.0f - std::round (v * 2.0f)) < 0.001f; }
            void parameterGestureChanged (int, bool start) override { if (start) ++begins; else ++ends; }
        } listener;
        auto* param = proc.apvts.getParameter ("v2_oct");
        param->addListener (&listener);
        auto external = [&] (float v) { param->setValueNotifyingHost (param->convertTo0to1 (v)); };
        auto centre = oct->getLocalBounds().getCentre().toFloat();
        const float step = (float) oct->getHeight() / 3.0f;
        auto drag = [&] (float pixels)
        {
            syntheticMouse (oct, centre, true, false);
            syntheticMouse (oct, centre.translated (0.0f, pixels), false, true);
            syntheticMouse (oct, centre.translated (0.0f, pixels), false, false);
        };
        external (0.0f);
        int before = listener.writes;
        drag (3.0f);
        check (listener.writes == before && oct->getSelectedRow() == 1, "octave jitter does not write or jump");
        drag (step);
        check (rawValue ("v2_oct") == 2.0f && oct->getSelectedRow() == 0, "octave drag down selects Same (2)");
        drag (-step);
        check (rawValue ("v2_oct") == 0.0f, "octave drag up selects -1 (0)");
        drag (-step);
        check (rawValue ("v2_oct") == 1.0f, "octave drag up selects -2 (1)");
        before = listener.writes;
        drag (-step * 4.0f);
        check (listener.writes == before, "octave lower end stops without repeated writes");
        check (listener.begins == 5 && listener.ends == 5 && listener.discrete,
               "octave drag gestures balanced; every pitch write discrete");
        auto wheel = [&] (float delta)
        {
            juce::MouseWheelDetails w {}; w.deltaY = delta;
            const auto now = juce::Time::getCurrentTime();
            juce::MouseEvent e (juce::Desktop::getInstance().getMainMouseSource(), centre, juce::ModifierKeys(),
                               1.0f, 0.0f, 0.0f, 0.0f, 0.0f, oct, oct, now, centre, now, 1, false);
            oct->mouseWheelMove (e, w);
        };
        constexpr float windowsNotch = 120.0f / 512.0f;
        wheel (windowsNotch); check (rawValue ("v2_oct") == 0.0f, "one native wheel notch selects -1 (0)");
        wheel (windowsNotch); check (rawValue ("v2_oct") == 2.0f, "second native wheel notch selects Same (2)");
        before = listener.writes;
        wheel (0.1f); check (listener.writes == before, "octave wheel upper end does not wrap");
        wheel (-0.1f); check (rawValue ("v2_oct") == 0.0f, "octave wheel reverses immediately at end");
        const int focusBefore = focus(), gesturesBefore = listener.begins;
        before = listener.writes;
        external (1.0f);
        check (oct->getSelectedRow() == 2 && listener.writes == before + 1
               && listener.begins == gesturesBefore && focus() == focusBefore,
               "external octave automation syncs display without echo or focus change");
        external (0.0f);
        syntheticMouse (oct, centre.translated (0.0f, -step), true, false);
        syntheticMouse (oct, centre.translated (0.0f, -step), false, false);
        check (rawValue ("v2_oct") == 2.0f && listener.begins == listener.ends,
               "octave adjacent number click uses complete gesture");
        external (0.0f);
        param->removeListener (&listener);
    }
    // 点启停不能改编辑焦点
    if (auto* pwr = findByComponentID (content, "sub1.power"))
    {
        const int fBefore = focus();
        const float direction = rawOn ("v1_enabled") ? 9.0f : -9.0f;
        syntheticLever (pwr, direction);
        check (focus() == fBefore, "power drag keeps edit focus");
        syntheticLever (pwr, -direction);
    }

    check (findByComponentID (content, "sub1.gate") == nullptr, "SUB1 GATE control absent");
    check (findByComponentID (content, "sub2.width") == nullptr, "SUB2 WIDTH control absent");

    // 外部开关变化不能抢编辑焦点
    editor.showLowerPanel (2);
    const int focusBeforeExternal = focus();
    if (auto* p = proc.apvts.getParameter ("v1_enabled"))
    {
        p->setValueNotifyingHost (p->convertTo0to1 (0.0f));
        check (focus() == focusBeforeExternal,
               "external power change keeps edit focus");
        p->setValueNotifyingHost (p->convertTo0to1 (1.0f));
    }

    if (auto* p = proc.apvts.getParameter ("v2_oct"))
    {
        p->setValueNotifyingHost (p->convertTo0to1 (2.0f));
        check (focus() == focusBeforeExternal,
               "external octave change keeps edit focus");
        p->setValueNotifyingHost (p->convertTo0to1 (0.0f));
    }

    editor.showLowerPanel (0);

    editor.showLowerPanel (1);
    check (s1 != nullptr && s1->isVisible() && s2 != nullptr && s2->isVisible(),
           "cards visible with SUB1 EQ open");
    check (spec != nullptr && ! spec->hitTest (spec->getWidth() / 2, spec->getHeight() / 2), "fading spectrum stops accepting input with SUB1 EQ open");
    check (eq1 != nullptr && eq1->isVisible() && back == nullptr,
           "SUB1 EQ opens without a separate return key");
    check (focus() == 0, "focus = SUB1 when opening SUB1 EQ");

    editor.showLowerPanel (2);
    check (eq2 != nullptr && eq2->isVisible() && s1 != nullptr && s1->isVisible(),
           "SUB2 EQ open keeps cards");
    check (focus() == 1, "focus = SUB2 when opening SUB2 EQ");

    editor.showLowerPanel (3);
    check (bus != nullptr && bus->isVisible() && s1 != nullptr && ! s1->isVisible()
           && s2 != nullptr && ! s2->isVisible(), "bus FX replaces cards");
    check (spec != nullptr && spec->isVisible() && meters != nullptr && meters->isVisible()
           && back == nullptr, "spectrum and meters stay visible with bus FX");

    for (auto [id, param] : { std::pair { "fx.drivePower", "driveEnabled" }, std::pair { "fx.clipPower", "clipEnabled" },
                              std::pair { "fx.compPower", "compOn" } })
    {
        auto* lever = findByComponentID (content, id);
        const bool original = rawOn (param);
        const float direction = original ? 9.0f : -9.0f;
        if (lever == nullptr) { check (false, juce::String (id) + " missing"); continue; }
        syntheticClick (lever);
        const bool ignoresClick = rawOn (param) == original;
        syntheticLever (lever, direction);
        const bool changes = rawOn (param) != original;
        syntheticLever (lever, direction);
        const bool stays = rawOn (param) != original;
        syntheticLever (lever, -direction);
        check (ignoresClick && changes && stays && rawOn (param) == original,
               juce::String (id) + " honors position and ignores clicks");
    }

    auto setFxParam = [&] (const char* id, float value) {
        auto* p = proc.apvts.getParameter (id);
        p->setValueNotifyingHost (p->convertTo0to1 (value));
    };
    auto dialToEnd = [&] (const char* id) {
        auto* dial = findByComponentID (content, id);
        auto* slider = dial != nullptr ? dial->getChildComponent (0) : nullptr;
        if (slider == nullptr) return false;
        syntheticLever (slider, -150.0f);
        return true;
    };
    if (auto* lever = findByComponentID (content, "fx.noisePower"))
    {
        const float initialMode = rawValue ("noiseMode"), initialGate = rawValue ("noiseEnabled");
        setFxParam ("noiseMode", 0.0f);
        setFxParam ("noiseEnabled", 1.0f);
        const bool turnedWhileOff = dialToEnd ("fx.noiseDial") && rawValue ("noiseMode") == 3.0f && ! rawOn ("noiseEnabled");
        syntheticLever (lever, -9.0f);
        const bool retainsBrown = rawOn ("noiseEnabled") && rawValue ("noiseMode") == 3.0f;
        syntheticLever (lever, 9.0f);
        check (turnedWhileOff && retainsBrown && ! rawOn ("noiseEnabled") && rawValue ("noiseMode") == 3.0f,
               "noise lever bypasses without resetting its selected color");
        setFxParam ("noiseMode", initialMode);
        setFxParam ("noiseEnabled", initialGate);
    }
    else check (false, "FX noise lever missing");
    const auto previousDrive = rawValue ("driveMode");
    setFxParam ("driveMode", 0.0f);
    check (dialToEnd ("fx.driveDial") && rawValue ("driveMode") == 4.0f, "Drive dial sets Fold mode");
    setFxParam ("driveMode", previousDrive);

    for (const auto* id : { "fx.noiseLevel", "fx.compRatio", "fx.lpFreq" })
    {
        auto* knob = dynamic_cast<subui::RotaryKnob*> (findByComponentID (content, id));
        if (knob == nullptr || bubble == nullptr) { check (false, juce::String (id) + " drag bubble target"); continue; }
        auto& slider = knob->getSlider();
        const auto original = slider.getValue();
        const auto centre = slider.getLocalBounds().getCentre().toFloat();
        const auto end = centre.translated (0.0f, original > (slider.getMaximum() + slider.getMinimum()) / 2.0 ? 60.0f : -60.0f);
        syntheticMouse (&slider, centre, true, false);
        const bool hiddenBefore = ! bubble->isVisible();
        syntheticMouse (&slider, end, false, true);
        const bool visibleWhileDragging = bubble->isVisible() && slider.getValue() != original;
        syntheticMouse (&slider, end, false, false);
        check (hiddenBefore && visibleWhileDragging && ! bubble->isVisible(),
               juce::String (id) + " shows precise value only during drag");
        slider.setValue (original);
    }

    for (const auto& specKnob : { std::pair { "sub1.freq", "v1_freq" }, std::pair { "fx.lpFreq", "masterLPHZ" } })
    {
        auto* knob = dynamic_cast<subui::RotaryKnob*> (findByComponentID (content, specKnob.first));
        auto* param = proc.apvts.getParameter (specKnob.second);
        if (knob == nullptr || param == nullptr) { check (false, specKnob.first); continue; }
        auto& slider = knob->getSlider();
        const double lo = slider.getMinimum(), hi = slider.getMaximum(), mid = (lo + hi) * 0.5;
        param->setValueNotifyingHost (param->convertTo0to1 ((float) mid));
        check (std::abs (slider.visualProportion (slider.getValue()) - 0.5) < 0.0001
                   && std::abs (slider.proportionOfLengthToValue (0.25) - (lo + 0.25 * (hi - lo))) < 0.0001,
               juce::String (specKnob.first) + " slider linear in Hz");
        param->setValueNotifyingHost (param->getDefaultValue());
    }

    if (auto* hard = dynamic_cast<subui::SegmentedSwitch*> (findByComponentID (content, "fx.hard")))
    {
        const auto previousMode = rawValue ("clipMode");
        setFxParam ("clipMode", 0.0f);
        syntheticClick (hard);
        const bool downIsHard = rawValue ("clipMode") == 1.0f && hard->getSelectedIndex() == 1;
        syntheticClick (hard);
        check (downIsHard && rawValue ("clipMode") == 0.0f && hard->getSelectedIndex() == 0,
               "HARD key latches hard and releases to soft");
        setFxParam ("clipMode", previousMode);
    }
    else check (false, "HARD key exists");

    if (auto* lp = dynamic_cast<subui::SegmentedSwitch*> (findByComponentID (content, "fx.lpKey")))
    {
        const auto previousMode = rawValue ("masterLPOn");
        setFxParam ("masterLPOn", 0.0f);
        syntheticClick (lp);
        const bool downIsOn = rawOn ("masterLPOn") && lp->getSelectedIndex() == 1;
        syntheticClick (lp);
        check (downIsOn && ! rawOn ("masterLPOn") && lp->getSelectedIndex() == 0,
               "LP key latches low-pass and releases to bypass");
        setFxParam ("masterLPOn", previousMode);
    }
    else check (false, "LP key exists");

    auto checkDetents = [&] (const char* id, const char* param, float travel, std::initializer_list<float> stops)
    {
        auto* knob = dynamic_cast<subui::RotaryKnob*> (findByComponentID (content, id));
        if (knob == nullptr) { check (false, juce::String (id) + " exists"); return; }
        const auto original = rawValue (param);
        setFxParam (param, *stops.begin());
        auto& slider = knob->getSlider();
        const auto centre = slider.getLocalBounds().getCentre().toFloat();
        syntheticMouse (&slider, centre, true, false);
        int i = 0;
        bool aligned = true;
        for (float stop : stops)
        {
            const float t = (float) i / (float) (stops.size() - 1);
            if (i++ > 0) syntheticMouse (&slider, centre.translated (0.0f, -travel * t), false, true);
            aligned = aligned && std::abs (rawValue (param) - stop) < 0.06f
                              && std::abs (slider.visualProportion (slider.getValue()) - t) < 0.002f;
        }
        syntheticMouse (&slider, centre.translated (0.0f, -travel), false, false);
        check (aligned, juce::String (id) + " drag visits all labeled detents in order");
        setFxParam (param, original);
    };
    checkDetents ("fx.compMode", "compMode", 125.0f, { 0, 1, 2 });
    checkDetents ("fx.attack", "compAttack", 250.0f, { 1, 25, 50, 75, 100 });
    checkDetents ("fx.release", "compRelease", 250.0f, { 20, 125, 250, 375, 500 });

    const auto* compLever = findByComponentID (content, "fx.compPower");
    const auto* driveLever = findByComponentID (content, "fx.drivePower");
    check (compLever != nullptr && driveLever != nullptr && compLever->getY() == driveLever->getY(),
           "compressor lever sits in the upper row");

    if (auto* ratio = dynamic_cast<subui::RotaryKnob*> (findByComponentID (content, "fx.compRatio")))
    {
        auto& slider = ratio->getSlider();
        auto* param = proc.apvts.getParameter ("compRatio");
        const auto orig = param->getValue();
        const auto centre = slider.getLocalBounds().getCentre().toFloat();
        param->setValueNotifyingHost (param->convertTo0to1 (0.5f));
        check (std::abs (slider.getValue() - 0.5) < 0.01, "SOFT ratio starts at 0.5");
        syntheticMouse (&slider, centre, true, false);
        const float ratios[] { 2.0f, 4.0f, 6.0f, 10.0f, 20.0f };
        for (int step = 1; step <= 5; ++step)
        {
            syntheticMouse (&slider, centre.translated (0.0f, -50.0f * (float) step), false, true);
            check (std::abs (rawValue ("compRatio") - ratios[step - 1]) < 0.01f,
                   "ratio detent " + juce::String (ratios[step - 1], 0));
        }
        syntheticMouse (&slider, centre.translated (0.0f, -250.0f), false, false);
        param->setValueNotifyingHost (param->convertTo0to1 (5.5f));
        check (std::abs (slider.getValue() - 5.5) < 0.01, "existing host ratio values are preserved");
        param->setValueNotifyingHost (orig);
    }
    else check (false, "FX ratio knob exists");

    editor.showLowerPanel (0);
    check (spec != nullptr && spec->isVisible() && back == nullptr,
           "spectrum restored without a separate return key");
    check (s1 != nullptr && s1->isVisible() && s2 != nullptr && s2->isVisible(),
           "cards visible on spectrum view");

    // 图上 SUB 1 / SUB 2 切换标签的点击区跟着缩放，不缩成一条线
    if (auto* spectrum = dynamic_cast<subui::SpectrumDisplay*> (spec))
    {
        const auto x = [spectrum] (float hz) { return spectrum->pointForFreq (hz).x; };
        const float step = x (40.0f) - x (20.0f);
        check (step > 0.0f && std::abs ((x (500.0f) - x (480.0f)) - step) < 0.001f,
               "spectrum uses equally spaced 20 Hz cells");

        editor.showLowerPanel (1);   // 先把焦点放到 SUB 1
        editor.showLowerPanel (0);
        check (focus() == 0, "focus reset to SUB1 before band drag");

        subui::SpectrumDisplay::Snapshot snap;
        snap.inputBins.assign (160, -60.0f);
        snap.subBins[0].assign (160, -60.0f);
        snap.subBins[1].assign (160, -60.0f);
        snap.subOn[0] = true;
        snap.subOn[1] = true;
        spectrum->setSnapshot (snap);

        auto raw = [&] (const char* id) {
            if (auto* p = proc.apvts.getRawParameterValue (id)) return p->load();
            return -1.0f;
        };

        const float lpBefore = raw ("v1_detectLP");
        syntheticMouse (spectrum, spectrum->pointForFreq (30.0f), true, false);
        syntheticMouse (spectrum, spectrum->pointForFreq (40.0f), false, true);
        syntheticMouse (spectrum, spectrum->pointForFreq (40.0f), false, false);
        check (std::abs (raw ("v1_detectHP") - 40.0f) < 1.5f
               && std::abs (raw ("v1_detectLP") - lpBefore) < 0.01f,
               "drag SUB1 band edge changes only detectHP");

        syntheticMouse (spectrum, spectrum->pointForFreq (40.0f), true, false);
        syntheticMouse (spectrum, spectrum->pointForFreq (30.0f), false, true);
        syntheticMouse (spectrum, spectrum->pointForFreq (30.0f), false, false);
        check (std::abs (raw ("v1_detectHP") - 30.0f) < 1.5f, "drag SUB1 band edge back to 30 Hz");

        const float hpAfter = raw ("v1_detectHP");
        const float hi2Before = raw ("v2_bandHi");
        syntheticMouse (spectrum, spectrum->pointForFreq (71.0f), true, false);
        syntheticMouse (spectrum, spectrum->pointForFreq (80.0f), false, true);
        syntheticMouse (spectrum, spectrum->pointForFreq (80.0f), false, false);
        check (std::abs (raw ("v2_bandLo") - 80.0f) < 1.5f
               && std::abs (raw ("v2_bandHi") - hi2Before) < 0.01f,
               "drag SUB2 band edge changes only bandLo ("
                   + juce::String (raw ("v2_bandLo"), 2) + "/"
                   + juce::String (raw ("v2_bandHi"), 2) + ")");
        check (focus() == 1, "dragging SUB2 band switches edit focus");
        check (std::abs (raw ("v1_detectHP") - hpAfter) < 0.01f,
               "drag SUB2 band does not touch SUB1");

        syntheticMouse (spectrum, spectrum->pointForFreq (80.0f), true, false);
        syntheticMouse (spectrum, spectrum->pointForFreq (71.0f), false, true);
        syntheticMouse (spectrum, spectrum->pointForFreq (71.0f), false, false);
        check (std::abs (raw ("v2_bandLo") - 71.0f) < 1.5f, "drag SUB2 band edge back to 71 Hz");
    }
    out.add (ok ? "AUDIT PASS" : "AUDIT FAIL");
    return out.joinIntoString ("\n");
}

class PreviewWindow final : public juce::DocumentWindow,
                            private juce::HighResolutionTimer,
                            private juce::Timer,
                            private juce::KeyListener
{
public:
    PreviewWindow (const juce::String& screenshotPath = {}, bool demoAllActive = false,
                   float uiScale = 0.0f, const juce::String& panel = {},
                   const juce::String& auditPath = {}, juce::StringArray presetSets = {}, bool silent = false,
                   const juce::String& recordingPath = {}, bool recordKnob = false)
        : DocumentWindow (juce::String::fromUTF8 ("Subadder — UI Preview [Demo: ON | Space 暂停/恢复测试信号]"),
                          subui::Theme::bg,
                          DocumentWindow::minimiseButton | DocumentWindow::closeButton),
          shotPath (screenshotPath), recordingDir (recordingPath), recordingKnob (recordKnob)
    {
        setUsingNativeTitleBar (true);

        processor = std::make_unique<SubadderAudioProcessor>();
        processor->prepareToPlay (kSampleRate, kBlockSize);

        if (demoAllActive)
        {
            auto setP = [this] (const char* id, float v) {
                if (auto* p = processor->apvts.getParameter (id))
                    p->setValueNotifyingHost (p->convertTo0to1 (v));
            };
            setP ("v1_enabled", 1.0f);
            setP ("v2_enabled", 1.0f);
            setP ("noiseMode", 2.0f);
            setP ("compOn", 1.0f);
            setP ("compMode", 2.0f);
            setP ("compThresh", -20.0f);
            setP ("compRatio", 6.0f);
        }

        // 额外的参数覆盖
        for (const auto& kv : presetSets)
        {
            const auto id = kv.upToFirstOccurrenceOf ("=", false, false).trim();
            const auto val = kv.fromFirstOccurrenceOf ("=", false, false).getFloatValue();
            if (id.isNotEmpty())
                if (auto* p = processor->apvts.getParameter (id))
                    p->setValueNotifyingHost (p->convertTo0to1 (val));
        }

        if (uiScale > 0.0f)
            processor->setUiScale (uiScale);

        auto* ed = processor->createEditor();
        setContentOwned (ed, true);

        if (panel.isNotEmpty())
            if (auto* sub = dynamic_cast<SubadderAudioEditor*> (ed))
                sub->showLowerPanel (panel == "eq1" ? 1 : (panel == "eq2" ? 2 : 3));
        setResizable (true, false);

        if (auto* c = ed->getConstrainer())
        {
            const auto border = getPeer() != nullptr ? getPeer()->getFrameSize() : juce::BorderSize<int>();
            setResizeLimits (c->getMinimumWidth() + border.getLeftAndRight(),
                             c->getMinimumHeight() + border.getTopAndBottom(),
                             c->getMaximumWidth() + border.getLeftAndRight(),
                             c->getMaximumHeight() + border.getTopAndBottom());
        }

        addKeyListener (this);
        centreWithSize (getWidth(), getHeight());
        setVisible (true);

        audioBuf.setSize (2, kBlockSize);
        demoOn.store (! silent, std::memory_order_relaxed);

        if (auditPath.isNotEmpty())
        {
            bool pass = false;

            if (auto* sub = dynamic_cast<SubadderAudioEditor*> (ed))
            {
                const float usedScale = uiScale > 0.0f ? uiScale : processor->getUiScale();
                const auto report = runLayoutAudit (*ed, *sub, *processor, usedScale);
                pass = report.endsWith ("AUDIT PASS");

                juce::File outFile (auditPath);
                outFile.getParentDirectory().createDirectory();
                outFile.replaceWithText (report);

                // 自检会切到频谱页，截图前把请求的面板重新打开
                if (panel.isNotEmpty())
                    sub->showLowerPanel (panel == "eq1" ? 1 : (panel == "eq2" ? 2 : 3));
            }

            if (! pass)
                juce::JUCEApplication::getInstance()->setApplicationReturnValue (1);

            if (shotPath.isEmpty())
            {
                juce::JUCEApplication::getInstance()->systemRequestedQuit();
                return;
            }
        }

        if (shotPath.isNotEmpty())
        {
            // 先预跑 ~3.2 秒测试音频，让频谱与 3 秒压缩历史波形完全铺满
            for (int blk = 0; blk < 320; ++blk)
                pumpDemoBlock();

            juce::Timer::callAfterDelay (420, [this] {
                if (auto* content = getContentComponent())
                {
                    auto img = content->createComponentSnapshot (content->getLocalBounds());
                    juce::File out (shotPath);
                    out.getParentDirectory().createDirectory();
                    if (auto stream = out.createOutputStream())
                    {
                        stream->setPosition (0);
                        stream->truncate();
                        juce::PNGImageFormat png;
                        png.writeImageToStream (img, *stream);
                    }
                }
                juce::JUCEApplication::getInstance()->systemRequestedQuit();
            });
            return;
        }

        juce::HighResolutionTimer::startTimer (10); // 10 ms = 480 samples @ 48 kHz
    }

    ~PreviewWindow() override
    {
        juce::Timer::stopTimer();
        juce::HighResolutionTimer::stopTimer();
        removeKeyListener (this);
        clearContentComponent();
        processor->releaseResources();
    }

    void closeButtonPressed() override
    {
        juce::JUCEApplication::getInstance()->systemRequestedQuit();
    }

private:
    bool keyPressed (const juce::KeyPress& key, juce::Component*) override
    {
        if (key == juce::KeyPress::F8Key && recordingDir.isNotEmpty())
        {
            if (recordedFrames == 0 && juce::File (recordingDir).createDirectory().wasOk())
                juce::Timer::startTimerHz (24);
            return true;
        }
        if (key == juce::KeyPress::spaceKey)
        {
            const bool next = ! demoOn.load (std::memory_order_relaxed);
            demoOn.store (next, std::memory_order_relaxed);
            setName (next
                ? juce::String::fromUTF8 ("Subadder — UI Preview [Demo: ON | Space 暂停/恢复测试信号]")
                : juce::String::fromUTF8 ("Subadder — UI Preview [Demo: OFF | Space 暂停/恢复测试信号]"));
            return true;
        }
        return false;
    }

    void timerCallback() override
    {
        auto* editor = getContentComponent();
        auto* target = editor != nullptr ? findByComponentID (*editor, recordingKnob ? "sub1.freq" : "sub2.oct") : nullptr;
        if (target == nullptr) { juce::Timer::stopTimer(); return; }

        const auto area = editor->getLocalArea (target, target->getLocalBounds()).expanded (55, 35);
        auto frame = editor->createComponentSnapshot (area);
        const auto pointer = editor->getMouseXYRelative() - area.getPosition();
        if (frame.getBounds().contains (pointer))
        {
            juce::Graphics graphics (frame);
            graphics.setColour (juce::Colours::white);
            graphics.drawEllipse ((float) pointer.x - 5.0f, (float) pointer.y - 5.0f, 10.0f, 10.0f, 1.4f);
        }
        const auto name = "frame-" + juce::String (recordedFrames++).paddedLeft ('0', 4) + ".png";
        if (auto stream = juce::File (recordingDir).getChildFile (name).createOutputStream())
            juce::PNGImageFormat().writeImageToStream (frame, *stream);
        if (recordedFrames >= 192) juce::Timer::stopTimer();
    }

    void hiResTimerCallback() override
    {
        pumpDemoBlock();
    }

    void pumpDemoBlock()
    {
        audioBuf.clear();

        if (demoOn.load (std::memory_order_relaxed))
        {
            auto* l = audioBuf.getWritePointer (0);
            auto* r = audioBuf.getWritePointer (1);

            static constexpr double kNotes[4] = { 55.0, 73.42, 82.41, 65.41 };

            for (int i = 0; i < kBlockSize; ++i)
            {
                const double t = (double) sampleCounter / kSampleRate;
                const double beatPos = std::fmod (t, 0.5);
                const int barNote = ((int) std::floor (t / 1.0)) & 3;
                const double f0 = kNotes[barNote];

                const double kickEnv = std::exp (-beatPos * 14.0);
                const double kickFreq = 46.0 + 84.0 * std::exp (-beatPos * 32.0);
                kickPhase += 2.0 * juce::MathConstants<double>::pi * kickFreq / kSampleRate;
                const double kick = 0.42 * kickEnv * std::sin (kickPhase);

                const double bassEnv = 0.25 + 0.55 * std::exp (-std::fmod (t + 0.25, 0.5) * 4.5);
                bassPhase += 2.0 * juce::MathConstants<double>::pi * f0 / kSampleRate;
                const double bass = 0.22 * bassEnv * (std::sin (bassPhase)
                                                      + 0.55 * std::sin (2.0 * bassPhase)
                                                      + 0.35 * std::sin (3.0 * bassPhase)
                                                      + 0.20 * std::sin (4.0 * bassPhase));

                const float s = (float) (kick + bass);
                l[i] = s;
                r[i] = s;
                ++sampleCounter;
            }
        }

        juce::MidiBuffer midi;
        processor->processBlock (audioBuf, midi);
    }

    static constexpr double kSampleRate = 48000.0;
    static constexpr int    kBlockSize  = 480;

    std::unique_ptr<SubadderAudioProcessor> processor;
    juce::AudioBuffer<float> audioBuf;
    juce::String shotPath;
    juce::String recordingDir;
    bool recordingKnob = false;
    int recordedFrames = 0;
    std::atomic<bool> demoOn { true };
    int64_t sampleCounter = 0;
    double kickPhase = 0.0;
    double bassPhase = 0.0;
};

class SubadderPreviewApp final : public juce::JUCEApplication
{
public:
    const juce::String getApplicationName() override    { return "Subadder UI Preview"; }
    const juce::String getApplicationVersion() override { return "0.1.0"; }
    bool moreThanOneInstanceAllowed() override          { return true; }

    void initialise (const juce::String& cmdLine) override
    {
        juce::String shot, panel, audit, recording;
        bool silent = false;
        bool recordKnob = false;
        bool demoAll = false;
        float scale = 0.0f;
        juce::StringArray sets;
        auto tokens = juce::StringArray::fromTokens (cmdLine, true);
        for (int i = 0; i < tokens.size(); ++i)
        {
            if (tokens[i] == "--screenshot" && i + 1 < tokens.size())
                shot = tokens[++i].unquoted();
            else if (tokens[i] == "--demo-all")
                demoAll = true;
            else if (tokens[i] == "--scale" && i + 1 < tokens.size())
                scale = tokens[++i].getFloatValue();
            else if (tokens[i] == "--panel" && i + 1 < tokens.size())
                panel = tokens[++i].unquoted().toLowerCase();
            else if (tokens[i] == "--audit" && i + 1 < tokens.size())
                audit = tokens[++i].unquoted();
            else if (tokens[i] == "--record-octave" && i + 1 < tokens.size())
            {
                recording = tokens[++i].unquoted();
                recordKnob = false;
            }
            else if (tokens[i] == "--record-knob" && i + 1 < tokens.size())
            {
                recording = tokens[++i].unquoted();
                recordKnob = true;
            }
            else if (tokens[i] == "--set" && i + 1 < tokens.size())
                sets.add (tokens[++i].unquoted());
        }
        silent = tokens.contains ("--silent");
        window = std::make_unique<PreviewWindow> (shot, demoAll, scale, panel, audit, sets, silent, recording, recordKnob);
    }

    void shutdown() override
    {
        window.reset();
    }

    void systemRequestedQuit() override
    {
        quit();
    }

private:
    std::unique_ptr<PreviewWindow> window;
};

} // namespace

START_JUCE_APPLICATION (SubadderPreviewApp)
