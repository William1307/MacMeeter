// SPDX-License-Identifier: GPL-3.0-or-later
// Engine tests. No dependencies: `cmake -S engine -B build/engine && cmake --build build/engine
// && ctest --test-dir build/engine --output-on-failure`. Runs on macOS and Linux.
#include <cmath>
#include <cstdio>
#include <functional>
#include <random>
#include <thread>
#include <string>
#include <vector>

#include "MacMeeterEngine.h"
#include "drift_reader.hpp"
#include "dsp.hpp"
#include "engine_core.hpp"
#include "mixer.hpp"
#include "ring_buffer.hpp"
#include "testing.hpp"

namespace {

constexpr double kSr = 48000.0;

std::vector<float> sine(double freq, int frames, float amp = 0.5f, double sr = kSr, double phase0 = 0) {
    std::vector<float> v(size_t(frames) * 2);
    for (int i = 0; i < frames; ++i) {
        const float x = amp * float(std::sin(phase0 + 2.0 * M_PI * freq * i / sr));
        v[size_t(2 * i)] = x;
        v[size_t(2 * i + 1)] = x;
    }
    return v;
}

double rms(const float* stereo, int frames, int channel = 0) {
    double acc = 0;
    for (int i = 0; i < frames; ++i) acc += double(stereo[2 * i + channel]) * stereo[2 * i + channel];
    return std::sqrt(acc / frames);
}

double peak(const std::vector<float>& v) {
    double p = 0;
    for (float x : v) p = std::max(p, double(std::fabs(x)));
    return p;
}

// Runs the mixer long enough for ramps to settle and returns bus A / bus B.
void runMixer(mm::Mixer& m, std::vector<float> in[3], int frames, std::vector<float>& a, std::vector<float>& b) {
    a.assign(size_t(frames) * 2, 0.0f);
    b.assign(size_t(frames) * 2, 0.0f);
    float* strips[3];
    for (int s = 0; s < 3; ++s) strips[s] = in[s].empty() ? nullptr : in[s].data();
    m.process(strips, frames, a.data(), b.data());
}

// ---------------------------------------------------------------- dsp ----

TEST(db_conversion) {
    CHECK_NEAR(mm::dbToGain(0), 1.0, 1e-6);
    CHECK_NEAR(mm::dbToGain(-6.0206f), 0.5, 1e-4);
    CHECK_NEAR(mm::dbToGain(12), 3.981, 1e-3);
    CHECK(mm::dbToGain(-60) == 0.0f);
    CHECK_NEAR(mm::gainToDb(0.5f), -6.0206, 1e-3);
}

TEST(eq_flat_is_identity_and_boosts_bass) {
    mm::ThreeBandEq eq;
    eq.prepare(kSr);
    auto x = sine(60, 48000);
    auto y = x;
    eq.process(y.data(), 48000, 0, 0, 0);
    CHECK(y == x);

    eq.process(y.data(), 48000, 12, 0, 0);
    // Steady state of the second half: low shelf at 120 Hz gives ~+11 dB at 60 Hz.
    const double gainDb = 20 * std::log10(rms(y.data() + 48000, 24000) / rms(x.data() + 48000, 24000));
    CHECK(gainDb > 9.0 && gainDb < 12.5);

    // A 5 kHz tone is barely touched by the bass shelf.
    mm::ThreeBandEq eq2;
    eq2.prepare(kSr);
    auto hi = sine(5000, 48000);
    auto hy = hi;
    eq2.process(hy.data(), 48000, 12, 0, 0);
    const double hiDb = 20 * std::log10(rms(hy.data() + 48000, 24000) / rms(hi.data() + 48000, 24000));
    CHECK(std::fabs(hiDb) < 0.5);
}

TEST(audibility_compresses_loud_and_gates_quiet) {
    mm::Audibility a;
    a.prepare(kSr);
    auto loud = sine(300, 48000, 0.9f);
    auto quiet = sine(300, 96000, 0.0001f);  // -80 dBFS, 2 s
    auto l2 = loud, q2 = quiet;
    a.process(l2.data(), 48000, 10.0f);
    mm::Audibility b;
    b.prepare(kSr);
    b.process(q2.data(), 96000, 10.0f);
    const double inDb = 20 * std::log10(rms(loud.data() + 24000, 24000));
    const double outDb = 20 * std::log10(rms(l2.data() + 24000, 24000));
    CHECK(outDb < inDb);                                   // loud peaks are pulled down
    CHECK(rms(q2.data() + 2 * 72000, 24000) < 1e-6);      // quiet noise is gated (after release)

    // Knob at 0 is a bypass.
    mm::Audibility c;
    c.prepare(kSr);
    auto x = loud;
    c.process(x.data(), 48000, 0.0f);
    CHECK(x == loud);
}

// --------------------------------------------------------------- ring ----

TEST(ring_wraps_and_limits) {
    mm::StereoRing r;
    r.allocate(100);  // rounds to 128
    CHECK(r.capacity() == 128);
    std::vector<float> in(200 * 2), out(200 * 2);
    for (size_t i = 0; i < in.size(); ++i) in[i] = float(i);
    CHECK(r.write(in.data(), 100) == 100);
    CHECK(r.read(out.data(), 60) == 60);
    CHECK(out[119] == 119.0f);
    CHECK(r.write(in.data() + 200, 100) == 88);  // only 88 free
    CHECK(r.available() == 128);
    CHECK(r.read(out.data(), 128) == 128);
    CHECK(out[0] == 120.0f);                      // frame 60 of the first write
    CHECK(out[2 * 40] == 200.0f);                 // then the second write, across the wrap
    CHECK(r.read(out.data(), 1) == 0);
}

TEST(ring_two_threads_keep_order) {
    // Real producer and consumer threads: every frame must arrive once, in order.
    mm::StereoRing r;
    r.allocate(1024);
    constexpr int kTotal = 2000000;
    std::thread producer([&] {
        std::vector<float> buf(2 * 97);
        int next = 0;
        while (next < kTotal) {
            const int n = std::min(97, kTotal - next);
            for (int i = 0; i < n; ++i) buf[size_t(2 * i)] = buf[size_t(2 * i + 1)] = float(next + i);
            next += int(r.write(buf.data(), size_t(n)));
        }
    });
    std::vector<float> buf(2 * 61);
    int expect = 0;
    bool ordered = true;
    while (expect < kTotal) {
        const int n = int(r.read(buf.data(), 61));
        for (int i = 0; i < n; ++i) ordered &= buf[size_t(2 * i)] == float(expect + i) && buf[size_t(2 * i + 1)] == float(expect + i);
        expect += n;
    }
    producer.join();
    CHECK(ordered);
}

// ------------------------------------------------------- drift reader ----

TEST(drift_reader_unity_ratio_passes_signal) {
    mm::StereoRing r;
    r.allocate(8192);
    mm::DriftReader rd;
    rd.prepare(&r, 1.0, 512, 4096);
    auto x = sine(1000, 48000);
    std::vector<float> y(x.size());
    for (int pos = 0; pos + 256 <= 48000; pos += 256) {
        r.write(x.data() + 2 * pos, 256);
        rd.read(y.data() + 2 * pos, 256);
    }
    CHECK(rd.underruns() == 0);
    CHECK_NEAR(rms(y.data() + 2 * 24000, 20000), rms(x.data() + 2 * 24000, 20000), 0.01);
}

// Simulates two free-running clocks: producer at rateP, consumer at rateC, each with
// its own block size, for `seconds`. The reader is told baseRatio (the nominal rates;
// default: the true ratio), so with a nominal ratio the integral has to learn the drift.
struct DriftResult { unsigned underruns; size_t maxFill; size_t minFillAfterWarmup; double ratio; double lateFill; };

DriftResult simulateDrift(double rateP, double rateC, int blockP, int blockC, double seconds, double baseRatio = 0) {
    mm::StereoRing r;
    r.allocate(32768);
    mm::DriftReader rd;
    const size_t target = size_t(blockP + blockC * rateP / rateC + 96);
    rd.prepare(&r, baseRatio > 0 ? baseRatio : rateP / rateC, target, 8192);
    std::vector<float> pbuf(size_t(blockP) * 2, 0.25f), cbuf(size_t(blockC) * 2);
    double tP = 0, tC = 0;
    const double dtP = blockP / rateP, dtC = blockC / rateC;
    DriftResult res{0, 0, size_t(-1), 0, 0};
    double ratioSum = 0, fillSum = 0;
    long ratioCount = 0, fillCount = 0;
    while (tP < seconds || tC < seconds) {
        if (tP <= tC) { r.write(pbuf.data(), size_t(blockP)); tP += dtP; }
        else {
            rd.read(cbuf.data(), blockC);
            tC += dtC;
            if (tC > seconds / 2) { ratioSum += rd.ratio(); ++ratioCount; }
            if (tC > 2.0) {
                res.maxFill = std::max(res.maxFill, r.available());
                res.minFillAfterWarmup = std::min(res.minFillAfterWarmup, r.available());
            }
            if (tC > seconds - 30) { fillSum += rd.smoothedFill(); ++fillCount; }
        }
    }
    res.underruns = rd.underruns();
    res.ratio = ratioSum / double(std::max(ratioCount, 1L));  // mean over the second half
    res.lateFill = fillSum / double(std::max(fillCount, 1L)) / double(target);  // last 30 s, 1 = on target
    return res;
}

TEST(drift_reader_tracks_fast_and_slow_clocks) {
    // +-200 ppm is about 4x worse than typical crystal drift.
    for (double ppm : {-200.0, 0.0, 200.0}) {
        auto res = simulateDrift(48000.0 * (1 + ppm * 1e-6), 48000.0, 512, 256, 120.0);
        CHECK(res.underruns == 0);
        CHECK(res.maxFill < 3000);
        CHECK(res.minFillAfterWarmup >= 96);  // after a read: the jitter margin is never eaten
        CHECK_NEAR(res.ratio, 1 + ppm * 1e-6, 2e-4);  // 2e-4 = 0.35 cent, inaudible
    }
}

TEST(drift_reader_learns_large_drift_from_nominal_ratio) {
    // Told only the nominal ratio (1.0), the integral must learn +-1000 ppm (5x the worst
    // crystal) and bring the fill back to target, without dropouts.
    for (double ppm : {-1000.0, 1000.0}) {
        auto res = simulateDrift(48000.0 * (1 + ppm * 1e-6), 48000.0, 512, 256, 300.0, 1.0);
        CHECK_NEAR(res.underruns, 0, 0);
        CHECK_NEAR(res.lateFill, 1.0, 0.1);
        CHECK_NEAR(res.ratio, 1 + ppm * 1e-6, 2e-4);
    }
    // A producer 3000 ppm fast outruns the P term and stalls the ring repeatedly at first;
    // those restarts must not keep reopening the settling window and lock the integral out.
    auto fast = simulateDrift(48000.0 * 1.003, 48000.0, 512, 256, 300.0, 1.0);
    CHECK_NEAR(fast.underruns, 0, 0);
    CHECK_NEAR(fast.lateFill, 1.0, 0.1);
}

TEST(drift_reader_converts_sample_rates) {
    auto res = simulateDrift(44100.0, 48000.0, 512, 512, 60.0);
    CHECK(res.underruns == 0);
    CHECK_NEAR(res.ratio, 44100.0 / 48000.0, 1e-3);
    auto res2 = simulateDrift(96000.0 * 1.0001, 48000.0, 1024, 128, 60.0);
    CHECK(res2.underruns == 0);
    CHECK_NEAR(res2.ratio, 2.0002, 1e-3);
}

TEST(drift_reader_resampled_tone_keeps_pitch) {
    // 1 kHz at 44.1 kHz read out at 48 kHz must still be 1 kHz: count zero crossings.
    mm::StereoRing r;
    r.allocate(16384);
    mm::DriftReader rd;
    rd.prepare(&r, 44100.0 / 48000.0, 1200, 4096);
    auto x = sine(1000, 44100 * 3, 0.5f, 44100.0);
    std::vector<float> y(size_t(48000 * 3) * 2);
    int wp = 0;
    for (int pos = 0; pos + 480 <= 48000 * 3; pos += 480) {
        const size_t topUp = rd.primed() ? 1200 : 2400;  // reach the start cushion, then hold the target
        while (r.available() < topUp && wp + 441 <= 44100 * 3) { r.write(x.data() + 2 * wp, 441); wp += 441; }
        rd.read(y.data() + 2 * pos, 480);
    }
    int crossings = 0;
    for (int i = 48000 + 1; i < 96000; ++i)
        if ((y[size_t(2 * i - 2)] < 0) != (y[size_t(2 * i)] < 0)) ++crossings;
    CHECK(crossings >= 1996 && crossings <= 2004);  // 1000 Hz -> 2000 crossings per second
}

// -------------------------------------------------------------- mixer ----

TEST(mixer_routes_strips_to_buses) {
    mm::Mixer m;
    m.prepare(kSr, 512);
    m.setStrip(MM_STRIP_HW1, MM_STRIP_ROUTE_A, 0);  // mic only to B (Discord)
    std::vector<float> in[3] = {sine(440, 4800), {}, sine(880, 4800, 0.25f)};
    std::vector<float> a, b;
    for (int k = 0; k < 3; ++k) { auto i0 = in[0], i2 = in[2]; std::vector<float> c[3] = {i0, {}, i2}; runMixer(m, c, 4800, a, b); }
    CHECK_NEAR(rms(a.data(), 4800), rms(in[2].data(), 4800), 1e-4);            // A = virtual only
    std::vector<float> sum(in[0].size());
    for (size_t i = 0; i < sum.size(); ++i) sum[i] = in[0][i] + in[2][i];
    CHECK_NEAR(rms(b.data(), 4800), rms(sum.data(), 4800), 1e-4);              // B = mic + virtual
}

TEST(mixer_gain_mute_solo_mono_pan) {
    mm::Mixer m;
    m.prepare(kSr, 512);
    auto x = sine(440, 4800);
    std::vector<float> a, b;
    auto run = [&](int strip) {
        for (int k = 0; k < 3; ++k) {
            std::vector<float> in[3];
            in[strip] = x;
            runMixer(m, in, 4800, a, b);
        }
    };

    m.setStrip(0, MM_STRIP_GAIN_DB, -6.0206f);
    run(0);
    CHECK_NEAR(rms(a.data(), 4800), rms(x.data(), 4800) * 0.5, 1e-4);
    m.setStrip(0, MM_STRIP_GAIN_DB, 99);                 // clamped to +12
    CHECK(m.strip(0, MM_STRIP_GAIN_DB) == 12.0f);
    m.setStrip(0, MM_STRIP_GAIN_DB, 0);

    m.setStrip(0, MM_STRIP_MUTE, 1);
    run(0);
    CHECK(peak(a) == 0.0 && peak(b) == 0.0);
    m.setStrip(0, MM_STRIP_MUTE, 0);

    m.setStrip(1, MM_STRIP_SOLO, 1);                    // soloing strip 2 silences strip 1
    run(0);
    CHECK(peak(a) == 0.0);
    m.setStrip(1, MM_STRIP_SOLO, 0);

    m.setStrip(0, MM_STRIP_PAN, 0.5f);                   // hard right
    run(0);
    CHECK(rms(a.data(), 4800, 0) == 0.0);
    CHECK_NEAR(rms(a.data(), 4800, 1), rms(x.data(), 4800), 1e-4);
    m.setStrip(0, MM_STRIP_MONO, 1);                     // mono before pan: still right only
    run(0);
    CHECK(rms(a.data(), 4800, 0) == 0.0);
    m.setStrip(0, MM_STRIP_PAN, 0);
    m.setStrip(0, MM_STRIP_MONO, 0);

    m.setBus(MM_BUS_A, MM_BUS_MUTE, 1);
    m.setBus(MM_BUS_B, MM_BUS_GAIN_DB, -6.0206f);
    run(0);
    CHECK(peak(a) == 0.0);
    CHECK_NEAR(rms(b.data(), 4800), rms(x.data(), 4800) * 0.5, 1e-4);
}

TEST(mixer_meters_report_peak) {
    mm::Mixer m;
    m.prepare(kSr, 512);
    std::vector<float> in[3] = {sine(440, 4800, 0.5f), {}, {}};
    std::vector<float> a, b;
    runMixer(m, in, 4800, a, b);
    float l, r;
    m.stripMeter(0, l, r);
    CHECK_NEAR(l, 0.5, 0.01);
    m.stripMeter(0, l, r);  // reading resets
    CHECK(l == 0.0f);
    m.busMeter(MM_BUS_A, l, r);
    CHECK(l > 0.4f);
}

TEST(mixer_fader_moves_do_not_click) {
    mm::Mixer m;
    m.prepare(kSr, 512);
    std::vector<float> dc(512 * 2, 0.5f);
    std::vector<float> a, b;
    { std::vector<float> in[3] = {dc, {}, {}}; runMixer(m, in, 512, a, b); }
    { std::vector<float> in[3] = {dc, {}, {}}; runMixer(m, in, 512, a, b); }
    m.setStrip(0, MM_STRIP_GAIN_DB, -60);
    std::vector<float> in[3] = {dc, {}, {}};
    runMixer(m, in, 512, a, b);
    double maxStep = 0;
    for (int i = 1; i < 512; ++i) maxStep = std::max(maxStep, double(std::fabs(a[size_t(2 * i)] - a[size_t(2 * i - 2)])));
    CHECK(maxStep < 0.01);  // ramp spreads the 0.5 drop over the block
}

// --------------------------------------------------------- engine core ----

TEST(engine_core_routes_through_rings) {
    // HW1 on a USB mic at 44.1 kHz, master = A1 at 48 kHz, B1 on the virtual device.
    mm::EngineCore core;
    std::array<mm::PortConfig, MM_NUM_STRIPS> in{};
    std::array<mm::PortConfig, MM_NUM_OUTPUTS> out{};
    in[0] = {true, false, 44100.0, 512};
    out[MM_OUT_A1] = {true, true, 48000.0, 256};
    out[MM_OUT_B1] = {true, false, 48000.0 * 1.00005, 512};
    core.configure(48000.0, 256, in, out);
    core.mixer().setStrip(0, MM_STRIP_ROUTE_A, 0);  // mic -> B only

    std::vector<float> mic(512 * 2, 0.3f), b1(512 * 2);
    double tMic = 0, tMaster = 0, tB = 0;
    double aPeak = 0, bLevel = 0;
    const float* noDirect[MM_NUM_STRIPS] = {nullptr, nullptr, nullptr};
    while (tMaster < 20.0) {
        const double next = std::min({tMic, tMaster, tB});
        if (next == tMic) { core.pushInput(0, mic.data(), 512); tMic += 512 / 44100.0; }
        else if (next == tMaster) {
            core.renderMaster(256, noDirect);
            if (tMaster > 1.0) for (int i = 0; i < 512; ++i) aPeak = std::max(aPeak, double(std::fabs(core.bus(MM_BUS_A)[i])));
            tMaster += 256 / 48000.0;
        } else {
            core.pullOutput(MM_OUT_B1, b1.data(), 512);
            if (tB > 1.0) bLevel = b1[100];
            tB += 512 / (48000.0 * 1.00005);
        }
    }
    CHECK(aPeak == 0.0);              // mic not on A
    CHECK_NEAR(bLevel, 0.3, 0.01);    // mic arrives on B1 through two drift readers
    CHECK(core.underruns() == 0);
}

TEST(engine_core_survives_device_startup) {
    // The reported setup: clock = Bluetooth speaker on A1 (44.1 kHz), HW1 = built-in mic
    // (48 kHz, own clock), virtual input and B1 on their own 44.1 kHz devices, 512 frames.
    // The backend starts the other devices first and the clock last; Bluetooth takes a
    // while to start, then runs its first three cycles back to back and the fourth late.
    // Swept over the clock's phase against the other devices.
    const double T = 512 / 44100.0;
    const double rMic = 48000.0 * (1 + 40e-6), rVirt = 44100.0 * (1 - 30e-6), rB1 = 44100.0 * (1 + 20e-6);
    unsigned underruns = 0;
    long gapFrames = 0;
    for (int phase = 0; phase < 8; ++phase) {
        mm::EngineCore core;
        std::array<mm::PortConfig, MM_NUM_STRIPS> in{};
        std::array<mm::PortConfig, MM_NUM_OUTPUTS> out{};
        in[MM_STRIP_HW1] = {true, false, 48000.0, 512};
        in[MM_STRIP_VIRTUAL] = {true, false, 44100.0, 512};
        out[MM_OUT_A1] = {true, true, 44100.0, 512};
        out[MM_OUT_B1] = {true, false, 44100.0, 512};
        core.configure(44100.0, 512, in, out);

        const double start = 0.3 + phase * T / 8;
        auto clockTime = [&](long n) { return n < 3 ? start : n == 3 ? start + 3.9 * T : start + double(n) * T; };
        std::vector<float> src(512 * 2, 0.25f), b1(512 * 2);
        const float* noDirect[MM_NUM_STRIPS] = {nullptr, nullptr, nullptr};
        double tMic = 0, tVirt = 0.004, tB1 = 0.008;
        long n = 0;
        bool audible = false;
        while (clockTime(n) < 60.0) {
            const double tM = clockTime(n);
            const double next = std::min({tMic, tVirt, tB1, tM});
            if (next == tMic) { core.pushInput(MM_STRIP_HW1, src.data(), 512); tMic += 512 / rMic; }
            else if (next == tVirt) { core.pushInput(MM_STRIP_VIRTUAL, src.data(), 512); tVirt += 512 / rVirt; }
            else if (next == tM) { core.renderMaster(512, noDirect); ++n; }
            else {
                core.pullOutput(MM_OUT_B1, b1.data(), 512);
                tB1 += 512 / rB1;
                // B1 carries mic + virtual (0.5). Once it has started, any near-silent frame is a gap.
                for (int i = 0; i < 512; ++i) {
                    if (b1[size_t(2 * i)] > 0.4f) audible = true;
                    else if (audible && b1[size_t(2 * i)] < 0.1f) ++gapFrames;
                }
            }
        }
        underruns += core.underruns();
    }
    CHECK_NEAR(underruns, 0, 0);  // prints the count on failure
    CHECK_NEAR(gapFrames, 0, 0);
}

TEST(rate_watch_waits_for_nominal_rate) {
    // Nominal callbacks: settled after the first 0.4 s block.
    mm::RateWatch w;
    w.reset(44100);
    double t = 0;
    for (; t < 0.35; t += 512 / 44100.0) w.tick(t, 512);
    CHECK(!w.settled());
    for (; t < 0.45; t += 512 / 44100.0) w.tick(t, 512);
    CHECK(w.settled());
    // 8.8 % fast (the HAL's 48 kHz timing on a 44.1 kHz device), or 2 % fast: not before
    // the 3 s give-up.
    for (double fast : {1.088, 1.02}) {
        w.reset(44100);
        for (t = 0; t < 2.9; t += 512 / (44100.0 * fast)) w.tick(t, 512);
        CHECK(!w.settled());
        for (; t < 3.1; t += 512 / (44100.0 * fast)) w.tick(t, 512);
        CHECK(w.settled());
    }
    // +-2 ms of callback time jitter at the nominal rate still settles in the first block.
    double worst = 0;
    for (unsigned seed = 1; seed <= 500; ++seed) {
        std::mt19937 rng(seed);
        std::uniform_real_distribution<double> jitter(-0.002, 0.002);
        w.reset(44100);
        long k = 0;
        for (; !w.settled() && k < 1000; ++k) w.tick(k * 512 / 44100.0 + jitter(rng), 512);
        worst = std::max(worst, k * 512 / 44100.0);
    }
    CHECK(worst < 0.45);
    // Unknown timing counts as settled; once settled it stays settled.
    w.reset(44100);
    w.tick(std::nan(""), 512);
    CHECK(w.settled());
    w.tick(0.0, 512);
    w.tick(1.0, 512);
    CHECK(w.settled());
}

// Callback times of a hidden virtual device after an engine start. measured: as the probe
// saw it on hardware (HAL timing at 48 kHz for 70 callbacks, then a 68.6 ms pause, 27 at
// 45 kHz, a 25.1 ms pause, then 44.1 kHz). Otherwise: 8.8 % fast for 0.55 s, 2 % fast for
// 0.4 s, then nominal, without pauses.
struct VirtualDeviceClock {
    bool measured;
    double t = 0;
    long k = 0;
    void advance() {
        ++k;
        if (measured) t += k < 70 ? 512 / 48000.0 : k == 70 ? 0.0686 : k < 98 ? 0.01137 : k == 98 ? 0.0251 : 512 / 44100.0;
        else t += 512 / (44100.0 * (t < 0.55 ? 1.088 : t < 0.95 ? 1.02 : 1.0));
    }
};

// Virtual input and B1 on two such devices, the clock (A1, 44.1 kHz) started 0.17 s after
// them. Returns the underruns; gapFrames counts silent B1 frames once B1 is audible.
unsigned runVirtualStartup(bool measured, bool passTimes, long& gapFrames) {
    mm::EngineCore core;
    std::array<mm::PortConfig, MM_NUM_STRIPS> in{};
    std::array<mm::PortConfig, MM_NUM_OUTPUTS> out{};
    in[MM_STRIP_VIRTUAL] = {true, false, 44100.0, 512};
    out[MM_OUT_A1] = {true, true, 44100.0, 512};
    out[MM_OUT_B1] = {true, false, 44100.0, 512};
    core.configure(44100.0, 512, in, out);
    std::vector<float> src(512 * 2, 0.25f), b1(512 * 2);
    const float* noDirect[MM_NUM_STRIPS] = {nullptr, nullptr, nullptr};
    VirtualDeviceClock virt{measured, 0.0}, dev{measured, 0.004};
    double tClock = 0.17;
    auto when = [&](double t) { return passTimes ? t : std::nan(""); };
    bool audible = false;
    gapFrames = 0;
    while (tClock < 20.0) {
        const double next = std::min({virt.t, dev.t, tClock});
        if (next == virt.t) {
            core.pushInput(MM_STRIP_VIRTUAL, src.data(), 512, when(virt.t));
            virt.advance();
        } else if (next == tClock) {
            core.renderMaster(512, noDirect, when(tClock));
            tClock += 512 / 44100.0;
        } else {
            core.pullOutput(MM_OUT_B1, b1.data(), 512, when(dev.t));
            dev.advance();
            for (int i = 0; i < 512; ++i) {  // B1 carries the virtual strip (0.25)
                if (b1[size_t(2 * i)] > 0.2f) audible = true;
                else if (audible && b1[size_t(2 * i)] < 0.05f) ++gapFrames;
            }
        }
    }
    return core.underruns();
}

TEST(drift_reader_starts_with_recent_audio_after_a_long_hold) {
    // A counter goes in while the reader is held for 1.5 s, far longer than the ring
    // holds. When it starts, it must play what was just written, not audio from before
    // the ring filled up.
    mm::StereoRing r;
    const size_t target = 512 + 512 + 96;
    r.allocate(std::max<size_t>(target * 8, 16384));  // as EngineCore does
    mm::DriftReader rd;
    rd.prepare(&r, 1.0, target, 4096);
    std::vector<float> block(512 * 2), out(512 * 2);
    long written = 0;
    double firstPlayed = -1, latestAtStart = 0;
    for (double t = 0; t < 2.0 && firstPlayed < 0; t += 512 / 44100.0) {
        for (int i = 0; i < 512; ++i) block[size_t(2 * i)] = block[size_t(2 * i + 1)] = float(written + i);
        r.write(block.data(), 512);  // on overflow the newest frames are dropped
        written += 512;
        rd.read(out.data(), 512, t >= 1.5);
        if (rd.primed()) {
            firstPlayed = out[2 * 511];  // the block's last frame (past the interpolator's start-up)
            latestAtStart = double(written - 1);
        }
    }
    CHECK(firstPlayed >= 0);
    CHECK_NEAR(latestAtStart - firstPlayed, 2.0 * target, 512.0 + 16);  // about the start fill behind
}

TEST(engine_core_waits_out_virtual_device_start_transient) {
    for (bool measured : {true, false}) {
        long gaps = 0;
        CHECK_NEAR(runVirtualStartup(measured, true, gaps), 0, 0);  // prints the count on failure
        CHECK_NEAR(gaps, 0, 0);
        // Without callback times the rings start inside the transient: the hardware bug.
        CHECK(runVirtualStartup(measured, false, gaps) > 0);
    }
}

}  // namespace

int main() {
    for (auto& [name, fn] : registry()) {
        const int before = g_failures;
        fn();
        std::printf("%s %s\n", g_failures == before ? "ok  " : "FAIL", name.c_str());
    }
    std::printf("%s (%zu tests, %d failed checks)\n", g_failures ? "FAILED" : "PASSED", registry().size(), g_failures);
    return g_failures ? 1 : 0;
}
