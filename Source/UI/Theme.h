#pragma once

#include <JuceHeader.h>
#include "HardwareArt.h"

namespace subui
{

struct Theme
{
    static constexpr int kCanvasW = 1100;
    static constexpr int kCanvasH = 680;
    static constexpr int kPad     = 14;
    static constexpr int kGap     = 14;
    static constexpr float kRadius = 4.0f;

    // 蓝灰皱纹钢 + 烟色仪表窗 + 琥珀点阵
    static inline const juce::Colour bg           { 0xff2a3d48 };
    static inline const juce::Colour panel        { 0xff304653 };
    static inline const juce::Colour panelHi      { 0xff3b5563 };
    static inline const juce::Colour panelLo      { 0xff243842 };
    static inline const juce::Colour panelEdge    { 0xff1d2d36 };

    static inline const juce::Colour glass        { 0xff211a10 };
    static inline const juce::Colour glassHi      { 0xff2d2417 };
    static inline const juce::Colour glassEdge    { 0xff0f0b06 };

    static inline const juce::Colour amber        { 0xfff3b65a };
    static inline const juce::Colour amberDim     { 0xffb9853f };
    static inline const juce::Colour amberGlow    { 0x33f3b65a };

    static inline const juce::Colour silk         { 0xffe4ded1 };
    static inline const juce::Colour silkDim      { 0xffaeb6b4 };
    static inline const juce::Colour silkFaint    { 0xff7e8b8c };

    static inline const juce::Colour metal        { 0xffc9cdcf };
    static inline const juce::Colour metalHi      { 0xffe6e8e8 };
    static inline const juce::Colour metalDark    { 0xff70787b };
    static inline const juce::Colour metalEdge    { 0xff23282b };

    static inline const juce::Colour red          { 0xffd84437 };
    static inline const juce::Colour redDark      { 0xff6e1f18 };

    // 兼容旧控件引用
    static inline const juce::Colour topBar       { 0xff2b404c };
    static inline const juce::Colour card         { 0xff304653 };
    static inline const juce::Colour cardActive   { 0xff35505e };
    static inline const juce::Colour well         { 0xff211a10 };
    static inline const juce::Colour controlBg    { 0xff283c47 };
    static inline const juce::Colour controlHover { 0xff3a5361 };
    static inline const juce::Colour border       { 0xff4b626e };
    static inline const juce::Colour borderBright { 0xff7e949e };

    static inline const juce::Colour textPrimary   { 0xffe4ded1 };
    static inline const juce::Colour textSecondary { 0xffb9c0bd };
    static inline const juce::Colour textMuted     { 0xff879596 };

    static inline const juce::Colour sub1   { 0xfff3b65a };   // 琥珀
    static inline const juce::Colour sub2   { 0xffa8c4cd };   // 冷银蓝
    static inline const juce::Colour bus    { 0xfff3b65a };
    static inline const juce::Colour danger { 0xffd84437 };
    static inline const juce::Colour meter  { 0xfff3b65a };

    static juce::Font font (float heightPx, bool bold = false, bool mono = false)
    {
        auto opts = juce::FontOptions (heightPx);
       #if JUCE_WINDOWS
        if (! mono) opts = opts.withName ("Segoe UI");
       #endif
        if (mono)
            opts = opts.withName (juce::Font::getDefaultMonospacedFontName()).withStyle ("Regular");
        if (bold && ! mono)
            opts = opts.withStyle ("Bold");
        return juce::Font (opts);
    }

    static juce::String hzText (float hz)
    {
        return juce::String ((int) std::lround (hz)) + " Hz";
    }
};

// ---------------------------------------------------------------------------
// 静态材质：只在画布重绘时调用，不进入 60 fps 的实时控件绘制
// ---------------------------------------------------------------------------
inline void fillMetal (juce::Graphics& g, juce::Rectangle<int> area)
{
    juce::Graphics::ScopedSaveState restore (g);
    juce::Path outline;
    outline.addRoundedRectangle (area.toFloat(), 15.0f);
    g.reduceClipRegion (outline);
    // Materialise a tile: some renderers repeat the parent JPEG of a subimage.
    static const auto tile = []
    {
        constexpr int w = 103, h = 84;
        juce::Image sample (juce::Image::RGB, w * 2, h * 2, true, juce::SoftwareImageType());
        juce::Graphics tileGraphics (sample);
        for (int y = 0; y < 2; ++y)
            for (int x = 0; x < 2; ++x)
            {
                juce::Graphics::ScopedSaveState restoreTile (tileGraphics);
                tileGraphics.addTransform (juce::AffineTransform::scale (x ? -1.0f : 1.0f, y ? -1.0f : 1.0f,
                                                                         (float) w, (float) h));
                hardware::drawDetail (tileGraphics, { 687, 824, 150, 122 }, { 0, 0, w, h });
            }
        return sample;
    }();
    g.setColour (juce::Colour (0xff344653));
    g.fillRect (area);
    g.setTiledImageFill (tile, 0, 0, 0.57f);
    g.fillRect (area);
    juce::ColourGradient lighting (juce::Colour (0x365f798b), 95.0f, 90.0f,
                                   juce::Colour (0x7a09141c), (float) area.getRight(),
                                   (float) area.getBottom(), false);
    lighting.addColour (0.46, juce::Colour (0x0c566a75));
    g.setGradientFill (lighting);
    g.fillRect (area);

    // Only the four rolled sheet-metal edges are sampled here.
    const int w = area.getWidth(), h = area.getHeight();
    hardware::drawDetail (g, { 0, 0, 1586, 11 }, { 0, 0, w, 8 });
    hardware::drawDetail (g, { 0, 978, 1586, 14 }, { 0, h - 10, w, 10 });
    hardware::drawDetail (g, { 0, 11, 10, 967 }, { 0, 8, 7, h - 18 });
    hardware::drawDetail (g, { 1575, 11, 11, 967 }, { w - 8, 8, 8, h - 18 });
}

inline void drawScrew (juce::Graphics& g, float cx, float cy, float rad)
{
    auto b = juce::Rectangle<float> (rad * 2.0f, rad * 2.0f).withCentre ({ cx, cy });
    juce::Graphics::ScopedSaveState restore (g);
    juce::Path outline;
    outline.addEllipse (b);
    g.reduceClipRegion (outline);
    hardware::drawDetail (g, { 11, 10, 42, 43 }, b.toNearestInt());
}

inline void drawGlassWindow (juce::Graphics& g, juce::Rectangle<int> area)
{
    const auto glass = area.reduced (19, 17).toFloat();
    juce::Path frame;
    frame.setUsingNonZeroWinding (false);
    frame.addRoundedRectangle (area.toFloat(), 7.0f);
    frame.addRoundedRectangle (glass, 16.0f);
    {
        juce::Graphics::ScopedSaveState restore (g);
        g.reduceClipRegion (frame);
        hardware::drawDetail (g, { 24, 79, 1539, 399 }, area);
    }
    juce::Path aperture;
    aperture.addRoundedRectangle (glass.expanded (0.5f), 16.0f);
    juce::Graphics::ScopedSaveState restore (g);
    g.reduceClipRegion (aperture);
    juce::ColourGradient tint (juce::Colour (0xff1b150e), glass.getX(), glass.getY(),
                               juce::Colour (0xff0c0907), glass.getRight(), glass.getBottom(), false);
    g.setGradientFill (tint);
    g.fillRect (glass.expanded (1.0f));
    juce::ColourGradient upperWall (juce::Colour (0x9407090b), glass.getX(), glass.getY(),
                                    juce::Colour (0x0007090b), glass.getX(), glass.getY() + 5.5f, false);
    g.setGradientFill (upperWall);
    g.fillRect (glass.withHeight (6.0f));
    for (int i = 0; i < 5; ++i)
    {
        g.setColour (juce::Colours::black.withAlpha (0.30f - i * 0.052f));
        g.drawRoundedRectangle (glass.reduced ((float) i), 16.0f - i, 1.4f);
    }
    const auto rim = glass.reduced (2.7f);
    g.setGradientFill (juce::ColourGradient (juce::Colour (0x28fff1d4), rim.getX(), rim.getY(),
                                             juce::Colour (0x00fff1d4), rim.getRight(), rim.getBottom(), false));
    g.drawRoundedRectangle (rim, 13.5f, 1.0f);
    juce::ColourGradient bevel (juce::Colour (0x00e1d2b5), rim.getCentreX(), rim.getBottom() - 2.0f,
                                juce::Colour (0x25e1d2b5), rim.getCentreX(), rim.getBottom(), false);
    g.setGradientFill (bevel);
    g.drawRoundedRectangle (rim, 13.5f, 0.85f);
}

inline void drawAmberPlate (juce::Graphics& g, juce::Rectangle<int> area, bool lit = true)
{
    auto r = area.toFloat().reduced (0.5f);
    g.setColour (juce::Colour (0xff100e09));
    g.fillRoundedRectangle (r, 3.0f);
    g.setColour (Theme::metalEdge);
    g.drawRoundedRectangle (r, 3.0f, 2.0f);
    g.setColour (Theme::metalDark.withAlpha (0.9f));
    g.drawRoundedRectangle (r.reduced (1.6f), 2.5f, 1.0f);
    if (lit)
    {
        auto face = r.reduced (2.5f);
        g.setGradientFill (juce::ColourGradient (juce::Colour (0xff100b06), face.getCentreX(), face.getY(),
                                                 juce::Colour (0xff382713), face.getCentreX(), face.getBottom(), false));
        g.fillRoundedRectangle (face, 2.0f);
    }
}

inline void drawSilkText (juce::Graphics& g, const juce::String& text, juce::Rectangle<int> area,
                          float size, juce::Colour colour = Theme::silk,
                          juce::Justification just = juce::Justification::centred, bool mono = false)
{
    g.setFont (Theme::font (size, true, mono));
    g.setColour (juce::Colours::black.withAlpha (0.45f));
    g.drawText (text, area.translated (0, 1), just, false);
    g.setColour (colour);
    g.drawText (text, area, just, false);
}

inline void drawDisplayText (juce::Graphics& g, const juce::String& text, juce::Rectangle<float> area,
                             float size, juce::Colour colour = juce::Colour (0xffffd486),
                             juce::Justification just = juce::Justification::centred)
{
    auto font = Theme::font (size, false, true);
   #if JUCE_WINDOWS
    font = juce::Font (juce::FontOptions (size).withName ("Consolas"));
   #endif
    juce::GlyphArrangement glyphs;
    glyphs.addFittedText (font, text, area.getX(), area.getY(), area.getWidth(), area.getHeight(), just, 1);
    juce::Path lettering;
    glyphs.createPath (lettering);
    const auto halo = juce::Colour (0xffff9b36);
    const float strength = colour.getFloatAlpha();
    g.setColour (halo.withAlpha (0.095f * strength));
    g.strokePath (lettering, juce::PathStrokeType (3.8f, juce::PathStrokeType::curved));
    g.setColour (halo.withAlpha (0.22f * strength));
    g.strokePath (lettering, juce::PathStrokeType (1.65f, juce::PathStrokeType::curved));
    g.setColour (colour);
    g.fillPath (lettering);
}

struct SpectrumRangePlates
{
    explicit SpectrumRangePlates (juce::Rectangle<int> bounds)
        : row (bounds.reduced (10, 3).removeFromBottom (23)),
          detect (row.getX() + row.getWidth() * 14 / 100, row.getY(), 224, row.getHeight()),
          band (row.getX() + row.getWidth() * 58 / 100, row.getY(), 208, row.getHeight()) {}

    static void draw (juce::Graphics& g, juce::Rectangle<int> box, const char* label,
                      float lo, float hi, bool active)
    {
        g.setColour (juce::Colour (0xffeee4d3).withAlpha (active ? 0.88f : 0.70f));
        g.drawRect (box.toFloat().reduced (0.5f), 1.0f);
        const auto text = juce::String (label) + "  " + juce::String (juce::roundToInt (lo))
            + juce::String::fromUTF8 ("–") + juce::String (juce::roundToInt (hi)) + " Hz";
        drawDisplayText (g, text, box.toFloat(), 18.0f,
                         juce::Colour (0xffffd9a3).withAlpha (active ? 1.0f : 0.83f));
    }

    juce::Rectangle<int> row, detect, band;
};

inline void drawHairline (juce::Graphics& g, juce::Rectangle<int> area, juce::Colour colour = Theme::silkDim)
{
    g.setColour (colour.withAlpha (0.55f));
    g.fillRect (area.getX(), area.getCentreY(), area.getWidth(), 1);
}

inline juce::Rectangle<float> headerKeyFace (juce::Rectangle<float> bounds, bool down)
{
    return bounds.reduced (3.2f, 0.0f).withTrimmedTop (down ? 6.1f : 1.3f)
                 .withTrimmedBottom (down ? 5.8f : 9.7f);
}

inline juce::Rectangle<float> presetGlassBounds (juce::Rectangle<float> bounds)
{
    return bounds.reduced (4.3f, 5.3f);
}

inline juce::Rectangle<float> drawHeaderKeyCap (juce::Graphics& g, juce::Rectangle<float> bounds,
                                                 bool down, bool hovered, float opacity)
{
    const auto ink = [opacity] (juce::uint32 rgb) { return juce::Colour (rgb).withMultipliedAlpha (opacity); };
    const auto seat = bounds.reduced (1.2f, 0.0f).withTrimmedTop (3.4f).withTrimmedBottom (2.5f);
    const auto cap = headerKeyFace (bounds, down);
    const float depth = down ? 0.65f : 4.5f;
    const float offset = down ? 0.10f : 0.7f;
    const auto foot = cap.translated (offset, depth);

    // The fixed surround sits flush with the panel. Its inside bevel catches light below the cap.
    juce::Path socket;
    socket.addRoundedRectangle (seat, 3.1f);
    juce::DropShadow (ink (0x9506090b), 3, { 1, 1 }).drawForPath (g, socket);
    juce::ColourGradient surround (ink (0xff242c31), seat.getX(), seat.getY(),
                                    ink (0xff435259), seat.getX(), seat.getBottom(), false);
    surround.addColour (0.46, ink (0xff141b1f));
    surround.addColour (0.76, ink (0xff242e33));
    g.setGradientFill (surround);
    g.fillPath (socket);

    const auto opening = seat.reduced (0.9f, 1.0f);
    juce::ColourGradient recess (ink (0xff0b0d0e), opening.getX(), opening.getY(),
                                 ink (0xff1b2124), opening.getX(), opening.getBottom(), false);
    recess.addColour (0.78, ink (0xff111517));
    g.setGradientFill (recess);
    g.fillRoundedRectangle (opening, 2.25f);

    // A raised cap casts into the opening and across the front lip; a lowered cap barely does.
    juce::Path cast;
    cast.addRoundedRectangle (foot.withTop (cap.getCentreY()).reduced (0.75f, 0.0f), 2.4f);
    juce::DropShadow (ink (down ? 0x5007090b : 0xad07090b), down ? 2 : 3,
                      { down ? 0 : 2, down ? 1 : 2 }).drawForPath (g, cast);

    constexpr float radius = 2.4f;
    juce::Path body;
    body.startNewSubPath (cap.getX() + radius, cap.getY());
    body.lineTo (cap.getRight() - radius, cap.getY());
    body.quadraticTo (cap.getRight(), cap.getY(), foot.getRight(), cap.getY() + radius + offset);
    body.lineTo (foot.getRight(), foot.getBottom() - radius);
    body.quadraticTo (foot.getRight(), foot.getBottom(), foot.getRight() - radius, foot.getBottom());
    body.lineTo (foot.getX() + radius, foot.getBottom());
    body.quadraticTo (foot.getX(), foot.getBottom(), cap.getX(), foot.getBottom() - radius);
    body.lineTo (cap.getX(), cap.getY() + radius);
    body.quadraticTo (cap.getX(), cap.getY(), cap.getX() + radius, cap.getY());
    body.closeSubPath();

    // A muted reflection from the blue panel separates the lower plastic wall from its shadow.
    juce::ColourGradient side (ink (0xff171a1b), cap.getX(), cap.getBottom() - 0.7f,
                               ink (0xff1b2022), cap.getX() + 0.49f * cap.getWidth(), foot.getBottom(), false);
    side.addColour (0.26, ink (0xff353b3d));
    side.addColour (0.60, ink (0xff292f31));
    g.setGradientFill (side);
    g.fillPath (body);
    {
        const juce::Graphics::ScopedSaveState saved (g);
        g.reduceClipRegion (body);
        g.setGradientFill ({ ink (0x00101517), foot.getRight() - 3.0f, foot.getY(),
                             ink (0xad101517), foot.getRight(), foot.getY(), false });
        g.fillRect (foot.withLeft (foot.getRight() - 3.0f).withTop (cap.getY()));
    }

    // A broad, low sheen across the molded face and a much tighter glint on the lit shoulder.
    const auto surface = down ? ink (0xff292c2d) : ink (0xff333739);
    juce::ColourGradient finish (hovered ? surface.brighter (0.13f) : surface,
                                 cap.getX() + cap.getWidth() * 0.15f, cap.getY(),
                                 ink (down ? 0xff17191a : 0xff1a1d1f),
                                 cap.getX() + cap.getWidth() * 0.32f, cap.getBottom(), false);
    finish.addColour (0.52, ink (down ? 0xff212425 : 0xff272a2c));
    g.setGradientFill (finish);
    g.fillRoundedRectangle (cap, radius);

    const auto rim = cap.reduced (0.55f, 0.55f);
    juce::Path highlight;
    highlight.startNewSubPath (rim.getX(), rim.getY() + rim.getHeight() * 0.59f);
    highlight.lineTo (rim.getX(), rim.getY() + 2.2f);
    highlight.quadraticTo (rim.getX(), rim.getY(), rim.getX() + 2.35f, rim.getY());
    highlight.lineTo (rim.getX() + juce::jmin (22.0f, rim.getWidth() * 0.77f), rim.getY());
    juce::ColourGradient glint (ink (down ? 0x389d9b91 : 0x9caeada3), rim.getX() + 1.4f, rim.getY(),
                                ink (0x00aeada3), rim.getX() + 11.0f, rim.getY() + 10.0f, true);
    g.setGradientFill (glint);
    g.strokePath (highlight, juce::PathStrokeType (0.8f, juce::PathStrokeType::curved,
                                                  juce::PathStrokeType::rounded));
    return cap;
}

inline juce::Rectangle<float> drawHardwareKeyCap (juce::Graphics& g, juce::Rectangle<float> well,
                                                   bool down, bool hovered, float opacity)
{
    const auto ink = [opacity] (juce::uint32 rgb) { return juce::Colour (rgb).withMultipliedAlpha (opacity); };
    g.setGradientFill ({ ink (0xff090b0c), well.getX(), well.getY(),
                         ink (0xff191a19), well.getX(), well.getBottom(), false });
    g.fillRoundedRectangle (well, 2.5f);

    const auto pocket = well.reduced (2.0f, 1.0f);
    const auto cap = down ? pocket.reduced (1.15f, 0.0f).withTrimmedTop (3.1f).withTrimmedBottom (1.7f)
                          : pocket.withTrimmedBottom (4.75f);
    auto topShape = [] (juce::Rectangle<float> b) {
        juce::Path path;
        path.startNewSubPath (b.getX(), b.getY());
        path.lineTo (b.getRight(), b.getY());
        path.lineTo (b.getRight(), b.getBottom());
        path.lineTo (b.getX(), b.getBottom());
        path.closeSubPath();
        return path.createPathWithRoundedCorners (1.7f);
    };

    const auto plane = topShape (cap);
    if (! down)
    {
        // The visible skirt belongs to the raised key. When it latches, the skirt
        // is below the socket and the smaller face sits in a shadowed well.
        const float travel = 3.95f;
        const auto skirt = topShape (cap.withBottom (cap.getBottom() + travel));
        g.setColour (ink (0x73030609));
        g.fillPath (skirt, juce::AffineTransform::translation (1.1f, 1.0f));
        g.setGradientFill (juce::ColourGradient (ink (0xff858579),
                                                 cap.getCentreX(), cap.getBottom() - 0.5f,
                                                 ink (0xff454640),
                                                 cap.getCentreX(), cap.getBottom() + travel, false));
        g.fillPath (skirt);
    }

    const auto top = ink (down ? 0xff4c4e50 : 0xffe1e0d5);
    const auto bottom = ink (down ? 0xff303234 : 0xffa5a79c);
    juce::ColourGradient capShade (hovered ? top.brighter (0.08f) : top, cap.getX(), cap.getY(),
                                   bottom, cap.getX() + 0.22f * cap.getHeight(), cap.getBottom(), false);
    if (! down) capShade.addColour (0.35, ink (0xffd8d8cb));
    if (down)
    {
        capShade.addColour (0.0, ink (0xff242626));
        capShade.addColour (0.19, top);
    }
    g.setGradientFill (capShade);
    g.fillPath (plane);
    return cap;
}

class LookAndFeel final : public juce::LookAndFeel_V4
{
public:
    LookAndFeel()
    {
        setColour (juce::ComboBox::backgroundColourId, Theme::glass);
        setColour (juce::ComboBox::textColourId, Theme::amber);
        setColour (juce::ComboBox::outlineColourId, Theme::metalEdge);
        setColour (juce::ComboBox::arrowColourId, Theme::amberDim);
        setColour (juce::ComboBox::focusedOutlineColourId, Theme::amber);

        setColour (juce::PopupMenu::backgroundColourId, Theme::panelLo);
        setColour (juce::PopupMenu::textColourId, Theme::silk);
        setColour (juce::PopupMenu::highlightedBackgroundColourId, Theme::controlHover);
        setColour (juce::PopupMenu::highlightedTextColourId, Theme::amber);

        setColour (juce::TextButton::buttonColourId, Theme::controlBg);
        setColour (juce::TextButton::buttonOnColourId, Theme::controlHover);
        setColour (juce::TextButton::textColourOffId, Theme::silk);
        setColour (juce::TextButton::textColourOnId, Theme::amber);

        setColour (juce::TextEditor::backgroundColourId, Theme::glass);
        setColour (juce::TextEditor::textColourId, Theme::amber);
        setColour (juce::TextEditor::outlineColourId, Theme::metalEdge);
        setColour (juce::TextEditor::focusedOutlineColourId, Theme::amber);
    }

    void drawRotarySlider (juce::Graphics&, int, int, int, int,
                           float, float, float, juce::Slider&) override
    {
        // 旋钮外观由 RotaryKnob::paint() 统一绘制
    }

    void drawComboBox (juce::Graphics& g, int w, int h, bool isDown,
                       int, int, int, int, juce::ComboBox& box) override
    {
        const auto well = juce::Rectangle<float> (0.5f, 0.5f, (float) w - 1.0f, (float) h - 1.0f);
        const auto bezel = well.reduced (1.55f, 2.5f).getSmallestIntegerContainer();
        drawAmberPlate (g, bezel, false);
        const auto glass = presetGlassBounds (well);
        const auto centre = glass.getCentre();
        juce::ColourGradient phos (juce::Colour (0xff22170c), centre.x, centre.y,
                                   juce::Colour (0xff100a06), glass.getRight(), centre.y, true);
        phos.addColour (0.49, juce::Colour (0xff171009));
        g.setGradientFill (phos);
        g.fillRoundedRectangle (glass, 2.0f);

        const auto rim = glass.expanded (1.4f);
        juce::ColourGradient edge (juce::Colour (0xff91918a), rim.getX(), rim.getY(),
                                    juce::Colour (0xff414442), rim.getRight(), rim.getBottom(), false);
        edge.addColour (0.45, juce::Colour (0xff555954));
        g.setGradientFill (edge);
        g.drawRoundedRectangle (rim, 2.4f, 0.85f);
        g.setGradientFill ({ juce::Colour (0x33fff1d3), glass.getX(), glass.getY(),
                             juce::Colour (0x00fff1d3), glass.getRight(), glass.getY(), false });
        g.fillRect (glass.getX() + 2.0f, glass.getY() + 0.6f, glass.getWidth() - 4.0f, 0.85f);

        juce::Path arrow;
        const float cx = glass.getRight() - 11.0f;
        const float direction = box.isPopupActive() ? -1.0f : 1.0f;
        arrow.addTriangle (cx - 3.2f, centre.y - 1.7f * direction,
                           cx + 3.2f, centre.y - 1.7f * direction, cx, centre.y + 2.5f * direction);
        const bool highlighted = isDown || box.isPopupActive() || box.isMouseOver() || box.hasKeyboardFocus (true);
        const auto ink = box.isEnabled() ? Theme::amber.withAlpha (highlighted ? 1.0f : 0.8f) : Theme::textMuted;
        g.setColour (ink.withMultipliedAlpha (0.24f));
        g.strokePath (arrow, juce::PathStrokeType (2.2f, juce::PathStrokeType::curved));
        g.setColour (ink);
        g.fillPath (arrow);
    }

    juce::Font getComboBoxFont (juce::ComboBox&) override
    {
        return Theme::font (15.0f, false, true);
    }

    void positionComboBoxText (juce::ComboBox& box, juce::Label& label) override
    {
        const auto glass = presetGlassBounds (box.getLocalBounds().toFloat().reduced (0.5f));
        label.setBounds (glass.reduced (2.0f, 1.0f).withTrimmedRight (21.0f).toNearestInt());
        label.setFont (getComboBoxFont (box));
        label.setJustificationType (juce::Justification::centred);
    }

    void drawLabel (juce::Graphics& g, juce::Label& label) override
    {
        if (dynamic_cast<juce::ComboBox*> (label.getParentComponent()) != nullptr && ! label.isBeingEdited())
        {
            const auto ink = juce::Colour (0xffffda8b).withAlpha (label.isEnabled() ? 1.0f : 0.5f);
            drawDisplayText (g, label.getText(), label.getLocalBounds().toFloat().reduced (3.0f, 0.0f),
                             label.getFont().getHeight(), ink);
            return;
        }
        juce::LookAndFeel_V4::drawLabel (g, label);
    }

    void drawButtonBackground (juce::Graphics& g, juce::Button& b, const juce::Colour&,
                               bool isHighlighted, bool isDown) override
    {
        const auto well = b.getLocalBounds().toFloat().reduced (0.5f);
        drawHeaderKeyCap (g, well, isDown || b.getToggleState(),
                          isHighlighted || b.hasKeyboardFocus (true), b.isEnabled() ? 1.0f : 0.52f);
    }

    void drawButtonText (juce::Graphics& g, juce::TextButton& b, bool, bool isDown) override
    {
        const bool active = b.getToggleState();
        const auto col = b.findColour (active ? juce::TextButton::textColourOnId : juce::TextButton::textColourOffId);
        const auto face = headerKeyFace (b.getLocalBounds().toFloat().reduced (0.5f), isDown || active);
        juce::GlyphArrangement label;
        label.addFittedText (getTextButtonFont (b, b.getHeight()), b.getButtonText(), 0.0f, 0.0f,
                             face.getWidth() - 8.0f, face.getHeight(), juce::Justification::centred, 1);
        juce::Path lettering;
        label.createPath (lettering);
        const auto centre = face.getCentre() - lettering.getBounds().getCentre();
        const auto position = juce::AffineTransform::translation (centre);
        g.setColour (juce::Colour (0xb808090a));
        g.fillPath (lettering, position.translated (0.0f, 1.0f));
        g.setColour (col.withMultipliedAlpha (b.isEnabled() ? 1.0f : 0.5f));
        g.fillPath (lettering, position);
    }

    juce::Font getTextButtonFont (juce::TextButton&, int) override
    {
        return Theme::font (13.0f, true, false);
    }

    void drawPopupMenuBackground (juce::Graphics& g, int w, int h) override
    {
        g.fillAll (Theme::panelLo);
        g.setColour (Theme::metalEdge);
        g.drawRect (0, 0, w, h, 1);
    }

    juce::Font getPopupMenuFont() override
    {
        return Theme::font (11.0f, true, false);
    }
};

// 数值气泡的分发目标。编辑器实现它；控件只往上找自己所属的编辑器。
class ValueBubbleHost
{
public:
    virtual ~ValueBubbleHost() = default;
    virtual void showValueBubbleText (const juce::String& text, juce::Component* source) = 0;
    virtual void hideValueBubble() = 0;
};

namespace valueBubble
{
    inline void dispatch (juce::Component* source, const juce::String& text, bool show)
    {
        if (source == nullptr)
            return;

        for (auto* c = source->getParentComponent(); c != nullptr; c = c->getParentComponent())
        {
            if (auto* host = dynamic_cast<ValueBubbleHost*> (c))
            {
                if (show)
                    host->showValueBubbleText (text, source);
                else
                    host->hideValueBubble();

                return;
            }
        }
    }
}

namespace levelScale
{
    inline constexpr int topDb = 6, floorDb = -54, stepDb = 6;

    // Keep all divisions equal; omit every other number below -12 to leave breathing room.
    inline constexpr bool hasLabel (int db) { return db >= -12 || db % 12 == 0; }

    inline juce::String tickText (int db)
    {
        return (db > 0 ? "+" : "") + juce::String (db);
    }

    inline float norm (float db)
    {
        return juce::jlimit (0.0f, 1.0f, (db - (float) floorDb) / (float) (topDb - floorDb));
    }

    inline void drawSpectrumGrid (juce::Graphics& g, juce::Rectangle<float> plot)
    {
        const float dashes[] { 1.45f, 3.55f };
        const auto graticule = juce::Colour (0xffedb573);
        for (int db = topDb; db > floorDb; db -= stepDb)
        {
            const float y = plot.getBottom() - norm ((float) db) * plot.getHeight();
            const bool label = hasLabel (db);
            g.setColour (graticule.withAlpha (db == 0 ? 0.68f : (label ? 0.48f : 0.27f)));
            g.drawDashedLine ({ plot.getX(), y, plot.getRight(), y }, dashes, 2, 1.0f);
            g.drawLine (plot.getX() - (label ? 4.0f : 2.0f), y, plot.getX(), y);
            if (label)
                drawDisplayText (g, tickText (db), { 0.0f, y - 7.0f, plot.getX() - 8.0f, 14.0f },
                                 12.0f, Theme::amber, juce::Justification::centredRight);
        }
    }
}

} // namespace subui
