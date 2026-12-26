#include "PluginProcessor.h"
#include "PluginEditor.h"

#include <cmath>

FreqOutAudioProcessor::FreqOutAudioProcessor()
    : AudioProcessor(BusesProperties()
                         .withInput("Input", juce::AudioChannelSet::stereo(), true)
                         .withOutput("Output", juce::AudioChannelSet::stereo(), true)),
      apvts_(*this, nullptr, "FreqOutState", createParameterLayout())
{
    typeParam_      = apvts_.getRawParameterValue(kParamType);
    gainParam_      = apvts_.getRawParameterValue(kParamGain);
    onsetParam_     = apvts_.getRawParameterValue(kParamOnset);
    dryParam_       = apvts_.getRawParameterValue(kParamDry);
    momentaryParam_ = apvts_.getRawParameterValue(kParamMomentary);
    activeParam_    = apvts_.getRawParameterValue(kParamActive);

    setLatencySamples(freqout::FreqOutEngine::getLatencySamples());
}

juce::AudioProcessorValueTreeState::ParameterLayout FreqOutAudioProcessor::createParameterLayout()
{
    std::vector<std::unique_ptr<juce::RangedAudioParameter>> params;

    params.push_back(std::make_unique<juce::AudioParameterChoice>(
        juce::ParameterID { kParamType, 1 },
        "Type",
        juce::StringArray { "SUB", "1ST", "2ND", "3RD", "5TH", "NAT LOW", "NAT HI" },
        static_cast<int>(freqout::FeedbackType::NatHi)));

    params.push_back(std::make_unique<juce::AudioParameterFloat>(
        juce::ParameterID { kParamGain, 1 },
        "Gain",
        juce::NormalisableRange<float>(0.0f, 1.0f, 0.001f),
        0.65f,
        juce::AudioParameterFloatAttributes().withStringFromValueFunction(
            [](float value, int) { return juce::String(juce::roundToInt(value * 100.0f)) + "%"; })));

    params.push_back(std::make_unique<juce::AudioParameterFloat>(
        juce::ParameterID { kParamOnset, 1 },
        "Onset",
        juce::NormalisableRange<float>(0.0f, 1.0f, 0.001f),
        0.35f,
        juce::AudioParameterFloatAttributes().withStringFromValueFunction(
            [](float value, int)
            {
                const float sec = freqout::FreqOutEngine::mapOnsetKnobToSeconds(value);
                if (sec < 1.0f)
                    return juce::String(juce::roundToInt(sec * 1000.0f)) + " ms";
                return juce::String(sec, 2) + " s";
            })));

    params.push_back(std::make_unique<juce::AudioParameterBool>(
        juce::ParameterID { kParamDry, 1 },
        "Dry",
        true));

    params.push_back(std::make_unique<juce::AudioParameterBool>(
        juce::ParameterID { kParamMomentary, 1 },
        "Momentary",
        false));

    params.push_back(std::make_unique<juce::AudioParameterBool>(
        juce::ParameterID { kParamActive, 1 },
        "Active",
        true));

    return { params.begin(), params.end() };
}

void FreqOutAudioProcessor::prepareToPlay(double sampleRate, int /*samplesPerBlock*/)
{
    engine_.prepare(sampleRate);
    midiMomentaryHeld_ = false;
    heldMidiNotes_ = 0;
    setLatencySamples(freqout::FreqOutEngine::getLatencySamples());
}

void FreqOutAudioProcessor::releaseResources()
{
    engine_.reset();
}

bool FreqOutAudioProcessor::isBusesLayoutSupported(const BusesLayout& layouts) const
{
    const auto& mainIn  = layouts.getMainInputChannelSet();
    const auto& mainOut = layouts.getMainOutputChannelSet();

    if (mainIn.isDisabled() || mainOut.isDisabled())
        return false;

    const bool validIn  = (mainIn == juce::AudioChannelSet::mono() || mainIn == juce::AudioChannelSet::stereo());
    const bool validOut = (mainOut == juce::AudioChannelSet::mono() || mainOut == juce::AudioChannelSet::stereo());

    // Support Mono->Mono, Mono->Stereo, and Stereo->Stereo (common in guitar DAW chains)
    if (!validIn || !validOut)
        return false;

    if (mainIn == juce::AudioChannelSet::stereo() && mainOut == juce::AudioChannelSet::mono())
        return false;

    return true;
}

void FreqOutAudioProcessor::processBlock(juce::AudioBuffer<float>& buffer, juce::MidiBuffer& midiMessages)
{
    juce::ScopedNoDenormals noDenormals;

    const int numInputChannels  = getTotalNumInputChannels();
    const int numOutputChannels = getTotalNumOutputChannels();
    const int numSamples        = buffer.getNumSamples();

    // Clear any unused output channels
    for (int ch = numInputChannels; ch < numOutputChannels; ++ch)
        buffer.clear(ch, 0, numSamples);

    if (numSamples <= 0 || numInputChannels <= 0 || numOutputChannels <= 0)
        return;

    // Handle MIDI momentary triggers (CC64 sustain pedal or MIDI notes)
    for (const auto metadata : midiMessages)
    {
        const auto msg = metadata.getMessage();
        if (msg.isController() && msg.getControllerNumber() == 64)
        {
            midiMomentaryHeld_ = (msg.getControllerValue() >= 64);
        }
        else if (msg.isNoteOn())
        {
            ++heldMidiNotes_;
        }
        else if (msg.isNoteOff())
        {
            heldMidiNotes_ = std::max(0, heldMidiNotes_ - 1);
        }
        else if (msg.isAllNotesOff() || msg.isAllSoundOff())
        {
            heldMidiNotes_ = 0;
            midiMomentaryHeld_ = false;
        }
    }

    const int typeIndex = std::clamp(static_cast<int>(std::lround(typeParam_->load(std::memory_order_relaxed))),
                                     0, freqout::kNumFeedbackTypes - 1);
    const bool isMomentary = (momentaryParam_->load(std::memory_order_relaxed) >= 0.5f);
    const bool paramActive = (activeParam_->load(std::memory_order_relaxed) >= 0.5f);
    const bool guiHeld     = guiMomentaryHeld_.load(std::memory_order_relaxed);
    const bool midiHeld    = midiMomentaryHeld_ || (heldMidiNotes_ > 0);

    // In Latching mode: activeParam controls bypass/engage.
    // In Momentary mode: engaged while GUI footswitch held, MIDI pedal/note held, or DAW automates Active=true.
    const bool isActive = isMomentary ? (guiHeld || midiHeld || paramActive) : paramActive;

    freqout::ParametersSnapshot params;
    params.type      = static_cast<freqout::FeedbackType>(typeIndex);
    params.gain      = gainParam_->load(std::memory_order_relaxed);
    params.onset     = onsetParam_->load(std::memory_order_relaxed);
    params.dryOn     = (dryParam_->load(std::memory_order_relaxed) >= 0.5f);
    params.momentary = isMomentary;
    params.active    = isActive;

    if (numInputChannels >= 2 && numOutputChannels >= 2)
    {
        float* left  = buffer.getWritePointer(0);
        float* right = buffer.getWritePointer(1);

        for (int i = 0; i < numSamples; ++i)
            engine_.processStereoSample(left[i], right[i], left[i], right[i], params);
    }
    else if (numInputChannels == 1 && numOutputChannels >= 2)
    {
        const float* inMono = buffer.getReadPointer(0);
        float* outLeft      = buffer.getWritePointer(0);
        float* outRight     = buffer.getWritePointer(1);

        for (int i = 0; i < numSamples; ++i)
        {
            const float y = engine_.processMonoSample(inMono[i], params);
            outLeft[i]  = y;
            outRight[i] = y;
        }
    }
    else
    {
        float* mono = buffer.getWritePointer(0);
        for (int i = 0; i < numSamples; ++i)
            mono[i] = engine_.processMonoSample(mono[i], params);
    }

    // Publish lock-free telemetry for the pedal LED ladder & status indicator
    onsetMeterLevel_.store(engine_.getOnsetMeterLevel(), std::memory_order_relaxed);
    trackedFundamentalHz_.store(engine_.getTrackedFundamentalHz(), std::memory_order_relaxed);
    activeFeedbackHz_.store(engine_.getActiveFeedbackHz(), std::memory_order_relaxed);
    effectiveActive_.store(isActive, std::memory_order_relaxed);
}

juce::AudioProcessorEditor* FreqOutAudioProcessor::createEditor()
{
    return new FreqOutAudioProcessorEditor(*this);
}

void FreqOutAudioProcessor::getStateInformation(juce::MemoryBlock& destData)
{
    auto state = apvts_.copyState();
    std::unique_ptr<juce::XmlElement> xml(state.createXml());
    copyXmlToBinary(*xml, destData);
}

void FreqOutAudioProcessor::setStateInformation(const void* data, int sizeInBytes)
{
    std::unique_ptr<juce::XmlElement> xmlState(getXmlFromBinary(data, sizeInBytes));
    if (xmlState != nullptr && xmlState->hasTagName(apvts_.state.getType()))
        apvts_.replaceState(juce::ValueTree::fromXml(*xmlState));
}

juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new FreqOutAudioProcessor();
}
