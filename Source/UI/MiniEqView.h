#pragma once

#include <JuceHeader.h>
#include "Theme.h"
#include "PhosphorSpectrum.h"

#include <cmath>
#include <vector>

namespace subui
{

// SUB 1 / SUB 2 底部迷你 EQ 面板（20–500 Hz，纵轴相对 0 到 -36 dB）
// - 实时归一化 SUB 频谱（避免 -36 dBFS 信号画到画布外）
// - 两条可拖竖线节点（HP / LP），±7 px 抓取，双击节点开关该段，滚轮调 Q
class MiniEqView : public juce::Component
{
public:
    MiniEqView (const juce::String& voicePrefix, juce::Colour accentCol)
        : prefix (voicePrefix), accent (accentCol)
    {
    }

    void setState (juce::AudioProcessorValueTreeState* apvts) { state = apvts; }
    void setSubSpectrum (const std::vector<float>& bins) { subBins = bins; repaint(); }
    void setDimmed (bool d) { if (dimmed != d) { dimmed = d; repaint(); } }

    void mouseMove (const juce::MouseEvent& e) override
    {
        const int h = hitHandle (e.position);
        if (h != hovered)
        {
            hovered = h;
            setMouseCursor (hovered != 0 ? juce::MouseCursor::LeftRightResizeCursor
                                         : juce::MouseCursor::NormalCursor);
            repaint();
        }
    }

    void mouseExit (const juce::MouseEvent&) override
    {
        if (dragging == 0 && hovered != 0)
        {
            hovered = 0;
            setMouseCursor (juce::MouseCursor::NormalCursor);
            repaint();
        }
    }

    void mouseDown (const juce::MouseEvent& e) override
    {
        dragging = hitHandle (e.position);
        movedDuringDrag = false;
        dragStartX = e.position.x;
        repaint();
    }

    void mouseDrag (const juce::MouseEvent& e) override
    {
        if (dragging == 0 || state == nullptr) return;
        if (std::abs (e.position.x - dragStartX) > 2.5f)
            movedDuringDrag = true;

        const float hz = freqOfX (e.position.x);
        if (dragging == 1)
        {
            if (readParam (prefix + "subHPOn", 0.0f) < 0.5f)
                writeParam (prefix + "subHPOn", 1.0f);
            writeParam (prefix + "subHPHz", juce::jlimit (20.0f, 500.0f, hz));
        }
        else if (dragging == 2)
        {
            if (readParam (prefix + "subLPOn", 1.0f) < 0.5f)
                writeParam (prefix + "subLPOn", 1.0f);
            writeParam (prefix + "subLPHZ", juce::jlimit (20.0f, 500.0f, hz));
        }
        repaint();
    }

    void mouseUp (const juce::MouseEvent&) override
    {
        dragging = 0;
        repaint();
    }

    void mouseDoubleClick (const juce::MouseEvent& e) override
    {
        const int h = hitHandle (e.position);
        if (h == 1)
        {
            const bool on = readParam (prefix + "subHPOn", 0.0f) >= 0.5f;
            writeParam (prefix + "subHPOn", on ? 0.0f : 1.0f);
            repaint();
        }
        else if (h == 2)
        {
            const bool on = readParam (prefix + "subLPOn", 1.0f) >= 0.5f;
            writeParam (prefix + "subLPOn", on ? 0.0f : 1.0f);
            repaint();
        }
    }

    void mouseWheelMove (const juce::MouseEvent& e, const juce::MouseWheelDetails& wheel) override
    {
        if (state == nullptr) return;
        const float q = readParam (prefix + "subQ", 0.7071f);
        const float step = e.mods.isShiftDown() ? 0.04f : 0.14f;
        writeParam (prefix + "subQ", juce::jlimit (0.4f, 4.0f, q + (wheel.deltaY > 0.0f ? step : -step)));
        repaint();
    }

    void paint (juce::Graphics& g) override
    {
        const float alpha = dimmed ? 0.35f : 1.0f;
        auto r = getLocalBounds().toFloat();
        g.setColour (Theme::well);
        g.fillRoundedRectangle (r, 6.0f);
        g.setColour (Theme::border);
        g.drawRoundedRectangle (r.reduced (0.5f), 6.0f, 1.0f);

        const auto plot = plotArea();

        g.saveState();
        g.reduceClipRegion (plot.toNearestInt());

        // 网格线（-12 / -24 dB 与 50 / 100 / 200 Hz）
        for (float db : { -12.0f, -24.0f })
        {
            const float y = yOfRelDb (db, plot);
            g.setColour (Theme::border.withAlpha (0.38f));
            g.drawHorizontalLine ((int) std::lround (y), plot.getX(), plot.getRight());
        }
        for (float f : { 50.0f, 100.0f, 200.0f })
        {
            const float x = xOfFreq (f, plot);
            g.setColour (Theme::border.withAlpha (0.38f));
            g.drawVerticalLine ((int) std::lround (x), plot.getY(), plot.getBottom());
        }

        // 1) 实时相对归一化 SUB 频谱（20–1000 Hz 重映射到 20–500 Hz）
        if (! subBins.empty())
        {
            float peakDb = -100.0f;
            for (float v : subBins) peakDb = juce::jmax (peakDb, v);
            if (peakDb > -85.0f)
                phosphorSpectrum::drawLogBins (g, plot, subBins,
                    phosphorSpectrum::voiceColour (prefix.startsWithIgnoreCase ("v2")).withMultipliedAlpha (alpha),
                    [&] (float db) { return plot.getBottom() - yOfRelDb (juce::jlimit (-36.0f, 0.0f, db - peakDb), plot); });
        }

        // 2) 解析二阶滤波响应曲线（与 Biquad::setHighpass / setLowpass 对应）
        const bool hpOn = readParam (prefix + "subHPOn", 0.0f) >= 0.5f;
        const float hpHz = readParam (prefix + "subHPHz", 20.0f);
        const bool lpOn = readParam (prefix + "subLPOn", 1.0f) >= 0.5f;
        const float lpHz = readParam (prefix + "subLPHZ", 250.0f);
        const float q    = readParam (prefix + "subQ", 0.7071f);

        juce::Path curve;
        constexpr int kPts = 96;
        for (int i = 0; i < kPts; ++i)
        {
            const float t = (float) i / (float) (kPts - 1);
            const float f = (float) (20.0 * std::pow (500.0 / 20.0, (double) t));
            const float magDb = filterMagDb (f, hpOn, hpHz, lpOn, lpHz, q);
            const float x = plot.getX() + t * plot.getWidth();
            const float y = yOfRelDb (magDb, plot);
            if (i == 0) curve.startNewSubPath (x, y);
            else curve.lineTo (x, y);
        }

        g.setColour (accent.withAlpha (0.90f * alpha));
        g.strokePath (curve, juce::PathStrokeType (1.8f));

        // 3) HP / LP 节点竖线与手柄
        auto drawNode = [&] (float hz, bool on, bool hot) {
            const float x = xOfFreq (hz, plot);
            const float magDb = filterMagDb (hz, hpOn, hpHz, lpOn, lpHz, q);
            const float y = yOfRelDb (magDb, plot);
            const float na = (on ? 1.0f : 0.35f) * alpha;
            g.setColour (accent.withAlpha ((hot ? 0.9f : 0.55f) * na));
            g.drawLine (x, plot.getY(), x, plot.getBottom(), hot ? 1.6f : 1.0f);
            g.setColour (on ? accent.withAlpha (alpha) : Theme::card);
            g.fillEllipse (x - 4.5f, y - 4.5f, 9.0f, 9.0f);
            g.setColour (accent.withAlpha (alpha));
            g.drawEllipse (x - 4.5f, y - 4.5f, 9.0f, 9.0f, 1.4f);
        };

        drawNode (hpHz, hpOn, hovered == 1 || dragging == 1);
        drawNode (lpHz, lpOn, hovered == 2 || dragging == 2);

        g.restoreState();

        // 顶部左侧实时频率（拖/悬停时显示当前节点 Hz），右上 Q 读数
        g.setFont (Theme::font (9.5f, true, true));
        const int activeH = dragging != 0 ? dragging : hovered;
        if (activeH == 1 || activeH == 2)
        {
            const float hz = (activeH == 1) ? hpHz : lpHz;
            g.setColour (accent.withAlpha (alpha));
            g.drawText (Theme::hzText (hz),
                        juce::Rectangle<float> (plot.getX() + 4.0f, r.getY() + 2.0f, 64.0f, 12.0f),
                        juce::Justification::centredLeft, false);
        }

        g.setColour (Theme::textSecondary.withAlpha (alpha));
        g.drawText ("Q " + juce::String (q, 2),
                    juce::Rectangle<float> (r.getRight() - 50.0f, r.getY() + 2.0f, 44.0f, 12.0f),
                    juce::Justification::centredRight, false);
    }

private:
    juce::Rectangle<float> plotArea() const
    {
        return getLocalBounds().toFloat().reduced (6.0f, 4.0f).withTrimmedTop (11.0f);
    }

    static float xOfFreq (float hz, const juce::Rectangle<float>& p)
    {
        const float t = (float) (std::log (juce::jlimit (20.0f, 500.0f, hz) / 20.0f) / std::log (500.0f / 20.0f));
        return p.getX() + t * p.getWidth();
    }

    float freqOfX (float x) const
    {
        const auto p = plotArea();
        const float t = juce::jlimit (0.0f, 1.0f, (x - p.getX()) / juce::jmax (1.0f, p.getWidth()));
        return (float) (20.0 * std::pow (500.0 / 20.0, (double) t));
    }

    static float yOfRelDb (float db, const juce::Rectangle<float>& p)
    {
        // +9 dB 留给高 Q 共振峰，底部 -36 dB
        const float t = juce::jlimit (0.0f, 1.0f, (db + 36.0f) / 45.0f);
        return p.getBottom() - t * p.getHeight();
    }

    static float biquad2ndDb (float f, float fc, float q, bool isHP)
    {
        const float r = f / juce::jmax (1.0f, fc);
        const float r2 = r * r;
        const float num = isHP ? r2 : 1.0f;
        const float dRe = 1.0f - r2;
        const float dIm = r / juce::jmax (0.1f, q);
        const float mag = num / std::sqrt (dRe * dRe + dIm * dIm);
        return 20.0f * std::log10 (juce::jmax (1.0e-5f, mag));
    }

    static float filterMagDb (float f, bool hpOn, float hpHz, bool lpOn, float lpHz, float q)
    {
        float db = 0.0f;
        if (hpOn) db += biquad2ndDb (f, hpHz, q, true);
        if (lpOn) db += biquad2ndDb (f, lpHz, q, false);
        return juce::jlimit (-36.0f, 9.0f, db);
    }

    int hitHandle (juce::Point<float> pt) const
    {
        const auto p = plotArea();
        if (! p.expanded (7.0f, 6.0f).contains (pt)) return 0;
        const float xHp = xOfFreq (readParam (prefix + "subHPHz", 20.0f), p);
        const float xLp = xOfFreq (readParam (prefix + "subLPHZ", 250.0f), p);
        const float dHp = std::abs (pt.x - xHp);
        const float dLp = std::abs (pt.x - xLp);
        if (dHp <= 7.0f && dHp <= dLp) return 1;
        if (dLp <= 7.0f) return 2;
        return 0;
    }

    float readParam (const juce::String& id, float fallback) const
    {
        if (state == nullptr) return fallback;
        if (auto* p = state->getRawParameterValue (id))
            return p->load();
        return fallback;
    }

    void writeParam (const juce::String& id, float v)
    {
        if (state == nullptr) return;
        if (auto* p = state->getParameter (id))
            p->setValueNotifyingHost (p->convertTo0to1 (v));
    }

    juce::String prefix;
    juce::Colour accent;
    juce::AudioProcessorValueTreeState* state = nullptr;
    std::vector<float> subBins;
    bool dimmed = false;
    int hovered = 0;
    int dragging = 0;
    float dragStartX = 0.0f;
    bool movedDuringDrag = false;
};

} // namespace subui
