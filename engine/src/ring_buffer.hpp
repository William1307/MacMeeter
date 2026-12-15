// SPDX-License-Identifier: GPL-3.0-or-later
// Single-producer / single-consumer lock-free ring of interleaved stereo float frames.
// The producer is one device's IO thread, the consumer is another's.
#pragma once

#include <algorithm>
#include <atomic>
#include <cstddef>
#include <cstring>
#include <vector>

namespace mm {

class StereoRing {
public:
    // Not real-time safe: call before the device threads start.
    void allocate(size_t capacityFrames) {
        size_t cap = 1;
        while (cap < capacityFrames) cap <<= 1;
        data_.assign(cap * 2, 0.0f);
        mask_ = cap - 1;
        capacity_ = cap;
        head_.store(0);
        tail_.store(0);
    }

    size_t capacity() const { return capacity_; }

    size_t available() const {
        return head_.load(std::memory_order_acquire) - tail_.load(std::memory_order_acquire);
    }

    size_t space() const { return capacity_ - available(); }

    // Producer. Writes as many frames as fit, returns the count written.
    size_t write(const float* stereo, size_t frames) {
        const size_t head = head_.load(std::memory_order_relaxed);
        const size_t tail = tail_.load(std::memory_order_acquire);
        const size_t n = std::min(frames, capacity_ - (head - tail));
        copyIn(head, stereo, n);
        head_.store(head + n, std::memory_order_release);
        return n;
    }

    // Producer. Writes n frames of silence (used to pre-fill latency).
    size_t writeSilence(size_t frames) {
        const size_t head = head_.load(std::memory_order_relaxed);
        const size_t tail = tail_.load(std::memory_order_acquire);
        const size_t n = std::min(frames, capacity_ - (head - tail));
        for (size_t i = 0; i < n; ++i) {
            const size_t idx = ((head + i) & mask_) * 2;
            data_[idx] = 0.0f;
            data_[idx + 1] = 0.0f;
        }
        head_.store(head + n, std::memory_order_release);
        return n;
    }

    // Consumer. Reads up to `frames`, returns the count read.
    size_t read(float* stereo, size_t frames) {
        const size_t tail = tail_.load(std::memory_order_relaxed);
        const size_t head = head_.load(std::memory_order_acquire);
        const size_t n = std::min(frames, head - tail);
        copyOut(tail, stereo, n);
        tail_.store(tail + n, std::memory_order_release);
        return n;
    }

    // Consumer. Drops up to `frames` of the oldest data.
    size_t skip(size_t frames) {
        const size_t tail = tail_.load(std::memory_order_relaxed);
        const size_t head = head_.load(std::memory_order_acquire);
        const size_t n = std::min(frames, head - tail);
        tail_.store(tail + n, std::memory_order_release);
        return n;
    }

private:
    void copyIn(size_t pos, const float* src, size_t n) {
        const size_t start = pos & mask_;
        const size_t first = std::min(n, capacity_ - start);
        std::memcpy(&data_[start * 2], src, first * 2 * sizeof(float));
        if (n > first) std::memcpy(&data_[0], src + first * 2, (n - first) * 2 * sizeof(float));
    }
    void copyOut(size_t pos, float* dst, size_t n) {
        const size_t start = pos & mask_;
        const size_t first = std::min(n, capacity_ - start);
        std::memcpy(dst, &data_[start * 2], first * 2 * sizeof(float));
        if (n > first) std::memcpy(dst + first * 2, &data_[0], (n - first) * 2 * sizeof(float));
    }

    std::vector<float> data_;
    size_t mask_ = 0, capacity_ = 0;
    alignas(64) std::atomic<size_t> head_{0};
    alignas(64) std::atomic<size_t> tail_{0};
};

}  // namespace mm
