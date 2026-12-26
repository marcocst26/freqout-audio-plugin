#pragma once

#include "PedalLookAndFeel.h"
#include <juce_gui_basics/juce_gui_basics.h>

namespace freqout::ui
{

/**
 * 7-segment vertical ONSET LED ladder matching the iconic DigiTech FreqOut front panel.
 * Illuminates bottom-to-top with smooth per-segment bloom as feedback swells in.
 */
class OnsetLedMeter : public juce::Component
{
public:
    static constexpr int kNumLeds = 7;

    void setLevel(float normalizedLevel) noexcept
    {
        const float clamped = std::clamp(normalizedLevel, 0.0f, 1.0f);
        if (std::abs(clamped - level_) > 0.004f)
        {
            level_ = clamped;
            repaint();
        }
    }

    void paint(juce::Graphics& g) override
    {
        const auto bounds = getLocalBounds().toFloat().reduced(2.0f);

        // Recessed dark bezel housing the 7 LEDs
        g.setColour(juce::Colour(0xff0d0f12));
        g.fillRoundedRectangle(bounds, 5.0f);
        g.setColour(juce::Colour(0xff333842));
        g.drawRoundedRectangle(bounds, 5.0f, 1.0f);

        const float padX = 5.0f;
        const float padY = 6.0f;
        const float innerH = bounds.getHeight() - padY * 2.0f;
        const float segGap = 4.0f;
        const float segH = (innerH - segGap * (kNumLeds - 1)) / static_cast<float>(kNumLeds);
        const float segW = bounds.getWidth() - padX * 2.0f;

        // Draw bottom-to-top (index 0 = bottom, index 6 = top)
        for (int i = 0; i < kNumLeds; ++i)
        {
            const float y = bounds.getBottom() - padY - static_cast<float>(i + 1) * segH - static_cast<float>(i) * segGap;
            const juce::Rectangle<float> ledRect(bounds.getX() + padX, y, segW, segH);

            // Threshold for this LED segment
            const float lowThresh  = static_cast<float>(i) / static_cast<float>(kNumLeds);
            const float highThresh = static_cast<float>(i + 1) / static_cast<float>(kNumLeds);
            const float brightness = std::clamp((level_ - lowThresh) / (highThresh - lowThresh), 0.0f, 1.0f);

            // Warm amber at bottom -> vibrant FreqOut orange-red at top
            const float gradT = static_cast<float>(i) / static_cast<float>(kNumLeds - 1);
            const juce::Colour litCol = Colors::accentAmber.interpolatedWith(juce::Colour(0xffff4814), gradT);
            const juce::Colour offCol = juce::Colour(0xff251e18);

            if (brightness > 0.02f)
            {
                // Soft outer LED halo
                g.setColour(litCol.withAlpha(0.32f * brightness));
                g.fillRoundedRectangle(ledRect.expanded(2.0f), 3.0f);
            }

            g.setColour(offCol.interpolatedWith(litCol, brightness));
            g.fillRoundedRectangle(ledRect, 2.2f);

            // Specular center hotspot when illuminated
            if (brightness > 0.15f)
            {
                g.setColour(juce::Colours::white.withAlpha(0.40f * brightness));
                g.fillRoundedRectangle(ledRect.reduced(segW * 0.25f, segH * 0.28f), 1.0f);
            }
        }
    }

private:
    float level_ = 0.0f;
};

} // namespace freqout::ui
