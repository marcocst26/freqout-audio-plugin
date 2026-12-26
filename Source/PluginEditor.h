#pragma once

#include "PluginProcessor.h"
#include "UI/OnsetLedMeter.h"
#include "UI/PedalLookAndFeel.h"

#include <juce_audio_processors/juce_audio_processors.h>

class FreqOutAudioProcessorEditor : public juce::AudioProcessorEditor,
                                    private juce::Timer
{
public:
    explicit FreqOutAudioProcessorEditor(FreqOutAudioProcessor& processor);
    ~FreqOutAudioProcessorEditor() override;

    void paint(juce::Graphics& g) override;
    void resized() override;

    bool keyStateChanged(bool isKeyDown) override;

private:
    void timerCallback() override;
    void handleMomentarySwitchChanged();

    static juce::String frequencyToNoteName(float freqHz);

    /** Custom tactile rubber/metal stomp footswitch supporting both Latching & Momentary hold. */
    class StompSwitch : public juce::Component
    {
    public:
        std::function<void()> onLatchToggle;
        std::function<void(bool)> onMomentaryHoldChanged;

        void setMomentaryMode(bool isMomentary) noexcept
        {
            if (momentaryMode_ != isMomentary)
            {
                momentaryMode_ = isMomentary;
                if (!momentaryMode_ && isHeld_)
                {
                    isHeld_ = false;
                    if (onMomentaryHoldChanged)
                        onMomentaryHoldChanged(false);
                }
                repaint();
            }
        }

        void setActiveState(bool active) noexcept
        {
            if (activeState_ != active)
            {
                activeState_ = active;
                repaint();
            }
        }

        void paint(juce::Graphics& g) override;
        void mouseDown(const juce::MouseEvent&) override;
        void mouseUp(const juce::MouseEvent&) override;

    private:
        bool momentaryMode_ = false;
        bool activeState_ = true;
        bool isHeld_ = false;
    };

    FreqOutAudioProcessor& processor_;
    freqout::ui::PedalLookAndFeel lookAndFeel_;

    juce::Slider gainSlider_;
    juce::Slider onsetSlider_;
    juce::Slider typeSlider_;

    juce::ToggleButton momentaryToggle_;
    juce::ToggleButton dryToggle_;

    freqout::ui::OnsetLedMeter onsetLedMeter_;
    StompSwitch stompSwitch_;

    std::unique_ptr<juce::AudioProcessorValueTreeState::SliderAttachment> gainAttachment_;
    std::unique_ptr<juce::AudioProcessorValueTreeState::SliderAttachment> onsetAttachment_;
    std::unique_ptr<juce::AudioProcessorValueTreeState::SliderAttachment> typeAttachment_;
    std::unique_ptr<juce::AudioProcessorValueTreeState::ButtonAttachment> momentaryAttachment_;
    std::unique_ptr<juce::AudioProcessorValueTreeState::ButtonAttachment> dryAttachment_;

    juce::Rectangle<float> typeKnobArea_;
    bool lastMomentaryUiState_ = false;
    bool cachedActiveLed_ = true;
    float cachedFundamentalHz_ = 0.0f;
    float cachedFeedbackHz_ = 0.0f;
    bool spaceKeyHeld_ = false;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(FreqOutAudioProcessorEditor)
};
