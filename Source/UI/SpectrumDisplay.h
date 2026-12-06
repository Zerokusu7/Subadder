#pragma once

#include <JuceHeader.h>
#include "Theme.h"
#include "PhosphorSpectrum.h"

#include <array>
#include <cmath>
#include <functional>
#include <vector>

namespace subui
{

// 烟色玻璃里的琥珀点阵频谱（20–500 Hz）：
// - 两路范围常显：当前编辑的一路实线，另一路短虚线
// - 端点可直接拖；点另一路的线会顺带把编辑焦点切过去
// - 生成音高用独立短指针，不与检测边界混用
class SpectrumDisplay : public juce::Component, private juce::Timer
{
public:
    struct Snapshot
    {
        std::vector<float> inputBins;
        std::vector<float> subBins[2];
        float sub1FreqHz = 50.0f;
        bool  subOn[2] { true, false };
    };

    void setState (juce::AudioProcessorValueTreeState* apvts) { state = apvts; }

    void setFocus (int f)
    {
        if (focus != f)
        {
            focus = f;
            startTimerHz (60);
            repaint();
        }
    }

    void setSnapshot (Snapshot s);

    void setBandOverride (float loHz, float hiHz)
    {
        if (bandLoOverride == loHz && bandHiOverride == hiHz)
            return;
        bandLoOverride = loHz;
        bandHiOverride = hiHz;
        repaint();
    }

    std::function<void (int)> onFocusChanged;

    juce::Point<float> pointForFreq (float hz) const
    {
        const auto p = plotArea();
        return { xOfFreq (hz, p), p.getCentreY() };
    }

    void resized() override { spectrumTex = {}; gridTex = {}; tracesDirty = true; }

    void mouseMove (const juce::MouseEvent& e) override
    {
        const int h = hitTestHandle (e.position);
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
        const int h = hitTestHandle (e.position);
        if (h != 0)
        {
            const int band = (h <= 2) ? 0 : 1;
            if (band != focus)
            {
                focus = band;
                if (onFocusChanged) onFocusChanged (focus);
            }
        }
        dragging = h;
        repaint();
    }

    void mouseDrag (const juce::MouseEvent& e) override
    {
        if (dragging == 0 || state == nullptr) return;
        const float hz = freqOfX (e.position.x);

        if (dragging == 1)
        {
            const float hi = readParam ("v1_detectLP", 120.0f);
            writeParam ("v1_detectHP", juce::jlimit (20.0f, juce::jmax (22.0f, hi - 4.0f), hz));
        }
        else if (dragging == 2)
        {
            const float lo = readParam ("v1_detectHP", 30.0f);
            writeParam ("v1_detectLP", juce::jlimit (juce::jmin (496.0f, lo + 4.0f), 500.0f, hz));
        }
        else if (dragging == 3)
        {
            const float hi = readParam ("v2_bandHi", 142.0f);
            const float newLo = juce::jlimit (20.0f, juce::jmax (22.0f, hi / 1.15f), hz);
            writeParam ("v2_bandLo", newLo);
            syncV2Width (newLo, hi);
        }
        else if (dragging == 4)
        {
            const float lo = readParam ("v2_bandLo", 71.0f);
            const float newHi = juce::jlimit (21.0f, 500.0f, hz);
            if (newHi > lo * 1.15f)
            {
                writeParam ("v2_bandHi", newHi);
                syncV2Width (lo, newHi);
            }
        }

        repaint();
    }

    void mouseUp (const juce::MouseEvent&) override
    {
        dragging = 0;
        repaint();
    }

    void paint (juce::Graphics& g) override;

private:
    static constexpr int firstHz = 20, lastHz = 500, gridStepHz = 20;

    juce::Rectangle<float> plotArea() const
    {
        return phosphorSpectrum::plotBounds (getLocalBounds());
    }

    static float xOfFreq (float hz, const juce::Rectangle<float>& p)
    {
        const float t = juce::jlimit (0.0f, 1.0f, (hz - firstHz) / (lastHz - firstHz));
        return p.getX() + t * p.getWidth();
    }

    float freqOfX (float x) const
    {
        return freqOfX (x, plotArea());
    }

    static float freqOfX (float x, const juce::Rectangle<float>& p)
    {
        const float t = juce::jlimit (0.0f, 1.0f, (x - p.getX()) / juce::jmax (1.0f, p.getWidth()));
        return firstHz + (lastHz - firstHz) * t;
    }

    static float yOfLevelDb (float db, const juce::Rectangle<float>& p)
    {
        return p.getBottom() - levelScale::norm (db) * p.getHeight();
    }



    void drawSpectrumCurve (juce::Image::BitmapData& pixels, const juce::Rectangle<float>& plot,
                            const std::vector<float>& bins, double srcLo, double srcHi,
                            juce::Colour colour) const;

    void drawBand (juce::Graphics& g, const juce::Rectangle<float>& plot,
                   float loHz, float hiHz, float intensity, int firstHandle) const;

    int hitTestHandle (juce::Point<float> pt) const;

    float readParam (const char* id, float fallback) const
    {
        if (state == nullptr) return fallback;
        if (auto* p = state->getRawParameterValue (id)) return p->load();
        return fallback;
    }

    void writeParam (const char* id, float v)
    {
        if (state == nullptr) return;
        if (auto* p = state->getParameter (id))
            p->setValueNotifyingHost (p->convertTo0to1 (v));
    }

    void syncV2Width (float lo, float hi)
    {
        if (lo > 0.0f && hi > lo)
            writeParam ("v2_band", juce::jlimit (0.25f, 4.0f, std::log2 (hi / lo)));
    }

    float bandLoForDraw() const { return bandLoOverride > 0.0f ? bandLoOverride : readParam ("v2_bandLo", 71.0f); }
    float bandHiForDraw() const { return bandHiOverride > 0.0f ? bandHiOverride : readParam ("v2_bandHi", 142.0f); }

    void rebuildTraces (const juce::Rectangle<float>& plot);
    void rebuildGrid();

    Snapshot snap;
    juce::AudioProcessorValueTreeState* state = nullptr;
    int focus = 0;
    int hovered = 0;
    int dragging = 0;

    float bandLoOverride = 0.0f, bandHiOverride = 0.0f;
    float refDb = -60.0f;
    float bandAlpha[2] { 1.0f, 0.0f };
    void timerCallback() override
    {
        bool settled = true;
        for (int i = 0; i < 2; ++i)
        {
            const float target = i == focus ? 1.0f : 0.0f;
            bandAlpha[i] += (target - bandAlpha[i]) * 0.23f;
            if (std::abs (target - bandAlpha[i]) < 0.005f) bandAlpha[i] = target;
            else settled = false;
        }
        if (settled) stopTimer();
        repaint();
    }
    double lastSnapMs = 0.0;
    juce::Image spectrumTex, gridTex;
    bool tracesDirty = true;
};

inline void SpectrumDisplay::rebuildTraces (const juce::Rectangle<float>& plot)
{
    const auto size = plot.toNearestInt().withZeroOrigin();
    if (size.isEmpty()) return;

    if (! spectrumTex.isValid())
        spectrumTex = juce::Image (juce::Image::ARGB, size.getWidth(), size.getHeight(), true, juce::SoftwareImageType());
    else
        spectrumTex.clear (size);

    juce::Image::BitmapData pixels (spectrumTex, juce::Image::BitmapData::readWrite);
    drawSpectrumCurve (pixels, plot, snap.inputBins, 20.0, 500.0, juce::Colour (0xffeeeae2).withAlpha (0.78f));
    if (snap.subOn[0])
        drawSpectrumCurve (pixels, plot, snap.subBins[0], 20.0, 1000.0, phosphorSpectrum::voiceColour (false));
    if (snap.subOn[1])
        drawSpectrumCurve (pixels, plot, snap.subBins[1], 20.0, 1000.0, phosphorSpectrum::voiceColour (true));
    tracesDirty = false;
}

inline void SpectrumDisplay::rebuildGrid()
{
    if (getWidth() <= 0 || getHeight() <= 0)
        return;

    gridTex = juce::Image (juce::Image::ARGB, getWidth(), getHeight(), true);
    juce::Graphics g (gridTex);
    const auto plot = plotArea();
    const float dashes[] { 1.45f, 3.55f };
    const auto graticule = juce::Colour (0xffedb573);
    for (int hz = firstHz; hz <= lastHz; hz += gridStepHz)
    {
        const bool labelled = (hz - firstHz) % (2 * gridStepHz) == 0;
        const float x = xOfFreq ((float) hz, plot);
        g.setColour (graticule.withAlpha (labelled ? 0.70f : 0.43f));
        g.drawDashedLine ({ x, plot.getY(), x, plot.getBottom() }, dashes, 2, labelled ? 1.15f : 0.85f);
        g.drawLine (x, plot.getBottom(), x, plot.getBottom() + (labelled ? 6.0f : 3.5f), 1.0f);
        if (labelled)
        {
            const auto label = juce::Rectangle<float> (x - 27.0f, plot.getBottom() + 6.0f, 54.0f, 23.0f);
            drawDisplayText (g, juce::String (hz) + (hz == lastHz ? " Hz" : ""), label, 16.0f);
        }
    }
    levelScale::drawSpectrumGrid (g, plot);
    g.setColour (graticule.withAlpha (0.82f));
    g.drawLine (plot.getX(), plot.getBottom(), plot.getRight(), plot.getBottom(), 1.0f);
}

inline void SpectrumDisplay::setSnapshot (Snapshot s)
{
    const double nowMs = juce::Time::getMillisecondCounterHiRes();
    const bool firstFrame = (lastSnapMs <= 0.0);
    const double dt = firstFrame ? 0.016 : juce::jlimit (0.0, 0.1, (nowMs - lastSnapMs) * 0.001);
    lastSnapMs = nowMs;

    float peak = -100.0f;
    for (float v : s.inputBins) peak = juce::jmax (peak, v);
    for (int i = 0; i < 2; ++i)
        if (s.subOn[i])
            for (float v : s.subBins[i]) peak = juce::jmax (peak, v);

    refDb = (peak > refDb) ? peak : refDb - (float) (6.0 * dt);
    refDb = juce::jlimit (-80.0f, 0.0f, refDb);

    snap = std::move (s);
    tracesDirty = true;

    repaint();
}

inline void SpectrumDisplay::paint (juce::Graphics& g)
{
    const auto plot = plotArea();
    if (! gridTex.isValid())
        rebuildGrid();
    if (tracesDirty)
        rebuildTraces (plot);
    g.setOpacity (1.0f);
    g.drawImageAt (gridTex, 0, 0);
    if (spectrumTex.isValid())
        g.drawImageAt (spectrumTex, plot.toNearestInt().getX(), plot.toNearestInt().getY());

    // 两路范围：当前编辑实线，另一路短虚线
    drawBand (g, plot, readParam ("v1_detectHP", 30.0f), readParam ("v1_detectLP", 120.0f), bandAlpha[0], 1);
    drawBand (g, plot, bandLoForDraw(), bandHiForDraw(), bandAlpha[1], 3);

    // 生成音高：短针 + 顶部小三角（只指向，不是检测边界）
    if (snap.subOn[0] && snap.sub1FreqHz >= 20.0f && snap.sub1FreqHz <= 500.0f)
    {
        const float tx = xOfFreq (snap.sub1FreqHz, plot);
        juce::Path tri;
        tri.addTriangle (tx - 4.0f, plot.getY(), tx + 4.0f, plot.getY(), tx, plot.getY() + 6.0f);
        g.setColour (Theme::amber.withAlpha (0.18f));
        g.drawLine (tx, plot.getY() + 4.0f, tx, plot.getY() + 20.0f, 4.0f);
        g.setColour (Theme::amber);
        g.fillPath (tri);
        g.drawLine (tx, plot.getY() + 6.0f, tx, plot.getY() + 18.0f, 1.0f);
        g.drawLine (tx - 3.0f, plot.getY() + 18.0f, tx + 3.0f, plot.getY() + 18.0f, 1.0f);
    }

    // 顶部标签：SPECTRUM + 两路名称，活动的一路带下划线
    {
        auto labels = getLocalBounds().reduced (30, 7).removeFromTop (27);
        drawDisplayText (g, "SPECTRUM", labels.removeFromLeft (190).toFloat(), 27.0f,
                         juce::Colour (0xffffd486), juce::Justification::centredLeft);
        auto labelFor = [&] (juce::Rectangle<int> r, const juce::String& txt, int voice)
        {
            const auto ink = juce::Colour (0xffffcd80).withAlpha (0.22f + 0.78f * bandAlpha[voice]);
            drawDisplayText (g, txt, r.toFloat(), 20.0f, ink);
        };
        labelFor (labels.removeFromLeft (170), "SUB 1 DETECT", 0);
        labels.removeFromLeft (64);
        labelFor (labels.removeFromLeft (170), "SUB 2 BAND", 1);
    }

    const SpectrumRangePlates footer (getLocalBounds());
    auto unlitChoice = [&] (juce::Rectangle<int> r, const juce::String& text)
    {
        const auto bounds = r.reduced (6, 0).toFloat().reduced (0.5f);
        g.setColour (juce::Colour (0xff110d08).withAlpha (0.55f));
        g.fillRoundedRectangle (bounds, 3.0f);
        g.setColour (Theme::amber.withAlpha (0.16f));
        g.drawRoundedRectangle (bounds, 3.0f, 1.0f);
        drawDisplayText (g, text, bounds, 13.0f, Theme::amber.withAlpha (0.22f));
    };
    unlitChoice (footer.row.withRight (footer.detect.getX()), "LOW PASS");
    unlitChoice (footer.row.withX (footer.detect.getRight()).withRight (footer.band.getX()), "HIGH PASS");
    unlitChoice (footer.row.withX (footer.band.getRight()).withRight (footer.row.getRight()), "PEAK");
    SpectrumRangePlates::draw (g, footer.detect, "DETECT", readParam ("v1_detectHP", 30.0f),
                               readParam ("v1_detectLP", 120.0f), focus == 0);
    SpectrumRangePlates::draw (g, footer.band, "BAND", bandLoForDraw(), bandHiForDraw(), focus == 1);
}

inline void SpectrumDisplay::drawSpectrumCurve (juce::Image::BitmapData& pixels, const juce::Rectangle<float>& plot,
                                                const std::vector<float>& bins, double srcLo, double srcHi,
                                                juce::Colour colour) const
{
    if (bins.size() < 4) return;

    const float logScale = (float) (bins.size() / std::log (srcHi / srcLo));
    phosphorSpectrum::draw (pixels, [&] (float x)
    {
        const float hz = freqOfX (plot.getX() + x, plot);
        const float index = juce::jlimit (0.0f, (float) (bins.size() - 1),
                                        (float) std::log (hz / srcLo) * logScale - 0.5f);
        const auto lo = juce::jmin ((size_t) index, bins.size() - 2);
        const float db = juce::jmap (index - (float) lo, bins[lo], bins[lo + 1]);
        return plot.getBottom() - yOfLevelDb (db, plot);
    }, colour);
}

inline void SpectrumDisplay::drawBand (juce::Graphics& g, const juce::Rectangle<float>& plot,
                                       float loHz, float hiHz, float intensity, int firstHandle) const
{
    const float x0 = xOfFreq (loHz, plot);
    const float x1 = xOfFreq (hiHz, plot);

    if (intensity < 0.005f) return;
    g.setColour (Theme::amber.withAlpha (0.026f * intensity));
    g.fillRect (juce::Rectangle<float> (juce::jmin (x0, x1), plot.getY(),
                                        std::abs (x1 - x0), plot.getHeight()));
    auto edge = [&] (float x, bool hot)
    {
        g.setColour (Theme::amber.withAlpha ((hot ? 0.36f : 0.20f) * intensity));
        g.drawLine (x, plot.getY(), x, plot.getBottom(), 4.5f);
        g.setColour (juce::Colour (0xffffd082).withAlpha (intensity));
        g.drawLine (x, plot.getY(), x, plot.getBottom(), hot ? 1.9f : 1.45f);
        g.drawLine (x - 4.0f, plot.getY() + 1.0f, x + 4.0f, plot.getY() + 1.0f, 1.0f);
        g.drawLine (x - 4.0f, plot.getBottom() - 1.0f, x + 4.0f, plot.getBottom() - 1.0f, 1.0f);
    };

    edge (x0, hovered == firstHandle || dragging == firstHandle);
    edge (x1, hovered == firstHandle + 1 || dragging == firstHandle + 1);
}

inline int SpectrumDisplay::hitTestHandle (juce::Point<float> pt) const
{
    const auto plot = plotArea();
    if (! plot.expanded (7.0f, 4.0f).contains (pt))
        return 0;

    const float edges[] { readParam ("v1_detectHP", 30.0f), readParam ("v1_detectLP", 120.0f),
                          bandLoForDraw(), bandHiForDraw() };
    float nearest = 7.0f;
    int hit = 0;
    for (int i = 0; i < 4; ++i)
    {
        const float distance = std::abs (pt.x - xOfFreq (edges[i], plot));
        if (distance < nearest || (distance == nearest && (hit == 0 || i / 2 == focus)))
        {
            nearest = distance;
            hit = i + 1;
        }
    }
    return hit;
}

} // namespace subui
