#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>

namespace freqout
{

struct PitchEstimate
{
    float frequencyHz = 0.0f;
    float clarity = 0.0f;     // [0, 1] NSDF peak confidence
    bool voiced = false;      // true when pitch is confident and above noise floor
    bool updated = false;     // true on the sample where a fresh analysis hop completed
};

/**
 * Ultra-low-latency monophonic guitar pitch tracker using decimated
 * McLeod Pitch Method (NSDF) with newest-window correlation and parabolic interpolation.
 *
 * - Zero dynamic memory allocations on the audio thread.
 * - Constant ~12 kHz internal analysis rate across 44.1kHz..192kHz hosts.
 * - Updates every ~2.67 ms (32 decimated samples) for fluid bends & vibrato.
 * - Supports 62 Hz (7-string low B1) up to 1400 Hz (24-fret E6).
 */
class PitchTracker
{
public:
    static constexpr int kWindowSize = 400;     // ~33.3 ms at 12 kHz
    static constexpr int kCorrLength = 200;     // ~16.7 ms newest-end correlation window
    static constexpr int kMaxLag = 196;         // down to ~61.2 Hz at 12 kHz
    static constexpr int kHopDecimated = 32;    // ~2.67 ms hop at 12 kHz

    void prepare(double sampleRate) noexcept
    {
        sampleRate_ = std::max(8000.0, sampleRate);
        decimFactor_ = std::max(1, static_cast<int>(std::llround(sampleRate_ / 12000.0)));
        decimatedSr_ = sampleRate_ / static_cast<double>(decimFactor_);

        minLag_ = std::max(6, static_cast<int>(std::floor(decimatedSr_ / 1450.0)));
        maxLag_ = std::min(kMaxLag, static_cast<int>(std::ceil(decimatedSr_ / 62.0)));

        // Design 2nd-order Butterworth low-pass anti-aliasing filter at 1900 Hz (full rate)
        configureAntiAliasFilter(1900.0);

        // 1st-order DC/subsonic high-pass at 48 Hz (full rate)
        const double wHp = 2.0 * kPi * 48.0 / sampleRate_;
        hpCoeff_ = static_cast<float>(std::exp(-wHp));

        reset();
    }

    void reset() noexcept
    {
        ringBuf_.fill(0.0f);
        workBuf_.fill(0.0f);
        prefixSq_.fill(0.0f);
        nsdf_.fill(0.0f);
        writePos_ = 0;
        decimCounter_ = 0;
        hopCounter_ = 0;

        hpPrevIn_ = 0.0f;
        hpPrevOut_ = 0.0f;
        lpZ1_ = 0.0f;
        lpZ2_ = 0.0f;

        lastEstimate_ = {};
        medianHistory_.fill(0.0f);
        medianIdx_ = 0;
        stableFreq_ = 0.0f;
        octaveCandidateCount_ = 0;
    }

    /**
     * Feed one full-rate mono sample. Returns the current pitch estimate;
     * `updated` is true whenever a new analysis frame completes.
     */
    inline PitchEstimate processSample(float x) noexcept
    {
        // High-pass to remove DC and low rumble
        const float hpOut = hpCoeff_ * (hpPrevOut_ + x - hpPrevIn_);
        hpPrevIn_ = x;
        hpPrevOut_ = hpOut;

        // 2nd-order Butterworth anti-aliasing LPF (Direct Form II Transposed)
        const float lpOut = lpB0_ * hpOut + lpZ1_;
        lpZ1_ = lpB1_ * hpOut - lpA1_ * lpOut + lpZ2_;
        lpZ2_ = lpB2_ * hpOut - lpA2_ * lpOut;

        lastEstimate_.updated = false;

        if (++decimCounter_ >= decimFactor_)
        {
            decimCounter_ = 0;

            ringBuf_[static_cast<size_t>(writePos_)] = lpOut;
            if (++writePos_ >= kWindowSize)
                writePos_ = 0;

            if (++hopCounter_ >= kHopDecimated)
            {
                hopCounter_ = 0;
                analyzeFrame();
                lastEstimate_.updated = true;
            }
        }

        return lastEstimate_;
    }

    /**
     * Evaluate relative energy at a target harmonic frequency (Hz) over the current
     * decimated buffer using a fast Goertzel resonator. Used by NAT LOW / NAT HI modes.
     */
    float measureHarmonicEnergy(float freqHz) const noexcept
    {
        if (freqHz <= 20.0f || freqHz >= static_cast<float>(decimatedSr_ * 0.45))
            return 0.0f;

        const float omega = static_cast<float>(2.0 * kPi * static_cast<double>(freqHz) / decimatedSr_);
        const float coeff = 2.0f * std::cos(omega);

        float s0 = 0.0f, s1 = 0.0f, s2 = 0.0f;
        // Run Goertzel over the newest kCorrLength samples with a Hann window
        constexpr size_t start = static_cast<size_t>(kWindowSize - kCorrLength);
        for (size_t i = 0; i < static_cast<size_t>(kCorrLength); ++i)
        {
            const float w = 0.5f - 0.5f * std::cos(static_cast<float>(2.0 * kPi * static_cast<double>(i)) / static_cast<float>(kCorrLength - 1));
            s0 = workBuf_[start + i] * w + coeff * s1 - s2;
            s2 = s1;
            s1 = s0;
        }
        const float power = s1 * s1 + s2 * s2 - coeff * s1 * s2;
        return std::max(0.0f, power);
    }

    double getDecimatedSampleRate() const noexcept { return decimatedSr_; }

private:
    static constexpr double kPi = 3.14159265358979323846;

    void configureAntiAliasFilter(double cutoffHz) noexcept
    {
        const double fc = std::min(cutoffHz, sampleRate_ * 0.42);
        const double k = std::tan(kPi * fc / sampleRate_);
        const double norm = 1.0 / (1.0 + std::sqrt(2.0) * k + k * k);
        lpB0_ = static_cast<float>(k * k * norm);
        lpB1_ = static_cast<float>(2.0 * lpB0_);
        lpB2_ = lpB0_;
        lpA1_ = static_cast<float>(2.0 * (k * k - 1.0) * norm);
        lpA2_ = static_cast<float>((1.0 - std::sqrt(2.0) * k + k * k) * norm);
    }

    void analyzeFrame() noexcept
    {
        // Linearize ring buffer (oldest at index 0, newest at kWindowSize - 1) and remove mean
        float sum = 0.0f;
        size_t idx = static_cast<size_t>(writePos_);
        for (size_t i = 0; i < static_cast<size_t>(kWindowSize); ++i)
        {
            const float v = ringBuf_[idx];
            workBuf_[i] = v;
            sum += v;
            if (++idx >= static_cast<size_t>(kWindowSize))
                idx = 0;
        }

        const float mean = sum / static_cast<float>(kWindowSize);
        prefixSq_[0] = 0.0f;
        for (size_t i = 0; i < static_cast<size_t>(kWindowSize); ++i)
        {
            const float v = workBuf_[i] - mean;
            workBuf_[i] = v;
            prefixSq_[i + 1] = prefixSq_[i] + v * v;
        }

        // Energy of the newest kCorrLength samples
        constexpr size_t base = static_cast<size_t>(kWindowSize - kCorrLength);
        const float energyNewest = prefixSq_[static_cast<size_t>(kWindowSize)] - prefixSq_[base];
        const float rmsNewest = std::sqrt(energyNewest / static_cast<float>(kCorrLength));

        // Noise floor gate (~ -66 dBFS)
        if (rmsNewest < 0.0005f)
        {
            lastEstimate_.voiced = false;
            lastEstimate_.clarity = 0.0f;
            octaveCandidateCount_ = 0;
            return;
        }

        // Compute NSDF(tau) for tau in [0 .. maxLag_ + 1]
        // Using newest correlation window [base .. kWindowSize - 1] vs shifted [base - tau .. kWindowSize - 1 - tau]
        const size_t evalMaxLag = static_cast<size_t>(std::min(kMaxLag, maxLag_ + 1));
        nsdf_[0] = 1.0f;

        const float* const newestPtr = workBuf_.data() + base;

        for (size_t tau = 1; tau <= evalMaxLag; ++tau)
        {
            const float* const shiftedPtr = newestPtr - tau;
            float acf = 0.0f;
            for (int k = 0; k < kCorrLength; ++k)
                acf += newestPtr[k] * shiftedPtr[k];

            const float energyShifted = prefixSq_[static_cast<size_t>(kWindowSize) - tau] - prefixSq_[base - tau];
            const float denom = energyNewest + energyShifted + 1.0e-12f;
            nsdf_[tau] = (2.0f * acf) / denom;
        }

        // McLeod Pitch Method key-maximum selection:
        // 1. Skip past the initial positive slope from lag 0 until the first zero-crossing (<= 0).
        size_t tau = 1;
        while (tau < evalMaxLag && nsdf_[tau] > 0.0f)
            ++tau;

        // 2. Collect local maxima of all positive lobes in [minLag_, maxLag_]
        struct Peak
        {
            size_t lag = 0;
            float value = 0.0f;
        };
        std::array<Peak, 32> peaks {};
        size_t numPeaks = 0;
        float highestPeak = 0.0f;
        const size_t minLagU = static_cast<size_t>(minLag_);
        const size_t maxLagU = static_cast<size_t>(maxLag_);

        while (tau < maxLagU)
        {
            // Advance to start of positive region
            while (tau < maxLagU && nsdf_[tau] <= 0.0f)
                ++tau;

            if (tau >= maxLagU)
                break;

            size_t bestLag = tau;
            float bestVal = nsdf_[tau];
            while (tau <= maxLagU && nsdf_[tau] > 0.0f)
            {
                if (nsdf_[tau] > bestVal)
                {
                    bestVal = nsdf_[tau];
                    bestLag = tau;
                }
                ++tau;
            }

            if (bestLag >= minLagU && bestLag <= maxLagU && numPeaks < peaks.size())
            {
                peaks[numPeaks++] = { bestLag, bestVal };
                if (bestVal > highestPeak)
                    highestPeak = bestVal;
            }
        }

        if (numPeaks == 0 || highestPeak < 0.58f)
        {
            lastEstimate_.voiced = false;
            lastEstimate_.clarity = highestPeak;
            return;
        }

        // 3. Pick the FIRST key maximum above kCutoff * highestPeak (prevents sub-octave errors)
        constexpr float kCutoff = 0.87f;
        const float threshold = highestPeak * kCutoff;
        Peak chosen = peaks[0];
        for (size_t i = 0; i < numPeaks; ++i)
        {
            if (peaks[i].value >= threshold)
            {
                chosen = peaks[i];
                break;
            }
        }

        // 4. Parabolic interpolation around chosen.lag
        float refinedLag = static_cast<float>(chosen.lag);
        if (chosen.lag > 1 && chosen.lag < evalMaxLag)
        {
            const float y0 = nsdf_[chosen.lag - 1];
            const float y1 = nsdf_[chosen.lag];
            const float y2 = nsdf_[chosen.lag + 1];
            const float denom = 2.0f * (2.0f * y1 - y0 - y2);
            if (std::abs(denom) > 1.0e-7f)
            {
                const float delta = std::clamp((y2 - y0) / denom, -0.5f, 0.5f);
                refinedLag += delta;
            }
        }

        const float rawFreq = static_cast<float>(decimatedSr_) / std::max(1.0f, refinedLag);

        // 5. Octave-glitch rejection & 3-point median smoothing
        float filteredFreq = rawFreq;
        if (stableFreq_ > 0.0f && lastEstimate_.voiced)
        {
            const float ratio = rawFreq / stableFreq_;
            const bool isOctaveJump = (ratio > 1.88f && ratio < 2.12f) || (ratio > 0.47f && ratio < 0.53f);
            if (isOctaveJump)
            {
                // Require 3 consecutive frames before accepting an exact octave flip
                if (++octaveCandidateCount_ < 3)
                {
                    filteredFreq = stableFreq_;
                }
                else
                {
                    octaveCandidateCount_ = 0;
                    stableFreq_ = rawFreq;
                }
            }
            else
            {
                octaveCandidateCount_ = 0;
                // Push into 3-sample median buffer for spike immunity
                medianHistory_[static_cast<size_t>(medianIdx_)] = rawFreq;
                medianIdx_ = (medianIdx_ + 1) % 3;

                float a = medianHistory_[0];
                float b = medianHistory_[1];
                float c = medianHistory_[2];
                if (a > 0.0f && b > 0.0f && c > 0.0f)
                {
                    // Median of 3
                    if (a > b) std::swap(a, b);
                    if (b > c) std::swap(b, c);
                    if (a > b) std::swap(a, b);
                    filteredFreq = b;
                }
                stableFreq_ = filteredFreq;
            }
        }
        else
        {
            medianHistory_.fill(rawFreq);
            stableFreq_ = rawFreq;
            octaveCandidateCount_ = 0;
        }

        lastEstimate_.frequencyHz = filteredFreq;
        lastEstimate_.clarity = chosen.value;
        lastEstimate_.voiced = (chosen.value >= 0.64f);
    }

    double sampleRate_ = 48000.0;
    int decimFactor_ = 4;
    double decimatedSr_ = 12000.0;
    int minLag_ = 8;
    int maxLag_ = 194;

    // Anti-aliasing and DC filters
    float hpCoeff_ = 0.993f;
    float hpPrevIn_ = 0.0f;
    float hpPrevOut_ = 0.0f;
    float lpB0_ = 0.0f, lpB1_ = 0.0f, lpB2_ = 0.0f;
    float lpA1_ = 0.0f, lpA2_ = 0.0f;
    float lpZ1_ = 0.0f, lpZ2_ = 0.0f;

    // Preallocated analysis buffers
    std::array<float, kWindowSize> ringBuf_ {};
    std::array<float, kWindowSize> workBuf_ {};
    std::array<float, kWindowSize + 1> prefixSq_ {};
    std::array<float, kMaxLag + 2> nsdf_ {};

    int writePos_ = 0;
    int decimCounter_ = 0;
    int hopCounter_ = 0;

    PitchEstimate lastEstimate_ {};
    std::array<float, 3> medianHistory_ {};
    int medianIdx_ = 0;
    float stableFreq_ = 0.0f;
    int octaveCandidateCount_ = 0;
};

} // namespace freqout
