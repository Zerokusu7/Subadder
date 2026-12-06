#pragma once

#include <JuceHeader.h>
#include "Theme.h"
#include "Controls.h"

#include <cmath>

namespace subui
{

// 整高竖推子 + 实时电平表 + dB 读数（用于左侧 IN、右侧 OUT）
class FaderStrip : public juce::Component
{
public:
    FaderStrip (const juce::String& titleText, juce::Colour accentCol)
        : title (titleText), accent (accentCol)
    {
    }

    void bind (juce::AudioProcessorValueTreeState& apvts, const juce::String& paramId)
    {
        param = apvts.getParameter (paramId);
        if (param != nullptr)
        {
            att = std::make_unique<juce::ParameterAttachment> (*param, [this] (float v) {
                gainDb = v;
                repaint();
            });
            att->sendInitialUpdate();
        }
    }

    void setPeakDb (float db)
    {
        // 峰值文字走缓释（约 36 dB/s），避免数字每帧乱跳
        shownDb = (db > shownDb) ? db : juce::jmax (db, shownDb - 0.6f);
        peakDb = db;
        const float target = subui::levelScale::norm (db);
        meterLevel = (target > meterLevel) ? target : (meterLevel * 0.86f);
        if (target >= peakHold)
        {
            peakHold = target;
            peakHoldFrames = 45;
        }
        else if (peakHoldFrames > 0)
        {
            --peakHoldFrames;
        }
        else
        {
            peakHold *= 0.94f;
        }
        repaint();
    }

    void mouseDown (const juce::MouseEvent& e) override
    {
        if (e.mods.isPopupMenu())
        {
            openDirectEdit();
            return;
        }
        if (param == nullptr || att == nullptr) return;
        const auto tr = trackRect();
        if (! tr.expanded (16.0f, 10.0f).contains (e.position))
            return;

        dragging = true;
        dragDb = gainDb;
        lastDragY = e.position.y;
        att->beginGesture();

        // 若点在滑块帽外，按相对拖动或直接跳转（仅直接按在轨道内且非 Shift）
        const float capY = yOfDb (gainDb, tr);
        if (! e.mods.isShiftDown() && std::abs (e.position.y - capY) > 12.0f)
        {
            dragDb = dbOfY (e.position.y, tr);
            att->setValueAsPartOfGesture (dragDb);
            lastDragY = e.position.y;
        }
    }

    void mouseDrag (const juce::MouseEvent& e) override
    {
        if (! dragging || param == nullptr || att == nullptr) return;
        const auto tr = trackRect();

        // 增量累加：Shift 只改变之后的每像素 dB，不重算已拖过的位移
        const float scale = e.mods.isShiftDown() ? 0.16f : 1.0f;
        const float dbPerPx = 48.0f / juce::jmax (40.0f, tr.getHeight());
        const float dy = lastDragY - e.position.y;
        lastDragY = e.position.y;

        dragDb = juce::jlimit (-24.0f, 24.0f, dragDb + dy * dbPerPx * scale);
        att->setValueAsPartOfGesture (dragDb);
    }

    void mouseUp (const juce::MouseEvent&) override
    {
        if (dragging && att != nullptr)
        {
            att->endGesture();
            dragging = false;
        }
    }

    void mouseDoubleClick (const juce::MouseEvent&) override
    {
        if (att != nullptr)
            att->setValueAsCompleteGesture (0.0f);
    }

    void mouseWheelMove (const juce::MouseEvent& e, const juce::MouseWheelDetails& wheel) override
    {
        if (att == nullptr) return;
        const float step = e.mods.isShiftDown() ? 0.1f : 0.5f;
        const float next = juce::jlimit (-24.0f, 24.0f, gainDb + (wheel.deltaY > 0.0f ? step : -step));
        att->setValueAsCompleteGesture (next);
    }

    void paint (juce::Graphics& g) override
    {
        auto b = getLocalBounds();

        // 标题
        g.setFont (Theme::font (10.5f, true));
        g.setColour (Theme::textSecondary);
        g.drawText (title, b.removeFromTop (20), juce::Justification::centred, false);

        // 底部：增益值 + 实时峰值读数（旁边那根会动的条对应的数字）
        auto bot = b.removeFromBottom (30);
        auto gainRow = bot.removeFromTop (17);

        const juce::String dbStr = (std::abs (gainDb) < 0.05f ? "0.0" :
                                    ((gainDb > 0.0f ? "+" : "") + juce::String (gainDb, 1)));
        g.setFont (Theme::font (11.0f, false, true));
        g.setColour (std::abs (gainDb) > 0.05f ? Theme::textPrimary : Theme::textSecondary);
        g.drawText (dbStr, gainRow, juce::Justification::centred, false);

        const juce::String pkStr = (shownDb > -59.5f)
            ? juce::String (shownDb, 1)
            : juce::String::fromUTF8 ("—");
        g.setFont (Theme::font (8.5f, false, true));
        g.setColour (shownDb > -1.0f ? Theme::danger : Theme::textMuted);
        g.drawText (pkStr, bot, juce::Justification::centred, false);

        const auto tr = trackRect();

        // 推子本身的刻度只保留短线（数值没用）；真正的数字放在右边的电平刻度上
        for (float tick : { 24.0f, 12.0f, 0.0f, -12.0f, -24.0f })
        {
            const float y = yOfDb (tick, tr);
            const bool zero = (tick == 0.0f);
            g.setColour (zero ? Theme::textSecondary.withAlpha (0.7f) : Theme::border);
            g.drawHorizontalLine ((int) std::lround (y), tr.getX() - (zero ? 9.0f : 5.0f), tr.getX() - 2.0f);
            g.drawHorizontalLine ((int) std::lround (y), tr.getRight() + 2.0f, tr.getRight() + (zero ? 9.0f : 5.0f));
        }

        // 槽背景（左半实时电平表 + 槽线）
        g.setColour (Theme::well);
        g.fillRoundedRectangle (tr, 3.0f);
        g.setColour (Theme::border);
        g.drawRoundedRectangle (tr, 3.0f, 1.0f);

        // 实时电平填充
        if (meterLevel > 0.005f)
        {
            auto inner = tr.reduced (2.0f);
            const float fillH = inner.getHeight() * meterLevel;
            auto mr = inner.withTop (inner.getBottom() - fillH);
            juce::ColourGradient grad (Theme::danger, inner.getX(), inner.getY(),
                                       accent, inner.getX(), inner.getBottom(), false);
            grad.addColour (0.22, Theme::bus);
            grad.addColour (0.55, accent);
            g.setGradientFill (grad);
            g.fillRoundedRectangle (mr, 1.5f);

            if (peakHold > 0.01f)
            {
                const float py = inner.getBottom() - inner.getHeight() * peakHold;
                g.setColour (peakHold > 0.96f ? Theme::danger : Theme::textPrimary.withAlpha (0.85f));
                g.fillRect (inner.getX(), py, inner.getWidth(), 1.5f);
            }
        }

        // 推子滑帽
        const float capY = yOfDb (gainDb, tr);
        auto cap = juce::Rectangle<float> (tr.getCentreX() - 16.0f, capY - 6.5f, 32.0f, 13.0f);
        g.setColour (dragging ? Theme::controlHover.brighter (0.15f) : Theme::controlBg.brighter (0.12f));
        g.fillRoundedRectangle (cap, 3.5f);
        g.setColour (dragging ? accent : Theme::borderBright);
        g.drawRoundedRectangle (cap, 3.5f, 1.0f);
        g.setColour (accent.withAlpha (0.95f));
        g.fillRect (cap.getX() + 4.0f, capY - 0.75f, cap.getWidth() - 8.0f, 1.5f);

        // 右侧刻度 = 当前音频电平（0 … -60 dBFS），不是推子值
        g.setFont (Theme::font (7.5f, false, true));

        for (float db : { 0.0f, -3.0f, -6.0f, -9.0f, -12.0f, -15.0f, -18.0f, -21.0f, -24.0f,
                          -30.0f, -36.0f, -45.0f, -60.0f })
        {
            const float lv = subui::levelScale::norm (db);
            const float y = tr.getBottom() - lv * tr.getHeight();
            const bool zero = (db == 0.0f);
            const bool major = (db == -24.0f);

            g.setColour (zero ? Theme::textSecondary
                              : (major ? Theme::textSecondary.withAlpha (0.8f) : Theme::textMuted.withAlpha (0.75f)));
            g.setFont (Theme::font (7.5f, false, true));
            g.drawText (juce::String ((int) db),
                        juce::Rectangle<float> (tr.getRight() + 11.0f, y - 5.0f, 22.0f, 10.0f),
                        juce::Justification::centredLeft, false);
        }
    }

private:
    juce::Rectangle<float> trackRect() const
    {
        auto b = getLocalBounds().toFloat();
        b.removeFromTop (24.0f);
        b.removeFromBottom (24.0f);
        const float w = 10.0f;
        return { b.getCentreX() - w * 0.5f, b.getY(), w, juce::jmax (40.0f, b.getHeight()) };
    }

    static float yOfDb (float db, const juce::Rectangle<float>& tr)
    {
        const float norm = juce::jlimit (0.0f, 1.0f, (db + 24.0f) / 48.0f);
        return tr.getBottom() - norm * tr.getHeight();
    }

    static float dbOfY (float y, const juce::Rectangle<float>& tr)
    {
        const float norm = juce::jlimit (0.0f, 1.0f, (tr.getBottom() - y) / juce::jmax (1.0f, tr.getHeight()));
        return -24.0f + norm * 48.0f;
    }

    void openDirectEdit()
    {
        if (att == nullptr) return;
        auto bot = getLocalBounds().removeFromBottom (22);
        showInlineNumberEditor (*this, bot, juce::String (gainDb, 1), [this] (const juce::String& txt) {
            const auto clean = txt.retainCharacters ("0123456789.-+");
            if (clean.isEmpty()) return;
            att->setValueAsCompleteGesture (juce::jlimit (-24.0f, 24.0f, clean.getFloatValue()));
        });
    }

    juce::String title;
    juce::Colour accent;
    float gainDb = 0.0f;
    float meterLevel = 0.0f;
    float peakDb = -100.0f;
    float shownDb = -100.0f;
    float peakHold = 0.0f;
    int peakHoldFrames = 0;
    bool dragging = false;
    float dragDb = 0.0f;
    float lastDragY = 0.0f;
    juce::RangedAudioParameter* param = nullptr;
    std::unique_ptr<juce::ParameterAttachment> att;
};

// ============================================================================
// 紧凑横向增益条（底部条用）：设定增益 + 实时电平，两者分开显示
// ============================================================================
class GainBar : public juce::Component
{
public:
    GainBar (const juce::String& titleText, juce::Colour accentCol)
        : title (titleText), accent (accentCol)
    {
    }

    void bind (juce::AudioProcessorValueTreeState& apvts, const juce::String& paramId)
    {
        param = apvts.getParameter (paramId);
        if (param != nullptr)
        {
            att = std::make_unique<juce::ParameterAttachment> (*param, [this] (float v) {
                gainDb = v;
                repaint();
            });
            att->sendInitialUpdate();
        }
    }

    void setPeakDb (float db)
    {
        shownPeak = (db > shownPeak) ? db : juce::jmax (db, shownPeak - 0.6f);
        const float target = subui::levelScale::norm (db);
        meterLevel = (target > meterLevel) ? target : meterLevel * 0.86f;

        if (target >= peakHold)
        {
            peakHold = target;
            peakHoldFrames = 45;
        }
        else if (peakHoldFrames > 0)
        {
            --peakHoldFrames;
        }
        else
        {
            peakHold *= 0.94f;
        }

        repaint();
    }

    void mouseDown (const juce::MouseEvent& e) override
    {
        if (e.mods.isPopupMenu())
        {
            openDirectEdit();
            return;
        }
        if (att == nullptr) return;

        dragging = true;
        lastY = e.position.y;
        att->beginGesture();
    }

    void mouseDrag (const juce::MouseEvent& e) override
    {
        if (! dragging || att == nullptr) return;
        const float scale = e.mods.isShiftDown() ? 0.2f : 1.0f;
        const float dy = lastY - e.position.y;
        lastY = e.position.y;
        att->setValueAsPartOfGesture (juce::jlimit (-24.0f, 24.0f, gainDb + dy * 0.25f * scale));
    }

    void mouseUp (const juce::MouseEvent&) override
    {
        if (dragging && att != nullptr)
        {
            dragging = false;
            att->endGesture();
        }
    }

    void mouseDoubleClick (const juce::MouseEvent&) override
    {
        if (att != nullptr)
            att->setValueAsCompleteGesture (0.0f);
    }

    void mouseWheelMove (const juce::MouseEvent& e, const juce::MouseWheelDetails& wheel) override
    {
        if (att == nullptr) return;
        const float step = e.mods.isShiftDown() ? 0.1f : 0.5f;
        att->setValueAsCompleteGesture (juce::jlimit (-24.0f, 24.0f,
                                                      gainDb + (wheel.deltaY > 0.0f ? step : -step)));
    }

    void paint (juce::Graphics& g) override
    {
        auto b = getLocalBounds();
        auto top = b.removeFromTop (16);
        auto peakRow = b.removeFromBottom (12);

        g.setFont (Theme::font (10.5f, true));
        g.setColour (Theme::textSecondary);
        g.drawText (title, top, juce::Justification::centredLeft, false);

        const juce::String dbStr = (std::abs (gainDb) < 0.05f ? "0.0"
                                   : ((gainDb > 0.0f ? "+" : "") + juce::String (gainDb, 1))) + " dB";
        g.setFont (Theme::font (11.0f, false, true));
        g.setColour (std::abs (gainDb) > 0.05f ? Theme::textPrimary : Theme::textSecondary);
        g.drawText (dbStr, top, juce::Justification::centredRight, false);

        auto track = b.reduced (0, 3).toFloat();
        track = track.withSizeKeepingCentre (track.getWidth(), 10.0f);

        g.setColour (Theme::well);
        g.fillRoundedRectangle (track, 3.0f);
        g.setColour (Theme::border);
        g.drawRoundedRectangle (track, 3.0f, 1.0f);

        // 0 dB 刻度
        const float zeroX = track.getX() + track.getWidth() * 0.5f;
        g.setColour (Theme::borderBright.withAlpha (0.7f));
        g.drawVerticalLine ((int) std::lround (zeroX), track.getY(), track.getBottom());

        if (meterLevel > 0.005f)
        {
            auto fill = track.reduced (1.0f);
            fill.setWidth (fill.getWidth() * meterLevel);
            juce::ColourGradient grad (accent, fill.getX(), fill.getY(),
                                       Theme::danger, fill.getRight(), fill.getY(), false);
            grad.addColour (0.72, accent.brighter (0.15f));
            g.setGradientFill (grad);
            g.fillRoundedRectangle (fill, 2.0f);

            if (peakHold > 0.01f)
            {
                const float px = track.getX() + track.getWidth() * peakHold;
                g.setColour (peakHold > 0.96f ? Theme::danger : Theme::textPrimary.withAlpha (0.9f));
                g.fillRect (px - 0.75f, track.getY(), 1.5f, track.getHeight());
            }
        }

        // 底部：实时峰值（与上面的设定增益分开）
        g.setFont (Theme::font (8.5f, false, true));
        g.setColour (Theme::textMuted);
        g.drawText (juce::String::fromUTF8 ("实时"), peakRow, juce::Justification::centredLeft, false);
        const juce::String pkStr = (shownPeak > -59.5f) ? juce::String (shownPeak, 1) + " dB"
                                                       : juce::String::fromUTF8 ("—");
        g.setColour (shownPeak > -1.0f ? Theme::danger : Theme::textSecondary);
        g.drawText (pkStr, peakRow, juce::Justification::centredRight, false);
    }

private:
    void openDirectEdit()
    {
        if (att == nullptr) return;
        showInlineNumberEditor (*this, getLocalBounds().removeFromTop (20),
                                juce::String (gainDb, 1), [this] (const juce::String& txt) {
            const auto clean = txt.retainCharacters ("0123456789.-+");
            if (clean.isEmpty()) return;
            att->setValueAsCompleteGesture (juce::jlimit (-24.0f, 24.0f, clean.getFloatValue()));
        });
    }

    juce::String title;
    juce::Colour accent;
    float gainDb = 0.0f;
    float meterLevel = 0.0f, peakHold = 0.0f, shownPeak = -100.0f;
    int peakHoldFrames = 0;
    bool dragging = false;
    float lastY = 0.0f;
    juce::RangedAudioParameter* param = nullptr;
    std::unique_ptr<juce::ParameterAttachment> att;
};

// ============================================================================
// 仪表窗右侧常驻 IN / OUT 双电平条（琥珀分段，真实峰值 + 保持）
// ============================================================================
class MeterPair : public juce::Component
{
public:
    void setLive (float inDb, float outDb)
    {
        auto update = [] (float db, float& level, float& peak, int& frames)
        {
            const float target = subui::levelScale::norm (db);
            level = (target > level) ? target : level * 0.88f;
            if (target >= peak)
            {
                peak = target;
                frames = 40;
            }
            else if (frames > 0)
            {
                --frames;
            }
            else
            {
                peak *= 0.95f;
            }
        };

        update (inDb, inLevel, inPeak, inHold);
        update (outDb, outLevel, outPeak, outHold);
        repaint();
    }

    void paint (juce::Graphics& g) override
    {
        auto b = getLocalBounds();
        const auto labels = b.removeFromTop (27);
        const auto area = b.reduced (5, 9);
        const auto inRect = area.withWidth (30);
        const auto outRect = area.withX (area.getRight() - 30).withWidth (30);
        const auto scale = area.withTrimmedLeft (30).withTrimmedRight (30).toFloat();
        drawDisplayText (g, "IN", labels.withX (inRect.getX() - 4).withWidth (38).toFloat(), 19.0f);
        drawDisplayText (g, "OUT", labels.withX (outRect.getX() - 4).withWidth (38).toFloat(), 19.0f);

        drawBar (g, inRect, inLevel, inPeak);
        drawBar (g, outRect, outLevel, outPeak);

        for (int db = levelScale::topDb; db > levelScale::floorDb; db -= levelScale::stepDb)
        {
            const float y = scale.getBottom() - 2.0f - (scale.getHeight() - 4.0f) * levelScale::norm ((float) db);
            const bool label = levelScale::hasLabel (db);
            const float tickLength = label ? 6.0f : 3.0f;
            g.setColour (Theme::amberDim.withAlpha (label ? 0.77f : 0.42f));
            g.drawLine (scale.getX() + 2.0f, y, scale.getX() + 2.0f + tickLength, y);
            g.drawLine (scale.getRight() - 2.0f - tickLength, y, scale.getRight() - 2.0f, y);
            if (label)
            {
                const float x = scale.getCentreX() - 11.5f;
                if (db != 0)
                    drawDisplayText (g, db > 0 ? "+" : "-", { x, y - 7.0f, 7.5f, 14.0f }, 12.0f, Theme::amber);
                drawDisplayText (g, juce::String (std::abs (db)), { x + 7.5f, y - 7.0f, 15.0f, 14.0f },
                                 12.0f, Theme::amber, juce::Justification::centredRight);
            }
        }
    }

private:
    static void drawBar (juce::Graphics& g, juce::Rectangle<int> area, float level, float peak)
    {
        auto r = area.toFloat();
        g.setColour (Theme::glassEdge);
        g.fillRoundedRectangle (r, 2.0f);
        g.setColour (Theme::amberDim);
        g.drawRoundedRectangle (r, 2.0f, 1.0f);

        constexpr int segments = 22;
        const float gap = 2.0f;
        const float segH = (r.getHeight() - gap * (segments - 1) - 4.0f) / (float) segments;

        for (int i = 0; i < segments; ++i)
        {
            const float t = (float) i / (float) (segments - 1);
            const float y = r.getBottom() - 2.0f - segH - (float) i * (segH + gap);
            const bool lit = level > 0.001f && t <= level + 0.001f;
            const bool hot = t > levelScale::norm (0.0f);
            g.setColour (lit ? (hot ? Theme::red : Theme::amber)
                             : Theme::amber.withAlpha (0.10f));
            g.fillRect (r.getX() + 3.0f, y, r.getWidth() - 6.0f, segH);
            if (lit)
            {
                g.setColour (juce::Colours::white.withAlpha (0.19f));
                g.fillRect (r.getX() + 3.0f, y, r.getWidth() - 6.0f, 0.8f);
            }
        }

        if (peak > 0.01f)
        {
            const float y = r.getBottom() - 2.0f - (r.getHeight() - 4.0f) * peak;
            g.setColour (Theme::silk);
            g.fillRect (r.getX() + 2.0f, y, r.getWidth() - 4.0f, 1.5f);
        }
    }

    float inLevel = 0.0f, outLevel = 0.0f;
    float inPeak = 0.0f, outPeak = 0.0f;
    int inHold = 0, outHold = 0;
};

} // namespace subui
