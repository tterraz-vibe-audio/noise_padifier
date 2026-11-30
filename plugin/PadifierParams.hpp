/*
 * Noise Padifier - parameters and presets, shared by the DSP, the UI and the tests.
 *
 * Copyright (C) 2026 Padifier authors
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#ifndef PADIFIER_PARAMS_HPP_INCLUDED
#define PADIFIER_PARAMS_HPP_INCLUDED

#include <cmath>
#include <cstddef>
#include <cstdio>

#ifndef M_PI
# define M_PI 3.14159265358979323846
#endif

enum PadifierParam {
    // inputs.  The indices of 1.0 are kept, except that Noise (white / pink) became Colour; the
    // parameters of 1.1 follow.  After 1.2.0: the rhythm gate (Rhythm, Duty, Attack, Release) and the
    // tempo of the host removed, without compatibility (no project uses the releases).
    kParamColour = 0,     // spectral slope of the noise, dB / octave (-3 pink, 0 white)
    kParamLength,         // length of the impulse response, s
    kParamSwell,          // rise time of the envelope, % of the length
    kParamDecay,          // part of the length taken by the fall to the minimum, % (1.2: was dB)
    kParamSeed,           // realisation of the noise (integer)
    kParamLowCut,         // high-pass on the wet signal, Hz (minimum = off)
    kParamHighCut,        // low-pass on the wet signal, Hz (maximum = off)
    kParamWidth,          // stereo width of the wet signal, %
    kParamMix,            // dry / wet, % (equal power)
    kParamOutput,         // output gain, dB
    kParamBypass,         // host bypass
    // 1.1
    kParamDensity,        // impulses per second of sparse (velvet) noise; maximum = smooth noise
    kParamTune,           // 0 off, 1 comb on the note, 2 combs on the notes of a chord
    kParamNote,           // root note, MIDI number
    kParamChord,          // kind of chord (kChords)
    kParamResonance,      // ring time of the combs, % (20 ms .. 5 s)
    kParamDamping,        // extra loss of the highs at the end, dB / octave above 250 Hz
    kParamBloom,          // shift of the peak with frequency, % (+: highs later, -: lows later)
    kParamLfoRate,        // LFO along the response, Hz
    kParamLfoPitch,       // depth on the note of the combs, semitones
    kParamLfoTone,        // depth on the spectral slope, dB / octave
    kParamPanRate,        // stereo motion along the response, Hz
    kParamPanDepth,       // depth of the stereo motion, %
    kParamCross,          // true stereo: left -> right and right -> left, %
    kParamPredelay,       // delay of the wet signal, ms
    // after 1.2.0: more targets of the LFO, and a phase per target (kPhaseNames)
    kParamLfoResonance,   // depth on Resonance, % (of the Resonance scale)
    kParamLfoDensity,     // depth on Density, octaves
    kParamLfoLowCut,      // depth on a high-pass of the response around Low cut, octaves
    kParamLfoHighCut,     // depth on a low-pass of the response around High cut, octaves
    kParamPhasePitch,     // phase of the LFO on the pitch (vibrato), 0 .. 3: 0, 90, 180, 270 degrees
    kParamPhaseTone,      // on the tone
    kParamPhaseResonance, // on Resonance
    kParamPhaseDensity,   // on Density
    kParamPhaseLowCut,    // on the high-pass
    kParamPhaseHighCut,   // on the low-pass
    // after 1.4.0: an image drawn into the response (PadifierImage.hpp; the image is the state "image")
    kParamImageScale,     // frequency scale of the image: 0 log, 1 linear
    kParamImageLow,       // frequency of the bottom of the image, Hz
    kParamImageInvert,    // 1: grey levels inverted (a dark drawing on a light background)
    kParamReverse,        // 1: the response reversed in time once built (reverse reverb)
    kParamShepard,        // depth of the Shepard-Risset glissando of the response, % (0: off)
    kParamShepardRate,    // its speed, octaves / s (+: rising, -: falling)
    // outputs
    kParamMeterIn,        // input peak, dBFS
    kParamMeterWet,       // wet peak, dBFS
    kParamMeterOut,       // output peak, dBFS
    kParamCount
};

static const int kParamFirstOutput = kParamMeterIn;

struct PadifierRange { float min, max, def; };

static const PadifierRange kPadifierRanges[kParamCount] = {
    {  -6.0f,     6.0f,    -3.0f },   // colour, dB / octave
    {   0.1f,    30.0f,     3.0f },   // length, s
    {   0.0f,   100.0f,    25.0f },   // swell, %
    {   0.0f,   100.0f,    75.0f },   // decay, % of the length (fall to -60 dB)
    {   1.0f,    99.0f,     1.0f },   // seed
    {  20.0f,  1000.0f,    20.0f },   // low cut, Hz (20 = off)
    { 1000.0f, 20000.0f, 20000.0f },  // high cut, Hz (20000 = off)
    {   0.0f,   200.0f,   100.0f },   // width, %
    {   0.0f,   100.0f,    50.0f },   // mix, %
    { -24.0f,    12.0f,     0.0f },   // output, dB
    {   0.0f,     1.0f,     0.0f },   // bypass
    {  10.0f, 10000.0f, 10000.0f },   // density, impulses / s (10000 = smooth)
    {   0.0f,     2.0f,     0.0f },   // tune: off
    {  24.0f,    96.0f,    57.0f },   // note: A3, 220 Hz
    {   0.0f,     8.0f,     0.0f },   // chord: major
    {   0.0f,   100.0f,    50.0f },   // resonance, %
    {   0.0f,    12.0f,     0.0f },   // damping, dB / octave
    {-100.0f,   100.0f,     0.0f },   // bloom, %
    {  0.05f,    10.0f,     0.5f },   // LFO rate, Hz
    {   0.0f,    12.0f,     0.0f },   // LFO pitch, semitones
    {   0.0f,     6.0f,     0.0f },   // LFO tone, dB / octave
    {  0.05f,    10.0f,     0.3f },   // pan rate, Hz
    {   0.0f,   100.0f,     0.0f },   // pan depth, %
    {   0.0f,   100.0f,     0.0f },   // cross, %
    {   0.0f,   500.0f,     0.0f },   // pre-delay, ms
    {   0.0f,   100.0f,     0.0f },   // LFO resonance, %
    {   0.0f,     4.0f,     0.0f },   // LFO density, octaves
    {   0.0f,     4.0f,     0.0f },   // LFO low cut, octaves
    {   0.0f,     4.0f,     0.0f },   // LFO high cut, octaves
    {   0.0f,     3.0f,     0.0f },   // phase pitch
    {   0.0f,     3.0f,     0.0f },   // phase tone
    {   0.0f,     3.0f,     0.0f },   // phase resonance
    {   0.0f,     3.0f,     0.0f },   // phase density
    {   0.0f,     3.0f,     0.0f },   // phase low cut
    {   0.0f,     3.0f,     0.0f },   // phase high cut
    {   0.0f,     1.0f,     0.0f },   // image scale: log
    {  20.0f,  5000.0f,   100.0f },   // image low, Hz
    {   0.0f,     1.0f,     0.0f },   // image invert: off
    {   0.0f,     1.0f,     0.0f },   // reverse: off
    {   0.0f,   100.0f,     0.0f },   // Shepard: off
    {  -2.0f,     2.0f,    0.25f },   // Shepard rate, octaves / s
    { -60.0f,     6.0f,   -60.0f },   // meter in
    { -60.0f,     6.0f,   -60.0f },   // meter wet
    { -60.0f,     6.0f,   -60.0f },   // meter out
};

static const float kLowCutOff = 20.0f;       // low cut at its minimum: no filter
static const float kHighCutOff = 20000.0f;   // high cut at its maximum: no filter
static const float kDensitySmooth = 10000.0f; // density at its maximum: Gaussian noise

// Parameters that may define the impulse response (a change rebuilds it if it changes the settings
// of PadifierIR::fromParams).  Low cut and High cut do while the LFO is on them.
static inline bool isIRParam(const int i)
{
    return i == kParamColour || i == kParamLength || i == kParamSwell || i == kParamDecay || i == kParamSeed
        || (i >= kParamDensity && i <= kParamCross) || (i >= kParamLfoResonance && i <= kParamShepardRate)
        || i == kParamLowCut || i == kParamHighCut;
}

// while the LFO is on a filter, the filter of the response swept around Low cut (High cut)
// replaces the fixed one of the pad
static inline bool lowCutInResponse(const float* const p) { return p[kParamLfoLowCut] > 0.0f; }
static inline bool highCutInResponse(const float* const p) { return p[kParamLfoHighCut] > 0.0f; }

// ------------------------------------------------------------------------------------------------
// Chords (semitones above the root)

struct PadifierChord { const char* name; int count; int steps[4]; };

static const PadifierChord kChords[] = {
    { "major", 3, { 0, 4, 7 } },
    { "minor", 3, { 0, 3, 7 } },
    { "sus2", 3, { 0, 2, 7 } },
    { "sus4", 3, { 0, 5, 7 } },
    { "fifth", 3, { 0, 7, 12 } },
    { "maj7", 4, { 0, 4, 7, 11 } },
    { "min7", 4, { 0, 3, 7, 10 } },
    { "dom7", 4, { 0, 4, 7, 10 } },
    { "octaves", 3, { 0, 12, 24 } },
};
static const int kChordCount = sizeof(kChords) / sizeof(kChords[0]);

static const char* const kTuneNames[] = { "off", "comb", "chord" };
static const char* const kPhaseNames[] = { "0", "90", "180", "270" };   // degrees
static const int kPhaseCount = 4;
static const char* const kImageScaleNames[] = { "log", "linear" };
static const int kLfoPhaseTargets = kParamPhaseHighCut - kParamPhasePitch + 1;   // pitch, tone, resonance,
                                                                                 // density, low cut, high cut

// ------------------------------------------------------------------------------------------------
// Factory presets: values of all the inputs (the bypass slot is ignored).  Set from the laws,
// not by ear.

static const int kPresetParamCount = kParamFirstOutput;

// the bypass is not part of a preset, nor of the A / B sets
static inline bool isPresetParam(const int i) { return i >= 0 && i < kPresetParamCount && i != kParamBypass; }

struct PadifierPreset {
    const char* name;
    float values[kPresetParamCount];
};

struct PadifierSetting { int param; float value; };

// the defaults, then the given settings
template <size_t N>
static PadifierPreset makePreset(const char* name, const PadifierSetting (&settings)[N])
{
    PadifierPreset p;
    p.name = name;
    for (int i = 0; i < kPresetParamCount; ++i)
        p.values[i] = kPadifierRanges[i].def;
    for (size_t k = 0; k < N; ++k)
        p.values[settings[k].param] = settings[k].value;
    return p;
}

static const PadifierSetting kNone[] = { { kParamBypass, 0.0f } };

static const PadifierPreset kPadifierPresets[] = {
    makePreset("Default", kNone),
    makePreset("Soft pad", { { kParamLength, 4 }, { kParamSwell, 50 }, { kParamDecay, 50 },
        { kParamLowCut, 80 }, { kParamHighCut, 8000 }, { kParamWidth, 120 }, { kParamMix, 60 },
        { kParamDamping, 3 } }),
    makePreset("Endless wash", { { kParamLength, 8 }, { kParamSwell, 40 }, { kParamDecay, 20 },
        { kParamSeed, 7 }, { kParamLowCut, 60 }, { kParamHighCut, 12000 }, { kParamWidth, 140 },
        { kParamMix, 70 }, { kParamCross, 40 } }),
    makePreset("Dark cloud", { { kParamColour, -4.5f }, { kParamLength, 6 }, { kParamSwell, 60 },
        { kParamDecay, 40 }, { kParamSeed, 3 }, { kParamLowCut, 40 }, { kParamHighCut, 3000 },
        { kParamMix, 60 }, { kParamDamping, 6 } }),
    makePreset("Airy halo", { { kParamColour, 0 }, { kParamSwell, 30 }, { kParamDecay, 70 },
        { kParamSeed, 5 }, { kParamLowCut, 400 }, { kParamWidth, 150 }, { kParamMix, 35 },
        { kParamBloom, 50 } }),
    makePreset("Short smear", { { kParamColour, 0 }, { kParamLength, 0.4f }, { kParamSwell, 20 },
        { kParamDecay, 80 }, { kParamSeed, 2 }, { kParamLowCut, 100 }, { kParamHighCut, 14000 },
        { kParamMix, 30 } }),
    makePreset("Reverse swell", { { kParamLength, 2 }, { kParamSwell, 100 }, { kParamDecay, 0 },
        { kParamSeed, 4 }, { kParamLowCut, 60 }, { kParamHighCut, 16000 }, { kParamWidth, 120 } }),
    makePreset("Tuned drone", { { kParamLength, 5 }, { kParamSwell, 40 }, { kParamDecay, 30 },
        { kParamTune, 1 }, { kParamNote, 45 }, { kParamResonance, 70 }, { kParamLowCut, 40 },
        { kParamMix, 60 } }),
    makePreset("Chord pad", { { kParamLength, 6 }, { kParamSwell, 45 }, { kParamDecay, 50 },
        { kParamTune, 2 }, { kParamNote, 50 }, { kParamChord, 6 }, { kParamResonance, 60 },
        { kParamLowCut, 80 }, { kParamWidth, 130 }, { kParamMix, 60 }, { kParamLfoRate, 0.2f },
        { kParamLfoPitch, 0.15f } }),
    makePreset("Grain cloud", { { kParamColour, -1.5f }, { kParamLength, 3 }, { kParamSwell, 30 },
        { kParamDecay, 70 }, { kParamDensity, 40 }, { kParamWidth, 150 }, { kParamMix, 45 },
        { kParamCross, 60 } }),
    makePreset("Blooming", { { kParamLength, 5 }, { kParamSwell, 35 }, { kParamDecay, 65 },
        { kParamBloom, -60 }, { kParamDamping, 4 }, { kParamLfoRate, 0.4f }, { kParamLfoTone, 2 },
        { kParamLowCut, 60 }, { kParamMix, 55 } }),
    makePreset("Filter sweep", { { kParamColour, 0 }, { kParamLength, 5 }, { kParamSwell, 30 },
        { kParamDecay, 60 }, { kParamSeed, 6 }, { kParamLowCut, 150 }, { kParamHighCut, 3000 },
        { kParamWidth, 130 }, { kParamMix, 60 }, { kParamLfoRate, 0.3f }, { kParamLfoLowCut, 1.5f },
        { kParamPhaseLowCut, 2 }, { kParamLfoHighCut, 2 } }),
    makePreset("Send (100 % wet)", { { kParamLowCut, 60 }, { kParamMix, 100 } }),
};

static const int kPadifierPresetCount = sizeof(kPadifierPresets) / sizeof(kPadifierPresets[0]);

// States saved with the project, written by the UI: the A/B sets (the DSP ignores them) and the
// image of the response (PadifierImage.hpp; used by the DSP)
enum { kStateAB = 0, kStateImage, kStateCount };
static const char* const kStateKeys[kStateCount] = { "ab", "image" };

// ------------------------------------------------------------------------------------------------

namespace PadifierLaw {

// equal-power mix: wet = sin(pi/2 m), dry = cos(pi/2 m), exact at both ends
static inline float wetGain(const float percent)
{
    const float m = std::fmin(std::fmax(percent * 0.01f, 0.0f), 1.0f);
    return m >= 1.0f ? 1.0f : m <= 0.0f ? 0.0f : static_cast<float>(std::sin(0.5 * M_PI * m));
}

static inline float dryGain(const float percent)
{
    const float m = std::fmin(std::fmax(percent * 0.01f, 0.0f), 1.0f);
    return m >= 1.0f ? 0.0f : m <= 0.0f ? 1.0f : static_cast<float>(std::cos(0.5 * M_PI * m));
}

static inline int seed(const float v) { return static_cast<int>(std::lround(v)); }
static inline int choice(const float v, const int count)
{
    const int i = static_cast<int>(std::lround(v));
    return i < 0 ? 0 : i >= count ? count - 1 : i;
}

// MIDI note -> Hz (A4 = 69 = 440 Hz)
static inline double noteHz(const double note) { return 440.0 * std::pow(2.0, (note - 69.0) / 12.0); }

// "A3", "C#4"
static inline void noteName(const int note, char* buf, const size_t size)
{
    static const char* const names[12] = { "C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B" };
    std::snprintf(buf, size, "%s%d", names[((note % 12) + 12) % 12], note / 12 - 1);
}

// ring time (-60 dB) of the combs, s: 20 ms at 0 %, 5 s at 100 %
static inline double ringSeconds(const float percent)
{
    return 0.02 * std::pow(250.0, std::fmin(std::fmax(percent * 0.01, 0.0), 1.0));
}

}   // namespace PadifierLaw

#endif
