#pragma once

#include <JuceHeader.h>
#include "Theme.h"
#include "../Dsp/Params.h"

#include <cmath>
#include <functional>

namespace subui
{

// 通用内联数字输入弹框（右键任意旋钮/数值框直接键入数值）
inline void showInlineNumberEditor (juce::Component& owner,
                                    juce::Rectangle<int> bounds,
                                    const juce::String& initialText,
                                    std::function<void (const juce::String&)> onCommit)
{
    auto* ed = new juce::TextEditor();
    ed->setFont (Theme::font (12.0f, false, true));
    ed->setJustification (juce::Justification::centred);
    ed->setText (initialText, false);
    ed->selectAll();
    ed->setBounds (bounds.expanded (4, 2));
    ed->setEscapeAndReturnKeysConsumed (true);

    struct Cleanup
    {
        juce::Component::SafePointer<juce::TextEditor> editor;
        bool done = false;
        std::function<void (const juce::String&)> commit;

        void finish (bool apply)
        {
            if (done) return;
            done = true;
            if (auto* e = editor.getComponent())
            {
                const auto txt = e->getText();
                if (apply && commit)
                    commit (txt);
                if (auto* p = e->getParentComponent())
                    p->removeChildComponent (e);
                delete e;
            }
        }
    };

    auto state = std::make_shared<Cleanup>();
    state->editor = ed;
    state->commit = std::move (onCommit);

    ed->onReturnKey = [state] { state->finish (true); };
    ed->onEscapeKey = [state] { state->finish (false); };
    ed->onFocusLost = [state] { state->finish (true); };

    owner.addAndMakeVisible (ed);
    ed->grabKeyboardFocus();
}

// ============================================================================
// 带 Shift 精细拖动（250 px -> 1500 px）的基础 Slider
// ============================================================================
class PrecisionSlider : public juce::Slider
{
public:
    PrecisionSlider()
    {
        setSliderStyle (juce::Slider::RotaryVerticalDrag);
        setTextBoxStyle (juce::Slider::NoTextBox, false, 0, 0);
        setMouseDragSensitivity (250);
        setVelocityBasedMode (false);
    }

    std::function<void()> onRightClick;
    std::function<void()> onUserInteraction;   // 用户碰这个旋钮时回调（用于自动选中所属 sub）
    std::function<void()> onDragStart, onDragMove, onDragEnd;

    // Keep the host parameter's range/automation curve. Only the hardware dial
    // presents the actual units linearly (including JUCE's wheel path).
    double valueToProportionOfLength (double value) override
    {
        const auto span = getMaximum() - getMinimum();
        return span > 0.0 ? juce::jlimit (0.0, 1.0, (value - getMinimum()) / span) : 0.0;
    }

    double proportionOfLengthToValue (double proportion) override
    {
        return getMinimum() + juce::jlimit (0.0, 1.0, proportion) * (getMaximum() - getMinimum());
    }

    void setUserDetents (std::initializer_list<double> values)
    {
        detents.clear();
        for (auto value : values) detents.add (value);
    }

    double nearestUserDetent (double value) const
    {
        return detents.isEmpty() ? value : detents[nearestDetentIndex (value)];
    }

    double visualProportion (double value)
    {
        if (detents.size() < 2) return valueToProportionOfLength (value);
        for (int i = 1; i < detents.size(); ++i)
            if (value <= detents[i])
            {
                const auto t = juce::jlimit (0.0, 1.0, (value - detents[i - 1]) / (detents[i] - detents[i - 1]));
                return (double (i - 1) + t) / double (detents.size() - 1);
            }
        return 1.0;
    }

    void mouseDown (const juce::MouseEvent& e) override
    {
        if (e.mods.isPopupMenu() && onRightClick)
        {
            onRightClick();
            return;
        }

        if (onUserInteraction) onUserInteraction();

        // 拖动自己按"每步位移 × 当前灵敏度"累加。
        // 交给 Slider 算不行：它用「起点值 + 总位移 / 灵敏度」重算，
        // 中途按下 Shift 时灵敏度从 250 变 1500，之前拖过的位移会被按 1/6 重算，
        // 数值当场跳回原位，然后才从那里继续。
        dragValue = getValue();
        if (! detents.isEmpty()) dragValue = (double) nearestDetentIndex (getValue());
        lastDragY = e.position.y;
        customDrag = true;
        if (onDragStart) onDragStart();
        juce::Slider::mouseDown (e);
    }

    void mouseDrag (const juce::MouseEvent& e) override
    {
        if (! customDrag)
        {
            juce::Slider::mouseDrag (e);
            return;
        }

        const double pxRange = e.mods.isShiftDown() ? coarsePx * 6.0 : coarsePx;
        const double dy = lastDragY - e.position.y;
        lastDragY = e.position.y;

        if (detents.size() > 1)
        {
            dragValue = juce::jlimit (0.0, (double) (detents.size() - 1),
                                      dragValue + dy * (double) (detents.size() - 1) / pxRange);
            setValue (detents[juce::roundToInt (dragValue)], juce::sendNotificationSync);
        }
        else
        {
            dragValue = juce::jlimit (getMinimum(), getMaximum(),
                                      dragValue + dy * (getMaximum() - getMinimum()) / pxRange);
            setValue (dragValue, juce::sendNotificationSync);
        }

        if (onDragMove) onDragMove();
    }

    void mouseUp (const juce::MouseEvent& e) override
    {
        customDrag = false;
        if (onDragEnd) onDragEnd();
        juce::Slider::mouseUp (e);
    }

    void mouseWheelMove (const juce::MouseEvent& e, const juce::MouseWheelDetails& w) override
    {
        if (onUserInteraction) onUserInteraction();
        if (detents.size() > 1)
        {
            const float delta = (w.isReversed ? -1.0f : 1.0f) * (w.deltaY != 0.0f ? w.deltaY : w.deltaX);
            if (w.isInertial || delta == 0.0f) return;
            const int index = juce::jlimit (0, detents.size() - 1,
                                             nearestDetentIndex (getValue()) + (delta > 0.0f ? 1 : -1));
            if (getValue() != detents[index])
            {
                const juce::Slider::ScopedDragNotification gesture (*this);
                setValue (detents[index], juce::sendNotificationSync);
            }
            return;
        }
        juce::Slider::mouseWheelMove (e, w);
    }

    void setCoarseSensitivity (double px) { coarsePx = juce::jmax (80.0, px); }

private:
    int nearestDetentIndex (double value) const
    {
        int closest = 0;
        for (int i = 1; i < detents.size(); ++i)
            if (std::abs (detents[i] - value) < std::abs (detents[closest] - value)) closest = i;
        return closest;
    }

    juce::Array<double> detents;
    double dragValue = 0.0, lastDragY = 0.0;
    double coarsePx = 250.0;
    bool customDrag = false;
};

// ============================================================================
// 旋钮控件（名称 + 矢量弧线 + 等宽数值，支持 Shift 精细 / 双击复位 / 滚轮 / 右键输入）
// ============================================================================
class RotaryKnob : public juce::Component
{
public:
    RotaryKnob (const juce::String& labelText, juce::Colour accentCol,
                const juce::String& unitSuffix = {}, int decimals = 1, bool bipolarMode = false)
        : label (labelText), accent (accentCol), suffix (unitSuffix), dec (decimals), bipolar (bipolarMode)
    {
        addAndMakeVisible (slider);
        slider.onValueChange = [this] { repaint(); if (onValueChanged) onValueChanged ((float) slider.getValue()); };
        slider.onRightClick  = [this] { openDirectEdit(); };
        slider.onUserInteraction = [this] { if (onUserInteraction) onUserInteraction(); };

        auto pushBubble = [this]
        {
            if (! showDragBubble) return;
            const float v = (float) slider.getValue();
            const juce::String txt = formatter ? formatter (v) : defaultFormat (v);
            subui::valueBubble::dispatch (this, (label.isEmpty() ? juce::String ("VALUE") : label) + " : " + txt, true);
        };

        slider.onDragStart = [this, pushBubble] { if (! dragBubbleAfterMove) pushBubble(); };
        slider.onDragMove  = pushBubble;
        slider.onDragEnd   = [this] { if (showDragBubble) subui::valueBubble::dispatch (this, {}, false); };
    }

    void bind (juce::AudioProcessorValueTreeState& apvts, const juce::String& paramId)
    {
        att = std::make_unique<juce::AudioProcessorValueTreeState::SliderAttachment> (apvts, paramId, slider);
        if (auto* p = apvts.getParameter (paramId))
        {
            const float def = p->convertFrom0to1 (p->getDefaultValue());
            slider.setDoubleClickReturnValue (true, (double) def);
        }
        repaint();
    }

    void setDisplayFormatter (std::function<juce::String (float)> fn,
                              std::function<float (float)> parseDisplayToParam = nullptr)
    {
        formatter = std::move (fn);
        parseDisplay = std::move (parseDisplayToParam);
        repaint();
    }

    void setKnobDiameter (int px) { preferredDiameter = px; resized(); repaint(); }
    void useGripCap() { gripCap = true; repaint(); }
    struct ScaleMark { double value; const char* text; };

    void setScale (std::initializer_list<ScaleMark> marks, bool detented = false)
    {
        scaleMarks.assign (marks);
        scaleLegends.clear();
        silkOnly = detented;
        repaint();
    }

    void setTickCount (int count) { tickCount = count; repaint(); }
    PrecisionSlider& getSlider() noexcept { return slider; }

    void setDragSensitivity (double px) { slider.setCoarseSensitivity (px); }

    // false = 数值常显；true（默认）= 只在悬停/拖动时显示
    void setValueOnDemand (bool d) { valueOnDemand = d; repaint(); }
    void setDragBubbleVisible (bool show) { showDragBubble = show; }
    void showBubbleOnlyWhileMoving() { dragBubbleAfterMove = true; }

    // true = 名称画在旋钮下方（用户草图：LEVEL 写在圆圈下面）
    void setLabelVisible (bool visible) { labelVisible = visible; repaint(); }
    void setLabelBelow (bool b) { labelBelow = b; repaint(); }

    std::function<void (float)> onValueChanged;
    std::function<void()> onUserInteraction;

    void resized() override
    {
        auto b = getLocalBounds();
        const int topH = b.getHeight() < 62 ? 11 : (valueOnDemand ? 22 : 14);
        const int botH = b.getHeight() < 62 ? 12 : (valueOnDemand ? 2 : 15);
        b.removeFromTop (topH);
        b.removeFromBottom (botH);
        slider.setBounds (b);
    }

    void paint (juce::Graphics& g) override
    {
        auto b = getLocalBounds();
        const bool compact = b.getHeight() < 62;
        const int topH = compact ? 11 : (valueOnDemand ? 22 : 14);
        const int botH = compact ? 12 : (valueOnDemand ? 2 : 15);

        auto top = b.removeFromTop (topH);
        auto bot = b.removeFromBottom (botH);

        const bool showVal = ! valueOnDemand;
        const juce::String valTxt = formatter ? formatter ((float) slider.getValue())
                                              : defaultFormat ((float) slider.getValue());

        auto& nameArea  = labelBelow ? bot : top;
        auto& valueArea = labelBelow ? top : bot;

        if (labelVisible)
        {
            // 丝印标签：米白、全大写
            g.setFont (Theme::font (valueOnDemand ? (preferredDiameter >= 100 ? 19.0f : 17.0f) : (compact ? 9.0f : 12.5f), true));
            g.setColour (juce::Colours::black.withAlpha (0.4f));
            g.drawText (label.toUpperCase(), nameArea.translated (0, 1), juce::Justification::centred, false);
            g.setColour (Theme::silk);
            g.drawText (label.toUpperCase(), nameArea, juce::Justification::centred, false);
        }

        if (showVal)
        {
            g.setFont (Theme::font (compact ? 9.5f : 10.5f, true, true));
            g.setColour (Theme::amber);
            g.drawText (valTxt, valueArea, juce::Justification::centred, false);
        }

        const float maxD = (float) juce::jmin (b.getWidth(), b.getHeight()) - 4.0f;
        const float d = preferredDiameter > 0 ? juce::jmin ((float) preferredDiameter, maxD) : maxD;
        if (d < 12.0f) return;

        const float cx = (float) b.getCentreX();
        const float cy = (float) b.getCentreY();
        const float r  = d * 0.5f;
        const float bodyR = r - juce::jlimit (6.0f, 15.0f, d * 0.093f);
        if (bodyR < 6.0f) return;
        const auto body = juce::Rectangle<float> (bodyR * 2.0f, bodyR * 2.0f).withCentre ({ cx, cy });
        {
            // Stretch the penumbra along the projected light ray. The housing
            // occludes its near edge, and the scale stays legible above its tail.
            juce::Graphics::ScopedSaveState restore (g);
            g.addTransform (juce::AffineTransform::scale (1.17f, 1.015f).rotated (0.82f)
                                .translated (cx + 0.16f * bodyR, cy + 0.19f * bodyR));
            juce::ColourGradient shade (juce::Colour (0x89000000), 0.0f, 0.0f,
                                        juce::Colours::transparentBlack, bodyR, 0.0f, true);
            shade.addColour (0.70, juce::Colour (0x84000000));
            shade.addColour (0.84, juce::Colour (0x59000000));
            shade.addColour (0.93, juce::Colour (0x24000000));
            g.setGradientFill (shade);
            g.fillEllipse (-bodyR, -bodyR, 2.0f * bodyR, 2.0f * bodyR);
        }

        const float startAng = juce::MathConstants<float>::pi * 1.25f;
        const float endAng   = juce::MathConstants<float>::pi * 2.75f;
        const float norm     = (float) slider.visualProportion (slider.getValue());

        const juce::Point<float> origin { cx, cy };
        auto axisAt = [&] (float t) -> juce::Point<float>
        {
            const float a = startAng + t * (endAng - startAng);
            return { std::sin (a), -std::cos (a) };
        };
        const float outer = r - (scaleMarks.empty() ? 1.4f : 2.4f);
        const auto bounds = getLocalBounds();
        bool rebuildLegends = (legendBounds != bounds || legendOrigin != origin
                               || legendRadius != outer || legendHeaderBottom != top.getBottom()
                               || scaleLegends.size() != scaleMarks.size());
        for (size_t i = 0; ! rebuildLegends && i < scaleMarks.size(); ++i)
            rebuildLegends = scaleLegends[i].proportion != (float) slider.visualProportion (scaleMarks[i].value);
        if (rebuildLegends)
        {
            legendBounds = bounds;
            legendOrigin = origin;
            legendRadius = outer;
            legendHeaderBottom = top.getBottom();
            scaleLegends.clear();
            scaleLegends.reserve (scaleMarks.size());
            const auto font = Theme::font (d >= 95.0f ? 12.0f : 10.5f, true);
            for (const auto& mark : scaleMarks)
            {
                const float t = (float) slider.visualProportion (mark.value);
                const auto axis = axisAt (t);
                juce::GlyphArrangement glyphs;
                glyphs.addLineOfText (font, mark.text, 0.0f, 0.0f);
                juce::Path ink;
                glyphs.createPath (ink);
                const auto anchor = placeScaleLegend (ink, bounds, top.getBottom(), origin, axis, outer);
                ink.applyTransform (juce::AffineTransform::translation (anchor - ink.getBounds().getCentre()));
                scaleLegends.push_back ({ t, std::move (ink) });
            }
        }
        const auto& legends = scaleLegends;

        struct Tick { float proportion; bool major; };
        std::vector<Tick> scaleTicks;
        const int ticks = tickCount > 1 ? tickCount : (d >= 100.0f ? 17 : 13);
        scaleTicks.reserve ((size_t) ticks + legends.size());
        if (! silkOnly)
            for (int i = 0; i < ticks; ++i)
            {
                const float t = (float) i / (float) (ticks - 1);
                const bool nearLegend = std::any_of (legends.begin(), legends.end(), [&] (const auto& legend) {
                    return std::abs (t - legend.proportion) <= (tickCount == 16 ? 0.002f : 0.043f);
                });
                if (! nearLegend)
                    scaleTicks.push_back ({ t, legends.empty() && (i == 0 || i == ticks - 1
                                             || i % (juce::jmax (1, (ticks - 1) / 4)) == 0) });
            }
        for (const auto& legend : legends)
            scaleTicks.push_back ({ legend.proportion, true });

        // Set the two tick lengths once. Text goes around the ring, so tight
        // labels cannot shorten a whole dial or its neighbouring marks.
        const float minRadius = bodyR + 0.15f;
        const float span = juce::jmax (0.0f, outer - minRadius);
        const float majorLength = juce::jmin (span, juce::jlimit (3.2f, 6.5f, d * 0.052f));
        const float minorLength = juce::jmin (span, majorLength * 0.58f);
        for (const auto& tick : scaleTicks)
        {
            const float length = tick.major ? majorLength : minorLength;
            if (length < 0.75f) continue;
            const auto axis = axisAt (tick.proportion);
            const juce::Line<float> stroke { origin + axis * outer, origin + axis * (outer - length) };
            g.setColour (juce::Colours::black.withAlpha (0.55f));
            g.drawLine ({ stroke.getStart().translated (0.0f, 0.8f), stroke.getEnd().translated (0.0f, 0.8f) },
                        tick.major ? 2.1f : 1.55f);
            g.setColour (Theme::silk.withAlpha (tick.major ? 0.96f : 0.64f));
            g.drawLine (stroke, tick.major ? majorTickWidth : 0.95f);
        }
        for (const auto& legend : legends)
        {
            g.setColour (juce::Colours::black.withAlpha (0.55f));
            g.fillPath (legend.ink, juce::AffineTransform::translation (0.0f, 0.65f));
            g.setColour (Theme::silk.withAlpha (0.89f));
            g.fillPath (legend.ink);
        }

        g.setColour (juce::Colour (0x90000000));
        g.fillEllipse (body.reduced (0.02f * bodyR).translated (0.021f * bodyR, 0.041f * bodyR));
        g.setOpacity (1.0f);
        hardware::drawKnob (g, body, norm, gripCap || preferredDiameter >= 95);

        juce::ignoreUnused (bipolar);
    }

private:
    struct Legend
    {
        float proportion;
        juce::Path ink;
    };
    static constexpr float majorTickWidth = 1.45f;

    static juce::Point<float> placeScaleLegend (const juce::Path& ink, juce::Rectangle<int> bounds, int headerBottom,
                                                juce::Point<float> origin, juce::Point<float> axis, float outerRadius)
    {
        constexpr float gap = 3.1f;
        const auto inkBounds = ink.getBounds();
        const auto centre = inkBounds.getCentre();
        const float halfWidth = inkBounds.getWidth() * 0.5f;
        const float halfHeight = inkBounds.getHeight() * 0.5f;
        const auto tip = origin + axis * outerRadius;
        const juce::Point<float> tangent { -axis.y, axis.x };
        const auto capHalf = tangent * (majorTickWidth * 0.5f);
        std::vector<juce::Line<float>> outline;
        juce::PathFlatteningIterator edges (ink, {}, 0.04f);
        while (edges.next())
            outline.emplace_back (juce::Point<float> { edges.x1, edges.y1 }, juce::Point<float> { edges.x2, edges.y2 });

        const auto anchorAt = [&] (float radialDistance) -> juce::Point<float> {
            const auto pos = origin + axis * radialDistance;
            return { juce::jlimit (1.0f + halfWidth, (float) bounds.getRight() - 1.0f - halfWidth, pos.x),
                     juce::jlimit ((float) headerBottom - 3.0f + halfHeight,
                                   (float) bounds.getBottom() - 1.0f - halfHeight, pos.y) };
        };
        const auto gapAt = [&] (float distance) {
            const auto localTip = tip - anchorAt (distance) + centre;
            const juce::Line<float> cap { localTip - capHalf, localTip + capHalf };
            if (ink.contains (localTip)) return 0.0f;
            float best = 1000.0f;
            for (const auto& edge : outline)
            {
                if (edge.intersects (cap)) return 0.0f;
                juce::Point<float> closest;
                best = juce::jmin (best, edge.getDistanceFromPoint (cap.getStart(), closest),
                                    edge.getDistanceFromPoint (cap.getEnd(), closest));
                best = juce::jmin (best, cap.getDistanceFromPoint (edge.getStart(), closest),
                                    cap.getDistanceFromPoint (edge.getEnd(), closest));
            }
            return best;
        };

        // Solve the visible gap to the thick tick's outer edge, not to a text box
        // corner. Digits on the diagonals otherwise look farther away than at noon.
        float near = outerRadius;
        float far = outerRadius + std::abs (axis.x) * halfWidth + std::abs (axis.y) * halfHeight + gap + 12.0f;
        for (int i = 0; i < 13; ++i)
        {
            const float mid = (near + far) * 0.5f;
            if (gapAt (mid) < gap) near = mid; else far = mid;
        }
        return anchorAt (far);
    }

    juce::String defaultFormat (float v) const
    {
        if (dec <= 0)
            return juce::String ((int) std::lround (v)) + suffix;
        return juce::String (v, dec) + suffix;
    }

    void openDirectEdit()
    {
        auto bot = getLocalBounds().removeFromBottom (17);
        const float curVal = (float) slider.getValue();
        const juce::String init = formatter && parseDisplay ? formatter (curVal).retainCharacters ("0123456789.-+")
                                            : juce::String (curVal, juce::jmax (0, dec));
        showInlineNumberEditor (*this, bot, init, [this] (const juce::String& txt) {
            const juce::String clean = txt.retainCharacters ("0123456789.-+");
            if (clean.isEmpty()) return;
            float parsed = clean.getFloatValue();
            if (parseDisplay)
                parsed = parseDisplay (parsed);
            slider.setValue (slider.nearestUserDetent (juce::jlimit (slider.getMinimum(), slider.getMaximum(), (double) parsed)),
                             juce::sendNotificationSync);
        });
    }

    juce::String label, suffix;
    juce::Colour accent;
    int dec = 1;
    int preferredDiameter = 0;
    bool bipolar = false;
    bool valueOnDemand = false;
    bool gripCap = false;
    bool labelVisible = true;
    int tickCount = 0;
    std::vector<ScaleMark> scaleMarks;
    std::vector<Legend> scaleLegends;
    juce::Rectangle<int> legendBounds;
    juce::Point<float> legendOrigin;
    float legendRadius = -1.0f;
    int legendHeaderBottom = -1;
    bool silkOnly = false;
    bool showDragBubble = true;
    bool dragBubbleAfterMove = false;
    bool labelBelow = true;   // 默认：名字在下、数值在上
    std::function<juce::String (float)> formatter;
    std::function<float (float)> parseDisplay;
    PrecisionSlider slider;
    std::unique_ptr<juce::AudioProcessorValueTreeState::SliderAttachment> att;
};

// ============================================================================
// 胶囊开关（带发光状态点，如 ON / OFF）
// ============================================================================
namespace toggleHardware
{
constexpr float shellWidth = 37.0f;
constexpr float lampOffsetX = 20.0f;
constexpr float lampDiameter = 6.0f;
constexpr float lampRimWidth = 1.2f;
constexpr float scaleFor (float width, float height)
{
    return juce::jmin (1.68f, height / 38.0f, width / 49.0f);
}
}

inline void drawToggleHardware (juce::Graphics& g, juce::Rectangle<float> area,
                                bool on, bool solo, juce::Colour indicator)
{
    juce::Graphics::ScopedSaveState restore (g);
    const float cx = area.getCentreX(), cy = area.getCentreY() - 2.0f;
    const float scale = toggleHardware::scaleFor (area.getWidth(), area.getHeight());
    g.addTransform (juce::AffineTransform::scale (scale, scale, cx, cy));
    const auto shell = juce::Rectangle<float> (toggleHardware::shellWidth, 40.5f).withCentre ({ cx, cy });
    const auto contact = juce::Rectangle<float> (22.0f, 21.0f).withCentre ({ cx + 1.1f, cy + 1.8f });
    // The shaft projects beyond its collar in the lower position.
    if (! on)
    {
        const auto end = juce::Point<float> (cx + 2.6f, cy + 14.8f);
        g.setGradientFill (juce::ColourGradient (juce::Colour (0x79000000), end.x, end.y,
                                                 juce::Colours::transparentBlack, end.x + 4.5f, end.y, true));
        g.fillEllipse (juce::Rectangle<float> (9.0f, 9.0f).withCentre (end));
    }
    g.setColour (juce::Colours::black.withAlpha (0.25f));
    g.fillEllipse (contact.expanded (1.6f));
    g.setColour (juce::Colours::black.withAlpha (0.49f));
    g.fillEllipse (contact);
    g.setOpacity (1.0f);
    g.drawImage (hardware::toggle (! on), shell, juce::RectanglePlacement::stretchToFit);

    const juce::Point<float> centre { cx + toggleHardware::lampOffsetX, cy - 8.0f };
    const auto lens = juce::Rectangle<float> (toggleHardware::lampDiameter, toggleHardware::lampDiameter).withCentre (centre);
    if (on)
    {
        const float radius = 5.9f;
        g.setGradientFill (juce::ColourGradient (indicator.withAlpha (0.31f), centre.x, centre.y,
                                                 indicator.withAlpha (0.0f), centre.x + radius, centre.y, true));
        g.fillEllipse (lens.expanded (radius - 3.0f));
    }
    const auto rim = lens.expanded (toggleHardware::lampRimWidth);
    g.setColour (juce::Colour (0x9a08090a));
    g.fillEllipse (rim.translated (0.6f, 0.8f));
    g.setGradientFill (juce::ColourGradient (juce::Colour (0xffa6a39c), rim.getX(), rim.getY(),
                                             juce::Colour (0xff17181a), rim.getRight(), rim.getBottom(), false));
    g.fillEllipse (rim);
    g.setColour (juce::Colour (0xff191717));
    g.fillEllipse (lens.expanded (0.35f));

    const auto die = centre.translated (-0.45f, -0.45f);
    const auto hot = indicator.interpolatedWith (juce::Colour (0xffffebbf), 0.68f);
    juce::ColourGradient glass (on ? hot : juce::Colour (0xff635746), die.x, die.y,
                                on ? indicator.darker (1.05f) : juce::Colour (0xff161412),
                                centre.x + 3.15f, centre.y + 0.7f, true);
    glass.addColour (0.45, on ? indicator : juce::Colour (0xff393127));
    g.setGradientFill (glass);
    g.fillEllipse (lens);
    g.setColour (on ? juce::Colour (0xffffe9bc) : juce::Colour (0x53fff3d6));
    g.fillEllipse (juce::Rectangle<float> (on ? 1.55f : 1.7f, on ? 1.15f : 0.6f)
                       .withCentre (on ? die : centre.translated (-0.9f, -1.1f)));
    juce::ignoreUnused (solo);
}

// A lever has a direction, not a click action. Distances are in panel pixels.
class LeverGesture : public juce::Component
{
public:
    void mouseDown (const juce::MouseEvent& e) override
    {
        tracking = e.mods.isLeftButtonDown();
        anchorY = e.position.y;
    }

    void mouseDrag (const juce::MouseEvent& e) override
    {
        if (! tracking || std::abs (e.position.y - anchorY) < 5.0f) return;
        const bool up = e.position.y < anchorY;
        tracking = false;
        requestLeverState (up);
    }

    void mouseUp (const juce::MouseEvent&) override { tracking = false; }

protected:
    virtual void requestLeverState (bool) = 0;

private:
    float anchorY = 0.0f;
    bool tracking = false;
};

class PowerPill : public LeverGesture
{
public:
    explicit PowerPill (juce::Colour accentCol, const juce::String& onText = "ON", const juce::String& offText = "OFF")
        : accent (accentCol), onLabel (onText), offLabel (offText)
    {
        setMouseCursor (juce::MouseCursor::PointingHandCursor);
    }

    void bind (juce::AudioProcessorValueTreeState& apvts, const juce::String& paramId)
    {
        if (auto* p = apvts.getParameter (paramId))
        {
            att = std::make_unique<juce::ParameterAttachment> (*p, [this] (float v) {
                isOn = v >= 0.5f;
                repaint();
                // 只有用户点出来的变化才带回手势标记：外部自动化/预设不该改编辑焦点
                const bool fromUser = userGesture;
                userGesture = false;
                if (onToggle) onToggle (isOn, fromUser);
            });
            att->sendInitialUpdate();
        }
    }

    bool getState() const noexcept { return isOn; }
    std::function<void (bool, bool userGesture)> onToggle;

    std::function<void (bool)> onRequest;

    void setState (bool on)
    {
        if (isOn != on) { isOn = on; repaint(); }
    }

    void requestLeverState (bool up) override
    {
        if (up == isOn) return;
        if (onRequest)
        {
            onRequest (up);
            return;
        }
        if (att)
        {
            userGesture = true;
            att->setValueAsCompleteGesture (up ? 1.0f : 0.0f);
            userGesture = false;
        }
    }

    void paint (juce::Graphics& g) override
    {
        drawToggleHardware (g, getLocalBounds().toFloat(), isOn, false, accent);
        juce::ignoreUnused (onLabel, offLabel);
    }

private:
    juce::Colour accent;
    juce::String onLabel, offLabel;
    bool isOn = false;
    bool userGesture = false;
    std::unique_ptr<juce::ParameterAttachment> att;
};

// ============================================================================
// 耳机监听按钮（solo1 / solo2 互斥）
// ============================================================================
class SoloButton : public LeverGesture
{
public:
    explicit SoloButton (juce::Colour accentCol) : accent (accentCol)
    {
        setMouseCursor (juce::MouseCursor::PointingHandCursor);
    }

    void bind (juce::AudioProcessorValueTreeState& apvts, const juce::String& myId, const juce::String& otherId)
    {
        otherParam = apvts.getParameter (otherId);
        if (auto* p = apvts.getParameter (myId))
        {
            att = std::make_unique<juce::ParameterAttachment> (*p, [this] (float v) {
                active = v >= 0.5f;
                repaint();
            });
            att->sendInitialUpdate();
        }
    }

    // 耳机图标旁加文字：启停（ON/OFF）与独听（SOLO）不只靠颜色区分
    void setShowLabel (bool s) { if (showLabel != s) { showLabel = s; repaint(); } }

    void requestLeverState (bool up) override
    {
        if (! att || up == active) return;
        if (up && otherParam != nullptr)
            otherParam->setValueNotifyingHost (0.0f);
        att->setValueAsCompleteGesture (up ? 1.0f : 0.0f);
    }

    void paint (juce::Graphics& g) override
    {
        drawToggleHardware (g, getLocalBounds().toFloat(), active, true, Theme::silk);
        juce::ignoreUnused (showLabel);
    }

private:
    juce::Colour accent;
    bool active = false;
    bool showLabel = false;
    juce::RangedAudioParameter* otherParam = nullptr;
    std::unique_ptr<juce::ParameterAttachment> att;
};

// ============================================================================
// 分段切换按钮组（2~4 选项，直接绑定 AudioParameterChoice）
// ============================================================================
class SegmentedSwitch : public juce::Component
{
public:
    SegmentedSwitch (juce::StringArray labels, juce::Colour accentCol)
        : items (std::move (labels)), accent (accentCol)
    {
        setMouseCursor (juce::MouseCursor::PointingHandCursor);
    }

    void bind (juce::AudioProcessorValueTreeState& apvts, const juce::String& paramId)
    {
        if (auto* p = apvts.getParameter (paramId))
        {
            att = std::make_unique<juce::ParameterAttachment> (*p, [this] (float v) {
                const int idx = juce::jlimit (0, juce::jmax (1, items.size() - 1), (int) std::lround (v));
                if (selected != idx)
                {
                    selected = idx;
                    repaint();
                    if (onChange) onChange (selected);
                }
            });
            att->sendInitialUpdate();
            if (onChange) onChange (selected);
        }
    }

    int getSelectedIndex() const noexcept { return selected; }
    void setDimmed (bool d) { if (dimmed != d) { dimmed = d; repaint(); } }

    // flat：嵌在别的小框里时不画自己的圆角底与描边

    std::function<void (int)> onChange;
    std::function<void()> onUserInteraction;

    void mouseDown (const juce::MouseEvent& e) override
    {
        if (items.isEmpty()) return;
        if (onUserInteraction) onUserInteraction();
        const float segW = (float) getWidth() / (float) items.size();
        const int idx = items.size() == 1 ? 1 - selected
                                          : juce::jlimit (0, items.size() - 1, (int) (e.position.x / segW));
        if (att)
            att->setValueAsCompleteGesture ((float) idx);
    }

    void paint (juce::Graphics& g) override
    {
        if (items.isEmpty()) return;
        const float alpha = dimmed ? 0.45f : 1.0f;
        auto r = getLocalBounds().toFloat().reduced (0.5f);
        g.setColour (juce::Colour (0xff171714).withAlpha (alpha));
        g.fillRoundedRectangle (r, 3.0f);

        const float segW = (r.getWidth() - 2.0f) / (float) items.size();

        for (int i = 0; i < items.size(); ++i)
        {
            auto sr = juce::Rectangle<float> (r.getX() + 1.0f + (float) i * segW,
                                              r.getY() + 1.0f, segW, r.getHeight() - 2.0f).reduced (1.0f);
            const bool isSel = items.size() == 1 ? (selected != 0) : (i == selected);
            const auto cap = drawHardwareKeyCap (g, sr, isSel, false, alpha);

            const float size = juce::jlimit (10.0f, 14.0f, cap.getHeight() * 0.47f);
            const auto textArea = cap.translated (0.0f, isSel ? 0.5f : 0.0f);
            const auto text = items[i].toUpperCase();
            const auto font = Theme::font (size, true);
            juce::GlyphArrangement glyphs;
            if (text.containsChar ('\n'))
            {
                const auto lines = juce::StringArray::fromLines (text);
                auto rows = textArea.withSizeKeepingCentre (textArea.getWidth(), juce::jmin (textArea.getHeight(), size * 1.9f));
                const float h = rows.getHeight() / (float) lines.size();
                for (const auto& line : lines)
                {
                    const auto row = rows.removeFromTop (h);
                    glyphs.addFittedText (font, line, row.getX(), row.getY(), row.getWidth(), row.getHeight(), juce::Justification::centred, 1);
                }
            }
            else
                glyphs.addFittedText (font, text, textArea.getX(), textArea.getY(),
                                      textArea.getWidth(), textArea.getHeight(), juce::Justification::centred, 1);
            juce::Path lettering;
            glyphs.createPath (lettering);
            if (isSel)
            {
                juce::Path mask;
                mask.addRoundedRectangle (cap.reduced (0.65f), 1.8f);
                juce::Graphics::ScopedSaveState save (g);
                g.reduceClipRegion (mask);
                const auto light = juce::Colour (0xfffffaf1).interpolatedWith (accent, 0.07f);
                const auto centre = textArea.getCentre();
                juce::ColourGradient glow (light.withAlpha (0.16f * alpha), centre.x, centre.y,
                                            light.withAlpha (0.0f), centre.x + cap.getWidth() * 0.39f, centre.y, true);
                g.setGradientFill (glow);
                g.fillRect (cap);
                g.setColour (light.withAlpha (0.15f * alpha));
                g.strokePath (lettering, juce::PathStrokeType (2.2f, juce::PathStrokeType::curved));
                g.setColour (light.withAlpha (0.28f * alpha));
                g.strokePath (lettering, juce::PathStrokeType (1.0f, juce::PathStrokeType::curved));
                g.setColour (light.withAlpha (alpha));
                g.fillPath (lettering);
            }
            else
            {
                g.setColour (juce::Colour (0xff292822).withAlpha (alpha));
                g.fillPath (lettering);
            }
        }
    }

private:
    juce::StringArray items;
    juce::Colour accent;
    int selected = 0;
    bool dimmed = false;
    std::unique_ptr<juce::ParameterAttachment> att;
};

// ============================================================================
// 大号可拖数值框：SUB 1 FREQ（显示整数 Hz + 音名）或 SUB 2 SHIFT（显示半音）
// ============================================================================
class DragValueBox : public juce::Component
{
public:
    enum class Mode { Frequency, Semitones };

    DragValueBox (Mode m, const juce::String& titleText, juce::Colour accentCol)
        : mode (m), title (titleText), accent (accentCol)
    {
        setMouseCursor (juce::MouseCursor::UpDownResizeCursor);
    }

    void bind (juce::AudioProcessorValueTreeState& apvts, const juce::String& paramId)
    {
        param = apvts.getParameter (paramId);
        if (param != nullptr)
        {
            att = std::make_unique<juce::ParameterAttachment> (*param, [this] (float v) {
                value = v;
                repaint();
            });
            att->sendInitialUpdate();
        }
    }

    // FREQ 模式：v1_snap 决定读数是 Hz 还是音名（0 = 不吸附，1 = 吸附到半音）
    void bindSnapMode (juce::AudioProcessorValueTreeState& apvts, const char* paramId)
    {
        snapParam = apvts.getParameter (paramId);
        repaint();
    }

    void setDisplayOverride (float liveFreqHz, int liveMidi)
    {
        overrideFreq = liveFreqHz;
        overrideMidi = liveMidi;
        repaint();
    }

    void setDimmed (bool d) { if (dimmed != d) { dimmed = d; repaint(); } }

    // flat：嵌在别的小框里时不画自己的圆角底与描边
    void setFlat (bool f) { if (flat != f) { flat = f; repaint(); } }

    // 主读数模式：不画左列的 FREQ / NOTE（吸附模式交给卡片上的独立三档开关，避免两处抢同一个参数）
    void setShowModeColumn (bool s) { if (showModeColumn != s) { showModeColumn = s; repaint(); } }

    void mouseDown (const juce::MouseEvent& e) override
    {
        if (e.mods.isPopupMenu())
        {
            openDirectEdit();
            return;
        }
        if (param == nullptr || att == nullptr) return;

        if (onUserInteraction) onUserInteraction();

        // 左列是模式选择：上行 OFF+FREQ（不吸附，显示 Hz）、下行 NOTE（吸附，显示音名）
        if (mode == Mode::Frequency && snapParam != nullptr && showModeColumn)
        {
            auto col = labelColumn();
            auto rowFreq = col.removeFromTop (19);
            col.removeFromTop (6);
            auto rowNote = col.removeFromTop (19);

            const bool onFreq = rowFreq.toFloat().contains (e.position);
            const bool onNote = rowNote.toFloat().contains (e.position);

            if (onFreq || onNote)
            {
                snapParam->setValueNotifyingHost (snapParam->convertTo0to1 (onNote ? 1.0f : 0.0f));
                repaint();
                return;
            }
        }

        dragNorm = param->convertTo0to1 (value);
        lastDragY = e.position.y;
        dragging = true;
        att->beginGesture();
    }

    void mouseDrag (const juce::MouseEvent& e) override
    {
        if (param == nullptr || att == nullptr || ! dragging) return;

        // 增量累加：换灵敏度只影响之后的位移，已走过的部分不会被重算
        const float pxRange = e.mods.isShiftDown() ? 1500.0f : 220.0f;
        const float dy = lastDragY - e.position.y;
        lastDragY = e.position.y;

        dragNorm = juce::jlimit (0.0f, 1.0f, dragNorm + dy / pxRange);
        att->setValueAsPartOfGesture (param->convertFrom0to1 (dragNorm));
    }

    void mouseUp (const juce::MouseEvent& e) override
    {
        if (dragging && att != nullptr)
        {
            dragging = false;
            att->endGesture();
        }

        juce::ignoreUnused (e);
    }

    void mouseDoubleClick (const juce::MouseEvent&) override
    {
        if (param == nullptr || att == nullptr) return;
        att->setValueAsCompleteGesture (param->convertFrom0to1 (param->getDefaultValue()));
    }

    void mouseWheelMove (const juce::MouseEvent& e, const juce::MouseWheelDetails& wheel) override
    {
        if (param == nullptr || att == nullptr) return;
        if (onUserInteraction) onUserInteraction();
        const float dir = wheel.deltaY > 0.0f ? 1.0f : -1.0f;
        if (mode == Mode::Semitones)
        {
            // 内部是音分：滚轮 10 音分，Shift 1 音分（保留 1 cent 精度）
            const float step = e.mods.isShiftDown() ? 1.0f : 10.0f;
            const float next = juce::jlimit (-1200.0f, 1200.0f, value + dir * step);
            att->setValueAsCompleteGesture (next);
        }
        else
        {
            const float step = e.mods.isShiftDown() ? 0.5f : 1.0f;
            const float next = juce::jlimit (20.0f, 500.0f, std::round (value) + dir * step);
            att->setValueAsCompleteGesture (next);
        }
    }

    void paint (juce::Graphics& g) override
    {
        const float alpha = dimmed ? 0.40f : 1.0f;
        auto r = getLocalBounds().toFloat().reduced (0.5f);

        if (! flat)
        {
            g.setColour (Theme::well);
            g.fillRoundedRectangle (r, 6.0f);
            g.setColour (isMouseOverOrDragging() ? accent.withAlpha (0.65f * alpha) : Theme::border);
            g.drawRoundedRectangle (r, 6.0f, 1.0f);
        }

        auto inner = getLocalBounds().reduced (6, 4);

        if (mode == Mode::Frequency)
        {
            // 左列只有两个选项：FREQ（不吸附，读数 Hz）/ NOTE（吸附，读数音名）
            const bool noteMode = snapIndex() >= 1;
            const float shownHz = (overrideFreq > 5.0f) ? overrideFreq : value;
            const int midi = (overrideMidi >= 0) ? overrideMidi : subadder::nearestMidi ((double) shownHz);

            if (! showModeColumn)
            {
                if (noteMode)
                {
                    const int oct = (midi / 12) - 1;
                    g.setFont (Theme::font (30.0f, true, true));
                    g.setColour (accent.withAlpha (alpha));
                    g.drawText (juce::String (subadder::noteNameOf (midi)) + juce::String (oct),
                                inner, juce::Justification::centred, false);
                }
                else
                {
                    g.setFont (Theme::font (28.0f, true, true));
                    g.setColour (accent.withAlpha (alpha));
                    g.drawText (Theme::hzText (shownHz), inner, juce::Justification::centred, false);
                }
                return;
            }

            auto col = labelColumn();
            // 两行作为一个整体在竖直方向居中，上下留白相等
            col = col.withSizeKeepingCentre (col.getWidth(), 19 + 6 + 19);

            auto drawMode = [&] (juce::Rectangle<int> row, const juce::String& text, bool selected)
            {
                g.setFont (Theme::font (10.5f, true));
                g.setColour ((selected ? accent : Theme::textSecondary).withAlpha (alpha));
                g.drawText (text, row, juce::Justification::centredLeft, false);

                if (selected)
                {
                    g.setColour (accent.withAlpha (0.85f * alpha));
                    g.fillRect (row.getX(), row.getBottom() - 1, juce::jmax (18, text.length() * 7), 1);
                }
            };

            auto row1 = col.removeFromTop (19);
            drawMode (row1, "FREQ", ! noteMode);

            col.removeFromTop (6);
            auto row2 = col.removeFromTop (19);
            drawMode (row2, "NOTE", noteMode);

            // 右侧：只显示一种读数，随上面的模式切换
            auto valueArea = valueColumn();

            if (noteMode)
            {
                const int oct = (midi / 12) - 1;
                g.setFont (Theme::font (26.0f, true, true));
                g.setColour (accent.withAlpha (alpha));
                g.drawText (juce::String (subadder::noteNameOf (midi)) + juce::String (oct),
                            valueArea, juce::Justification::centred, false);
            }
            else
            {
                g.setFont (Theme::font (22.0f, true, true));
                g.setColour (accent.withAlpha (alpha));
                g.drawText (Theme::hzText (shownHz), valueArea, juce::Justification::centred, false);
            }

            return;
        }

        g.setFont (Theme::font (9.5f, true));
        g.setColour (Theme::textSecondary.withAlpha (alpha));
        g.drawText (title, inner.removeFromTop (12), juce::Justification::centredLeft, false);

        {
            const float st = value / 100.0f;
            // 两位小数 = 1 音分；正数带 +，与「八度档」分开阅读
            const juce::String stStr = (st < 0.0f ? "" : "+") + juce::String (st, 2) + " st";

            g.setFont (Theme::font (22.0f, true, true));
            g.setColour ((std::abs (st) > 0.005f ? accent : Theme::textPrimary).withAlpha (alpha));
            g.drawText (stStr, inner, juce::Justification::centred, false);
        }
    }

private:
    juce::Rectangle<int> labelColumn() const
    {
        auto b = getLocalBounds().reduced (8, 6);
        return b.removeFromLeft (juce::jmin (78, b.getWidth() / 2));
    }

    juce::Rectangle<int> valueColumn() const
    {
        auto b = getLocalBounds().reduced (8, 6);
        b.removeFromLeft (juce::jmin (78, b.getWidth() / 2));
        return b;
    }

    int snapIndex() const
    {
        if (snapParam == nullptr) return 0;
        return (int) std::lround (snapParam->convertFrom0to1 (snapParam->getValue()));
    }

    void openDirectEdit()
    {
        if (param == nullptr || att == nullptr) return;
        const juce::String init = (mode == Mode::Frequency)
            ? juce::String ((int) std::lround (value))
            : juce::String (value / 100.0f, 2);

        showInlineNumberEditor (*this, getLocalBounds().reduced (6, 12), init, [this] (const juce::String& txt) {
            const juce::String clean = txt.retainCharacters ("0123456789.-+");
            if (clean.isEmpty()) return;
            float v = clean.getFloatValue();
            if (mode == Mode::Semitones)
                v = juce::jlimit (-1200.0f, 1200.0f, v * 100.0f);
            else
                v = juce::jlimit (20.0f, 500.0f, v);
            att->setValueAsCompleteGesture (v);
        });
    }

    Mode mode;
    juce::String title;
    juce::Colour accent;
    float value = 50.0f;
    float overrideFreq = 0.0f;
    int overrideMidi = -1;
    bool dimmed = false;
    float dragNorm = 0.0f;
    float lastDragY = 0.0f;
    bool dragging = false;
    bool flat = false;
    bool showModeColumn = true;

public:
    std::function<void()> onUserInteraction;

private:
    juce::RangedAudioParameter* param = nullptr;
    juce::RangedAudioParameter* snapParam = nullptr;
    std::unique_ptr<juce::ParameterAttachment> att;
};

// ============================================================================
// SUB 2 WIDTH 旋钮：绕分析带几何中心同步缩放 v2_bandLo / v2_bandHi
// ============================================================================
class WidthRatioKnob : public juce::Component
{
public:
    explicit WidthRatioKnob (juce::Colour accentCol) : knob ("WIDTH", accentCol, " oct", 2)
    {
        addAndMakeVisible (knob);
        knob.onUserInteraction = [this] { if (onUserInteraction) onUserInteraction(); };
    }

    std::function<void()> onUserInteraction;

    void bind (juce::AudioProcessorValueTreeState& apvts)
    {
        state = &apvts;
        loParam = apvts.getParameter ("v2_bandLo");
        hiParam = apvts.getParameter ("v2_bandHi");
        knob.bind (apvts, "v2_band");
        knob.onValueChanged = [this] (float oct) {
            if (syncing || loParam == nullptr || hiParam == nullptr)
                return;
            const float lo = loParam->convertFrom0to1 (loParam->getValue());
            const float hi = hiParam->convertFrom0to1 (hiParam->getValue());
            const float center = std::sqrt (juce::jmax (20.0f, lo) * juce::jmax (20.0f, hi));
            const float halfMul = std::pow (2.0f, oct * 0.5f);
            float newLo = juce::jlimit (20.0f, 480.0f, center / halfMul);
            float newHi = juce::jlimit (newLo * 1.15f, 500.0f, center * halfMul);
            if (newHi >= 500.0f)
                newLo = juce::jlimit (20.0f, 480.0f, 500.0f / std::pow (2.0f, oct));
            syncing = true;
            loParam->setValueNotifyingHost (loParam->convertTo0to1 (newLo));
            hiParam->setValueNotifyingHost (hiParam->convertTo0to1 (newHi));
            syncing = false;
        };
    }

    void syncFromBand()
    {
        if (syncing || loParam == nullptr || hiParam == nullptr || state == nullptr)
            return;
        const float lo = loParam->convertFrom0to1 (loParam->getValue());
        const float hi = hiParam->convertFrom0to1 (hiParam->getValue());
        if (lo > 0.0f && hi > lo)
        {
            const float oct = juce::jlimit (0.25f, 4.0f, std::log2 (hi / lo));
            if (std::abs ((float) knob.getSlider().getValue() - oct) > 0.03f)
            {
                syncing = true;
                knob.getSlider().setValue (oct, juce::dontSendNotification);
                syncing = false;
            }
        }
    }

    void setKnobDiameter (int px) { knob.setKnobDiameter (px); }
    void resized() override { knob.setBounds (getLocalBounds()); }

private:
    RotaryKnob knob;
    juce::AudioProcessorValueTreeState* state = nullptr;
    juce::RangedAudioParameter* loParam = nullptr;
    juce::RangedAudioParameter* hiParam = nullptr;
    bool syncing = false;
};

// ============================================================================
// 模块头部小电平条（SUB 1 / SUB 2 各自输出电平）
// ============================================================================
class MiniLevelBar : public juce::Component
{
public:
    explicit MiniLevelBar (juce::Colour accentCol) : accent (accentCol) {}

    void setPeakDb (float db, bool enabled)
    {
        active = enabled;
        const float target = enabled ? juce::jlimit (0.0f, 1.0f, (db + 60.0f) / 60.0f) : 0.0f;
        level = (target > level) ? target : (level * 0.84f);
        repaint();
    }

    void paint (juce::Graphics& g) override
    {
        auto r = getLocalBounds().toFloat().reduced (1.0f);
        g.setColour (Theme::well);
        g.fillRoundedRectangle (r, 2.0f);

        if (level > 0.01f)
        {
            const float h = r.getHeight() * level;
            auto fill = r.withTop (r.getBottom() - h);
            g.setColour (active ? accent : Theme::textMuted);
            g.fillRoundedRectangle (fill, 2.0f);
        }
    }

private:
    juce::Colour accent;
    float level = 0.0f;
    bool active = true;
};

// ============================================================================
// 「⋯」进阶抽屉按钮
// ============================================================================
class DrawerButton : public juce::Component
{
public:
    explicit DrawerButton (juce::Colour accentCol) : accent (accentCol)
    {
        setMouseCursor (juce::MouseCursor::PointingHandCursor);
    }

    void setOpen (bool o) { if (open != o) { open = o; repaint(); } }
    bool isOpen() const noexcept { return open; }
    std::function<void()> onClick;

    void mouseDown (const juce::MouseEvent&) override
    {
        if (onClick) onClick();
    }

    void paint (juce::Graphics& g) override
    {
        auto r = getLocalBounds().toFloat().reduced (0.5f);
        g.setColour (open ? Theme::panelHi : Theme::panelLo);
        g.fillRoundedRectangle (r, 3.0f);
        g.setColour (open ? Theme::amberDim : Theme::metalEdge);
        g.drawRoundedRectangle (r, 3.0f, 1.0f);

        // 三条横线（菜单图标），比三个点更容易认出来
        g.setColour (open ? Theme::amber : Theme::silkDim);
        const float cy = r.getCentreY();
        const float cx = r.getCentreX();
        for (int i = -1; i <= 1; ++i)
            g.fillRoundedRectangle (cx - 5.0f, cy + (float) i * 3.0f - 0.75f, 10.0f, 1.5f, 0.75f);
    }

private:
    juce::Colour accent;
    bool open = false;
};

// ============================================================================
// 数值气泡：拖动旋钮时在鼠标附近浮出一个小窗（Serum 那种），松手消失
// ============================================================================
// ============================================================================
// 琥珀读数牌：烟色底、细金属边、常驻数值（不参与拖动）
// ============================================================================
class ValuePlate : public juce::Component
{
public:
    void setText (juce::String value)
    {
        if (noteMode || text != value) { noteMode = false; text = std::move (value); repaint(); }
    }

    void setNote (const juce::String& name, int octave)
    {
        const auto fields = name.substring (0, 1) + (name.length() > 1 ? name.substring (1, 2) : " ");
        const auto octaveText = juce::String (octave);
        if (! noteMode || text != fields || octaveLabel != octaveText)
        {
            noteMode = true; text = fields; octaveLabel = octaveText; repaint();
        }
    }

    void setTextSize (float size) { textSize = size; repaint(); }
    void setFixedFields (juce::String unit, int characters, bool sign)
    {
        fixedUnit = std::move (unit);
        numberCharacters = characters;
        reserveSign = sign;
        repaint();
    }

    void paint (juce::Graphics& g) override
    {
        const auto b = getLocalBounds();
        // The metal lip is fixed. The smoked lens contains live type at every value.
        {
            juce::Graphics::ScopedSaveState restore (g);
            g.excludeClipRegion (b.reduced (5, 5));
            hardware::drawDetail (g, { 81, 839, 174, 58 }, b);
        }
        const auto glass = b.reduced (4).toFloat();
        juce::Path lens;
        lens.addRoundedRectangle (glass, 2.0f);
        juce::Graphics::ScopedSaveState save (g);
        g.reduceClipRegion (lens);
        juce::ColourGradient tint (juce::Colour (0xff1b140e), glass.getX(), glass.getY(),
                                   juce::Colour (0xff0a0705), glass.getRight(), glass.getBottom(), false);
        g.setGradientFill (tint);
        g.fillRect (glass);
        const auto centre = glass.getCentre();
        g.setGradientFill (juce::ColourGradient (juce::Colour (0x13e88522), centre.x, centre.y,
                                                 juce::Colour (0x00e88522), glass.getRight(), centre.y, true));
        g.fillRect (glass);
        g.setGradientFill (juce::ColourGradient (juce::Colour (0x28fff1d3), glass.getX(), glass.getY(),
                                                 juce::Colour (0x00fff1d3), glass.getRight(), glass.getY(), false));
        g.fillRect (glass.getX() + 2.0f, glass.getY() + 0.7f, glass.getWidth() - 4.0f, 0.9f);
        const auto ink = juce::Colour (0xffffda8b);
        const auto ghost = juce::Colour (0x16f5b966);
        if (fixedUnit.isEmpty() || numberCharacters == 0)
        {
            drawDisplayText (g, text, glass.reduced (4.0f, 0.0f), textSize, ink);
            return;
        }

        const float unitSize = textSize * 0.86f;
        const float slot = textSize * 0.65f;
        const float unitWidth = unitSize * 0.66f * (float) fixedUnit.length();
        const float gap = fixedUnit.startsWithChar (':') ? 0.0f : slot * 0.30f;
        const float cellCount = (float) (numberCharacters + (reserveSign ? 1 : 0));
        const float fieldWidth = juce::jmin (glass.getWidth() - 4.0f, slot * cellCount + gap + unitWidth);
        const float cellWidth = (fieldWidth - unitWidth - gap) / cellCount;
        if (cellWidth <= 0.0f) return;
        auto fields = glass.withSizeKeepingCentre (fieldWidth, glass.getHeight());
        const auto drawCell = [&] (const juce::String& ch, const juce::String& unlit, juce::Rectangle<float> cell)
        {
            const bool lit = ch.trim().isNotEmpty();
            drawDisplayText (g, lit ? ch : unlit, cell, textSize, lit ? ink : ghost);
        };

        if (noteMode)
        {
            drawCell (text.substring (0, 1), "A", fields.removeFromLeft (cellWidth));
            drawCell (text.substring (1, 2), "#", fields.removeFromLeft (cellWidth));
            drawCell (octaveLabel, "8", fields.removeFromLeft (cellWidth));
            fields.removeFromLeft (gap);
            drawDisplayText (g, fixedUnit, fields, unitSize, ghost);
            return;
        }

        const bool numeric = text.endsWith (fixedUnit);
        auto number = numeric ? text.dropLastCharacters (fixedUnit.length()).trim() : juce::String();
        if (! numeric && text.isNotEmpty())
        {
            drawDisplayText (g, text, fields, textSize, ink);
            return;
        }
        if (reserveSign)
        {
            auto signCell = fields.removeFromLeft (cellWidth);
            if (number.startsWithChar ('+') || number.startsWithChar ('-'))
            {
                drawCell (number.substring (0, 1), "+", signCell);
                number = number.substring (1);
            }
            else
                drawCell ({}, "+", signCell);
        }
        const int pad = juce::jmax (0, numberCharacters - number.length());
        for (int i = 0; i < numberCharacters; ++i)
            drawCell (i < pad ? juce::String() : number.substring (i - pad, i - pad + 1), "8",
                      fields.removeFromLeft (cellWidth));
        fields.removeFromLeft (gap);
        drawDisplayText (g, fixedUnit, fields, unitSize, numeric ? ink : ghost);
    }

private:
    juce::String text, octaveLabel;
    juce::String fixedUnit;
    int numberCharacters = 0;
    bool reserveSign = false;
    bool noteMode = false;
    float textSize = 28.0f;
};

// ============================================================================
// 三档机械八度选择器：界面 0 / -1 / -2，参数映射仍是 Same / -1 / -2
// ============================================================================
class OctaveSelector : public juce::Component, private juce::Timer
{
public:
    ~OctaveSelector() override { if (dragging && att) att->endGesture(); }
    int getSelectedRow() const noexcept { return selected; }
    void bind (juce::AudioProcessorValueTreeState& apvts)
    {
        param = apvts.getParameter ("v2_oct");
        if (param != nullptr)
        {
            att = std::make_unique<juce::ParameterAttachment> (*param, [this] (float v) {
                const int idx = juce::jlimit (0, 2, (int) std::lround (v));
                static const int paramToRow[3] = { 1, 2, 0 };   // -1 -> row1, -2 -> row2, Same -> row0
                selected = paramToRow[idx];
                if (! writing)
                {
                    visualRow = (float) selected;
                    anchorRow = visualRow;
                    anchorY = lastY;
                    stopTimer();
                }
                repaint();
            });
            att->sendInitialUpdate();
        }
    }

    std::function<void()> onUserInteraction;

    void mouseDown (const juce::MouseEvent& e) override
    {
        if (param == nullptr || ! e.mods.isLeftButtonDown()) return;
        if (onUserInteraction) onUserInteraction();
        stopTimer();
        dragging = true;
        moved = false;
        anchorY = downY = lastY = e.position.y;
        anchorRow = visualRow;
        att->beginGesture();
    }

    void mouseDrag (const juce::MouseEvent& e) override
    {
        if (! dragging) return;
        lastY = e.position.y;
        moved = moved || std::abs (lastY - downY) > 5.0f;
        if (! moved) return;
        visualRow = juce::jlimit (0.0f, 2.0f, anchorRow - (lastY - anchorY) / rowHeight());
        int nextRow = selected;
        while (nextRow < 2 && visualRow > (float) nextRow + 0.57f) ++nextRow;
        while (nextRow > 0 && visualRow < (float) nextRow - 0.57f) --nextRow;
        writeRow (nextRow, false);
        repaint();
    }

    void mouseUp (const juce::MouseEvent& e) override
    {
        if (! dragging) return;
        if (! moved && std::abs (e.position.y - downY) <= 5.0f)
            writeRow (selected + (int) std::lround ((e.position.y - getHeight() * 0.5f) / rowHeight()), false);
        dragging = false;
        att->endGesture();
        startTimerHz (60);
    }

    void mouseWheelMove (const juce::MouseEvent&, const juce::MouseWheelDetails& w) override
    {
        if (! att || dragging || w.deltaY == 0.0f || w.isInertial) return;
        if (! w.isSmooth)
        {
            if (onUserInteraction) onUserInteraction();
            writeRow (selected + (w.deltaY > 0.0f ? -1 : 1), true);
            startTimerHz (60);
            return;
        }
        if (onUserInteraction) onUserInteraction();
        const double now = juce::Time::getMillisecondCounterHiRes();
        if (now - lastWheelMs > 350.0) wheelRemainder = 0.0f;
        lastWheelMs = now;
        wheelRemainder += w.deltaY * 10.0f;
        const int steps = (int) wheelRemainder;
        if (steps == 0) return;
        wheelRemainder -= (float) steps;
        writeRow (selected - steps, true);
        if (selected == 0 || selected == 2) wheelRemainder = 0.0f;
        startTimerHz (60);
    }

    void paint (juce::Graphics& g) override
    {
        const auto bounds = getLocalBounds().toFloat();
        g.setColour (juce::Colours::black.withAlpha (0.44f));
        g.fillRoundedRectangle (bounds.reduced (2.0f).translated (0.5f, 1.5f), 7.0f);
        g.setOpacity (1.0f);
        hardware::drawDetail (g, { 701, 606, 180, 199 }, getLocalBounds());
        // The lettering and both grip bands sit on the same rotating drum.
        constexpr float step = 0.72f;
        const auto opening = bounds.reduced (0.0f, bounds.getHeight() * 0.056f);
        const float w = bounds.getWidth();
        for (float x : { 0.070f, 0.721f })
        {
            const auto rail = opening.withX (w * x).withWidth (w * 0.209f);
            juce::Graphics::ScopedSaveState save (g);
            juce::Path mask;
            mask.addRoundedRectangle (rail, 3.0f);
            g.reduceClipRegion (mask);
            hardware::drawOctaveRail (g, rail, visualRow);
        }
        const auto r = opening.withX (w * 0.279f).withWidth (w * 0.442f);
        g.saveState();
        juce::Path aperture;
        aperture.addRoundedRectangle (r, 4.0f);
        g.reduceClipRegion (aperture);
        juce::ColourGradient cylinder (juce::Colour (0xff181817), r.getX(), r.getY(),
                                       juce::Colour (0xff161512), r.getX(), r.getBottom(), false);
        cylinder.addColour (0.32, juce::Colour (0xff363636));
        cylinder.addColour (0.56, juce::Colour (0xff282827));
        g.setGradientFill (cylinder);
        g.fillRect (r);
        juce::Random grain (518);
        for (int i = 0; i < 950; ++i)
        {
            const float x = r.getX() + grain.nextFloat() * r.getWidth();
            const float y = r.getY() + grain.nextFloat() * r.getHeight();
            g.setColour ((i % 2 == 0 ? juce::Colours::white : juce::Colours::black).withAlpha (0.055f));
            g.fillRect (x, y, 0.85f, 0.85f);
        }
        const float radius = r.getHeight() * 0.65f;
        const auto projectedY = [&] (float angle) { return r.getCentreY() + radius * std::sin (angle); };
        const auto font = Theme::font (25.0f, true, true);
        const juce::String labels[] { "0", juce::String::fromUTF8 ("−1"), juce::String::fromUTF8 ("−2") };
        for (int i = 0; i < 3; ++i)
        {
            const float angle = ((float) i - visualRow) * step;
            const float seamAngle = angle + step * 0.5f;
            if (i < 2 && std::abs (seamAngle) < 1.15f)
            {
                const float y = projectedY (seamAngle);
                g.setColour (juce::Colours::black.withAlpha (0.65f));
                g.fillRect (r.getX(), y, r.getWidth(), 1.3f);
            }
            if (std::abs (angle) >= 1.15f)
                continue;

            juce::GlyphArrangement glyphs;
            glyphs.addLineOfText (font, labels[i], 0.0f, 0.0f);
            juce::Path lettering;
            glyphs.createPath (lettering);
            const auto centre = lettering.getBounds().getCentre();
            const float squeeze = std::cos (angle);
            lettering.applyTransform (juce::AffineTransform::translation (-centre.x, -centre.y)
                .scaled (0.87f + 0.13f * squeeze, squeeze)
                .translated (r.getCentreX(), projectedY (angle)));
            g.setColour (Theme::silk.withAlpha (0.55f + 0.45f * squeeze));
            g.fillPath (lettering);
        }
        juce::ColourGradient shade (juce::Colours::black.withAlpha (0.32f), r.getX(), r.getY(),
                                   juce::Colours::transparentBlack, r.getX(), r.getCentreY(), false);
        g.setGradientFill (shade); g.fillRect (r.withHeight (r.getHeight() * 0.5f));
        shade = juce::ColourGradient (juce::Colours::transparentBlack, r.getX(), r.getCentreY(),
                                     juce::Colours::black.withAlpha (0.32f), r.getX(), r.getBottom(), false);
        g.setGradientFill (shade); g.fillRect (r.withY (r.getCentreY()).withHeight (r.getHeight() * 0.5f));
        g.restoreState();

        g.setColour (Theme::amber);
        g.fillRect (r.getX() - 3.0f, r.getCentreY() - 1.0f, 5.0f, 2.0f);
        g.fillRect (r.getRight() - 2.0f, r.getCentreY() - 1.0f, 5.0f, 2.0f);
    }

private:
    float rowHeight() const { return juce::jmax (12.0f, (float) getHeight() / 3.0f); }
    void writeRow (int row, bool complete)
    {
        row = juce::jlimit (0, 2, row);
        if (row == selected || ! att) return;
        static constexpr int mapping[] { 2, 0, 1 };
        writing = true;
        if (complete) att->setValueAsCompleteGesture ((float) mapping[row]);
        else att->setValueAsPartOfGesture ((float) mapping[row]);
        writing = false;
    }
    void timerCallback() override
    {
        visualRow += ((float) selected - visualRow) * 0.32f;
        if (std::abs (visualRow - (float) selected) < 0.002f)
        { visualRow = (float) selected; stopTimer(); }
        repaint();
    }
    juce::RangedAudioParameter* param = nullptr;
    std::unique_ptr<juce::ParameterAttachment> att;
    int selected = 0;
    bool dragging = false, moved = false, writing = false;
    float visualRow = 0.0f, anchorRow = 0.0f, anchorY = 0.0f, downY = 0.0f, lastY = 0.0f;
    float wheelRemainder = 0.0f;
    double lastWheelMs = 0.0;
};

class ValueBubble : public juce::Component
{
public:
    ValueBubble()
    {
        setInterceptsMouseClicks (false, false);
        setAlwaysOnTop (true);
    }

    // anchorInParent = 来源控件在本组件父级里的矩形；气泡摆在它正下方，装不下就翻到上方
    void showText (const juce::String& t, juce::Rectangle<int> anchorInParent)
    {
        text = t;
        const int w = juce::jmax (86, 20 + (int) text.length() * 7);
        const int h = 24;
        setSize (w, h);

        const int cx = anchorInParent.getCentreX();
        int x = cx - w / 2;
        int y = anchorInParent.getBottom() + 4;

        if (auto* parent = getParentComponent())
        {
            x = juce::jlimit (0, juce::jmax (0, parent->getWidth() - w), x);

            if (y + h > parent->getHeight() - 2)
                y = anchorInParent.getY() - h - 4;      // 下面放不下就放到控件上方
        }

        setTopLeftPosition (x, y);
        setVisible (true);
        toFront (false);
        repaint();
    }

    void hideBubble() { setVisible (false); }

    void paint (juce::Graphics& g) override
    {
        auto r = getLocalBounds().toFloat().reduced (1.0f);
        g.setColour (juce::Colour (0xf5141619));
        g.fillRoundedRectangle (r, 6.0f);
        g.setColour (Theme::borderBright);
        g.drawRoundedRectangle (r, 6.0f, 1.0f);

        g.setFont (Theme::font (11.5f, false, true));
        g.setColour (Theme::textPrimary);
        g.drawText (text, getLocalBounds(), juce::Justification::centred, false);
    }

private:
    juce::String text;
};

} // namespace subui
