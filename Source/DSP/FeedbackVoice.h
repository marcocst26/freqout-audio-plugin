#pragma once

#include "FeedbackTypes.h"
#include <algorithm>
#include <cmath>

namespace freqout
{

/**
 * Unconditionally modulation-stable Cytomic / Andrew Simper Zero-Delay Feedback (ZDF)
 * State Variable Filter (Bandpass output), ideal for pitch-tracked guitar bends & vibrato.
 */
class ZdfBandpass
{
public:
    void prepare(double sampleRate) noexcept
    {
        sampleRate_ = std::max(8000.0, sampleRate);
        reset();
    }

    void reset() noexcept
    {
        ic1eq_ = 0.0f;
        ic2eq_ = 0.0f;
    }

    inline void setParams(float freqHz, float q) noexcept
    {
        const float clampedFreq = std::clamp(freqHz, 32.0f, static_cast<float>(sampleRate_ * 0.42));
        g_ = std::tan(static_cast<float>(kPi) * clampedFreq / static_cast<float>(sampleRate_));
        k_ = 1.0f / std::max(0.5f, q);
        a1_ = 1.0f / (1.0f + g_ * (g_ + k_));
        a2_ = g_ * a1_;
        a3_ = g_ * a2_;
    }

    // Unity-gain bandpass at center frequency (multiplied by k_ so peak gain = 1.0)
    inline float process(float v0) noexcept
    {
        const float v3 = v0 - ic2eq_;
        const float v1 = a1_ * ic1eq_ + a2_ * v3;
        const float v2 = ic2eq_ + a2_ * ic1eq_ + a3_ * v3;
        ic1eq_ = 2.0f * v1 - ic1eq_;
        ic2eq_ = 2.0f * v2 - ic2eq_;
        return v1 * k_;
    }

private:
    static constexpr double kPi = 3.14159265358979323846;
    double sampleRate_ = 48000.0;
    float g_ = 0.05f;
    float k_ = 0.1f;
    float a1_ = 1.0f, a2_ = 0.0f, a3_ = 0.0f;
    float ic1eq_ = 0.0f, ic2eq_ = 0.0f;
};

/**
 * Single acoustic feedback voice used in a 2-voice ping-pong pair so note changes
 * crossfade organically without siren glissandos while bends & vibrato track smoothly.
 */
class FeedbackVoice
{
public:
    enum class State
    {
        Idle,
        Active,
        Releasing
    };

    void prepare(double sampleRate) noexcept
    {
        sampleRate_ = std::max(8000.0, sampleRate);
        bp1_.prepare(sampleRate_);
        bp2_.prepare(sampleRate_);

        // ~6.5 ms frequency smoothing for fluid bends & vibrato without zipper noise
        freqSmoothCoeff_ = 1.0f - std::exp(-1.0f / (0.0065f * static_cast<float>(sampleRate_)));
        // ~12 ms level follower smoothing
        levelSmoothCoeff_ = 1.0f - std::exp(-1.0f / (0.012f * static_cast<float>(sampleRate_)));

        reset();
    }

    void reset() noexcept
    {
        state_ = State::Idle;
        targetFreq_ = 220.0f;
        currentFreq_ = 220.0f;
        harmonicMultiplier_ = 1.0f;
        isSubMode_ = false;
        phase_ = 0.0;
        driftPhase_ = 0.0;
        swellProgress_ = 0.0f;
        swellEnv_ = 0.0f;
        releaseGain_ = 1.0f;
        releaseCoeff_ = 0.999f;
        onsetRate_ = 0.0001f;
        sustainLevel_ = 0.0f;
        bp1_.reset();
        bp2_.reset();
        coeffUpdateCounter_ = 0;
    }

    void trigger(float targetFreqHz, float harmonicMultiplier, bool isSubMode, float onsetSeconds) noexcept
    {
        state_ = State::Active;
        targetFreq_ = std::clamp(targetFreqHz, 38.0f, 5200.0f);
        currentFreq_ = targetFreq_;
        harmonicMultiplier_ = harmonicMultiplier;
        isSubMode_ = isSubMode;

        swellProgress_ = 0.0f;
        swellEnv_ = 0.0f;
        releaseGain_ = 1.0f;
        setOnsetTime(onsetSeconds);

        // Reset resonator state cleanly so previous note energy doesn't ring into the new pitch
        bp1_.reset();
        bp2_.reset();
        bp1_.setParams(currentFreq_, isSubMode_ ? 10.0f : 16.0f);
        bp2_.setParams(currentFreq_, isSubMode_ ? 7.0f : 11.0f);
        coeffUpdateCounter_ = 0;
    }

    void updateTargetFrequency(float targetFreqHz) noexcept
    {
        if (state_ == State::Active)
            targetFreq_ = std::clamp(targetFreqHz, 38.0f, 5200.0f);
    }

    void setOnsetTime(float onsetSeconds) noexcept
    {
        const float clampedSec = std::clamp(onsetSeconds, 0.025f, 3.0f);
        onsetRate_ = 1.0f / (clampedSec * static_cast<float>(sampleRate_));
    }

    void release(float releaseSeconds = 0.055f) noexcept
    {
        if (state_ == State::Idle)
            return;

        state_ = State::Releasing;
        const float clampedRel = std::clamp(releaseSeconds, 0.015f, 0.40f);
        // Exponential decay reaching -60 dB in ~releaseSeconds * 2.3
        releaseCoeff_ = std::exp(-3.0f / (clampedRel * static_cast<float>(sampleRate_)));
    }

    bool isIdle() const noexcept { return state_ == State::Idle; }
    bool isActive() const noexcept { return state_ == State::Active; }
    float getSwellLevel() const noexcept { return (state_ == State::Idle) ? 0.0f : (swellEnv_ * releaseGain_); }
    float getCurrentFreq() const noexcept { return currentFreq_; }

    /**
     * Render one sample of natural acoustic feedback for this voice.
     *
     * @param inputSample     Mono guitar input sample
     * @param inputEnv        Smoothed guitar RMS envelope [0..1+]
     * @param gainParam       GAIN knob [0..1]
     */
    inline float processSample(float inputSample, float inputEnv, float gainParam) noexcept
    {
        if (state_ == State::Idle)
            return 0.0f;

        // Smooth pitch tracking for bends & vibrato
        currentFreq_ += freqSmoothCoeff_ * (targetFreq_ - currentFreq_);

        // Subtle organic acoustic breathing drift (~0.4 Hz, +/- 0.06% pitch micro-movement)
        driftPhase_ += (0.41 / sampleRate_) * kTwoPi;
        if (driftPhase_ >= kTwoPi)
            driftPhase_ -= kTwoPi;
        const float drift = static_cast<float>(std::sin(driftPhase_));
        const float modulatedFreq = currentFreq_ * (1.0f + 0.00055f * drift);

        // Update ZDF resonator coefficients every 8 samples (~0.16 ms at 48 kHz) to save trig calls
        if ((coeffUpdateCounter_++ & 7) == 0)
        {
            const float q1 = isSubMode_ ? 10.0f : 16.0f;
            const float q2 = isSubMode_ ? 7.0f : 11.0f;
            bp1_.setParams(modulatedFreq, q1);
            bp2_.setParams(modulatedFreq, q2);
        }

        // Update swell / release envelope
        if (state_ == State::Active)
        {
            swellProgress_ = std::min(1.0f, swellProgress_ + onsetRate_);
            // Acoustic exponential-S bloom curve: slow organic onset, smooth saturation into sustain
            const float p = swellProgress_;
            const float smooth = p * p * (3.0f - 2.0f * p);
            swellEnv_ = smooth * (0.28f + 0.72f * p);
        }
        else // Releasing
        {
            releaseGain_ *= releaseCoeff_;
            if (releaseGain_ < 1.0e-4f)
            {
                state_ = State::Idle;
                swellEnv_ = 0.0f;
                releaseGain_ = 0.0f;
                return 0.0f;
            }
        }

        const float env = swellEnv_ * releaseGain_;

        // Sustain compressor/leveler: tracks guitar loudness dynamically, but boosts soft
        // sustaining tail like acoustic speaker-to-string feedback holding a note alive.
        const float targetSustain = std::clamp(std::pow(std::max(0.0f, inputEnv) * 4.5f, 0.42f), 0.0f, 1.25f);
        sustainLevel_ += levelSmoothCoeff_ * (targetSustain - sustainLevel_);

        // --- Layer A: Sympathetic String-Excited Resonator ---
        // Soft-saturate input mildly so clean pickups still excite higher harmonic bins cleanly
        const float excitedIn = std::tanh(inputSample * 3.0f) * 0.65f;
        const float res1 = bp1_.process(excitedIn);
        const float resOut = std::tanh(bp2_.process(res1) * 3.2f);

        // --- Layer B: Phase-Locked Acoustic Bloom Core ---
        const double phaseInc = (static_cast<double>(modulatedFreq) / sampleRate_) * kTwoPi;
        phase_ += phaseInc;
        if (phase_ >= kTwoPi)
            phase_ -= kTwoPi;

        const float sin1 = static_cast<float>(std::sin(phase_));
        const float sin2 = static_cast<float>(std::sin(2.0 * phase_));
        const float sin3 = static_cast<float>(std::sin(3.0 * phase_));

        // Harmonic richness blooms naturally as feedback level & GAIN knob increase
        const float bloomAmt = (0.12f + 0.24f * gainParam) * env;
        const float h2Weight = isSubMode_ ? (0.28f + 0.14f * gainParam) : (0.13f * bloomAmt + 0.05f);
        const float h3Weight = isSubMode_ ? 0.04f : (0.07f * bloomAmt + 0.02f);

        // Micro-AM coupled slightly to live guitar dynamics so it breathes with the string
        const float coreRaw = sin1 + h2Weight * sin2 + h3Weight * sin3;
        const float drive = 1.15f + 1.35f * gainParam * env;
        const float bloomCore = std::tanh(coreRaw * drive) * (1.0f / std::tanh(drive));

        // Blend sympathetic resonator + acoustic bloom core
        // SUB mode relies more heavily on bloom core since guitar has no sub-octave energy
        const float resMix = isSubMode_ ? 0.15f : 0.38f;
        const float coreMix = 1.0f - resMix;

        const float combined = (resMix * resOut + coreMix * bloomCore * sustainLevel_);
        return combined * env;
    }

private:
    static constexpr double kPi = 3.14159265358979323846;
    static constexpr double kTwoPi = 6.28318530717958647692;

    double sampleRate_ = 48000.0;
    State state_ = State::Idle;

    float targetFreq_ = 220.0f;
    float currentFreq_ = 220.0f;
    float harmonicMultiplier_ = 1.0f;
    bool isSubMode_ = false;

    double phase_ = 0.0;
    double driftPhase_ = 0.0;

    float swellProgress_ = 0.0f;
    float swellEnv_ = 0.0f;
    float releaseGain_ = 1.0f;
    float releaseCoeff_ = 0.999f;
    float onsetRate_ = 0.0001f;
    float sustainLevel_ = 0.0f;

    float freqSmoothCoeff_ = 0.003f;
    float levelSmoothCoeff_ = 0.002f;

    ZdfBandpass bp1_;
    ZdfBandpass bp2_;
    int coeffUpdateCounter_ = 0;
};

} // namespace freqout
