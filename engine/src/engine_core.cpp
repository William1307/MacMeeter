// SPDX-License-Identifier: GPL-3.0-or-later
#include "engine_core.hpp"

#include <algorithm>
#include <cstring>

namespace mm {

namespace {
constexpr int kMaxCallbackFrames = 16384;  // larger IO cycles are truncated (never seen in practice)

size_t targetFill(double producerBlock, double consumerBlockInProducerFrames) {
    // Enough for one block of each side plus jitter margin.
    return size_t(producerBlock + consumerBlockInProducerFrames + 96.0);
}
}  // namespace

void EngineCore::configure(double engineRate, int masterBuffer,
                           const std::array<PortConfig, MM_NUM_STRIPS>& inputs,
                           const std::array<PortConfig, MM_NUM_OUTPUTS>& outputs) {
    maxFrames_ = kMaxCallbackFrames;
    mixer_.prepare(engineRate, 1024);
    masterWatch_.reset(engineRate);
    for (auto& b : stripBuf_) b.assign(size_t(maxFrames_) * 2, 0.0f);
    for (auto& b : busBuf_) b.assign(size_t(maxFrames_) * 2, 0.0f);

    for (int s = 0; s < MM_NUM_STRIPS; ++s) {
        Port& p = in_[size_t(s)];
        p.cfg = inputs[size_t(s)];
        p.watch.reset(p.cfg.deviceRate);
        if (p.cfg.enabled && !p.cfg.direct) {
            // producer: input device; consumer: master.
            const double ratio = p.cfg.deviceRate / engineRate;
            const size_t target = targetFill(p.cfg.deviceBuffer, masterBuffer * ratio);
            p.ring.allocate(std::max<size_t>(target * 8, 16384));
            p.reader.prepare(&p.ring, ratio, target, maxFrames_);
        } else {
            p.reader.prepare(nullptr, 1.0, 16, 16);  // clears stats from a previous run
        }
    }
    for (int o = 0; o < MM_NUM_OUTPUTS; ++o) {
        Port& p = out_[size_t(o)];
        p.cfg = outputs[size_t(o)];
        p.watch.reset(p.cfg.deviceRate);
        if (p.cfg.enabled && !p.cfg.direct) {
            // producer: master; consumer: output device.
            const double ratio = engineRate / p.cfg.deviceRate;
            const size_t target = targetFill(masterBuffer, p.cfg.deviceBuffer * ratio);
            p.ring.allocate(std::max<size_t>(target * 8, 16384));
            p.reader.prepare(&p.ring, ratio, target, maxFrames_);
        } else {
            p.reader.prepare(nullptr, 1.0, 16, 16);
        }
    }
}

void EngineCore::pushInput(int strip, const float* stereo, int frames, double hostSeconds) {
    if (strip < 0 || strip >= MM_NUM_STRIPS) return;
    Port& p = in_[size_t(strip)];
    if (!p.cfg.enabled || p.cfg.direct) return;
    p.watch.tick(hostSeconds, frames);
    p.ring.write(stereo, size_t(frames));  // on overflow the newest audio is dropped
}

void EngineCore::renderMaster(int frames, const float* const direct[MM_NUM_STRIPS], double hostSeconds) {
    frames = std::min(frames, maxFrames_);
    masterWatch_.tick(hostSeconds, frames);
    float* strips[MM_NUM_STRIPS] = {nullptr, nullptr, nullptr};
    for (int s = 0; s < MM_NUM_STRIPS; ++s) {
        Port& p = in_[size_t(s)];
        if (!p.cfg.enabled) continue;
        float* buf = stripBuf_[size_t(s)].data();
        if (p.cfg.direct) {
            if (!direct || !direct[s]) continue;
            std::memcpy(buf, direct[s], sizeof(float) * 2 * size_t(frames));
        } else {
            p.reader.read(buf, frames, p.watch.settled() && masterWatch_.settled());
        }
        strips[s] = buf;
    }

    mixer_.process(strips, frames, busBuf_[MM_BUS_A].data(), busBuf_[MM_BUS_B].data());

    for (int o = 0; o < MM_NUM_OUTPUTS; ++o) {
        Port& p = out_[size_t(o)];
        if (p.cfg.enabled && !p.cfg.direct)
            p.ring.write(busBuf_[size_t(busForOutput(o))].data(), size_t(frames));
    }
}

void EngineCore::pullOutput(int output, float* stereo, int frames, double hostSeconds) {
    if (output < 0 || output >= MM_NUM_OUTPUTS) return;
    Port& p = out_[size_t(output)];
    if (!p.cfg.enabled || p.cfg.direct) {
        std::fill(stereo, stereo + 2 * frames, 0.0f);
        return;
    }
    p.watch.tick(hostSeconds, frames);
    p.reader.read(stereo, frames, p.watch.settled() && masterWatch_.settled());
}

unsigned EngineCore::underruns() const {
    unsigned n = 0;
    for (auto& p : in_) n += p.reader.underruns();
    for (auto& p : out_) n += p.reader.underruns();
    return n;
}

}  // namespace mm
