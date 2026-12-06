#pragma once

#include <JuceHeader.h>
#include <array>
#include <cmath>
#include <vector>

namespace subui::phosphorSpectrum
{
inline juce::Rectangle<float> plotBounds (juce::Rectangle<int> screen)
{
    return screen.toFloat().withTrimmedLeft (34.0f).withTrimmedRight (35.0f)
                  .withTrimmedTop (42.0f).withTrimmedBottom (53.0f);
}

inline juce::Colour voiceColour (bool secondVoice)
{
    return juce::Colour (secondVoice ? 0xffff922f : 0xffffd05c);
}

// Height is supplied by the caller so linear and logarithmic axes can share the same dots.
template <typename HeightAtX>
void draw (juce::Image::BitmapData& pixels, HeightAtX heightAtX, juce::Colour colour)
{
    static constexpr int levels = 32, pitch = 4;
    static const auto kernels = []
    {
        std::array<std::array<float, pitch * pitch>, levels> result {};
        for (int level = 0; level < levels; ++level)
        {
            const float energy = (float) level / (float) (levels - 1);
            const float radius = 0.50f + energy * 1.16f;
            for (int y = 0; y < pitch; ++y)
                for (int x = 0; x < pitch; ++x)
                {
                    const float distance = std::hypot ((float) x - 1.25f, (float) y - 1.25f);
                    const float core = juce::jlimit (0.0f, 1.0f, (radius + 0.46f - distance) / 0.92f);
                    const float halo = juce::jlimit (0.0f, 1.0f, (2.50f - distance) / 1.4f);
                    result[(size_t) level][(size_t) (y * pitch + x)] =
                        juce::jmin (1.0f, core * (0.12f + 0.88f * energy) + halo * energy * energy * 0.19f);
                }
        }
        return result;
    }();

    std::array<std::array<juce::PixelARGB, pitch * pitch>, levels> ink;
    for (size_t i = 0; i < ink.size(); ++i)
        for (size_t j = 0; j < ink[i].size(); ++j)
            ink[i][j] = colour.withMultipliedAlpha (kernels[i][j]).getPixelARGB();

    for (int x = 0; x + pitch <= pixels.width; x += pitch)
    {
        const float height = heightAtX ((float) x + 1.25f);
        const float fadeHeight = juce::jmin (height * 0.96f, juce::jmax (0.0f, height - (float) pixels.height * 0.12f) * 1.17f);
        for (int y = pixels.height - pitch; y >= 0; y -= pitch)
        {
            const float distanceFromFloor = (float) (pixels.height - y) - 1.25f;
            if (distanceFromFloor - 1.0f > height) break;
            const float taper = juce::jlimit (0.0f, 1.0f, distanceFromFloor / juce::jmax (1.0f, fadeHeight));
            const float energy = (0.10f + 0.90f * taper)
                * juce::jlimit (0.0f, 1.0f, (height - distanceFromFloor + 1.0f) / 2.0f);
            const auto& kernel = ink[(size_t) juce::roundToInt (energy * (levels - 1))];
            for (int py = 0; py < pitch; ++py)
            {
                auto* dest = reinterpret_cast<juce::PixelARGB*> (pixels.getPixelPointer (x, y + py));
                for (int px = 0; px < pitch; ++px)
                    dest[px].blend (kernel[(size_t) (py * pitch + px)]);
            }
        }
    }
}

template <typename HeightOfDb>
void drawLinearBins (juce::Graphics& g, juce::Rectangle<float> plot, const std::vector<float>& bins,
                     juce::Colour colour, HeightOfDb heightOfDb)
{
    if (bins.size() < 4) return;
    const auto size = plot.toNearestInt().withZeroOrigin();
    if (size.isEmpty()) return;
    juce::Image image (juce::Image::ARGB, size.getWidth(), size.getHeight(), true, juce::SoftwareImageType());
    {
        juce::Image::BitmapData pixels (image, juce::Image::BitmapData::readWrite);
        draw (pixels, [&] (float x)
        {
            const float t = juce::jlimit (0.0f, 1.0f, x / juce::jmax (1.0f, plot.getWidth()));
            const float hz = 20.0f + 480.0f * t;
            const float index = juce::jlimit (0.0f, (float) (bins.size() - 1),
                (float) std::log (hz / 20.0f) / (float) std::log (1000.0 / 20.0) * (float) bins.size() - 0.5f);
            const auto lo = juce::jmin ((size_t) index, bins.size() - 2);
            return heightOfDb (juce::jmap (index - (float) lo, bins[lo], bins[lo + 1]));
        }, colour);
    }
    g.drawImageAt (image, plot.toNearestInt().getX(), plot.toNearestInt().getY());
}

template <typename HeightOfDb>
void drawLogBins (juce::Graphics& g, juce::Rectangle<float> plot, const std::vector<float>& bins,
                  juce::Colour colour, HeightOfDb heightOfDb)
{
    if (bins.size() < 4) return;
    const auto size = plot.toNearestInt().withZeroOrigin();
    if (size.isEmpty()) return;
    juce::Image image (juce::Image::ARGB, size.getWidth(), size.getHeight(), true, juce::SoftwareImageType());
    {
        juce::Image::BitmapData pixels (image, juce::Image::BitmapData::readWrite);
        draw (pixels, [&] (float x)
        {
            const float t = juce::jlimit (0.0f, 1.0f, x / juce::jmax (1.0f, plot.getWidth()));
            const float index = juce::jlimit (0.0f, (float) (bins.size() - 1),
                t * (float) (std::log (500.0 / 20.0) / std::log (1000.0 / 20.0)) * (float) bins.size() - 0.5f);
            const auto lo = juce::jmin ((size_t) index, bins.size() - 2);
            return heightOfDb (juce::jmap (index - (float) lo, bins[lo], bins[lo + 1]));
        }, colour);
    }
    g.drawImageAt (image, plot.toNearestInt().getX(), plot.toNearestInt().getY());
}
}
