#pragma once

#include "FeedbackTypes.h"
#include "FeedbackVoice.h"
#include "PitchTracker.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>

namespace freqout
{

/**
 * Complete zero-latency DigiTech FreqOut Natural Feedback Creator DSP engine.
 *
 * Architecture:
 *  - 0 samples dry latency (direct sample-accurate dry passthrough).
 *  - Decimated McLeod NSDF pitch tracker updating every ~2.67 ms.
 *  - 2-voice ping-pong acoustic feedback generator (smooth note crossfades + fluid bend/vibrato tracking).
 *  - Spectral harmonic picker for NAT LOW and NAT HI modes.
 *  - 7-segment onset swell meter output for authentic pedal LED feedback.
 */
class FreqOutEngine
{
public:
    static constexpr int getLatencySamples() noexcept { return 0; }

    void prepare(double sampleRate) noexcept
    {
        sampleRate_ = std::max(8000.0, sampleRate);
        pitchTracker_.prepare(sampleRate_);
        for (auto& v : voices_)
            v.prepare(sampleRate_);

        // Envelope follower coefficients
        fastAttackCoeff_  = 1.0f - std::exp(-1.0f / (0.002f * static_cast<float>(sampleRate_)));
        fastReleaseCoeff_ = 1.0f - std::exp(-1.0f / (0.022f * static_cast<float>(sampleRate_)));
        slowEnvCoeff_     = 1.0f - std::exp(-1.0f / (0.055f * static_cast<float>(sampleRate_)));

        // Parameter smoothers (~14 ms)
        paramSmoothCoeff_ = 1.0f - std::exp(-1.0f / (0.014f * static_cast<float>(sampleRate_)));

        // Output voicing filters (42 Hz HPF + 4500 Hz warm cabinet LPF)
        fbHpCoeff_ = static_cast<float>(std::exp(-2.0 * kPi * 42.0 / sampleRate_));
        fbLpCoeff_ = 1.0f - static_cast<float>(std::exp(-2.0 * kPi * 4500.0 / sampleRate_));

        // Refractory, post-transient pitch-settle, & unvoiced hold timers in samples
        transientRefractorySamples_ = static_cast<int>(0.085 * sampleRate_);
        postTransientHoldSamples_   = static_cast<int>(0.018 * sampleRate_);
        unvoicedHoldSamples_        = static_cast<int>(0.065 * sampleRate_);

        // Sample-rate-independent LED ladder smoothing (~12 ms attack, ~55 ms release)
        meterAttackCoeff_  = 1.0f - std::exp(-1.0f / (0.012f * static_cast<float>(sampleRate_)));
        meterReleaseCoeff_ = 1.0f - std::exp(-1.0f / (0.055f * static_cast<float>(sampleRate_)));

        reset();
    }

    void reset() noexcept
    {
        pitchTracker_.reset();
        for (auto& v : voices_)
            v.reset();

        activeVoiceIdx_ = 0;
        noteLatched_ = false;
        trackingFreqHz_ = 0.0f;
        lockedMultiplier_ = 1.0f;
        lastType_ = FeedbackType::NatHi;
        wasActive_ = false;

        fastEnv_ = 0.0f;
        slowEnv_ = 0.0f;
        transientCooldown_ = 0;
        postTransientHold_ = 0;
        unvoicedCounter_ = 0;

        dryGainSmooth_ = 1.0f;
        fbGainSmooth_ = 0.65f;
        onsetMeterSmooth_ = 0.0f;

        fbHpPrevIn_ = 0.0f;
        fbHpPrevOut_ = 0.0f;
        fbLpState_ = 0.0f;
    }

    /**
     * Process a single stereo (or mono-duplicated) sample frame with 0-sample dry latency.
     */
    inline void processStereoSample(float inL, float inR, float& outL, float& outR,
                                    const ParametersSnapshot& params) noexcept
    {
        const float monoIn = 0.5f * (inL + inR);
        const float feedback = processControlAndFeedback(monoIn, params);

        // Smooth dry mix (always 1.0 when bypassed, or when dryOn is true)
        const float targetDry = (!params.active || params.dryOn) ? 1.0f : 0.0f;
        dryGainSmooth_ += paramSmoothCoeff_ * (targetDry - dryGainSmooth_);

        outL = dryGainSmooth_ * inL + feedback;
        outR = dryGainSmooth_ * inR + feedback;
    }

    /**
     * Process a single mono sample with 0-sample dry latency.
     */
    inline float processMonoSample(float inSample, const ParametersSnapshot& params) noexcept
    {
        const float feedback = processControlAndFeedback(inSample, params);

        const float targetDry = (!params.active || params.dryOn) ? 1.0f : 0.0f;
        dryGainSmooth_ += paramSmoothCoeff_ * (targetDry - dryGainSmooth_);

        return dryGainSmooth_ * inSample + feedback;
    }

    /** Normalized [0..1] onset swell level for the 7-segment LED ladder. */
    float getOnsetMeterLevel() const noexcept { return onsetMeterSmooth_; }

    /** Most recently tracked guitar fundamental frequency in Hz (0 if unvoiced). */
    float getTrackedFundamentalHz() const noexcept { return noteLatched_ ? trackingFreqHz_ : 0.0f; }

    /** Current target feedback harmonic frequency in Hz (0 if idle). */
    float getActiveFeedbackHz() const noexcept
    {
        return voices_[activeVoiceIdx_].isIdle() ? 0.0f : voices_[activeVoiceIdx_].getCurrentFreq();
    }

    /** Map normalized ONSET knob [0..1] to swell time in seconds (~35 ms to ~2.5 s). */
    static float mapOnsetKnobToSeconds(float onsetNorm) noexcept
    {
        const float clamped = std::clamp(onsetNorm, 0.0f, 1.0f);
        // Musical logarithmic/power curve: 0.0 -> 0.035s, 0.5 -> 0.55s, 1.0 -> 2.50s
        return 0.035f + 2.465f * std::pow(clamped, 2.2f);
    }

private:
    static constexpr double kPi = 3.14159265358979323846;
    static constexpr float kGateOpenThreshold  = 0.0028f; // ~ -51 dBFS
    static constexpr float kGateCloseThreshold = 0.0011f; // ~ -59 dBFS

    inline float processControlAndFeedback(float monoIn, const ParametersSnapshot& params) noexcept
    {
        // 1. Update fast & slow envelopes + pick transient detection
        const float absIn = std::abs(monoIn);
        const float fastCoeff = (absIn > fastEnv_) ? fastAttackCoeff_ : fastReleaseCoeff_;
        fastEnv_ += fastCoeff * (absIn - fastEnv_);
        slowEnv_ += slowEnvCoeff_ * (absIn - slowEnv_);

        if (postTransientHold_ > 0)
            --postTransientHold_;

        bool transientDetected = false;
        if (transientCooldown_ > 0)
        {
            --transientCooldown_;
        }
        else if (fastEnv_ > 0.015f && fastEnv_ > slowEnv_ * 2.25f)
        {
            transientDetected = true;
            transientCooldown_ = transientRefractorySamples_;
        }

        // 2. Always feed pitch tracker so engaging the pedal (even momentarily) has zero warmup lag!
        const PitchEstimate est = pitchTracker_.processSample(monoIn);

        // 3. Handle pedal bypass / momentary release
        if (!params.active)
        {
            if (wasActive_)
            {
                for (auto& v : voices_)
                    v.release(0.045f);
                noteLatched_ = false;
                wasActive_ = false;
            }
        }
        else
        {
            const float onsetSec = mapOnsetKnobToSeconds(params.onset);
            voices_[activeVoiceIdx_].setOnsetTime(onsetSec);

            // Detect feedback TYPE switch while playing
            const bool typeChanged = (params.type != lastType_);
            lastType_ = params.type;

            if (!wasActive_)
            {
                wasActive_ = true;
                // If guitarist is already holding a note when clicking/holding momentary, engage immediately!
                if (est.voiced && est.frequencyHz >= 55.0f && fastEnv_ > kGateOpenThreshold)
                    triggerNewNote(est.frequencyHz, params.type, onsetSec);
            }
            else if (typeChanged && noteLatched_ && trackingFreqHz_ > 55.0f)
            {
                triggerNewNote(trackingFreqHz_, params.type, onsetSec);
            }
            else if (transientDetected && noteLatched_)
            {
                // Fresh pick attack on a held or repeated note: release current feedback
                // and allow ~18 ms for the new string pitch to fill the analysis window.
                voices_[activeVoiceIdx_].release(0.045f);
                noteLatched_ = false;
                postTransientHold_ = postTransientHoldSamples_;
            }

            // Update note state on each pitch analysis hop (~2.67 ms)
            if (est.updated && postTransientHold_ == 0)
            {
                const bool signalPresent = noteLatched_
                                               ? (fastEnv_ > kGateCloseThreshold)
                                               : (fastEnv_ > kGateOpenThreshold);

                if (est.voiced && est.frequencyHz >= 55.0f && signalPresent)
                {
                    unvoicedCounter_ = 0;

                    if (!noteLatched_)
                    {
                        triggerNewNote(est.frequencyHz, params.type, onsetSec);
                    }
                    else
                    {
                        // Compare against smoothly tracked pitch so continuous bends & vibrato stay locked,
                        // while abrupt jumps to a different note crossfade cleanly onto the second voice!
                        const float semitoneDelta = std::abs(12.0f * std::log2(est.frequencyHz / std::max(20.0f, trackingFreqHz_)));

                        if (semitoneDelta > 1.75f)
                        {
                            triggerNewNote(est.frequencyHz, params.type, onsetSec);
                        }
                        else
                        {
                            // Continuous bend / vibrato tracking
                            trackingFreqHz_ = 0.65f * trackingFreqHz_ + 0.35f * est.frequencyHz;
                            const float targetFbHz = computeTargetFreq(trackingFreqHz_, lockedMultiplier_, params.type);
                            voices_[activeVoiceIdx_].updateTargetFrequency(targetFbHz);
                        }
                    }
                }
                else
                {
                    // String muted or unvoiced transient/scrape
                    unvoicedCounter_ += static_cast<int>(PitchTracker::kHopDecimated * std::max(1.0, sampleRate_ / pitchTracker_.getDecimatedSampleRate()));
                    if (noteLatched_ && (fastEnv_ < kGateCloseThreshold || unvoicedCounter_ >= unvoicedHoldSamples_))
                    {
                        voices_[activeVoiceIdx_].release(0.070f);
                        noteLatched_ = false;
                    }
                }
            }
        }

        // 4. Render both feedback voices (ping-pong crossfade)
        const float targetGain = std::clamp(params.gain, 0.0f, 1.0f);
        fbGainSmooth_ += paramSmoothCoeff_ * (targetGain - fbGainSmooth_);

        const float v0 = voices_[0].processSample(monoIn, fastEnv_, fbGainSmooth_);
        const float v1 = voices_[1].processSample(monoIn, fastEnv_, fbGainSmooth_);
        float fbSum = v0 + v1;

        // 5. Guitar-chain acoustic coupling voicing (42 Hz HPF + 4.5 kHz warm LPF)
        const float hpOut = fbHpCoeff_ * (fbHpPrevOut_ + fbSum - fbHpPrevIn_);
        fbHpPrevIn_ = fbSum;
        fbHpPrevOut_ = hpOut;

        fbLpState_ += fbLpCoeff_ * (hpOut - fbLpState_);

        // Scale feedback output musically: GAIN at 0.0 = silent, 0.65 = natural amp match, 1.0 = strong singing feedback
        const float gainCurve = fbGainSmooth_ * (0.45f + 0.95f * fbGainSmooth_);
        const float scaledFb = fbLpState_ * gainCurve * 0.85f;

        // Gentle tube-style protective saturation so feedback never clips harshly
        const float outFb = std::tanh(scaledFb * 1.05f) * 0.95f;

        // 6. Update onset swell LED meter (peak of active voices)
        const float rawMeter = std::max(voices_[0].getSwellLevel(), voices_[1].getSwellLevel());
        const float meterCoeff = (rawMeter > onsetMeterSmooth_) ? meterAttackCoeff_ : meterReleaseCoeff_;
        onsetMeterSmooth_ += meterCoeff * (rawMeter - onsetMeterSmooth_);

        return outFb;
    }

    void triggerNewNote(float fundamentalHz, FeedbackType type, float onsetSec) noexcept
    {
        // Release the previously active voice smoothly so there is zero click or pitch siren
        voices_[activeVoiceIdx_].release(0.050f);

        // Ping-pong to the other voice for the new note
        activeVoiceIdx_ = 1 - activeVoiceIdx_;

        trackingFreqHz_ = fundamentalHz;
        lockedMultiplier_ = selectHarmonicMultiplier(fundamentalHz, type);
        noteLatched_ = true;

        const float targetFbHz = computeTargetFreq(fundamentalHz, lockedMultiplier_, type);
        const bool isSub = (type == FeedbackType::Sub);
        voices_[activeVoiceIdx_].trigger(targetFbHz, lockedMultiplier_, isSub, onsetSec);
    }

    float selectHarmonicMultiplier(float f0, FeedbackType type) const noexcept
    {
        switch (type)
        {
            case FeedbackType::Sub:    return 0.5f;
            case FeedbackType::First:  return 1.0f;
            case FeedbackType::Second: return 2.0f;
            case FeedbackType::Third:  return 3.0f;
            case FeedbackType::Fifth:  return 5.0f;

            case FeedbackType::NatLow:
            {
                // Natural low acoustic feedback: favors singing lower harmonics (220..780 Hz sweet spot)
                // combining real guitar spectral content (Goertzel) + amp/body resonance curve.
                constexpr std::array<float, 3> candidates = { 1.0f, 2.0f, 3.0f };
                return pickNaturalHarmonic(f0, candidates.data(), static_cast<int>(candidates.size()), 420.0f, 0.85f);
            }

            case FeedbackType::NatHi:
            case FeedbackType::Count:
            default:
            {
                // Natural high acoustic feedback: favors singing upper harmonics (700..2200 Hz sweet spot)
                constexpr std::array<float, 4> candidates = { 2.0f, 3.0f, 4.0f, 5.0f };
                return pickNaturalHarmonic(f0, candidates.data(), static_cast<int>(candidates.size()), 1250.0f, 0.78f);
            }
        }
    }

    float pickNaturalHarmonic(float f0, const float* multipliers, int count,
                              float sweetSpotHz, float octWidth) const noexcept
    {
        float bestMult = multipliers[0];
        float bestScore = -1.0f;

        for (int i = 0; i < count; ++i)
        {
            const float mult = multipliers[i];
            const float freq = f0 * mult;
            if (freq < 95.0f || freq > 3600.0f)
                continue;

            // Acoustic cabinet/room resonance weighting (Gaussian in log-frequency space)
            const float octDist = std::log2(freq / sweetSpotHz);
            const float resonanceWeight = std::exp(-0.5f * (octDist / octWidth) * (octDist / octWidth));

            // Real guitar harmonic presence measured via Goertzel
            const float measuredEnergy = std::sqrt(pitchTracker_.measureHarmonicEnergy(freq) + 1.0e-8f);
            const float spectralFactor = 0.55f + 0.45f * std::tanh(measuredEnergy * 4.0f);

            const float score = resonanceWeight * spectralFactor;
            if (score > bestScore)
            {
                bestScore = score;
                bestMult = mult;
            }
        }

        return bestMult;
    }

    static float computeTargetFreq(float fundamentalHz, float multiplier, FeedbackType type) noexcept
    {
        float freq = fundamentalHz * multiplier;

        // Keep SUB musical and within guitar speaker range; keep 5TH from getting piercingly ultrasonic
        if (type == FeedbackType::Sub && freq < 38.0f)
            freq *= 2.0f;

        while (freq > 4400.0f)
            freq *= 0.5f;

        return std::clamp(freq, 38.0f, 4400.0f);
    }

    double sampleRate_ = 48000.0;
    PitchTracker pitchTracker_;
    std::array<FeedbackVoice, 2> voices_;
    size_t activeVoiceIdx_ = 0;

    bool noteLatched_ = false;
    float trackingFreqHz_ = 0.0f;
    float lockedMultiplier_ = 1.0f;
    FeedbackType lastType_ = FeedbackType::NatHi;
    bool wasActive_ = false;

    float fastEnv_ = 0.0f;
    float slowEnv_ = 0.0f;
    float fastAttackCoeff_ = 0.01f;
    float fastReleaseCoeff_ = 0.001f;
    float slowEnvCoeff_ = 0.0005f;
    float paramSmoothCoeff_ = 0.0015f;

    int transientRefractorySamples_ = 4000;
    int transientCooldown_ = 0;
    int postTransientHoldSamples_ = 864;
    int postTransientHold_ = 0;
    int unvoicedHoldSamples_ = 3000;
    int unvoicedCounter_ = 0;

    float dryGainSmooth_ = 1.0f;
    float fbGainSmooth_ = 0.65f;
    float onsetMeterSmooth_ = 0.0f;
    float meterAttackCoeff_ = 0.002f;
    float meterReleaseCoeff_ = 0.0004f;

    float fbHpCoeff_ = 0.994f;
    float fbHpPrevIn_ = 0.0f;
    float fbHpPrevOut_ = 0.0f;
    float fbLpCoeff_ = 0.45f;
    float fbLpState_ = 0.0f;
};

} // namespace freqout
