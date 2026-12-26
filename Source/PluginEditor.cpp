#include "PluginEditor.h"

#include <array>
#include <cmath>

namespace
{
    constexpr float kRotaryStartAngle = juce::MathConstants<float>::pi * 1.25f; // -135 deg (7:30)
    constexpr float kRotaryEndAngle   = juce::MathConstants<float>::pi * 2.75f; // +135 deg (4:30)

    const std::array<const char*, 7> kTypeLabels = {
        "SUB", "1ST", "2ND", "3RD", "5TH", "NAT LOW", "NAT HI"
    };

    juce::Font makeFont(float height, bool bold = false)
    {
        auto opts = juce::FontOptions(height);
        if (bold)
            opts = opts.withStyle("Bold");
        return juce::Font(opts);
    }
}

void FreqOutAudioProcessorEditor::StompSwitch::paint(juce::Graphics& g)
{
    auto bounds = getLocalBounds().toFloat().reduced(2.0f);
    const float pressOffset = isHeld_ ? 2.5f : 0.0f;

    // Outer recessed metal housing
    g.setColour(juce::Colour(0xff0b0d10));
    g.fillRoundedRectangle(bounds, 10.0f);
    g.setColour(juce::Colour(0xff383d47));
    g.drawRoundedRectangle(bounds, 10.0f, 1.4f);

    // Rubberized stomp pad with subtle top-to-bottom lighting
    auto pad = bounds.reduced(5.0f).translated(0.0f, pressOffset);
    juce::ColourGradient padGrad(
        isHeld_ ? juce::Colour(0xff1e2128) : juce::Colour(0xff2c303a),
        pad.getX(), pad.getY(),
        isHeld_ ? juce::Colour(0xff111318) : juce::Colour(0xff181b21),
        pad.getX(), pad.getBottom(), false);
    g.setGradientFill(padGrad);
    g.fillRoundedRectangle(pad, 7.0f);

    // Subtle orange top rim when active
    g.setColour(activeState_ ? freqout::ui::Colors::accentOrange.withAlpha(0.65f)
                             : juce::Colour(0xff424854));
    g.drawRoundedRectangle(pad, 7.0f, 1.3f);

    // Tactile grip ribs across the stomp pad
    const float ribLeft = pad.getX() + 18.0f;
    const float ribRight = pad.getRight() - 18.0f;
    for (int i = 0; i < 4; ++i)
    {
        const float y = pad.getY() + 14.0f + static_cast<float>(i) * 10.5f;
        g.setColour(juce::Colours::black.withAlpha(0.50f));
        g.drawLine(ribLeft, y + 1.0f, ribRight, y + 1.0f, 2.2f);
        g.setColour(juce::Colours::white.withAlpha(0.08f));
        g.drawLine(ribLeft, y, ribRight, y, 1.2f);
    }

    // Mode label centered near bottom of pad
    g.setFont(makeFont(11.5f, true));
    g.setColour(activeState_ ? freqout::ui::Colors::silkscreen
                             : freqout::ui::Colors::silkscreenDim);
    const juce::String text = momentaryMode_
                                  ? (isHeld_ ? "FEEDBACK ENGAGED (HOLDING)" : "HOLD FOR FEEDBACK  (OR MIDI CC64)")
                                  : (activeState_ ? "ENGAGED  •  CLICK TO BYPASS" : "BYPASSED  •  CLICK TO ENGAGE");
    g.drawText(text, pad.withTrimmedTop(pad.getHeight() - 28.0f), juce::Justification::centred);
}

void FreqOutAudioProcessorEditor::StompSwitch::mouseDown(const juce::MouseEvent&)
{
    isHeld_ = true;
    if (momentaryMode_)
    {
        if (onMomentaryHoldChanged)
            onMomentaryHoldChanged(true);
    }
    else
    {
        if (onLatchToggle)
            onLatchToggle();
    }
    repaint();
}

void FreqOutAudioProcessorEditor::StompSwitch::mouseUp(const juce::MouseEvent&)
{
    if (isHeld_)
    {
        isHeld_ = false;
        if (momentaryMode_ && onMomentaryHoldChanged)
            onMomentaryHoldChanged(false);
        repaint();
    }
}

FreqOutAudioProcessorEditor::FreqOutAudioProcessorEditor(FreqOutAudioProcessor& p)
    : AudioProcessorEditor(&p), processor_(p)
{
    setLookAndFeel(&lookAndFeel_);
    setWantsKeyboardFocus(true);

    auto configureKnob = [this](juce::Slider& s, bool stepped)
    {
        s.setSliderStyle(juce::Slider::RotaryHorizontalVerticalDrag);
        s.setTextBoxStyle(juce::Slider::NoTextBox, false, 0, 0);
        s.setRotaryParameters(kRotaryStartAngle, kRotaryEndAngle, true);
        s.setDoubleClickReturnValue(true, stepped ? 6.0 : 0.5);
        s.getProperties().set("stepped", stepped);
        s.onValueChange = [this]() { repaint(); };
        addAndMakeVisible(s);
    };

    configureKnob(gainSlider_, false);
    configureKnob(onsetSlider_, false);
    configureKnob(typeSlider_, true);
    typeSlider_.setRange(0.0, 6.0, 1.0);
    typeSlider_.setDoubleClickReturnValue(true, 6.0);
    gainSlider_.setDoubleClickReturnValue(true, 0.65);
    onsetSlider_.setDoubleClickReturnValue(true, 0.35);

    addAndMakeVisible(momentaryToggle_);
    addAndMakeVisible(dryToggle_);
    addAndMakeVisible(onsetLedMeter_);
    addAndMakeVisible(stompSwitch_);

    auto& apvts = processor_.getAPVTS();
    gainAttachment_      = std::make_unique<juce::AudioProcessorValueTreeState::SliderAttachment>(apvts, FreqOutAudioProcessor::kParamGain, gainSlider_);
    onsetAttachment_     = std::make_unique<juce::AudioProcessorValueTreeState::SliderAttachment>(apvts, FreqOutAudioProcessor::kParamOnset, onsetSlider_);
    typeAttachment_      = std::make_unique<juce::AudioProcessorValueTreeState::SliderAttachment>(apvts, FreqOutAudioProcessor::kParamType, typeSlider_);
    momentaryAttachment_ = std::make_unique<juce::AudioProcessorValueTreeState::ButtonAttachment>(apvts, FreqOutAudioProcessor::kParamMomentary, momentaryToggle_);
    dryAttachment_       = std::make_unique<juce::AudioProcessorValueTreeState::ButtonAttachment>(apvts, FreqOutAudioProcessor::kParamDry, dryToggle_);

    momentaryToggle_.onClick = [this]() { handleMomentarySwitchChanged(); };

    stompSwitch_.onLatchToggle = [this]()
    {
        if (auto* param = processor_.getAPVTS().getParameter(FreqOutAudioProcessor::kParamActive))
        {
            const float nextVal = (param->getValue() >= 0.5f) ? 0.0f : 1.0f;
            param->beginChangeGesture();
            param->setValueNotifyingHost(nextVal);
            param->endChangeGesture();
        }
    };

    stompSwitch_.onMomentaryHoldChanged = [this](bool held)
    {
        processor_.setGuiMomentaryHeld(held);
    };

    lastMomentaryUiState_ = momentaryToggle_.getToggleState();
    stompSwitch_.setMomentaryMode(lastMomentaryUiState_);
    stompSwitch_.setActiveState(processor_.isEffectivelyActive());

    setSize(400, 650);
    startTimerHz(60);
}

FreqOutAudioProcessorEditor::~FreqOutAudioProcessorEditor()
{
    stopTimer();
    processor_.setGuiMomentaryHeld(false);
    setLookAndFeel(nullptr);
}

void FreqOutAudioProcessorEditor::handleMomentarySwitchChanged()
{
    const bool isMom = momentaryToggle_.getToggleState();
    stompSwitch_.setMomentaryMode(isMom);

    // Just like the hardware FreqOut: switching MOMENTARY ON disengages latched active
    // so feedback waits until you press/hold the footswitch (or MIDI CC64).
    if (isMom && !lastMomentaryUiState_)
    {
        if (auto* param = processor_.getAPVTS().getParameter(FreqOutAudioProcessor::kParamActive))
        {
            param->beginChangeGesture();
            param->setValueNotifyingHost(0.0f);
            param->endChangeGesture();
        }
    }
    lastMomentaryUiState_ = isMom;
    repaint();
}

bool FreqOutAudioProcessorEditor::keyStateChanged(bool /*isKeyDown*/)
{
    if (!momentaryToggle_.getToggleState())
        return false;

    const bool spaceDown = juce::KeyPress::isKeyCurrentlyDown(juce::KeyPress::spaceKey);
    if (spaceDown != spaceKeyHeld_)
    {
        spaceKeyHeld_ = spaceDown;
        processor_.setGuiMomentaryHeld(spaceKeyHeld_);
        return true;
    }
    return false;
}

void FreqOutAudioProcessorEditor::timerCallback()
{
    onsetLedMeter_.setLevel(processor_.getOnsetMeterLevel());

    const bool isMom = momentaryToggle_.getToggleState();
    if (isMom != lastMomentaryUiState_)
    {
        lastMomentaryUiState_ = isMom;
        stompSwitch_.setMomentaryMode(isMom);
    }

    const bool nowActive = processor_.isEffectivelyActive();
    const float f0 = processor_.getTrackedFundamentalHz();
    const float fb = processor_.getActiveFeedbackHz();

    stompSwitch_.setActiveState(nowActive);

    if (nowActive != cachedActiveLed_
        || std::abs(f0 - cachedFundamentalHz_) > 0.8f
        || std::abs(fb - cachedFeedbackHz_) > 0.8f)
    {
        cachedActiveLed_ = nowActive;
        cachedFundamentalHz_ = f0;
        cachedFeedbackHz_ = fb;
        repaint();
    }
}

juce::String FreqOutAudioProcessorEditor::frequencyToNoteName(float freqHz)
{
    if (freqHz < 30.0f)
        return "--";

    static constexpr const char* kNotes[12] = {
        "C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B"
    };
    const int midi = juce::roundToInt(69.0f + 12.0f * std::log2(freqHz / 440.0f));
    const int noteIdx = ((midi % 12) + 12) % 12;
    const int octave = (midi / 12) - 1;
    return juce::String(kNotes[noteIdx]) + juce::String(octave);
}

void FreqOutAudioProcessorEditor::resized()
{
    // Top row: GAIN (left), 7-LED ONSET meter (center), ONSET (right)
    gainSlider_.setBounds(26, 62, 120, 120);
    onsetLedMeter_.setBounds(182, 68, 36, 114);
    onsetSlider_.setBounds(254, 62, 120, 120);

    // Middle row: MOMENTARY toggle (left), 7-way TYPE knob (center), DRY toggle (right)
    momentaryToggle_.setBounds(24, 270, 56, 56);
    typeSlider_.setBounds(140, 240, 120, 120);
    typeKnobArea_ = typeSlider_.getBounds().toFloat();
    dryToggle_.setBounds(320, 270, 56, 56);

    // Bottom stomp pad
    stompSwitch_.setBounds(38, 526, 324, 102);
}

void FreqOutAudioProcessorEditor::paint(juce::Graphics& g)
{
    using namespace freqout::ui;

    const auto full = getLocalBounds().toFloat();

    // Brushed metallic pedal enclosure background
    juce::ColourGradient chassisGrad(Colors::chassisTop, 0.0f, 0.0f,
                                     Colors::chassisBottom, 0.0f, full.getBottom(), false);
    g.setGradientFill(chassisGrad);
    g.fillAll();

    // Subtle radial top-light sheen
    juce::ColourGradient sheen(juce::Colours::white.withAlpha(0.055f), full.getCentreX(), 90.0f,
                               juce::Colours::transparentBlack, full.getCentreX(), 460.0f, true);
    g.setGradientFill(sheen);
    g.fillRect(full);

    // Outer pedal bevel frame
    const auto frame = full.reduced(8.0f);
    g.setColour(Colors::chassisBorder);
    g.drawRoundedRectangle(frame, 14.0f, 2.0f);

    // Corner mounting screws
    auto drawScrew = [&g](float cx, float cy)
    {
        g.setColour(juce::Colour(0xff0d0f13));
        g.fillEllipse(cx - 6.0f, cy - 6.0f, 12.0f, 12.0f);
        g.setColour(juce::Colour(0xff49505c));
        g.drawEllipse(cx - 5.2f, cy - 5.2f, 10.4f, 10.4f, 1.1f);
        g.drawLine(cx - 3.0f, cy - 2.0f, cx + 3.0f, cy + 2.0f, 1.3f);
    };
    drawScrew(24.0f, 24.0f);
    drawScrew(full.getWidth() - 24.0f, 24.0f);
    drawScrew(24.0f, full.getHeight() - 24.0f);
    drawScrew(full.getWidth() - 24.0f, full.getHeight() - 24.0f);

    // Top silkscreen header strip
    g.setFont(makeFont(10.5f, true));
    g.setColour(Colors::silkscreenDim);
    g.drawText("OUT", 38, 16, 48, 16, juce::Justification::centredLeft);
    g.drawText("IN", static_cast<int>(full.getWidth()) - 86, 16, 48, 16, juce::Justification::centredRight);

    g.setColour(Colors::accentOrange.withAlpha(0.85f));
    g.drawText("ZERO-LATENCY REALTIME DSP", 100, 16, 200, 16, juce::Justification::centred);

    // Subtle decorative orange accent rules
    g.setColour(Colors::accentOrange.withAlpha(0.35f));
    g.drawLine(28.0f, 38.0f, full.getWidth() - 28.0f, 38.0f, 1.0f);

    // Top Knob labels & live values
    g.setFont(makeFont(14.0f, true));
    g.setColour(Colors::silkscreen);
    g.drawText("GAIN", 26, 42, 120, 20, juce::Justification::centred);
    g.drawText("ONSET", 254, 42, 120, 20, juce::Justification::centred);

    g.setFont(makeFont(10.0f, true));
    g.setColour(Colors::silkscreenDim);
    g.drawText("SWELL", 166, 46, 68, 16, juce::Justification::centred);

    // Readouts beneath GAIN and ONSET
    g.setFont(makeFont(11.5f, false));
    g.setColour(Colors::accentAmber.withAlpha(0.9f));
    const int gainPct = juce::roundToInt(gainSlider_.getValue() * 100.0);
    g.drawText(juce::String(gainPct) + "%", 26, 184, 120, 18, juce::Justification::centred);

    const float onsetSec = freqout::FreqOutEngine::mapOnsetKnobToSeconds(static_cast<float>(onsetSlider_.getValue()));
    const juce::String onsetStr = (onsetSec < 1.0f)
                                      ? (juce::String(juce::roundToInt(onsetSec * 1000.0f)) + " ms")
                                      : (juce::String(onsetSec, 2) + " s");
    g.drawText(onsetStr, 254, 184, 120, 18, juce::Justification::centred);

    // Toggle switch silkscreen labels
    g.setFont(makeFont(11.0f, true));
    g.setColour(Colors::silkscreen);
    g.drawText("MOMENTARY", 8, 232, 88, 16, juce::Justification::centred);
    g.drawText("DRY", 304, 232, 88, 16, juce::Justification::centred);

    g.setFont(makeFont(9.5f, true));
    g.setColour(momentaryToggle_.getToggleState() ? Colors::accentOrange : Colors::silkscreenDim);
    g.drawText("ON", 24, 254, 56, 14, juce::Justification::centred);
    g.setColour(!momentaryToggle_.getToggleState() ? Colors::silkscreen : Colors::silkscreenDim);
    g.drawText("OFF", 24, 326, 56, 14, juce::Justification::centred);

    g.setColour(dryToggle_.getToggleState() ? Colors::accentOrange : Colors::silkscreenDim);
    g.drawText("ON", 320, 254, 56, 14, juce::Justification::centred);
    g.setColour(!dryToggle_.getToggleState() ? Colors::silkscreen : Colors::silkscreenDim);
    g.drawText("OFF", 320, 326, 56, 14, juce::Justification::centred);

    // 7-position TYPE radial silkscreen labels
    const auto typeCentre = typeKnobArea_.getCentre();
    const float labelRadius = 77.0f;
    const int selectedType = juce::roundToInt(typeSlider_.getValue());

    for (int i = 0; i < 7; ++i)
    {
        const float norm = static_cast<float>(i) / 6.0f;
        const float a = kRotaryStartAngle + norm * (kRotaryEndAngle - kRotaryStartAngle);
        const float lx = typeCentre.x + std::sin(a) * labelRadius;
        const float ly = typeCentre.y - std::cos(a) * labelRadius;

        const bool isSelected = (i == selectedType);
        g.setFont(makeFont(isSelected ? 11.5f : 10.2f, isSelected));
        g.setColour(isSelected ? Colors::accentOrange : Colors::silkscreen);

        juce::Rectangle<float> labelBox(lx - 32.0f, ly - 9.0f, 64.0f, 18.0f);
        if (i == 5) labelBox.translate(10.0f, 2.0f);   // NAT LOW slight nudge right
        if (i == 6) labelBox.translate(10.0f, 6.0f);   // NAT HI slight nudge right
        if (i == 0) labelBox.translate(-6.0f, 6.0f);   // SUB slight nudge left
        g.drawText(kTypeLabels[static_cast<size_t>(i)], labelBox, juce::Justification::centred);
    }

    g.setFont(makeFont(12.5f, true));
    g.setColour(Colors::silkscreenDim);
    g.drawText("TYPE", static_cast<int>(typeCentre.x) - 35, static_cast<int>(typeKnobArea_.getBottom()) + 8, 70, 18, juce::Justification::centred);

    // Brand Nameplate ("FreqOut" + "NATURAL FEEDBACK CREATOR")
    g.setFont(makeFont(34.0f, true));
    g.setColour(Colors::silkscreen);
    g.drawText("Freq", 112, 398, 90, 38, juce::Justification::centredRight);
    g.setColour(Colors::accentOrange);
    g.drawText("Out", 200, 398, 90, 38, juce::Justification::centredLeft);

    g.setFont(makeFont(10.5f, true));
    g.setColour(Colors::silkscreenDim);
    g.drawText("NATURAL FEEDBACK CREATOR", 60, 434, 280, 16, juce::Justification::centred);

    // Sleek live tracking OLED readout pill
    const juce::Rectangle<float> oledRect(44.0f, 456.0f, 312.0f, 26.0f);
    g.setColour(juce::Colour(0xff0b0d10));
    g.fillRoundedRectangle(oledRect, 6.0f);
    g.setColour(juce::Colour(0xff2c313b));
    g.drawRoundedRectangle(oledRect, 6.0f, 1.0f);

    g.setFont(makeFont(11.5f, true));
    juce::String statusText;
    if (!cachedActiveLed_)
    {
        g.setColour(Colors::silkscreenDim);
        statusText = momentaryToggle_.getToggleState()
                         ? "MOMENTARY READY  •  HOLD PAD / SPACE / CC64"
                         : "BYPASSED  •  DRY PASS-THROUGH (0 SAMPLES)";
    }
    else if (cachedFundamentalHz_ > 40.0f && cachedFeedbackHz_ > 35.0f)
    {
        g.setColour(Colors::accentAmber);
        statusText = frequencyToNoteName(cachedFundamentalHz_) + " ("
                     + juce::String(juce::roundToInt(cachedFundamentalHz_)) + " Hz)  ->  "
                     + kTypeLabels[static_cast<size_t>(std::clamp(selectedType, 0, 6))]
                     + " (" + juce::String(juce::roundToInt(cachedFeedbackHz_)) + " Hz)";
    }
    else
    {
        g.setColour(Colors::silkscreen.withAlpha(0.75f));
        statusText = "LISTENING  •  MODE: "
                     + juce::String(kTypeLabels[static_cast<size_t>(std::clamp(selectedType, 0, 6))])
                     + "  •  0 ms LATENCY";
    }
    g.drawText(statusText, oledRect, juce::Justification::centred);

    // Red Bypass / Active Status LED above stomp switch
    const float ledCx = full.getCentreX();
    const float ledCy = 504.0f;
    const float ledR = 7.5f;

    // Chrome LED bezel
    g.setColour(juce::Colour(0xff4a505c));
    g.fillEllipse(ledCx - ledR - 2.5f, ledCy - ledR - 2.5f, (ledR + 2.5f) * 2.0f, (ledR + 2.5f) * 2.0f);

    if (cachedActiveLed_)
    {
        // Glowing red halo
        juce::ColourGradient halo(Colors::ledRedOn.withAlpha(0.55f), ledCx, ledCy,
                                  juce::Colours::transparentBlack, ledCx, ledCy + 20.0f, true);
        g.setGradientFill(halo);
        g.fillEllipse(ledCx - 20.0f, ledCy - 20.0f, 40.0f, 40.0f);

        g.setColour(Colors::ledRedOn);
        g.fillEllipse(ledCx - ledR, ledCy - ledR, ledR * 2.0f, ledR * 2.0f);
        g.setColour(juce::Colours::white.withAlpha(0.65f));
        g.fillEllipse(ledCx - 3.2f, ledCy - 4.0f, 4.5f, 3.5f);
    }
    else
    {
        g.setColour(Colors::ledRedOff);
        g.fillEllipse(ledCx - ledR, ledCy - ledR, ledR * 2.0f, ledR * 2.0f);
    }
}
