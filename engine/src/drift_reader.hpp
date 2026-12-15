// SPDX-License-Identifier: GPL-3.0-or-later
// Consumer side of a StereoRing that runs on a different clock than the producer.
//
// Two devices never tick at exactly the same speed (and may run at different
// nominal rates), so the consumer resamples by a ratio that a small PI controller
// keeps adjusting, holding the ring's fill level near a target. This is what lets
// a USB mic, built-in speakers and the virtual devices share one mix without
// clicks building up over time.
#pragma once

#include <algorithm>
#include <atomic>
#include <cmath>
#include <vector>

#include "ring_buffer.hpp"

namespace mm {

// Watches when a device's IO callbacks really happen. After every start the HAL runs the
// hidden virtual devices at the wrong rate for about a second, up to ~60 ms ahead, then
// pauses to catch up (docs/architecture.md, Clocking); a ring started in that window is
// drained by the pause. settled() turns true once the device delivered its nominal rate
// (within 1 %) over a 0.4 s block, or after 3 s at most, and then stays true. The block
// is long enough that +-2 ms of callback time jitter cannot fail it.
class RateWatch {
public:
    // Not real-time safe. Call while the device's thread is not running.
    void reset(double nominalRate) {
        rate_ = nominalRate;
        startT_ = blockT_ = NAN;
        blockFrames_ = 0;
        settled_.store(false);
    }

    // The device's IO thread, once per callback. seconds: host time of the callback;
    // NaN means the timing is unknown, which counts as settled.
    void tick(double seconds, int frames) {
        if (settled_.load(std::memory_order_relaxed)) return;
        if (std::isnan(startT_) || std::isnan(seconds)) {
            startT_ = blockT_ = seconds;
            if (std::isnan(seconds)) settled_.store(true, std::memory_order_relaxed);
            return;
        }
        blockFrames_ += frames;  // the callbacks after blockT_ delivered these over the span
        const double span = seconds - blockT_;
        if (span < kBlockSeconds && seconds - startT_ < kGiveUpSeconds) return;
        const bool nominal = std::fabs(double(blockFrames_) / span / rate_ - 1.0) < kTolerance;
        if (nominal || seconds - startT_ >= kGiveUpSeconds) settled_.store(true, std::memory_order_relaxed);
        blockT_ = seconds;
        blockFrames_ = 0;
    }

    // Any thread.
    bool settled() const { return settled_.load(std::memory_order_relaxed); }

private:
    static constexpr double kBlockSeconds = 0.4, kTolerance = 0.01, kGiveUpSeconds = 3.0;
    double rate_ = 48000, startT_ = NAN, blockT_ = NAN;
    long blockFrames_ = 0;
    std::atomic<bool> settled_{false};
};

class DriftReader {
public:
    // Not real-time safe. baseRatio = producer rate / consumer rate.
    void prepare(StereoRing* ring, double baseRatio, size_t targetFill, int maxFrames) {
        ring_ = ring;
        base_ = baseRatio;
        ratio_ = baseRatio;
        publishedRatio_.store(baseRatio);
        underruns_.store(0);
        target_ = double(std::max<size_t>(targetFill, 16));
        // Worst case input per call: maxFrames * ratio * (1 + max adjustment) + margin.
        scratch_.assign(size_t((maxFrames * (baseRatio * 1.01) + 8)) * 2, 0.0f);
        resetState();
    }

    void resetState() {
        primed_ = false;
        frac_ = 0.0;
        fillEma_ = target_;
        integ_ = 0.0;
        settleFrames_ = 0.0;
        for (auto& f : h_) f[0] = f[1] = 0.0f;
    }

    // Real-time safe. Produces exactly `frames` stereo frames into out. Until mayStart,
    // a reader that has not started yet outputs silence.
    void read(float* out, int frames, bool mayStart = true) {
        if (!primed_ && !mayStart && ring_) {
            // Held: keep only the start fill, or the ring fills up, drops the newest audio
            // and would start with audio from long ago.
            const size_t have = ring_->available(), keep = size_t(2.0 * target_);
            if (have > keep) ring_->skip(have - keep);
        }
        if (!ring_ || frames <= 0 || (!primed_ && !mayStart)) {
            std::fill(out, out + 2 * std::max(frames, 0), 0.0f);
            return;
        }
        const double fill = double(ring_->available());

        // (Re)start with twice the target: devices deliver bursts and late cycles while
        // they start, far beyond steady-state jitter, and a consumer stall (fill far above
        // target) is just as irregular. Older audio beyond that is dropped. The controller
        // then eases the extra away.
        if (!primed_ || fill > target_ * 3.0 + 64.0) {
            const double startFill = 2.0 * target_;
            if (fill < startFill) {
                std::fill(out, out + 2 * frames, 0.0f);
                return;
            }
            ring_->skip(size_t(fill - startFill));
            primed_ = true;
            fillEma_ = startFill;
            // Integral held while the P term drains the cushion (it would wind up and
            // undershoot): until the fill is near target, at most 3 P time constants.
            // An open window is never extended, or repeated stalls would lock it out.
            if (settleFrames_ <= 0) settleFrames_ = 3.0 * target_ / (base_ * kKp);
            // integ_ keeps the drift learned before an underrun or stall.
        }

        // PI controller on the smoothed fill level.
        fillEma_ += 0.02 * (double(ring_->available()) - fillEma_);
        const double err = std::clamp((fillEma_ - target_) / target_, -1.0, 1.0);
        if (settleFrames_ > 0) settleFrames_ = err < 0.25 ? 0.0 : settleFrames_ - frames;
        if (settleFrames_ <= 0)
            integ_ = std::clamp(integ_ + err * kKiPerFrame * frames, -kMaxAdjust, kMaxAdjust);
        const double adjust = std::clamp(err * kKp + integ_, -kMaxAdjust, kMaxAdjust);
        ratio_ = base_ * (1.0 + adjust);
        publishedRatio_.store(ratio_, std::memory_order_relaxed);

        // Pass 1: how many input frames will this call consume? (same arithmetic as pass 2)
        size_t need = 0;
        double p = frac_;
        for (int i = 0; i < frames; ++i) {
            p += ratio_;
            while (p >= 1.0) { p -= 1.0; ++need; }
        }
        need = std::min(need, scratch_.size() / 2);
        size_t got = ring_->read(scratch_.data(), need);
        if (got < need) {
            std::fill(scratch_.begin() + long(got * 2), scratch_.begin() + long(need * 2), 0.0f);
            underruns_.fetch_add(1, std::memory_order_relaxed);
            primed_ = false;  // wait for the target fill again
        }

        // Pass 2: 4-point Hermite interpolation between h_[1] and h_[2].
        size_t idx = 0;
        for (int i = 0; i < frames; ++i) {
            const float t = float(frac_);
            for (int c = 0; c < 2; ++c) {
                const float xm1 = h_[0][c], x0 = h_[1][c], x1 = h_[2][c], x2 = h_[3][c];
                const float c1 = 0.5f * (x1 - xm1);
                const float c2 = xm1 - 2.5f * x0 + 2.0f * x1 - 0.5f * x2;
                const float c3 = 0.5f * (x2 - xm1) + 1.5f * (x0 - x1);
                out[2 * i + c] = ((c3 * t + c2) * t + c1) * t + x0;
            }
            frac_ += ratio_;
            while (frac_ >= 1.0) {
                frac_ -= 1.0;
                h_[0][0] = h_[1][0]; h_[0][1] = h_[1][1];
                h_[1][0] = h_[2][0]; h_[1][1] = h_[2][1];
                h_[2][0] = h_[3][0]; h_[2][1] = h_[3][1];
                if (idx < need) {
                    h_[3][0] = scratch_[2 * idx];
                    h_[3][1] = scratch_[2 * idx + 1];
                    ++idx;
                } else {
                    h_[3][0] = h_[3][1] = 0.0f;
                }
            }
        }
    }

    // Safe to call from any thread.
    double ratio() const { return publishedRatio_.load(std::memory_order_relaxed); }
    double baseRatio() const { return base_; }
    unsigned underruns() const { return underruns_.load(std::memory_order_relaxed); }
    // Audio thread only.
    bool primed() const { return primed_; }
    double smoothedFill() const { return fillEma_; }
    double integral() const { return integ_; }

private:
    // Proportional gain: with fill error e (relative to target) the ratio moves by
    // kKp * e, which closes the gap with a time constant of target / (base * kKp)
    // consumer frames, about 10 s at 48 kHz. The slow integral removes the remaining
    // offset that a constant clock difference would otherwise leave (about 40 s).
    static constexpr double kKp = 0.002;
    static constexpr double kKiPerFrame = 1.0e-9;
    static constexpr double kMaxAdjust = 0.005;  // +-0.5 %; drift learned comfortably to ~+-700 ppm

    StereoRing* ring_ = nullptr;
    std::vector<float> scratch_;
    double base_ = 1.0, ratio_ = 1.0, target_ = 512.0;
    double frac_ = 0.0, fillEma_ = 0.0, integ_ = 0.0, settleFrames_ = 0.0;
    float h_[4][2] = {};
    bool primed_ = false;
    std::atomic<double> publishedRatio_{1.0};
    std::atomic<unsigned> underruns_{0};
};

}  // namespace mm
