#pragma once

#include <JuceHeader.h>
#include "Theme.h"
#include "../Dsp/Params.h"

#include <cmath>
#include <vector>

namespace subui
{

// 压缩器 3 秒右→左滚动历史波形图：
// - 灰填充：压缩前检测电平（随 SUB / DRY / BOTH 自动切换）
// - 琥珀填充：压缩后电平（两者之间的灰色差即直观被压掉的部分）
// - 红线：从顶部 0 dB 下垂的增益衰减曲线
// - 横向虚线：阈值（可直接上下拖动，与 compThresh 双向同步）
class CompHistoryView : public juce::Component
{
public:
    CompHistoryView()
    {
        ring.assign (kRingSize, { -100.0f, -100.0f, 0.0f });
    }

    void setState (juce::AudioProcessorValueTreeState* apvts)
    {
        state = apvts;
        threshParam = apvts != nullptr ? apvts->getParameter ("compThresh") : nullptr;
    }

    void pushSamples (const subadder::CompHistorySample* samples, int count)
    {
        if (count <= 0) return;
        for (int i = 0; i < count; ++i)
        {
            ring[(size_t) writePos] = samples[i];
            writePos = (writePos + 1) % kRingSize;
        }
        repaint();
    }

    void setCompActive (bool on)
    {
        if (compActive != on)
        {
            compActive = on;
            repaint();
        }
    }

    void mouseMove (const juce::MouseEvent& e) override
    {
        const bool over = hitThresholdLine (e.position);
        if (over != hoverThresh)
        {
            hoverThresh = over;
            setMouseCursor (hoverThresh ? juce::MouseCursor::UpDownResizeCursor
                                        : juce::MouseCursor::NormalCursor);
            repaint();
        }
    }

    void mouseExit (const juce::MouseEvent&) override
    {
        if (! dragThresh && hoverThresh)
        {
            hoverThresh = false;
            setMouseCursor (juce::MouseCursor::NormalCursor);
            repaint();
        }
    }

    void mouseDown (const juce::MouseEvent& e) override
    {
        if (threshParam == nullptr) return;
        if (hitThresholdLine (e.position))
        {
            dragThresh = true;
            threshParam->beginChangeGesture();
            repaint();
        }
    }

    void mouseDrag (const juce::MouseEvent& e) override
    {
        if (! dragThresh || threshParam == nullptr) return;
        const auto plot = plotArea();
        const float db = dbOfY (e.position.y, plot);
        const float clamped = juce::jlimit (-60.0f, 0.0f, db);
        threshParam->setValueNotifyingHost (threshParam->convertTo0to1 (clamped));
        repaint();
    }

    void mouseUp (const juce::MouseEvent&) override
    {
        if (dragThresh && threshParam != nullptr)
        {
            threshParam->endChangeGesture();
            dragThresh = false;
            repaint();
        }
    }

    void paint (juce::Graphics& g) override
    {
        auto outer = getLocalBounds().toFloat();
        g.setColour (Theme::well);
        g.fillRoundedRectangle (outer, 6.0f);
        g.setColour (Theme::border);
        g.drawRoundedRectangle (outer.reduced (0.5f), 6.0f, 1.0f);

        const auto plot = plotArea();

        // dB 刻度字（左侧）
        g.setFont (Theme::font (9.0f, false, true));
        g.setColour (Theme::textMuted);
        for (float db : { 0.0f, -12.0f, -24.0f, -36.0f, -48.0f, -60.0f })
        {
            const float y = yOfDb (db, plot);
            g.drawText (juce::String ((int) db),
                        juce::Rectangle<float> (2.0f, y - 5.5f, plot.getX() - 5.0f, 11.0f),
                        juce::Justification::centredRight, false);
        }

        g.saveState();
        g.reduceClipRegion (plot.toNearestInt());

        // 水平参考网格
        for (float db : { -12.0f, -24.0f, -36.0f })
        {
            const float y = yOfDb (db, plot);
            g.setColour (Theme::border.withAlpha (0.40f));
            g.drawHorizontalLine ((int) std::lround (y), plot.getX(), plot.getRight());
        }

        // 构建三条滚动路径（最旧在左，最新在右）
        juce::Path preFill, postFill, postLine, grFill, grLine;
        const float x0 = plot.getX();
        const float w  = plot.getWidth();
        const float botY = plot.getBottom();
        const float topY = plot.getY();

        preFill.startNewSubPath (x0, botY);
        postFill.startNewSubPath (x0, botY);
        grFill.startNewSubPath (x0, topY);

        for (int i = 0; i < kRingSize; ++i)
        {
            const int idx = (writePos + i) % kRingSize;
            const auto& s = ring[(size_t) idx];
            const float x = x0 + w * (float) i / (float) (kRingSize - 1);
            const float yPre  = yOfDb (s.preDb, plot);
            const float yPost = yOfDb (s.postDb, plot);
            const float yGr   = yOfDb (s.grDb, plot);

            preFill.lineTo (x, yPre);
            postFill.lineTo (x, yPost);
            grFill.lineTo (x, yGr);

            if (i == 0)
            {
                postLine.startNewSubPath (x, yPost);
                grLine.startNewSubPath (x, yGr);
            }
            else
            {
                postLine.lineTo (x, yPost);
                grLine.lineTo (x, yGr);
            }
        }

        preFill.lineTo (plot.getRight(), botY);
        preFill.closeSubPath();

        postFill.lineTo (plot.getRight(), botY);
        postFill.closeSubPath();

        grFill.lineTo (plot.getRight(), topY);
        grFill.closeSubPath();

        // 1) 灰色压缩前电平
        g.setColour (Theme::textSecondary.withAlpha (compActive ? 0.34f : 0.20f));
        g.fillPath (preFill);

        if (compActive)
        {
            // 2) 琥珀色压缩后电平（盖在灰色上，露出的灰色帽即为压掉的量）
            g.setColour (Theme::bus.withAlpha (0.28f));
            g.fillPath (postFill);
            g.setColour (Theme::bus.withAlpha (0.92f));
            g.strokePath (postLine, juce::PathStrokeType (1.4f));

            // 3) 顶部垂下的红色 GR 曲线
            g.setColour (Theme::danger.withAlpha (0.16f));
            g.fillPath (grFill);
            g.setColour (Theme::danger.withAlpha (0.95f));
            g.strokePath (grLine, juce::PathStrokeType (1.5f));
        }

        // 4) 可拖动阈值虚线
        const float threshDb = readThreshDb();
        const float ty = yOfDb (threshDb, plot);
        const bool hot = hoverThresh || dragThresh;
        const float dashLens[2] = { 5.0f, 4.0f };
        g.setColour ((compActive ? Theme::bus : Theme::textSecondary).withAlpha (hot ? 1.0f : 0.65f));
        g.drawDashedLine (juce::Line<float> (plot.getX(), ty, plot.getRight(), ty),
                          dashLens, 2, hot ? 1.6f : 1.0f);

        if (hot)
        {
            const juce::String txt = juce::String (threshDb, 1) + " dB";
            auto pill = juce::Rectangle<float> (plot.getRight() - 56.0f,
                                                juce::jlimit (plot.getY() + 2.0f, plot.getBottom() - 18.0f, ty - 18.0f),
                                                52.0f, 16.0f);
            g.setColour (Theme::card.withAlpha (0.92f));
            g.fillRoundedRectangle (pill, 3.5f);
            g.setColour (Theme::bus.withAlpha (0.85f));
            g.drawRoundedRectangle (pill, 3.5f, 1.0f);
            g.setFont (Theme::font (9.5f, true, true));
            g.setColour (Theme::textPrimary);
            g.drawText (txt, pill, juce::Justification::centred, false);
        }

        g.restoreState();
    }

private:
    static constexpr int kRingSize = 560; // ~3.0 s @ 48 kHz / 256

    juce::Rectangle<float> plotArea() const
    {
        return getLocalBounds().toFloat().withTrimmedLeft (26.0f).withTrimmedRight (6.0f).reduced (0.0f, 5.0f);
    }

    // 纵轴覆盖参数完整范围 −60…0 dB（阈值最低能拖到 −60，图上必须能表达）
    static float yOfDb (float db, const juce::Rectangle<float>& p)
    {
        const float norm = juce::jlimit (0.0f, 1.0f, (db + 60.0f) / 60.0f);
        return p.getBottom() - norm * p.getHeight();
    }

    static float dbOfY (float y, const juce::Rectangle<float>& p)
    {
        const float norm = juce::jlimit (0.0f, 1.0f, (p.getBottom() - y) / juce::jmax (1.0f, p.getHeight()));
        return -60.0f + norm * 60.0f;
    }

    float readThreshDb() const
    {
        if (state == nullptr) return -24.0f;
        if (auto* p = state->getRawParameterValue ("compThresh"))
            return p->load();
        return -24.0f;
    }

    bool hitThresholdLine (juce::Point<float> pt) const
    {
        const auto plot = plotArea();
        if (! plot.expanded (4.0f, 7.0f).contains (pt)) return false;
        const float ty = yOfDb (readThreshDb(), plot);
        return std::abs (pt.y - ty) <= 7.0f;
    }

    std::vector<subadder::CompHistorySample> ring;
    int writePos = 0;
    bool compActive = false;
    bool hoverThresh = false;
    bool dragThresh = false;
    juce::AudioProcessorValueTreeState* state = nullptr;
    juce::RangedAudioParameter* threshParam = nullptr;
};

} // namespace subui
