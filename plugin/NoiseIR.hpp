/*
 * Noise Padifier - the impulse responses: noise, tuned and shaped along the response.
 *
 * Copyright (C) 2026 Padifier authors
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * Streams: k = 0 left -> left, 1 right -> right (direct), 2 right -> left, 3 left -> right
 * (cross, made only when Cross > 0).  Each stream, N = round(length fs) samples, is made in
 * this order:
 * 1. source w: Gaussian noise (Box-Muller on SplitMix64 seeded by (seed, k): the same samples
 *    on every computer), or sparse "velvet" noise when Density is below its maximum: one
 *    impulse of random sign at a random place in each period fs / density, scaled to unit
 *    power (with LFO density: cells of fs / (density x 2^(depth x lfo(t))) samples, within
 *    10 .. 10000 impulses / s);
 * 2. colour: spectrum (FFT over the next power of two, circular) multiplied by
 *    (max(f, 20 Hz) / 1 kHz)^(colour / 6.0206): colour dB per octave of power, DC removed
 *    (-3: pink, 0: white, unchanged);
 * 3. tune: combs y(n) = x(n) + g y(n - D(n)) on the note (comb) or on each note of the chord
 *    (chord, summed), D = fs / f(n), f(n) = note x 2^(LFO pitch x lfo(t) / 12),
 *    g = 10^(-3 D / (fs T60)), T60 = ring time of Resonance (+ LFO resonance x lfo(t), within
 *    0 .. 100 %; g updated every 16 samples while an LFO moves it); the combs run over a lead-in
 *    of min(largest T60, 5 s) of noise before t = 0, so that they ring steadily from the start;
 *    with Shepard d > 0, each note also glides endlessly at the Shepard rate: two combs an octave
 *    apart, comb j at f 2^th_j, th_j = wrap(rate t + j) in [-1, 1), weight sin(pi/2 (th_j + 1))
 *    (constant power; a comb jumps back two octaves at weight 0, its delay line emptied), their
 *    resonances (output - input) scaled to the power of the fixed comb's, g^2 / (1 - g^2) for a
 *    white input (a higher comb rings louder), the pair divided by sqrt(1 + 2 rho w_0 w_1) (an octave
 *    apart on the same input they are correlated: rho = g / sqrt(1 + g^2), g the feedback of the
 *    higher one), and mixed sqrt(d) with the fixed comb's sqrt(1 - d);
 * 4. envelope.  Without damping, bloom or LFO on the tone or the filters: e(t) in the time domain,
 *      rise   sin^2(pi/2 t / Ta), Ta = swell x length,
 *      hold   1 from Ta to the start of the fall Tf = max(length (1 - decay), Ta),
 *      fall   10^(-60 / 20 x (t - Tf) / (length - Tf)) (straight line in dB down to -60 dB).
 *    With one of them: short-time Fourier transform (sqrt-Hann windows of 2048 samples at
 *    48 kHz, hop 1/4) and a gain per frame and frequency:
 *      e(f, t) with Ta(f) = Ta + bloom x length / 2 x u(f), u = log2(f / 1 kHz) / 4 within
 *      [-1, 1] (bloom > 0: the highs peak later), the fall from max(length (1 - decay), Ta(f)),
 *      and an extra loss growing from the peak to damping x max(0, log2(f / 250 Hz)) dB at the
 *      end (the highs die sooner),
 *      times (max(f, 20 Hz) / 1 kHz)^(LFO tone x lfo(t) / 6.0206),
 *      times the magnitude of 2nd-order Butterworth filters swept by the LFO: high-pass
 *      1 / sqrt(1 + (fl / f)^4), fl = Low cut x 2^(depth x lfo(t)), low-pass
 *      1 / sqrt(1 + (f / fh)^4), fh = High cut x 2^(depth x lfo(t)) (the fixed filters of the
 *      pad are then off: PadifierPlugin.cpp),
 *      times the image, if any (PadifierImage.hpp): 10^(-60 (1 - l) / 20), l the grey level
 *      (bilinear; 1 - l with Invert) at x = t / length and y = log(f / low) / log(top / low) (log scale) or
 *      (f - low) / (top - low) (linear), top = min(20 kHz, fs / 2); outside 0 .. 1: -60 dB;
 *      times the Shepard-Risset glissando, if Shepard d > 0: 1 - d + d E(f) B(f, t), bands an
 *      octave apart B = (1/2 + 1/2 cos(2 pi (log2(f / 20 Hz) - o - rate t)))^2 gliding at rate
 *      octaves / s (+: up; o = 0, or with Tune log2(note / 20 Hz) for each note of the comb or
 *      chord, B the largest: the bands follow the octaves of the gliding notes) under the fixed bell E = 1/2 - 1/2 cos(2 pi log2(f / 20 Hz) /
 *      log2(1000)) (0 at 20 Hz and 20 kHz, peak at 632 Hz): an endless rise or fall;
 *    then, in both cases, the fade cos^2 over the last min(20 ms, length / 10);
 * 5. unit energy (sum of h^2 = 1).
 * Then the output o (0 left, 1 right) is made of the direct stream o x cos(c pi / 4) and the
 * cross stream x sin(c pi / 4), c = Cross: an input with uncorrelated channels keeps its level.
 * The streams are computed in parallel threads (never in the audio thread).
 * Last, stereo motion: output o multiplied by sqrt(2) cos (left) or sin (right) of
 * pi/4 + depth pi/4 sin(2 pi pan rate t).  With Reverse, every response is then reversed in time
 * (h(n) -> h(N - 1 - n)): the pad swells up to the end of the response, as a reverse reverb.
 * LFO: lfo(t) = sin(2 pi LFO rate t + phase of the target), phase 0, 90, 180 or 270 degrees.
 */
#ifndef PADIFIER_NOISE_IR_HPP_INCLUDED
#define PADIFIER_NOISE_IR_HPP_INCLUDED

#include "PadifierParams.hpp"
#include "PadifierImage.hpp"
#include "pffft/pffft.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <thread>
#include <vector>

namespace PadifierIR {

// dB per octave of power for an amplitude in f^1: 20 log10(2)
static const double kDbPerOctave = 6.020599913279624;

struct Settings {
    double colour = -3.0;    // dB / octave
    double length = 3.0;     // s
    double swell = 0.25;     // fraction of the length
    double decay = 0.75;     // part of the length taken by the fall to the minimum
    int seed = 1;
    double density = kDensitySmooth;   // impulses / s; >= kDensitySmooth: Gaussian noise
    int tune = 0;            // 0 off, 1 comb, 2 chord
    double note = 57.0;      // MIDI
    int chord = 0;           // index in kChords
    double resonance = 50.0; // %
    double damping = 0.0;    // dB / octave
    double bloom = 0.0;      // -1 .. 1
    double lfoRate = 0.5;    // Hz
    double lfoPitch = 0.0;   // semitones
    double lfoTone = 0.0;    // dB / octave
    double lfoResonance = 0.0; // % of the Resonance scale
    double lfoDensity = 0.0; // octaves
    double lfoLowCut = 0.0;  // octaves
    double lfoHighCut = 0.0; // octaves
    double lowCut = kLowCutOff;    // Hz, centre of the swept high-pass (with its LFO only)
    double highCut = kHighCutOff;  // Hz, centre of the swept low-pass (with its LFO only)
    int phase[6] = { 0, 0, 0, 0, 0, 0 };   // per LfoTarget, quarter turns
    double panRate = 0.3;    // Hz
    double panDepth = 0.0;   // 0 .. 1
    double cross = 0.0;      // 0 .. 1
    PadifierImage::Shared image;   // none: nullptr
    int imageScale = 0;      // 0 log, 1 linear
    double imageLow = 100.0; // Hz, bottom of the image
    bool imageInvert = false;  // grey levels inverted
    bool reverse = false;    // the responses reversed in time once built
    double shepard = 0.0;    // depth of the Shepard-Risset glissando, 0 .. 1
    double shepardRate = 0.25; // octaves / s
    double fs = 48000.0;
};

// targets of the LFO, in the order of their phase parameters
enum LfoTarget { kLfoPitch = 0, kLfoTone, kLfoResonance, kLfoDensity, kLfoLowCut, kLfoHighCut, kLfoTargets };
static_assert(kLfoTargets == kLfoPhaseTargets, "one phase parameter per target of the LFO");

static inline double clampf(const double v, const double a, const double b) { return std::fmin(std::fmax(v, a), b); }

static inline double param(const float* const p, const int i)
{
    return clampf(p[i], kPadifierRanges[i].min, kPadifierRanges[i].max);
}

// params: values of all the inputs (kParamFirstOutput); image: the state "image" decoded, if any
static inline Settings fromParams(const float* const p, const double fs, const PadifierImage::Shared& image = nullptr)
{
    Settings s;
    s.colour = param(p, kParamColour);
    s.length = param(p, kParamLength);
    s.swell = param(p, kParamSwell) * 0.01;
    s.decay = param(p, kParamDecay) * 0.01;
    s.seed = PadifierLaw::seed(p[kParamSeed]);
    s.density = param(p, kParamDensity);
    s.tune = PadifierLaw::choice(p[kParamTune], 3);
    s.note = param(p, kParamNote);
    s.chord = PadifierLaw::choice(p[kParamChord], kChordCount);
    s.resonance = param(p, kParamResonance);
    s.damping = param(p, kParamDamping);
    s.bloom = param(p, kParamBloom) * 0.01;
    s.lfoRate = param(p, kParamLfoRate);
    s.lfoPitch = param(p, kParamLfoPitch);
    s.lfoTone = param(p, kParamLfoTone);
    s.lfoResonance = param(p, kParamLfoResonance);
    s.lfoDensity = param(p, kParamLfoDensity);
    s.lfoLowCut = param(p, kParamLfoLowCut);
    s.lfoHighCut = param(p, kParamLfoHighCut);
    s.lowCut = param(p, kParamLowCut);
    s.highCut = param(p, kParamHighCut);
    for (int k = 0; k < kLfoTargets; ++k)
        s.phase[k] = PadifierLaw::choice(p[kParamPhasePitch + k], kPhaseCount);
    s.panRate = param(p, kParamPanRate);
    s.panDepth = param(p, kParamPanDepth) * 0.01;
    s.cross = param(p, kParamCross) * 0.01;
    s.image = image;
    s.imageScale = PadifierLaw::choice(p[kParamImageScale], 2);
    s.imageLow = param(p, kParamImageLow);
    s.imageInvert = p[kParamImageInvert] > 0.5f;
    s.reverse = p[kParamReverse] > 0.5f;
    s.shepard = param(p, kParamShepard) * 0.01;
    s.shepardRate = param(p, kParamShepardRate);
    s.fs = fs;
    // settings without effect are set to their defaults, so that they do not cause a rebuild
    const Settings d;
    if (s.tune == 0)
    {
        s.note = d.note;
        s.chord = d.chord;
        s.resonance = d.resonance;
        s.lfoPitch = d.lfoPitch;
        s.lfoResonance = d.lfoResonance;
    }
    else if (s.tune == 1)
        s.chord = d.chord;
    if (s.density >= kDensitySmooth)
        s.lfoDensity = d.lfoDensity;
    if (s.lfoLowCut == 0.0)
        s.lowCut = d.lowCut;
    if (s.lfoHighCut == 0.0)
        s.highCut = d.highCut;
    const double depth[kLfoTargets] = { s.lfoPitch, s.lfoTone, s.lfoResonance, s.lfoDensity, s.lfoLowCut, s.lfoHighCut };
    bool lfoOn = false;
    for (int k = 0; k < kLfoTargets; ++k)
    {
        if (depth[k] == 0.0)
            s.phase[k] = 0;
        lfoOn = lfoOn || depth[k] != 0.0;
    }
    if (!lfoOn)
        s.lfoRate = d.lfoRate;
    if (s.panDepth == 0.0)
        s.panRate = d.panRate;
    if (s.shepard == 0.0)
        s.shepardRate = d.shepardRate;
    if (!s.image)
    {
        s.imageScale = d.imageScale;
        s.imageLow = d.imageLow;
        s.imageInvert = d.imageInvert;
    }
    return s;
}

static inline bool operator==(const Settings& a, const Settings& b)
{
    return a.colour == b.colour && a.length == b.length && a.swell == b.swell && a.decay == b.decay
        && a.seed == b.seed && a.density == b.density && a.tune == b.tune && a.note == b.note && a.chord == b.chord
        && a.resonance == b.resonance && a.damping == b.damping && a.bloom == b.bloom && a.lfoRate == b.lfoRate
        && a.lfoPitch == b.lfoPitch && a.lfoTone == b.lfoTone && a.lfoResonance == b.lfoResonance
        && a.lfoDensity == b.lfoDensity && a.lfoLowCut == b.lfoLowCut && a.lfoHighCut == b.lfoHighCut
        && a.lowCut == b.lowCut && a.highCut == b.highCut
        && std::equal(a.phase, a.phase + kLfoTargets, b.phase) && a.panRate == b.panRate && a.panDepth == b.panDepth && a.cross == b.cross
        && a.image == b.image && a.imageScale == b.imageScale && a.imageLow == b.imageLow
        && a.imageInvert == b.imageInvert && a.reverse == b.reverse
        && a.shepard == b.shepard && a.shepardRate == b.shepardRate
        && a.fs == b.fs;
}

static inline int lengthSamples(const Settings& s)
{
    return std::max(1, static_cast<int>(std::lround(s.length * s.fs)));
}

static inline bool spectralEnvelope(const Settings& s)
{
    return s.damping != 0.0 || s.bloom != 0.0 || s.lfoTone != 0.0 || s.lfoLowCut != 0.0 || s.lfoHighCut != 0.0
        || s.image != nullptr || s.shepard != 0.0;
}

// ------------------------------------------------------------------------------------------------
// Laws along the response, shared with the interface (drawing) and the tests

// the LFO of a target (its phase in quarter turns; phase 0: exactly sin(2 pi rate t))
static inline double lfo(const Settings& s, const double t, const int target)
{
    return std::sin(2.0 * M_PI * s.lfoRate * t + s.phase[target] * (0.5 * M_PI));
}

// cut-off frequencies of the filters swept by the LFO at time t, Hz (0: no filter)
static inline void sweptCutoffs(const Settings& s, const double t, double& fl, double& fh)
{
    fl = s.lfoLowCut != 0.0 ? s.lowCut * std::exp2(s.lfoLowCut * lfo(s, t, kLfoLowCut)) : 0.0;
    fh = s.lfoHighCut != 0.0 ? s.highCut * std::exp2(s.lfoHighCut * lfo(s, t, kLfoHighCut)) : 0.0;
}

// magnitudes of the 2nd-order Butterworth high-pass at fl and low-pass at fh (0: none) at f
static inline double butterworthGain(const double f, const double fl, const double fh)
{
    double g = 1.0;
    if (fl > 0.0)
    {
        const double r = fl / std::fmax(f, 1e-3);
        g /= std::sqrt(1.0 + r * r * r * r);
    }
    if (fh > 0.0)
    {
        const double r = f / fh;
        g /= std::sqrt(1.0 + r * r * r * r);
    }
    return g;
}

// gain of the filters swept by the LFO at frequency f, time t (1 without them)
static inline double sweptFilters(const Settings& s, const double f, const double t)
{
    double fl, fh;
    sweptCutoffs(s, t, fl, fh);
    return butterworthGain(f, fl, fh);
}

// ring time of the combs at time t (Resonance and its LFO), s
static inline double ringAt(const Settings& s, const double t)
{
    const double p = s.lfoResonance != 0.0 ? clampf(s.resonance + s.lfoResonance * lfo(s, t, kLfoResonance), 0.0, 100.0)
                                           : s.resonance;
    return PadifierLaw::ringSeconds(static_cast<float>(p));
}

// density of the velvet noise at time t (Density and its LFO), impulses / s
static inline double densityAt(const Settings& s, const double t)
{
    return clampf(s.density * std::exp2(s.lfoDensity * lfo(s, t, kLfoDensity)), kPadifierRanges[kParamDensity].min,
                  kDensitySmooth);
}

static const double kFloorDb = -60.0;   // level at the end of the fall

// peak time of frequency f, s
static inline double peakTime(const Settings& s, const double f)
{
    const double L = s.length;
    const double u = clampf(std::log2(std::fmax(f, 1.0) / 1000.0) / 4.0, -1.0, 1.0);
    return clampf(s.swell * L + s.bloom * 0.5 * L * u, 0.0, L);
}

// start of the fall after a peak at ta, s
static inline double fallStart(const Settings& s, const double ta)
{
    return std::fmax(s.length * (1.0 - s.decay), ta);
}

// extra loss of frequency f at the end (damping), dB (<= 0)
static inline double dampingDb(const Settings& s, const double f)
{
    return -s.damping * std::fmax(0.0, std::log2(std::fmax(f, 1.0) / 250.0));
}

// level at the end for frequency f (before the final fade), dB
static inline double endDb(const Settings& s, const double f)
{
    return (s.decay > 0.0 ? kFloorDb : 0.0) + dampingDb(s, f);
}

// rise, hold, fall to -60 dB and extra loss (dB at the end) for a peak at ta; t in [0, L)
static inline double envelopeLaw(const Settings& s, const double ta, const double extraDb, const double t)
{
    const double L = s.length;
    if (t < 0.0 || t >= L)
        return 0.0;
    if (t < ta)
    {
        const double r = std::sin(0.5 * M_PI * t / ta);
        return r * r;
    }
    double db = L - ta > 0.0 ? extraDb * (t - ta) / (L - ta) : 0.0;
    const double tf = fallStart(s, ta);
    if (t > tf && L - tf > 0.0)
        db += kFloorDb * (t - tf) / (L - tf);
    return std::pow(10.0, db / 20.0);
}

// final fade cos^2 over the last min(20 ms, L / 10)
static inline double endFade(const Settings& s, const double t)
{
    const double L = s.length, tf = std::fmin(0.02, 0.1 * L);
    if (t < 0.0 || t >= L)
        return 0.0;
    if (t <= L - tf)
        return 1.0;
    const double c = std::cos(0.5 * M_PI * (t - (L - tf)) / tf);
    return c * c;
}

// envelope without frequency dependence, with the fade
static inline double envelope(const Settings& s, const double t)
{
    return envelopeLaw(s, s.swell * s.length, 0.0, t) * endFade(s, t);
}

// height of frequency f on the image: 0 bottom (Low) .. 1 top (min(20 kHz, fs / 2)); outside: < 0 or > 1
static inline double imageHeight(const Settings& s, const double f)
{
    const double top = std::fmax(std::fmin(PadifierImage::kTopHz, 0.5 * s.fs), 1.01 * s.imageLow);
    if (s.imageScale == 0)
        return f > 0.0 ? std::log(f / s.imageLow) / std::log(top / s.imageLow) : -1.0;
    return (f - s.imageLow) / (top - s.imageLow);
}

// gain of the image at height v (imageHeight) and time t (1 without image)
static inline double imageGainAt(const Settings& s, const double v, const double t)
{
    if (!s.image)
        return 1.0;
    if (v < 0.0 || v > 1.0)
        return PadifierImage::gain(0.0);
    const double l = PadifierImage::level(*s.image, t / s.length, v);
    return PadifierImage::gain(s.imageInvert ? 1.0 - l : l);
}

// Shepard-Risset glissando: u = log2(f / 20 Hz); bell of the frequency (fixed) and bands (moving)
static inline double shepardBell(const double u)
{
    const double x = u / 9.965784284662087;   // log2(1000): 20 Hz .. 20 kHz
    return x <= 0.0 || x >= 1.0 ? 0.0 : 0.5 - 0.5 * std::cos(2.0 * M_PI * x);
}

// offsets of the bands, octaves: 0 without Tune, else log2(note / 20 Hz) for each note
struct ShepardBands {
    int count = 1;
    double offset[4] = { 0.0, 0.0, 0.0, 0.0 };
};

static inline std::vector<double> notes(const Settings& s);

static inline ShepardBands shepardBands(const Settings& s)
{
    ShepardBands b;
    const std::vector<double> f = notes(s);
    if (!f.empty())
    {
        b.count = static_cast<int>(std::min<size_t>(f.size(), 4));
        for (int i = 0; i < b.count; ++i)
            b.offset[i] = std::log2(f[static_cast<size_t>(i)] / 20.0);
    }
    return b;
}

static inline double shepardGainAt(const Settings& s, const ShepardBands& b, const double u, const double bell, const double t)
{
    if (s.shepard == 0.0)
        return 1.0;
    double m = 0.0;
    for (int i = 0; i < b.count; ++i)
    {
        const double c = 0.5 + 0.5 * std::cos(2.0 * M_PI * (u - b.offset[i] - s.shepardRate * t));
        m = std::fmax(m, c * c);
    }
    return 1.0 - s.shepard + s.shepard * bell * m;
}

// position of comb j (0, 1) of a gliding note at time t, octaves in [-1, 1), and its weight
static inline double shepardWrap(const double x) { return x - 2.0 * std::floor((x + 1.0) * 0.5); }
static inline double shepardCombOctave(const Settings& s, const int j, const double t) { return shepardWrap(s.shepardRate * t + j); }
static inline double shepardCombWeight(const double octave) { return std::sin(0.5 * M_PI * (octave + 1.0)); }

static inline double shepardOctaves(const double f) { return f > 0.0 ? std::log2(f / 20.0) : -1.0; }

// gain of frequency f at time t: envelope, damping, bloom, LFO on the tone, swept filters, image,
// Shepard (no fade)
static inline double spectralGain(const Settings& s, const double f, const double t)
{
    double g = envelopeLaw(s, peakTime(s, f), dampingDb(s, f), t);
    if (s.lfoTone != 0.0)
        g *= std::pow(std::fmax(f, 20.0) / 1000.0, s.lfoTone * lfo(s, t, kLfoTone) / kDbPerOctave);
    const double u = shepardOctaves(f);
    return g * sweptFilters(s, f, t) * imageGainAt(s, imageHeight(s, f), t)
         * (s.shepard != 0.0 ? shepardGainAt(s, shepardBands(s), u, shepardBell(u), t) : 1.0);
}

// stereo motion: gain of output o (0 left, 1 right) at time t
static inline double panGain(const Settings& s, const int o, const double t)
{
    if (s.panDepth <= 0.0)
        return 1.0;
    const double a = 0.25 * M_PI * (1.0 + s.panDepth * std::sin(2.0 * M_PI * s.panRate * t));
    return M_SQRT2 * (o == 0 ? std::cos(a) : std::sin(a));
}

// frequencies of the combs at t = 0, Hz
static inline std::vector<double> notes(const Settings& s)
{
    std::vector<double> f;
    if (s.tune == 1)
        f.push_back(PadifierLaw::noteHz(s.note));
    else if (s.tune == 2)
        for (int i = 0; i < kChords[s.chord].count; ++i)
            f.push_back(PadifierLaw::noteHz(s.note + kChords[s.chord].steps[i]));
    return f;
}

// ------------------------------------------------------------------------------------------------

// signals of the streams, single precision (they are noise; computations in double)
using Signal = std::vector<float>;

// SplitMix64 (Steele, Lea, Flood 2014): portable, the same sequence everywhere
struct Random {
    uint64_t x;
    explicit Random(const uint64_t s) : x(s) {}
    uint64_t next()
    {
        uint64_t z = (x += 0x9E3779B97F4A7C15ull);
        z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ull;
        z = (z ^ (z >> 27)) * 0x94D049BB133111EBull;
        return z ^ (z >> 31);
    }
    // uniform in (0, 1]
    double uniform() { return (static_cast<double>(next() >> 11) + 1.0) * (1.0 / 9007199254740992.0); }
};

static inline int nextPowerOf2(const int n)
{
    int p = 64;   // pffft: real transforms of at least 32 points
    while (p < n)
        p *= 2;
    return p;
}

// pffft buffers and setup of one size, freed on exit
struct Fft {
    int n;
    PFFFT_Setup* setup;
    float* buf;
    float* work;
    explicit Fft(const int size)
        : n(size), setup(pffft_new_setup(size, PFFFT_REAL)),
          buf(static_cast<float*>(pffft_aligned_malloc(sizeof(float) * size))),
          work(static_cast<float*>(pffft_aligned_malloc(sizeof(float) * size))) {}
    ~Fft()
    {
        pffft_aligned_free(work);
        pffft_aligned_free(buf);
        pffft_destroy_setup(setup);
    }
    Fft(const Fft&) = delete;
    Fft& operator=(const Fft&) = delete;
    // ordered layout: [DC, Nyquist, re1, im1, re2, im2, ...]
    void forward() { pffft_transform_ordered(setup, buf, buf, work, PFFFT_FORWARD); }
    void backward() { pffft_transform_ordered(setup, buf, buf, work, PFFFT_BACKWARD); }
};

// 1. source: n samples of unit power for stream k, the first `lead` before t = 0
static inline Signal source(const Settings& s, const int k, const int n, const int lead)
{
    Signal w(static_cast<size_t>(n), 0.0);
    Random rng(static_cast<uint64_t>(s.seed) * 0x100000001B3ull + static_cast<uint64_t>(k) + 1u);
    if (s.density >= kDensitySmooth)
    {
        for (int i = 0; i < n; i += 2)
        {
            const double r = std::sqrt(-2.0 * std::log(rng.uniform())), a = 2.0 * M_PI * rng.uniform();
            w[i] = static_cast<float>(r * std::cos(a));
            if (i + 1 < n)
                w[i + 1] = static_cast<float>(r * std::sin(a));
        }
        return w;
    }
    if (s.lfoDensity != 0.0)
    {
        // velvet noise, cells of fs / density(t) samples (power 1 in each)
        for (double start = 0.0; start < n;)
        {
            const double td = s.fs / densityAt(s, (start - lead) / s.fs);
            const long pos = static_cast<long>(start + rng.uniform() * td * (1.0 - 1e-12));
            const double sign = rng.uniform() < 0.5 ? -1.0 : 1.0;
            if (pos < n)
                w[static_cast<size_t>(pos)] = static_cast<float>(sign * std::sqrt(td));
            start += td;
        }
        return w;
    }
    // velvet noise: one impulse per cell of td samples
    const double td = s.fs / s.density, amp = std::sqrt(td);
    for (long j = 0;; ++j)
    {
        const double start = j * td;
        if (start >= n)
            break;
        const long pos = static_cast<long>(start + rng.uniform() * td * (1.0 - 1e-12));
        const double sign = rng.uniform() < 0.5 ? -1.0 : 1.0;
        if (pos < n)
            w[static_cast<size_t>(pos)] = static_cast<float>(sign * amp);
    }
    return w;
}

// Tables shared by the streams (they depend on the settings only)
struct Tables {
    int n = 0, lead = 0;              // samples of the response, of the lead-in of the combs
    int nf = 0;                       // FFT size of the colour
    std::vector<float> colourGain;    // per bin of nf
    std::vector<double> pitch;        // LFO factor of the frequency of the combs, per sample
    std::vector<double> ring;         // ln(1000) / (fs T60) per block of 16 samples (LFO resonance)
    int W = 0, hop = 0, frames = 0;   // short-time transform
    std::vector<double> window;       // sqrt of the periodic Hann window
    std::vector<float> spectral;      // gains, frames x (W / 2 + 1)
};

static inline Tables makeTables(const Settings& s)
{
    Tables t;
    t.n = lengthSamples(s);
    t.lead = s.tune > 0
        ? static_cast<int>(std::ceil(std::fmin(PadifierLaw::ringSeconds(static_cast<float>(
              std::fmin(s.resonance + s.lfoResonance, 100.0))), 5.0) * s.fs))
        : 0;
    const int total = t.n + t.lead;
    if (s.colour != 0.0)
    {
        t.nf = nextPowerOf2(total);
        t.colourGain.resize(static_cast<size_t>(t.nf / 2 + 1));
        const double df = s.fs / t.nf, e = s.colour / kDbPerOctave;
        for (int k = 0; k <= t.nf / 2; ++k)
            t.colourGain[k] = k == 0 ? 0.0f : static_cast<float>(std::exp(e * std::log(std::fmax(k * df, 20.0) / 1000.0)));
    }
    if (s.tune > 0 && s.lfoPitch != 0.0)
    {
        t.pitch.resize(static_cast<size_t>(total));
        for (int i = 0; i < total; ++i)
            t.pitch[i] = std::exp2(s.lfoPitch * lfo(s, (i - t.lead) / s.fs, kLfoPitch) / 12.0);
    }
    if (s.tune > 0 && s.lfoResonance != 0.0)
    {
        t.ring.resize(static_cast<size_t>((total + 15) / 16));
        for (size_t b = 0; b < t.ring.size(); ++b)
            t.ring[b] = 6.907755278982137 / (s.fs * ringAt(s, (static_cast<double>(16 * b) - t.lead) / s.fs));
    }
    if (spectralEnvelope(s))
    {
        t.W = std::max(256, nextPowerOf2(static_cast<int>(2048.0 * s.fs / 48000.0) - 1));
        t.hop = t.W / 4;
        t.frames = (t.n + t.W + t.hop - 1) / t.hop;
        t.window.resize(static_cast<size_t>(t.W));
        for (int i = 0; i < t.W; ++i)
            t.window[i] = std::sqrt(0.5 - 0.5 * std::cos(2.0 * M_PI * i / t.W));
        const int bins = t.W / 2 + 1;
        // per bin: peak time, start of the fall, slopes (log of the gain per s) of the extra loss and
        // of the fall, log of the frequency for the tone
        std::vector<double> ta(static_cast<size_t>(bins)), tf(static_cast<size_t>(bins)), extra(static_cast<size_t>(bins)),
            fall(static_cast<size_t>(bins)), lnf(static_cast<size_t>(bins)), height(static_cast<size_t>(bins)),
            octaves(static_cast<size_t>(bins)), bell(static_cast<size_t>(bins));
        const double L = s.length, ln10_20 = std::log(10.0) / 20.0;
        for (int k = 0; k < bins; ++k)
        {
            const double f = k * s.fs / t.W;
            ta[k] = peakTime(s, f);
            tf[k] = fallStart(s, ta[k]);
            extra[k] = L - ta[k] > 0.0 ? dampingDb(s, f) * ln10_20 / (L - ta[k]) : 0.0;
            fall[k] = L - tf[k] > 0.0 ? kFloorDb * ln10_20 / (L - tf[k]) : 0.0;
            lnf[k] = std::log(std::fmax(f, 20.0) / 1000.0);
            height[k] = s.image ? imageHeight(s, f) : 0.0;
            octaves[k] = shepardOctaves(f);
            bell[k] = shepardBell(octaves[k]);
        }
        const ShepardBands sb = shepardBands(s);
        t.spectral.resize(static_cast<size_t>(t.frames) * bins);
        for (int j = 0; j < t.frames; ++j)
        {
            const double tc = (-t.W + j * t.hop + 0.5 * t.W) / s.fs;
            const double tone = s.lfoTone != 0.0 ? s.lfoTone * lfo(s, tc, kLfoTone) / kDbPerOctave : 0.0;
            const bool swept = s.lfoLowCut != 0.0 || s.lfoHighCut != 0.0;
            double fl = 0.0, fh = 0.0;
            if (swept)
                sweptCutoffs(s, tc, fl, fh);
            float* const g = &t.spectral[static_cast<size_t>(j) * bins];
            for (int k = 0; k < bins; ++k)
            {
                double v;
                if (tc < 0.0 || tc >= L)
                    v = 0.0;
                else if (tc < ta[k])
                {
                    const double r = std::sin(0.5 * M_PI * tc / ta[k]);
                    v = r * r;
                }
                else
                    v = std::exp(extra[k] * (tc - ta[k]) + (tc > tf[k] ? fall[k] * (tc - tf[k]) : 0.0));
                if (tone != 0.0)
                    v *= std::exp(tone * lnf[k]);
                if (swept && v != 0.0)
                    v *= butterworthGain(k * s.fs / t.W, fl, fh);
                if (s.image && v != 0.0)
                    v *= imageGainAt(s, height[k], tc);
                if (s.shepard != 0.0 && v != 0.0)
                    v *= shepardGainAt(s, sb, octaves[k], bell[k], tc);
                g[k] = static_cast<float>(v);
            }
        }
    }
    return t;
}

// 2. colour, in place
static inline void colour(const Tables& t, Signal& w)
{
    if (t.nf == 0)
        return;
    const int n = static_cast<int>(w.size()), nf = t.nf;
    Fft fft(nf);
    for (int i = 0; i < nf; ++i)
        fft.buf[i] = i < n ? static_cast<float>(w[i]) : 0.0f;
    fft.forward();
    fft.buf[0] = 0.0f;
    fft.buf[1] *= t.colourGain[nf / 2];
    for (int k = 1; k < nf / 2; ++k)
    {
        fft.buf[2 * k] *= t.colourGain[k];
        fft.buf[2 * k + 1] *= t.colourGain[k];
    }
    fft.backward();
    const double scale = 1.0 / nf;
    for (int i = 0; i < n; ++i)
        w[i] = static_cast<float>(fft.buf[i] * scale);
}

// a comb: delay line of a power of two, read with linear interpolation
struct CombLine {
    std::vector<double> ring;
    long mask = 0;
    explicit CombLine(const double dmax)
    {
        const int size = nextPowerOf2(static_cast<int>(dmax) + 4);
        ring.assign(static_cast<size_t>(size), 0.0);
        mask = size - 1;
    }
    // v = in + g x(i - d) stored at i; returns g x(i - d) (the resonance)
    double step(const long i, const double d, const double g, const double in)
    {
        const double pos = i - d;
        const long p0 = static_cast<long>(std::floor(pos));
        const double a = pos - p0;
        const double r = g * ((1.0 - a) * ring[static_cast<size_t>(p0 & mask)] + a * ring[static_cast<size_t>((p0 + 1) & mask)]);
        ring[static_cast<size_t>(i & mask)] = in + r;
        return r;
    }
};

// 3. comb of note f with Shepard: y += x + sqrt(1 - d) r_fixed + sqrt(d) (w_0 r_0 + w_1 r_1), the
// two gliding combs an octave apart (r: resonances); feedback and delays updated every 16 samples
static inline void glidingComb(const Settings& s, const Tables& t, const Signal& x, const double f, Signal& y)
{
    const int n = static_cast<int>(x.size());
    const double c = 6.907755278982137 / (s.fs * PadifierLaw::ringSeconds(static_cast<float>(s.resonance)));   // ln(1000)
    const bool lfoOn = !t.pitch.empty(), ringOn = !t.ring.empty();
    const double d0 = s.fs / f, vib = std::exp2(s.lfoPitch / 12.0);
    const double wFixed = std::sqrt(1.0 - s.shepard), wGlide = std::sqrt(s.shepard);
    CombLine fixed(wFixed > 0.0 ? d0 * vib + 4.0 : 1.0);
    CombLine glide[2] = { CombLine(2.0 * d0 * vib + 4.0), CombLine(2.0 * d0 * vib + 4.0) };
    double oct[2], w[2], dg[2], gg[2], df = d0, gf = 0.0;
    for (int j = 0; j < 2; ++j)
        oct[j] = shepardCombOctave(s, j, -t.lead / s.fs);
    for (int i = 0; i < n; ++i)
    {
        if ((i & 15) == 0)
        {
            const double tt = (i - t.lead) / s.fs, pitch = lfoOn ? t.pitch[i] : 1.0;
            const double loss = ringOn ? t.ring[static_cast<size_t>(i >> 4)] : c;
            df = d0 / pitch;
            gf = std::exp(-loss * df);
            const double power = gf * gf / (1.0 - gf * gf);   // of the resonance, white input
            for (int j = 0; j < 2; ++j)
            {
                const double o = shepardCombOctave(s, j, tt);
                if (std::fabs(o - oct[j]) > 1.0)
                    std::fill(glide[j].ring.begin(), glide[j].ring.end(), 0.0);   // jumped back, at weight 0
                oct[j] = o;
                dg[j] = df * std::exp2(-o);
                gg[j] = std::exp(-loss * dg[j]);
                w[j] = shepardCombWeight(o);
            }
            const int high = oct[0] > oct[1] ? 0 : 1;
            const double rho = gg[high] / std::sqrt(1.0 + gg[high] * gg[high]);
            const double pair = wGlide / std::sqrt(1.0 + 2.0 * rho * w[0] * w[1]);
            for (int j = 0; j < 2; ++j)
                w[j] *= pair * std::sqrt(power * (1.0 - gg[j] * gg[j]) / (gg[j] * gg[j]));
        }
        double out = x[i];
        if (wFixed > 0.0)
            out += wFixed * fixed.step(i, df, gf, x[i]);
        for (int j = 0; j < 2; ++j)
            out += w[j] * glide[j].step(i, dg[j], gg[j], x[i]);
        y[i] += static_cast<float>(out);
    }
}

// 3. combs over the whole signal (lead-in samples before t = 0 included)
static inline Signal combs(const Settings& s, const Tables& t, const Signal& x)
{
    const std::vector<double> f0 = notes(s);
    const int n = static_cast<int>(x.size());
    const double c = 6.907755278982137 / (s.fs * PadifierLaw::ringSeconds(static_cast<float>(s.resonance)));   // ln(1000)
    const bool lfoOn = !t.pitch.empty(), ringOn = !t.ring.empty();
    Signal y(static_cast<size_t>(n), 0.0);
    for (const double f : f0)
    {
        if (s.shepard != 0.0)
        {
            glidingComb(s, t, x, f, y);
            continue;
        }
        const double d0 = s.fs / f;
        const double dmax = d0 * std::exp2(s.lfoPitch / 12.0) + 4.0;
        const int size = nextPowerOf2(static_cast<int>(dmax) + 4), mask = size - 1;
        std::vector<double> ring(static_cast<size_t>(size), 0.0);
        double d = d0, g = std::exp(-(ringOn ? t.ring[0] : c) * d0);   // feedback: 10^(-3 d / (fs T60))
        for (int i = 0; i < n; ++i)
        {
            if (lfoOn)
                d = d0 / t.pitch[i];
            if ((lfoOn || ringOn) && (i & 15) == 0)
                g = std::exp(-(ringOn ? t.ring[static_cast<size_t>(i >> 4)] : c) * d);   // updated every 16 samples
            const double pos = i - d;
            const long p0 = static_cast<long>(std::floor(pos));
            const double a = pos - p0;
            const double past = (1.0 - a) * ring[static_cast<size_t>(p0 & mask)] + a * ring[static_cast<size_t>((p0 + 1) & mask)];
            const double v = x[i] + g * past;
            ring[static_cast<size_t>(i & mask)] = v;
            y[i] += static_cast<float>(v);
        }
    }
    return y;
}

// 4. envelope by short-time Fourier transform with the gains of the tables, in place
static inline void spectralShape(const Tables& t, Signal& x)
{
    const int n = static_cast<int>(x.size()), W = t.W, bins = W / 2 + 1;
    const double norm = 1.0 / (2.0 * W);   // Hann (analysis x synthesis) summed at hop W/4: 2
    Signal y(static_cast<size_t>(n), 0.0);
    Fft fft(W);
    for (int j = 0; j < t.frames; ++j)
    {
        const int start = -W + j * t.hop;
        bool any = false;
        for (int i = 0; i < W; ++i)
        {
            const int k = start + i;
            const double v = k >= 0 && k < n ? x[k] * t.window[i] : 0.0;
            fft.buf[i] = static_cast<float>(v);
            any = any || v != 0.0;
        }
        const float* const g = &t.spectral[static_cast<size_t>(j) * bins];
        if (!any)
            continue;
        fft.forward();
        fft.buf[0] *= g[0];
        fft.buf[1] *= g[W / 2];
        for (int k = 1; k < W / 2; ++k)
        {
            fft.buf[2 * k] *= g[k];
            fft.buf[2 * k + 1] *= g[k];
        }
        fft.backward();
        for (int i = 0; i < W; ++i)
        {
            const int k = start + i;
            if (k >= 0 && k < n)
                y[k] += static_cast<float>(fft.buf[i] * t.window[i] * norm);
        }
    }
    x.swap(y);
}

// one stream, steps 1 to 5 (unit energy)
static inline Signal stream(const Settings& s, const Tables& t, const int k)
{
    const int n = t.n;
    Signal w = source(s, k, n + t.lead, t.lead);
    colour(t, w);
    if (s.tune > 0)
    {
        Signal y = combs(s, t, w);
        w.assign(y.begin() + t.lead, y.end());
    }
    const bool spectral = spectralEnvelope(s);
    if (spectral)
        spectralShape(t, w);
    double energy = 0.0;
    for (int i = 0; i < n; ++i)
    {
        const double tt = i / s.fs;
        w[i] = static_cast<float>(w[i] * (spectral ? endFade(s, tt) : envelope(s, tt)));
        energy += static_cast<double>(w[i]) * w[i];
    }
    const double g = energy > 0.0 ? 1.0 / std::sqrt(energy) : 0.0;
    for (float& v : w)
        v = static_cast<float>(v * g);
    return w;
}

// The responses: h[i][o] from input i to output o; h[1][0] and h[0][1] empty without Cross.
struct Response {
    int length = 0;
    bool cross = false;
    std::vector<float> h[2][2];
};

static inline Response generate(const Settings& s)
{
    Response r;
    r.length = lengthSamples(s);
    r.cross = s.cross > 0.0;
    const Tables t = makeTables(s);
    const double direct = std::cos(0.25 * M_PI * s.cross), cross = std::sin(0.25 * M_PI * s.cross);
    // the streams are independent: one thread each (outside the audio thread; same result)
    const int count = r.cross ? 4 : 2;
    Signal streams[4];
    std::thread threads[4];
    for (int k = 0; k < count; ++k)
        threads[k] = std::thread([&s, &t, &streams, k] { streams[k] = stream(s, t, k); });
    for (int k = 0; k < count; ++k)
        threads[k].join();
    for (int o = 0; o < 2; ++o)
    {
        const Signal& d = streams[o];
        const Signal& c = streams[2 + o];   // from the other input
        std::vector<float>& hd = r.h[o][o];
        std::vector<float>& hc = r.h[1 - o][o];
        hd.resize(static_cast<size_t>(r.length));
        if (r.cross)
            hc.resize(static_cast<size_t>(r.length));
        for (int i = 0; i < r.length; ++i)
        {
            const double p = panGain(s, o, i / s.fs);
            hd[i] = static_cast<float>(d[i] * direct * p);
            if (r.cross)
                hc[i] = static_cast<float>(c[i] * cross * p);
        }
        if (s.reverse)
        {
            std::reverse(hd.begin(), hd.end());
            std::reverse(hc.begin(), hc.end());
        }
    }
    return r;
}

}   // namespace PadifierIR

#endif
