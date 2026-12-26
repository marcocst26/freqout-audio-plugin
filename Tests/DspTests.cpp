#include "DSP/FreqOutEngine.h"

#include <cassert>
#include <chrono>
#include <cmath>
#include <iomanip>
#include <iostream>
#include <string>
#include <vector>

namespace
{
constexpr double kPi = 3.14159265358979323846;

// Synthesize a realistic harmonic-rich guitar string sample at time t (seconds)
float synthGuitarSample(double t, double f0, double amp = 0.45)
{
    // Exponential string decay + harmonic overtones typical of an electric guitar pickup
    const double env = amp * std::exp(-t * 0.65);
    const double h1 = 1.00 * std::sin(2.0 * kPi * f0 * t);
    const double h2 = 0.62 * std::sin(2.0 * kPi * 2.0 * f0 * t + 0.3) * std::exp(-t * 0.4);
    const double h3 = 0.36 * std::sin(2.0 * kPi * 3.0 * f0 * t + 1.1) * std::exp(-t * 0.8);
    const double h4 = 0.18 * std::sin(2.0 * kPi * 4.0 * f0 * t + 0.7) * std::exp(-t * 1.2);
    const double h5 = 0.10 * std::sin(2.0 * kPi * 5.0 * f0 * t + 2.0) * std::exp(-t * 1.6);
    return static_cast<float>(env * (h1 + h2 + h3 + h4 + h5) * 0.55);
}

// Measure dominant frequency of a signal buffer via simple DFT search around candidate freqs
float estimateDominantFreq(const std::vector<float>& buf, double sr, float minHz, float maxHz)
{
    const size_t n = buf.size();
    float bestFreq = 0.0f;
    double bestMag = -1.0;

    // Coarse log-spaced scan (1% steps) then fine scan
    for (double f = minHz; f <= maxHz; f *= 1.008)
    {
        double re = 0.0, im = 0.0;
        const double w = 2.0 * kPi * f / sr;
        for (size_t i = 0; i < n; ++i)
        {
            const double win = 0.5 - 0.5 * std::cos(2.0 * kPi * static_cast<double>(i) / static_cast<double>(n - 1));
            const double s = static_cast<double>(buf[i]) * win;
            re += s * std::cos(w * static_cast<double>(i));
            im += s * std::sin(w * static_cast<double>(i));
        }
        const double mag = re * re + im * im;
        if (mag > bestMag)
        {
            bestMag = mag;
            bestFreq = static_cast<float>(f);
        }
    }
    return bestFreq;
}

float centsError(float measured, float expected)
{
    if (measured <= 0.0f || expected <= 0.0f)
        return 9999.0f;
    return std::abs(1200.0f * std::log2(measured / expected));
}

bool require(bool cond, const std::string& msg)
{
    if (!cond)
    {
        std::cerr << "[FAIL] " << msg << "\n";
        return false;
    }
    std::cout << "[PASS] " << msg << "\n";
    return true;
}
} // namespace

int main()
{
    bool allPassed = true;

    // -------------------------------------------------------------------------
    // Test 1: Exact 0-Sample Dry Latency
    // -------------------------------------------------------------------------
    {
        freqout::FreqOutEngine engine;
        engine.prepare(48000.0);
        freqout::ParametersSnapshot params;
        params.active = true;
        params.dryOn = true;
        params.gain = 0.8f;

        const float y0 = engine.processMonoSample(1.0f, params);
        allPassed &= require(std::abs(y0 - 1.0f) < 1.0e-5f && freqout::FreqOutEngine::getLatencySamples() == 0,
                             "Zero dry latency verified (sample 0 impulse response = " + std::to_string(y0) + ", reported latency = 0 samples)");
    }

    // -------------------------------------------------------------------------
    // Test 2: Pitch Tracking Accuracy Across Guitar Range & Sample Rates
    // -------------------------------------------------------------------------
    for (double sr : { 44100.0, 48000.0, 96000.0 })
    {
        const std::vector<std::pair<std::string, double>> notes = {
            { "E2", 82.41 }, { "A2", 110.00 }, { "D3", 146.83 }, { "G3", 196.00 },
            { "B3", 246.94 }, { "E4", 329.63 }, { "A5", 880.00 }, { "E6", 1318.51 }
        };

        float worstCents = 0.0f;
        for (const auto& [name, f0] : notes)
        {
            freqout::PitchTracker tracker;
            tracker.prepare(sr);

            freqout::PitchEstimate est {};
            const int totalSamples = static_cast<int>(sr * 0.14); // 140 ms
            for (int i = 0; i < totalSamples; ++i)
                est = tracker.processSample(synthGuitarSample(static_cast<double>(i) / sr, f0));

            const float err = centsError(est.frequencyHz, static_cast<float>(f0));
            worstCents = std::max(worstCents, err);
            if (!est.voiced || err > 15.0f)
            {
                std::cerr << "  Detail: sr=" << sr << " note=" << name
                          << " expected=" << f0 << "Hz got=" << est.frequencyHz
                          << "Hz voiced=" << est.voiced << " err=" << err << " cents\n";
                allPassed = false;
            }
        }
        allPassed &= require(worstCents <= 15.0f,
                             "Pitch tracking across E2..E6 @ " + std::to_string(static_cast<int>(sr))
                             + " Hz (max error = " + std::to_string(worstCents) + " cents)");
    }

    // -------------------------------------------------------------------------
    // Test 3: All 7 FreqOut Feedback Modes (SUB, 1ST, 2ND, 3RD, 5TH, NAT LOW, NAT HI)
    // -------------------------------------------------------------------------
    {
        constexpr double sr = 48000.0;
        constexpr double f0 = 220.0; // A3

        struct ModeExpectation
        {
            freqout::FeedbackType type;
            float minExpectedHz;
            float maxExpectedHz;
        };
        const std::vector<ModeExpectation> cases = {
            { freqout::FeedbackType::Sub,    106.0f, 114.0f }, // 110 Hz
            { freqout::FeedbackType::First,  214.0f, 226.0f }, // 220 Hz
            { freqout::FeedbackType::Second, 430.0f, 450.0f }, // 440 Hz
            { freqout::FeedbackType::Third,  645.0f, 675.0f }, // 660 Hz
            { freqout::FeedbackType::Fifth, 1075.0f, 1125.0f }, // 1100 Hz
            { freqout::FeedbackType::NatLow, 210.0f, 680.0f }, // 1ST/2ND/3RD natural low
            { freqout::FeedbackType::NatHi,  430.0f, 1130.0f } // 2ND/3RD/4TH/5TH natural high
        };

        for (const auto& tc : cases)
        {
            freqout::FreqOutEngine engine;
            engine.prepare(sr);

            freqout::ParametersSnapshot params;
            params.type = tc.type;
            params.gain = 0.80f;
            params.onset = 0.10f; // fast swell (~50ms)
            params.dryOn = false; // feedback-only so we inspect pure feedback spectrum
            params.active = true;

            const int totalSamples = static_cast<int>(sr * 0.45);
            std::vector<float> tail;
            tail.reserve(static_cast<size_t>(sr * 0.15));

            double tailRmsAcc = 0.0;
            for (int i = 0; i < totalSamples; ++i)
            {
                const float x = synthGuitarSample(static_cast<double>(i) / sr, f0, 0.55);
                const float y = engine.processMonoSample(x, params);
                if (!std::isfinite(y))
                    allPassed = false;

                if (i >= static_cast<int>(sr * 0.30))
                {
                    tail.push_back(y);
                    tailRmsAcc += static_cast<double>(y) * static_cast<double>(y);
                }
            }

            const double tailRms = std::sqrt(tailRmsAcc / static_cast<double>(tail.size()));
            const float measuredHz = estimateDominantFreq(tail, sr, 80.0f, 1800.0f);
            const bool ok = (tailRms > 0.05) && (measuredHz >= tc.minExpectedHz && measuredHz <= tc.maxExpectedHz);
            allPassed &= require(ok, std::string("Mode ") + freqout::getFeedbackTypeName(tc.type)
                                     + " on A3 (220 Hz) -> feedback peak = " + std::to_string(measuredHz)
                                     + " Hz, RMS = " + std::to_string(tailRms));
        }
    }

    // -------------------------------------------------------------------------
    // Test 4: Continuous Whole-Step String Bend Tracking (+2 semitones)
    // -------------------------------------------------------------------------
    {
        constexpr double sr = 48000.0;
        freqout::FreqOutEngine engine;
        engine.prepare(sr);

        freqout::ParametersSnapshot params;
        params.type = freqout::FeedbackType::Second; // +1 octave
        params.gain = 0.75f;
        params.onset = 0.12f;
        params.dryOn = false;
        params.active = true;

        double phase = 0.0;
        float meterMinDuringBend = 1.0f;
        float fbAtStart = 0.0f;
        float fbAtEnd = 0.0f;

        const int totalSamples = static_cast<int>(sr * 0.90);
        for (int i = 0; i < totalSamples; ++i)
        {
            const double t = static_cast<double>(i) / sr;
            // Hold A3 (220 Hz) for 0.30s, bend smoothly up to B3 (246.94 Hz) from 0.30s..0.65s, hold B3
            double f = 220.0;
            if (t > 0.30 && t < 0.65)
            {
                const double u = (t - 0.30) / 0.35;
                f = 220.0 * std::pow(2.0, (2.0 * u) / 12.0);
            }
            else if (t >= 0.65)
            {
                f = 220.0 * std::pow(2.0, 2.0 / 12.0); // 246.94 Hz
            }

            phase += (2.0 * kPi * f) / sr;
            const float x = static_cast<float>(0.35 * (std::sin(phase) + 0.5 * std::sin(2.0 * phase) + 0.25 * std::sin(3.0 * phase)));
            engine.processMonoSample(x, params);

            if (i == static_cast<int>(sr * 0.28))
                fbAtStart = engine.getActiveFeedbackHz();
            if (t >= 0.32 && t <= 0.85)
                meterMinDuringBend = std::min(meterMinDuringBend, engine.getOnsetMeterLevel());
            if (i == totalSamples - 1)
                fbAtEnd = engine.getActiveFeedbackHz();
        }

        const bool bendOk = (centsError(fbAtStart, 440.0f) < 20.0f)
                            && (centsError(fbAtEnd, 493.88f) < 25.0f)
                            && (meterMinDuringBend > 0.65f);
        allPassed &= require(bendOk, "Whole-step bend tracking in 2ND mode: "
                                     + std::to_string(fbAtStart) + " Hz -> " + std::to_string(fbAtEnd)
                                     + " Hz (min swell meter during bend = " + std::to_string(meterMinDuringBend) + ")");
    }

    // -------------------------------------------------------------------------
    // Test 5: Onset Timing & Clean Bypass/Mute Release (Zero Stuck Notes)
    // -------------------------------------------------------------------------
    {
        constexpr double sr = 48000.0;
        freqout::FreqOutEngine fastEngine, slowEngine;
        fastEngine.prepare(sr);
        slowEngine.prepare(sr);

        freqout::ParametersSnapshot fastP, slowP;
        fastP.type = slowP.type = freqout::FeedbackType::Second;
        fastP.gain = slowP.gain = 0.75f;
        fastP.dryOn = slowP.dryOn = false;
        fastP.active = slowP.active = true;
        fastP.onset = 0.05f; // ~40 ms
        slowP.onset = 0.85f; // ~1.76 s

        for (int i = 0; i < static_cast<int>(sr * 0.25); ++i)
        {
            const float x = synthGuitarSample(static_cast<double>(i) / sr, 196.0, 0.5);
            fastEngine.processMonoSample(x, fastP);
            slowEngine.processMonoSample(x, slowP);
        }

        const float fastMeterAt250ms = fastEngine.getOnsetMeterLevel();
        const float slowMeterAt250ms = slowEngine.getOnsetMeterLevel();

        // Now release via bypass and verify clean decay to near-zero within 250 ms
        fastP.active = false;
        float tailPeakAfterBypass = 0.0f;
        for (int i = 0; i < static_cast<int>(sr * 0.25); ++i)
        {
            const float y = fastEngine.processMonoSample(0.0f, fastP);
            if (i > static_cast<int>(sr * 0.20))
                tailPeakAfterBypass = std::max(tailPeakAfterBypass, std::abs(y));
        }

        allPassed &= require(fastMeterAt250ms > 0.85f && slowMeterAt250ms < 0.25f && tailPeakAfterBypass < 0.002f,
                             "Onset curve & bypass release (fast@250ms=" + std::to_string(fastMeterAt250ms)
                             + ", slow@250ms=" + std::to_string(slowMeterAt250ms)
                             + ", post-bypass tail=" + std::to_string(tailPeakAfterBypass) + ")");
    }

    // -------------------------------------------------------------------------
    // Test 6: Real-Time CPU Performance Benchmark (64-sample buffer @ 48 kHz & 96 kHz)
    // -------------------------------------------------------------------------
    for (double sr : { 48000.0, 96000.0 })
    {
        freqout::FreqOutEngine engine;
        engine.prepare(sr);

        freqout::ParametersSnapshot params;
        params.type = freqout::FeedbackType::NatHi;
        params.gain = 0.75f;
        params.onset = 0.25f;
        params.dryOn = true;
        params.active = true;

        constexpr int blockSize = 64;
        const int numBlocks = static_cast<int>((sr * 10.0) / blockSize); // 10 seconds of audio
        std::vector<float> inL(blockSize), inR(blockSize);
        for (int i = 0; i < blockSize; ++i)
        {
            inL[static_cast<size_t>(i)] = synthGuitarSample(static_cast<double>(i) / sr, 220.0, 0.4);
            inR[static_cast<size_t>(i)] = inL[static_cast<size_t>(i)];
        }

        volatile float sink = 0.0f;
        const auto t0 = std::chrono::high_resolution_clock::now();
        for (int b = 0; b < numBlocks; ++b)
        {
            float outL = 0.0f, outR = 0.0f;
            for (int i = 0; i < blockSize; ++i)
                engine.processStereoSample(inL[static_cast<size_t>(i)], inR[static_cast<size_t>(i)], outL, outR, params);
            sink = outL + outR;
        }
        const auto t1 = std::chrono::high_resolution_clock::now();
        (void)sink;

        const double totalUs = std::chrono::duration<double, std::micro>(t1 - t0).count();
        const double usPerBlock = totalUs / static_cast<double>(numBlocks);
        const double budgetUs = (static_cast<double>(blockSize) / sr) * 1.0e6;
        const double cpuPct = (usPerBlock / budgetUs) * 100.0;

        std::cout << std::fixed << std::setprecision(2);
        allPassed &= require(cpuPct < 10.0,
                             "Realtime CPU @ " + std::to_string(static_cast<int>(sr)) + " Hz (64-sample block): "
                             + std::to_string(usPerBlock) + " us / " + std::to_string(budgetUs)
                             + " us budget (" + std::to_string(cpuPct) + "% single-core CPU)");
    }

    if (!allPassed)
    {
        std::cerr << "\nSome DSP tests FAILED.\n";
        return 1;
    }

    std::cout << "\nAll FreqOut DSP tests and realtime benchmarks PASSED!\n";
    return 0;
}
