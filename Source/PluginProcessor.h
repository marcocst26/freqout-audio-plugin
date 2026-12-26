#pragma once

#include <juce_audio_processors/juce_audio_processors.h>
#include "DSP/FreqOutEngine.h"

#include <atomic>

class FreqOutAudioProcessor : public juce::AudioProcessor
{
public:
    FreqOutAudioProcessor();
    ~FreqOutAudioProcessor() override = default;

    void prepareToPlay(double sampleRate, int samplesPerBlock) override;
    void releaseResources() override;

    bool isBusesLayoutSupported(const BusesLayout& layouts) const override;

    void processBlock(juce::AudioBuffer<float>&, juce::MidiBuffer&) override;
    using juce::AudioProcessor::processBlock;

    juce::AudioProcessorEditor* createEditor() override;
    bool hasEditor() const override { return true; }

    const juce::String getName() const override { return JucePlugin_Name; }

    bool acceptsMidi() const override { return true; }
    bool producesMidi() const override { return false; }
    bool isMidiEffect() const override { return false; }
    double getTailLengthSeconds() const override { return 0.35; }

    int getNumPrograms() override { return 1; }
    int getCurrentProgram() override { return 0; }
    void setCurrentProgram(int) override {}
    const juce::String getProgramName(int) override { return {}; }
    void changeProgramName(int, const juce::String&) override {}

    void getStateInformation(juce::MemoryBlock& destData) override;
    void setStateInformation(const void* data, int sizeInBytes) override;

    juce::AudioProcessorValueTreeState& getAPVTS() noexcept { return apvts_; }

    // Parameter IDs
    static constexpr const char* kParamType      = "type";
    static constexpr const char* kParamGain      = "gain";
    static constexpr const char* kParamOnset     = "onset";
    static constexpr const char* kParamDry       = "dry";
    static constexpr const char* kParamMomentary = "momentary";
    static constexpr const char* kParamActive    = "active";

    // Lock-free telemetry read by the GUI timer
    float getOnsetMeterLevel() const noexcept      { return onsetMeterLevel_.load(std::memory_order_relaxed); }
    float getTrackedFundamentalHz() const noexcept { return trackedFundamentalHz_.load(std::memory_order_relaxed); }
    float getActiveFeedbackHz() const noexcept     { return activeFeedbackHz_.load(std::memory_order_relaxed); }
    bool isEffectivelyActive() const noexcept      { return effectiveActive_.load(std::memory_order_relaxed); }

    // Called by GUI footswitch in Momentary mode
    void setGuiMomentaryHeld(bool held) noexcept   { guiMomentaryHeld_.store(held, std::memory_order_relaxed); }

    static juce::AudioProcessorValueTreeState::ParameterLayout createParameterLayout();

private:
    juce::AudioProcessorValueTreeState apvts_;
    freqout::FreqOutEngine engine_;

    // Cached atomic parameter pointers (zero lookup cost on audio thread)
    std::atomic<float>* typeParam_      = nullptr;
    std::atomic<float>* gainParam_      = nullptr;
    std::atomic<float>* onsetParam_     = nullptr;
    std::atomic<float>* dryParam_       = nullptr;
    std::atomic<float>* momentaryParam_ = nullptr;
    std::atomic<float>* activeParam_    = nullptr;

    // Momentary trigger state (GUI footswitch + MIDI CC64 / Notes)
    std::atomic<bool> guiMomentaryHeld_ { false };
    bool midiMomentaryHeld_ = false;
    int heldMidiNotes_ = 0;

    // Telemetry for pedal UI
    std::atomic<float> onsetMeterLevel_      { 0.0f };
    std::atomic<float> trackedFundamentalHz_ { 0.0f };
    std::atomic<float> activeFeedbackHz_     { 0.0f };
    std::atomic<bool>  effectiveActive_      { true };

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(FreqOutAudioProcessor)
};
