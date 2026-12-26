# FreqOut — Natural Feedback Creator (AU / VST3 / Standalone)

A zero-latency, real-time C++/JUCE guitar feedback audio plugin modeled after the **DigiTech FreqOut Natural Feedback Creator** stompbox.

## Features

- **Exact 0-Sample Dry Latency**: Direct dry pass-through for real-time live guitar playing at 32–64 sample audio buffer sizes.
- **All 7 Feedback Modes (`TYPE`)**:
  - `SUB` — One octave below fundamental ($0.5 \times f_0$)
  - `1ST` — Unison / fundamental feedback ($1.0 \times f_0$)
  - `2ND` — 2nd harmonic / +1 octave ($2.0 \times f_0$)
  - `3RD` — 3rd harmonic / +1 octave + 5th ($3.0 \times f_0$)
  - `5TH` — 5th harmonic / +2 octaves + major 3rd ($5.0 \times f_0$)
  - `NAT LOW` — Spectral natural low-register acoustic feedback (dynamically locks onto the strongest lower harmonic in your guitar's pickup/tone)
  - `NAT HI` — Spectral natural high-register singing feedback (dynamically locks onto upper singing overtones)
- **Authentic Stompbox Controls**:
  - **GAIN**: Feedback volume and harmonic bloom saturation.
  - **ONSET**: Feedback swell time from near-instant (~35 ms) to slow dramatic swells (~2.5 s).
  - **7-Segment SWELL LED Ladder**: Real-time visual onset swell meter.
  - **DRY (`ON`/`OFF`)**: Keep dry guitar signal (`ON`) or output feedback-only swells (`OFF`, great for e-bow pads & parallel chains).
  - **MOMENTARY (`ON`/`OFF`)**: Switch between latching footswitch (`OFF`) and hold-to-feedback (`ON`).
  - **MIDI Foot Controller Support**: Use a USB sustain pedal (MIDI CC64) or MIDI notes to hold/trigger feedback hands-free while playing guitar!
- **Natural Playing Feel**:
  - Tracks continuous **string bends and vibrato** smoothly without glitching.
  - **2-voice ping-pong crossfading**: switching notes or re-picking cleanly fades out the previous feedback pitch and swells in the new one with zero siren glitches or clicks.
  - Supports **Mono → Mono**, **Mono → Stereo**, and **Stereo → Stereo** DAW tracks at 44.1 kHz – 192 kHz.

## Recommended Guitar Chain Placement

Just like the physical DigiTech FreqOut pedal, insert **FreqOut at the very front of your guitar chain**:

```
Guitar DI -> [FreqOut] -> Overdrive / Fuzz -> Amp Sim -> Cab IR -> Delay / Reverb
```

Placing it before overdrive/amp sims gives the pitch tracker the cleanest fundamental note AND lets the generated harmonic feedback push naturally into your amp's distortion and cabinet resonance!

## Building & Installing on macOS (Apple Silicon + Intel Universal AU & VST3)

### Prerequisites
- Xcode Command Line Tools (`xcode-select --install`)
- CMake (`brew install cmake`)

### One-Command Build, Sign, Install & `auval` Verification
```bash
./scripts/build_macos.sh
```

This automatically:
1. Fetches JUCE 8.0.9 via CMake `FetchContent`.
2. Builds Universal Binaries (`arm64` + `x86_64`) for **Audio Unit (`.component`)**, **VST3 (`.vst3`)**, and **Standalone (`.app`)**.
3. Runs the DSP verification & real-time latency benchmark suite.
4. Installs directly to:
   - `~/Library/Audio/Plug-Ins/Components/FreqOut.component`
   - `~/Library/Audio/Plug-Ins/VST3/FreqOut.vst3`
5. Ad-hoc signs the bundles and validates the Audio Unit with Apple's `auval -v aumf Fq01 FrqO`.

> **Tip for Logic Pro / MainStage MIDI Foot Control**: Because FreqOut is registered as a `kAudioUnitType_MusicEffect` (`aumf`), you can route a MIDI controller / sustain pedal (CC64) directly to it via Logic's sidechain or as a MIDI-controlled effect, or automate the `Active` parameter in any DAW.

### Cloud Build (No Xcode Required)
Push this repository to GitHub — the included [`.github/workflows/build.yml`](.github/workflows/build.yml) workflow automatically builds and validates the macOS Universal AU, VST3, and Standalone `.app` on an Apple Silicon runner and uploads them as a downloadable workflow artifact.

## Verified DSP & Real-Time Performance

Validated by [`Tests/DspTests.cpp`](Tests/DspTests.cpp):
- **Dry Latency**: Exact `0` samples (sample-0 impulse passthrough = `1.000000`, reported host latency = `0`)
- **Pitch Tracking Accuracy (E2 82 Hz – E6 1318 Hz)**: Max error `1.45 cents` @ 48 kHz & 96 kHz (`3.51 cents` @ 44.1 kHz)
- **Whole-Step Bend Tracking**: Continuous lock from `440.0 Hz -> 493.9 Hz` in `2ND` mode with zero swell dropouts
- **Real-Time CPU Load (64-sample live buffer)**:
  - **48 kHz**: ~`50.6 µs` per 1,333 µs block (~`3.8%` single-core CPU)
  - **96 kHz**: ~`38.1 µs` per 667 µs block (~`5.7%` single-core CPU)

