#pragma once

#include <juce_gui_basics/juce_gui_basics.h>
#include <cmath>

namespace freqout::ui
{

namespace Colors
{
    inline const juce::Colour chassisTop     { 0xff22252b };
    inline const juce::Colour chassisBottom  { 0xff14161a };
    inline const juce::Colour chassisBorder  { 0xff3b4049 };
    inline const juce::Colour silkscreen     { 0xfff0ece3 };
    inline const juce::Colour silkscreenDim  { 0xff9a9fa8 };
    inline const juce::Colour accentOrange   { 0xffff6a1a };
    inline const juce::Colour accentAmber    { 0xffffb32c };
    inline const juce::Colour ledRedOn       { 0xffff2a2a };
    inline const juce::Colour ledRedOff      { 0xff3a1618 };
    inline const juce::Colour knobDark       { 0xff16181c };
    inline const juce::Colour knobRim        { 0xff464c57 };
}

class PedalLookAndFeel : public juce::LookAndFeel_V4
{
public:
    PedalLookAndFeel()
    {
        setColour(juce::Label::textColourId, Colors::silkscreen);
    }

    void drawRotarySlider(juce::Graphics& g,
                          int x, int y, int width, int height,
                          float sliderPosProportional,
                          float rotaryStartAngle,
                          float rotaryEndAngle,
                          juce::Slider& slider) override
    {
        const auto bounds = juce::Rectangle<float>(static_cast<float>(x), static_cast<float>(y),
                                                   static_cast<float>(width), static_cast<float>(height));
        const float radius = std::min(bounds.getWidth(), bounds.getHeight()) * 0.44f;
        const auto centre = bounds.getCentre();
        const float angle = rotaryStartAngle + sliderPosProportional * (rotaryEndAngle - rotaryStartAngle);

        const bool isStepped = (slider.getProperties().getWithDefault("stepped", false));

        // Outer tick marks around the knob
        const int numTicks = isStepped ? 7 : 11;
        for (int i = 0; i < numTicks; ++i)
        {
            const float norm = static_cast<float>(i) / static_cast<float>(numTicks - 1);
            const float tickAngle = rotaryStartAngle + norm * (rotaryEndAngle - rotaryStartAngle);
            const float innerR = radius * 1.10f;
            const float outerR = radius * (isStepped ? 1.24f : 1.20f);

            const float sx = centre.x + std::sin(tickAngle) * innerR;
            const float sy = centre.y - std::cos(tickAngle) * innerR;
            const float ex = centre.x + std::sin(tickAngle) * outerR;
            const float ey = centre.y - std::cos(tickAngle) * outerR;

            const bool isSelectedStep = isStepped && (std::abs(norm - sliderPosProportional) < 0.08f);
            g.setColour(isSelectedStep ? Colors::accentOrange : Colors::silkscreenDim.withAlpha(0.7f));
            g.drawLine(sx, sy, ex, ey, isSelectedStep ? 2.6f : 1.5f);
        }

        // Drop shadow under knob
        g.setColour(juce::Colours::black.withAlpha(0.55f));
        g.fillEllipse(centre.x - radius + 2.0f, centre.y - radius + 4.0f, radius * 2.0f, radius * 2.0f);

        // Knurled outer skirt
        juce::ColourGradient outerGrad(juce::Colour(0xff3b404a), centre.x - radius * 0.6f, centre.y - radius * 0.8f,
                                       juce::Colour(0xff111317), centre.x + radius * 0.7f, centre.y + radius * 0.8f, false);
        g.setGradientFill(outerGrad);
        g.fillEllipse(centre.x - radius, centre.y - radius, radius * 2.0f, radius * 2.0f);

        // Subtle metallic knurl flutes
        g.setColour(juce::Colours::white.withAlpha(0.08f));
        constexpr int flutes = 24;
        for (int i = 0; i < flutes; ++i)
        {
            const float a = static_cast<float>(i) * (juce::MathConstants<float>::twoPi / flutes) + angle;
            const float x1 = centre.x + std::sin(a) * (radius * 0.82f);
            const float y1 = centre.y - std::cos(a) * (radius * 0.82f);
            const float x2 = centre.x + std::sin(a) * (radius * 0.98f);
            const float y2 = centre.y - std::cos(a) * (radius * 0.98f);
            g.drawLine(x1, y1, x2, y2, 1.0f);
        }

        // Top brushed aluminum cap
        const float capR = radius * 0.76f;
        juce::ColourGradient capGrad(juce::Colour(0xff2c3038), centre.x - capR * 0.5f, centre.y - capR * 0.7f,
                                     juce::Colour(0xff15171c), centre.x + capR * 0.6f, centre.y + capR * 0.7f, false);
        g.setGradientFill(capGrad);
        g.fillEllipse(centre.x - capR, centre.y - capR, capR * 2.0f, capR * 2.0f);

        g.setColour(Colors::knobRim.withAlpha(0.75f));
        g.drawEllipse(centre.x - capR, centre.y - capR, capR * 2.0f, capR * 2.0f, 1.2f);

        // Pointer indicator line (electric orange)
        juce::Path pointer;
        const float pWidth = isStepped ? 3.8f : 3.2f;
        const float pLen = capR * 0.76f;
        pointer.addRoundedRectangle(-pWidth * 0.5f, -capR * 0.88f, pWidth, pLen, 1.5f);
        pointer.applyTransform(juce::AffineTransform::rotation(angle).translated(centre.x, centre.y));

        g.setColour(Colors::accentOrange);
        g.fillPath(pointer);
    }

    /**
     * Draw an authentic chrome mini toggle switch (for MOMENTARY and DRY).
     */
    void drawToggleButton(juce::Graphics& g,
                          juce::ToggleButton& button,
                          bool shouldDrawButtonAsHighlighted,
                          bool /*shouldDrawButtonAsDown*/) override
    {
        const auto bounds = button.getLocalBounds().toFloat();
        const auto cx = bounds.getCentreX();
        const auto cy = bounds.getCentreY();
        const bool isOn = button.getToggleState();

        // Hex mounting nut & bushing
        const float nutR = 13.0f;
        juce::Path hex;
        for (int i = 0; i < 6; ++i)
        {
            const float a = static_cast<float>(i) * (juce::MathConstants<float>::pi / 3.0f) + 0.5236f;
            const float px = cx + std::cos(a) * nutR;
            const float py = cy + std::sin(a) * nutR;
            if (i == 0) hex.startNewSubPath(px, py);
            else        hex.lineTo(px, py);
        }
        hex.closeSubPath();

        juce::ColourGradient metalGrad(juce::Colour(0xffc9cfd8), cx - nutR, cy - nutR,
                                       juce::Colour(0xff525863), cx + nutR, cy + nutR, false);
        g.setGradientFill(metalGrad);
        g.fillPath(hex);
        g.setColour(juce::Colours::black.withAlpha(0.65f));
        g.strokePath(hex, juce::PathStrokeType(1.2f));

        // Inner circular well
        g.setColour(juce::Colour(0xff101216));
        g.fillEllipse(cx - 7.0f, cy - 7.0f, 14.0f, 14.0f);

        // Chrome bat handle angled UP when ON, DOWN when OFF
        const float tipY = isOn ? (cy - 13.5f) : (cy + 13.5f);
        const float tipR = 5.4f;

        g.setColour(juce::Colours::black.withAlpha(0.45f));
        g.drawLine(cx + 1.5f, cy + 1.5f, cx + 1.5f, tipY + 1.5f, 5.0f);

        juce::ColourGradient batGrad(juce::Colour(0xfff4f7fa), cx - 4.0f, std::min(cy, tipY),
                                     juce::Colour(0xff7d8591), cx + 4.0f, std::max(cy, tipY), false);
        g.setGradientFill(batGrad);
        g.drawLine(cx, cy, cx, tipY, 4.6f);
        g.fillEllipse(cx - tipR, tipY - tipR, tipR * 2.0f, tipR * 2.0f);

        // Subtle highlight ring on hover
        if (shouldDrawButtonAsHighlighted)
        {
            g.setColour(Colors::accentOrange.withAlpha(0.55f));
            g.drawEllipse(cx - nutR - 2.0f, cy - nutR - 2.0f, (nutR + 2.0f) * 2.0f, (nutR + 2.0f) * 2.0f, 1.2f);
        }
    }
};

} // namespace freqout::ui
