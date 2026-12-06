#pragma once

#include <JuceHeader.h>
#include "Theme.h"
#include "PhosphorSpectrum.h"
#include "Controls.h"
#include "../Dsp/Biquad.h"

#include <cmath>
#include <functional>
#include <vector>

namespace subui
{

class EqModeSelector : public juce::Component
{
public:
    EqModeSelector() { setMouseCursor (juce::MouseCursor::PointingHandCursor); }
    void configure (int wanted, juce::String text) { target = wanted; label = std::move (text); }
    void setMode (int m) { if (mode != m) { mode = m; repaint(); } }
    std::function<void (int)> onPick;
    void paint (juce::Graphics& g) override
    {
        const auto r = getLocalBounds().toFloat().reduced (0.5f);
        const bool on = mode == target;
        g.setColour (juce::Colour (0xff110d08).withAlpha (0.94f));
        g.fillRoundedRectangle (r, 3.0f);
        g.setColour (Theme::amber.withAlpha (on ? 0.85f : (isMouseOver() ? 0.65f : 0.38f)));
        g.drawRoundedRectangle (r, 3.0f, 1.0f);
        static const juce::StringArray names { "OFF", "LP", "HP", "LS", "HS", "PK", "NOTCH" };
        const juce::String legacy = mode != 0 && ! on ? " [" + names[juce::jlimit (0, 6, mode)] + "]" : "";
        drawDisplayText (g, label + legacy, r, 13.0f, Theme::amber.withAlpha (on ? 1.0f : 0.72f));
    }
    void mouseDown (const juce::MouseEvent&) override
    {
        if (onPick) onPick (mode == target ? 0 : target);
    }
private:
    int mode = 0, target = 0;
    juce::String label;
};

// 每路 sub 的输出 EQ：3 段
// - 图上三个圆圈直接标 1 / 2 / 3，位置 = 该段的频率与增益
// - 底部固定 LP / HP / Peak 开关
// - 拖圆圈：左右 = 频率，上下 = 增益（Shift 精细）；滚轮 = Q
class SubEqPanel : public juce::Component
{
public:
    SubEqPanel (juce::String paramPrefix, juce::Colour accentCol)
        : prefix (std::move (paramPrefix)), accent (accentCol)
    {
    }

    void setState (juce::AudioProcessorValueTreeState* apvts)
    {
        state = apvts;

        for (int b = 0; b < 3; ++b)
        {
            static constexpr int targets[] { 1, 2, 5 };
            static const char* names[] { "LOW PASS", "HIGH PASS", "PEAK" };
            modeBox[b].configure (targets[b], names[b]);
            addAndMakeVisible (modeBox[b]);

            modeBox[b].onPick = [this, b] (int m)
            {
                writeParam (idOf (b, "Mode"), (float) m);
                refresh();
                repaint();
            };
        }

        // SUB 1 的门限已移到主卡片上常显，这里不再重复放
        refresh();
        resized();
    }

    void setTitle (const juce::String& t) { title = t; }

    void updateLive (const std::vector<float>& bins)
    {
        liveBins = bins;
        refresh();
        repaint();          // 频谱要跟着音频动，不能只在交互时重画
    }

    void refresh()
    {
        if (state == nullptr) return;

        for (int b = 0; b < 3; ++b)
        {
            band[b].mode   = (int) std::lround (readParam (idOf (b, "Mode"), 0.0f));
            band[b].freqHz = readParam (idOf (b, "Freq"), 100.0f);
            band[b].gainDb = readParam (idOf (b, "Gain"), 0.0f);
            band[b].q      = readParam (idOf (b, "Q"), 0.7071f);

            modeBox[b].setMode (band[b].mode);
        }
    }

    void resized() override
    {
        const SpectrumRangePlates footer (getLocalBounds());
        modeBox[0].setBounds (footer.row.withRight (footer.detect.getX()).reduced (6, 0));
        modeBox[1].setBounds (footer.row.withX (footer.detect.getRight()).withRight (footer.band.getX()).reduced (6, 0));
        modeBox[2].setBounds (footer.row.withX (footer.band.getRight()).withRight (footer.row.getRight()).reduced (6, 0));
    }

    void setBandRange (float lo, float hi) { bandLo = lo; bandHi = hi; }

    std::function<void()> onClose;

    // ------------------------------------------------------------------ 交互
    void mouseDown (const juce::MouseEvent& e) override
    {
        const int dot = dotAt (e.position);

        if (dot >= 0)
        {
            selected = dot;
            dragMode = 1;
            lastX = e.position.x;
            lastY = e.position.y;
            repaint();
        }
    }

    void mouseDrag (const juce::MouseEvent& e) override
    {
        if (dragMode == 0 || selected < 0) return;

        const float scale = e.mods.isShiftDown() ? 0.22f : 1.0f;
        const float dx = (e.position.x - lastX) * scale;
        const float dy = (e.position.y - lastY) * scale;
        lastX = e.position.x;
        lastY = e.position.y;

        writeParam (idOf (selected, "Freq"),
                    juce::jlimit (20.0f, 500.0f, band[selected].freqHz + dx * 480.0f / juce::jmax (1.0f, plotArea().getWidth())));

        if (band[selected].mode == 3 || band[selected].mode == 4 || band[selected].mode == 5)
            writeParam (idOf (selected, "Gain"),
                        juce::jlimit (-18.0f, 18.0f, band[selected].gainDb - dy * 0.125f));

        refresh();
        repaint();
    }

    void mouseUp (const juce::MouseEvent&) override { dragMode = 0; }

    void mouseWheelMove (const juce::MouseEvent& e, const juce::MouseWheelDetails& wheel) override
    {
        const int dot = dotAt (e.position);
        const int target = (dot >= 0) ? dot : nearestBand (e.position);
        if (target < 0) return;

        const float factor = std::exp (wheel.deltaY * 1.2f);
        writeParam (idOf (target, "Q"), juce::jlimit (0.3f, 8.0f, band[target].q * factor));
        refresh();
        repaint();
    }

    // ------------------------------------------------------------------ 绘制
    void paint (juce::Graphics& g) override
    {
        auto labels = getLocalBounds().reduced (30, 7).removeFromTop (27);
        const auto unlit = juce::Colour (0xffffcd80).withAlpha (0.22f);
        drawDisplayText (g, "SPECTRUM", labels.removeFromLeft (190).toFloat(), 27.0f,
                         juce::Colour (0xffffd486), juce::Justification::centredLeft);
        drawDisplayText (g, "SUB 1 DETECT", labels.removeFromLeft (170).toFloat(), 20.0f, unlit);
        labels.removeFromLeft (64);
        drawDisplayText (g, "SUB 2 BAND", labels.removeFromLeft (170).toFloat(), 20.0f, unlit);

        drawPlot (g);
        const SpectrumRangePlates footer (getLocalBounds());
        const bool second = prefix == "v2_";
        g.beginTransparencyLayer (0.22f);
        SpectrumRangePlates::draw (g, footer.detect, "DETECT", readParam ("v1_detectHP", 30.0f),
                                   readParam ("v1_detectLP", 120.0f), ! second);
        SpectrumRangePlates::draw (g, footer.band, "BAND", bandLo, bandHi, second);
        g.endTransparencyLayer();
    }

private:
    static const juce::StringArray& modeNames()
    {
        static const juce::StringArray names { "OFF", "LP", "HP", "LS", "HS", "PK", "Notch" };
        return names;
    }

    juce::String idOf (int bandIndex, const char* what) const
    {
        return prefix + "eq" + juce::String (bandIndex + 1) + what;
    }

    float readParam (const juce::String& paramId, float fallback) const
    {
        if (state == nullptr) return fallback;
        if (auto* p = state->getRawParameterValue (paramId)) return p->load();
        return fallback;
    }

    void writeParam (const juce::String& paramId, float v)
    {
        if (state == nullptr) return;
        if (auto* p = state->getParameter (paramId))
            p->setValueNotifyingHost (p->convertTo0to1 (v));
    }

    juce::Rectangle<float> plotArea() const
    {
        return phosphorSpectrum::plotBounds (getLocalBounds());
    }

    juce::Rectangle<int> headerRect() const
    {
        return getLocalBounds().reduced (12, 3).removeFromTop (16);
    }


    juce::Point<float> dotCentre (int b) const
    {
        const auto plot = plotArea();
        float db = band[b].gainDb;

        if (band[b].mode == 1 || band[b].mode == 2 || band[b].mode == 6)
        {
            db = 0.0f;

            if (band[b].mode != 0)
            {
                const auto bq = subadder::makeEqBand (band[b].mode, 48000.0, band[b].freqHz,
                                                      band[b].gainDb, band[b].q);
                db = (float) juce::jlimit (-18.0, 18.0, bq.magnitudeDb (48000.0, band[b].freqHz));
            }
        }

        return { xOfFreq (band[b].freqHz, plot), yOfGain (juce::jlimit (-18.0f, 18.0f, db), plot) };
    }

    int dotAt (juce::Point<float> pt) const
    {
        for (int b = 0; b < 3; ++b)
        {
            // OFF 段不画圆圈，也就不该抢命中（否则叠在可见段上时拖到的是看不见的那一段）
            if (band[b].mode == 0)
                continue;

            if (pt.getDistanceFrom (dotCentre (b)) <= 12.0f)
                return b;
        }

        return -1;
    }

    int nearestBand (juce::Point<float> pt) const
    {
        const auto plot = plotArea();
        int best = -1;
        float bestD = 1.0e9f;

        for (int b = 0; b < 3; ++b)
        {
            if (band[b].mode == 0)
                continue;

            const float d = std::abs (pt.x - xOfFreq (band[b].freqHz, plot));

            if (d < bestD) { bestD = d; best = b; }
        }

        return best;
    }

    static float xOfFreq (float hz, const juce::Rectangle<float>& p)
    {
        const float t = (juce::jlimit (20.0f, 500.0f, hz) - 20.0f) / 480.0f;
        return p.getX() + t * p.getWidth();
    }

    static float yOfGain (float db, const juce::Rectangle<float>& p)
    {
        const float t = juce::jlimit (0.0f, 1.0f, (db + 18.0f) / 36.0f);
        return p.getBottom() - t * p.getHeight();
    }

    void drawPlot (juce::Graphics& g)
    {
        const auto plot = plotArea();

        const auto graticule = juce::Colour (0xffedb573);
        const float dashes[] { 1.45f, 3.55f };
        for (int hz = 20; hz <= 500; hz += 20)
        {
            const bool labelled = (hz - 20) % 40 == 0;
            const float x = xOfFreq ((float) hz, plot);
            g.setColour (graticule.withAlpha (labelled ? 0.70f : 0.43f));
            g.drawDashedLine ({ x, plot.getY(), x, plot.getBottom() }, dashes, 2, labelled ? 1.15f : 0.85f);
            g.drawLine (x, plot.getBottom(), x, plot.getBottom() + (labelled ? 6.0f : 3.5f), 1.0f);
            if (labelled)
                drawDisplayText (g, juce::String (hz) + (hz == 500 ? " Hz" : ""),
                                 { x - 27.0f, plot.getBottom() + 6.0f, 54.0f, 23.0f }, 16.0f);
        }
        levelScale::drawSpectrumGrid (g, plot);
        drawDisplayText (g, "GAIN", { plot.getRight(), plot.getY() - 22.0f, 35.0f, 13.0f }, 10.5f, Theme::amber);
        for (int db : { 18, 0, -18 })
        {
            const float y = yOfGain ((float) db, plot);
            if (db == 0)
            {
                g.setColour (Theme::amber.withAlpha (0.8f));
                g.drawLine (plot.getX(), y, plot.getRight(), y, 1.0f);
            }
            drawDisplayText (g, (db > 0 ? "+" : "") + juce::String (db),
                             { plot.getRight() + 3.0f, y - 7.0f, 29.0f, 14.0f }, 11.0f, Theme::amber);
        }
        g.setColour (graticule.withAlpha (0.82f));
        g.drawLine (plot.getX(), plot.getBottom(), plot.getRight(), plot.getBottom(), 1.0f);
        if (liveBins.size() > 4)
            phosphorSpectrum::drawLinearBins (g, plot, liveBins,
                phosphorSpectrum::voiceColour (prefix.startsWithIgnoreCase ("v2")),
                [&] (float db) { return levelScale::norm (db) * plot.getHeight(); });

        // EQ 曲线
        juce::Path curve;
        bool started = false;

        for (int i = 0; i <= 200; ++i)
        {
            const double t = (double) i / 200.0;
            const double f = 20.0 + 480.0 * t;
            double db = 0.0;

            for (int b = 0; b < 3; ++b)
            {
                if (band[b].mode == 0) continue;
                const auto bq = subadder::makeEqBand (band[b].mode, 48000.0, (double) band[b].freqHz,
                                                      (double) band[b].gainDb, (double) band[b].q);
                db += bq.magnitudeDb (48000.0, f);
            }

            const float x = xOfFreq ((float) f, plot);
            const float y = yOfGain (juce::jlimit (-18.0f, 18.0f, (float) db), plot);

            if (! started) { curve.startNewSubPath (x, y); started = true; }
            else curve.lineTo (x, y);
        }

        if (started)
        {
            g.setColour (Theme::amber);
            g.strokePath (curve, juce::PathStrokeType (1.5f));
        }

        // 三个编号圆圈（OFF 的段不画，避免叠在同一个位置）
        for (int b = 0; b < 3; ++b)
        {
            if (band[b].mode == 0) continue;

            const auto c = dotCentre (b);
            const bool sel = (b == selected);
            const bool on = band[b].mode != 0;

            g.setColour (on ? Theme::amber.withAlpha (sel ? 0.35f : 0.16f) : Theme::glassEdge);
            g.fillEllipse (c.x - 10.0f, c.y - 10.0f, 20.0f, 20.0f);

            g.setColour (sel ? Theme::amber : (on ? Theme::amberDim : Theme::metalEdge));
            g.drawEllipse (c.x - 10.0f, c.y - 10.0f, 20.0f, 20.0f, sel ? 1.8f : 1.0f);

            g.setFont (Theme::font (10.5f, true));
            g.setColour (on ? Theme::textPrimary : Theme::textMuted);
            g.drawText (juce::String (b + 1), juce::Rectangle<float> (c.x - 9.0f, c.y - 7.0f, 18.0f, 14.0f),
                        juce::Justification::centred, false);
        }
    }

    struct BandView { int mode = 0; float freqHz = 100.0f; float gainDb = 0.0f; float q = 0.7071f; };

    juce::String prefix;
    juce::String title { "EQ" };
    juce::Colour accent;
    juce::AudioProcessorValueTreeState* state = nullptr;
    std::vector<float> liveBins;
    BandView band[3];
    EqModeSelector modeBox[3];
    float bandLo = 71.0f, bandHi = 142.0f;
    int selected = 0;
    int dragMode = 0;
    float lastX = 0.0f, lastY = 0.0f;
};

} // namespace subui
