// SPDX-License-Identifier: GPL-3.0-or-later
// CoreAudio (HAL) backend. One IOProc per physical device, whatever roles it has
// (a USB headset can be strip 1 *and* A1). The A1 device is the clock; without A1
// the hidden "MacMeeter Output (Engine)" device is the clock.
//
// Audio thread rules (IOProc): no allocation, no locks, no Objective-C, no logging.
#include "backend.hpp"

#if defined(__APPLE__)

#include <CoreAudio/CoreAudio.h>
#include <CoreFoundation/CoreFoundation.h>
#include <mach/mach_time.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstring>
#include <mutex>
#include <thread>
#include <vector>

namespace mm {

static_assert(kAudioObjectUnknown == 0, "RoleDevices uses 0 for an absent device");

namespace {

// --------------------------------------------------------------- helpers ----

AudioObjectPropertyAddress addr(AudioObjectPropertySelector sel,
                                AudioObjectPropertyScope scope = kAudioObjectPropertyScopeGlobal) {
    return {sel, scope, kAudioObjectPropertyElementMain};
}

template <typename T>
bool getProp(AudioObjectID obj, AudioObjectPropertySelector sel, T& out,
             AudioObjectPropertyScope scope = kAudioObjectPropertyScopeGlobal) {
    auto a = addr(sel, scope);
    UInt32 size = sizeof(T);
    return AudioObjectGetPropertyData(obj, &a, 0, nullptr, &size, &out) == noErr;
}

template <typename T>
bool setProp(AudioObjectID obj, AudioObjectPropertySelector sel, const T& value,
             AudioObjectPropertyScope scope = kAudioObjectPropertyScopeGlobal) {
    auto a = addr(sel, scope);
    return AudioObjectSetPropertyData(obj, &a, 0, nullptr, sizeof(T), &value) == noErr;
}

std::string toStd(CFStringRef s) {
    if (!s) return {};
    char buf[MM_STR_LEN * 2];
    if (CFStringGetCString(s, buf, sizeof(buf), kCFStringEncodingUTF8)) return buf;
    return {};
}

std::string stringProp(AudioObjectID obj, AudioObjectPropertySelector sel) {
    CFStringRef s = nullptr;
    if (!getProp(obj, sel, s) || !s) return {};
    std::string r = toStd(s);
    CFRelease(s);
    return r;
}

std::vector<AudioObjectID> allDevices() {
    auto a = addr(kAudioHardwarePropertyDevices);
    UInt32 size = 0;
    if (AudioObjectGetPropertyDataSize(kAudioObjectSystemObject, &a, 0, nullptr, &size) != noErr) return {};
    std::vector<AudioObjectID> ids(size / sizeof(AudioObjectID));
    if (AudioObjectGetPropertyData(kAudioObjectSystemObject, &a, 0, nullptr, &size, ids.data()) != noErr) return {};
    ids.resize(size / sizeof(AudioObjectID));
    return ids;
}

// Channel count of each stream buffer the IOProc will see on this scope.
std::vector<UInt32> streamChannels(AudioObjectID dev, AudioObjectPropertyScope scope) {
    auto a = addr(kAudioDevicePropertyStreamConfiguration, scope);
    UInt32 size = 0;
    if (AudioObjectGetPropertyDataSize(dev, &a, 0, nullptr, &size) != noErr || size == 0) return {};
    std::vector<UInt8> raw(size);
    auto* list = reinterpret_cast<AudioBufferList*>(raw.data());
    if (AudioObjectGetPropertyData(dev, &a, 0, nullptr, &size, list) != noErr) return {};
    std::vector<UInt32> ch;
    for (UInt32 i = 0; i < list->mNumberBuffers; ++i) ch.push_back(list->mBuffers[i].mNumberChannels);
    return ch;
}

int totalChannels(AudioObjectID dev, AudioObjectPropertyScope scope) {
    int n = 0;
    for (UInt32 c : streamChannels(dev, scope)) n += int(c);
    return n;
}

// The IOProc sees each stream in its virtual format. MacMeeter handles 32-bit float,
// interleaved, which is what CoreAudio uses for practically every device.
bool streamsAreFloat32(AudioObjectID dev, AudioObjectPropertyScope scope) {
    auto a = addr(kAudioDevicePropertyStreams, scope);
    UInt32 size = 0;
    if (AudioObjectGetPropertyDataSize(dev, &a, 0, nullptr, &size) != noErr) return false;
    std::vector<AudioStreamID> streams(size / sizeof(AudioStreamID));
    if (AudioObjectGetPropertyData(dev, &a, 0, nullptr, &size, streams.data()) != noErr) return false;
    for (AudioStreamID s : streams) {
        AudioStreamBasicDescription f{};
        if (!getProp(s, kAudioStreamPropertyVirtualFormat, f)) return false;
        const bool ok = f.mFormatID == kAudioFormatLinearPCM && (f.mFormatFlags & kAudioFormatFlagIsFloat) &&
                        !(f.mFormatFlags & kAudioFormatFlagIsNonInterleaved) && f.mBitsPerChannel == 32;
        if (!ok) return false;
    }
    return true;
}

AudioObjectID deviceForUid(const std::string& uid) {
    if (uid.empty()) return kAudioObjectUnknown;
    CFStringRef cf = CFStringCreateWithCString(nullptr, uid.c_str(), kCFStringEncodingUTF8);
    if (!cf) return kAudioObjectUnknown;
    AudioObjectID dev = kAudioObjectUnknown;
    auto a = addr(kAudioHardwarePropertyTranslateUIDToDevice);
    UInt32 size = sizeof(dev);
    OSStatus err = AudioObjectGetPropertyData(kAudioObjectSystemObject, &a, sizeof(cf), &cf, &size, &dev);
    CFRelease(cf);
    return err == noErr ? dev : kAudioObjectUnknown;
}

bool isEngineSideUid(const std::string& uid) {
    return uid == MM_VIRTUAL_INPUT_ENGINE_UID || uid == MM_VIRTUAL_OUTPUT_ENGINE_UID;
}

bool isVisibleVirtualUid(const std::string& uid) {
    return uid == MM_VIRTUAL_INPUT_UID || uid == MM_VIRTUAL_OUTPUT_UID;
}

// ------------------------------------------------------ change callback ----

std::mutex g_cbMutex;
mm_device_change_fn g_cbFn = nullptr;
void* g_cbCtx = nullptr;
bool g_systemListenerInstalled = false;
// Bumped when coreaudiod restarts: every device object is rebuilt, possibly with the
// same IDs, so the running engine's IOProcs are dead even if the UIDs look unchanged.
std::atomic<unsigned> g_serviceRestarts{0};

void notifyChange() {
    mm_device_change_fn fn;
    void* ctx;
    {
        std::lock_guard<std::mutex> lock(g_cbMutex);
        fn = g_cbFn;
        ctx = g_cbCtx;
    }
    if (fn) fn(ctx);
}

OSStatus systemListener(AudioObjectID, UInt32 n, const AudioObjectPropertyAddress* addrs, void*) {
    for (UInt32 i = 0; i < n; ++i)
        if (addrs[i].mSelector == kAudioHardwarePropertyServiceRestarted) ++g_serviceRestarts;
    notifyChange();
    return noErr;
}

// -------------------------------------------------------------- session ----

struct Session {
    AudioObjectID dev = kAudioObjectUnknown;
    AudioDeviceIOProcID proc = nullptr;
    std::string name;
    double rate = 0;
    UInt32 buffer = 0;
    bool master = false;
    bool listening = false;
    std::vector<int> inputs;   // strips fed by this device
    std::vector<int> outputs;  // outputs played by this device
    EngineCore* core = nullptr;
    std::vector<float> inScratch;
    std::vector<float> outScratch;
    std::atomic<bool>* changed = nullptr;  // the backend's inUseChanged_
};

// Copies the first two channels of `list` into interleaved stereo. A mono device
// feeds both sides. Returns frames.
int extractStereo(const AudioBufferList* list, float* dst, int maxFrames) {
    const float* p[2] = {nullptr, nullptr};
    UInt32 stride[2] = {0, 0};
    int frames = -1, found = 0;
    for (UInt32 b = 0; b < list->mNumberBuffers && found < 2; ++b) {
        const AudioBuffer& buf = list->mBuffers[b];
        if (buf.mNumberChannels == 0 || !buf.mData) continue;
        const int n = int(buf.mDataByteSize / (buf.mNumberChannels * sizeof(float)));
        frames = frames < 0 ? n : std::min(frames, n);
        for (UInt32 c = 0; c < buf.mNumberChannels && found < 2; ++c) {
            p[found] = static_cast<const float*>(buf.mData) + c;
            stride[found] = buf.mNumberChannels;
            ++found;
        }
    }
    if (found == 0 || frames <= 0) return 0;
    if (found == 1) { p[1] = p[0]; stride[1] = stride[0]; }
    frames = std::min(frames, maxFrames);
    for (int i = 0; i < frames; ++i) {
        dst[2 * i] = p[0][size_t(i) * stride[0]];
        dst[2 * i + 1] = p[1][size_t(i) * stride[1]];
    }
    return frames;
}

int outputFrames(const AudioBufferList* list) {
    for (UInt32 b = 0; b < list->mNumberBuffers; ++b) {
        const AudioBuffer& buf = list->mBuffers[b];
        if (buf.mNumberChannels && buf.mData) return int(buf.mDataByteSize / (buf.mNumberChannels * sizeof(float)));
    }
    return 0;
}

// Writes stereo into the first two channels (mono devices get the average).
void writeStereo(AudioBufferList* list, const float* src, int frames) {
    float* p[2] = {nullptr, nullptr};
    UInt32 stride[2] = {0, 0};
    int found = 0;
    for (UInt32 b = 0; b < list->mNumberBuffers && found < 2; ++b) {
        AudioBuffer& buf = list->mBuffers[b];
        if (!buf.mNumberChannels || !buf.mData) continue;
        for (UInt32 c = 0; c < buf.mNumberChannels && found < 2; ++c) {
            p[found] = static_cast<float*>(buf.mData) + c;
            stride[found] = buf.mNumberChannels;
            ++found;
        }
    }
    if (found == 1) {
        for (int i = 0; i < frames; ++i) p[0][size_t(i) * stride[0]] = 0.5f * (src[2 * i] + src[2 * i + 1]);
    } else if (found == 2) {
        for (int i = 0; i < frames; ++i) {
            p[0][size_t(i) * stride[0]] = src[2 * i];
            p[1][size_t(i) * stride[1]] = src[2 * i + 1];
        }
    }
}

// Initialised at load, so the IOProc never runs a static-init guard.
const double kSecondsPerTick = [] {
    mach_timebase_info_data_t tb{};
    mach_timebase_info(&tb);
    return double(tb.numer) / double(tb.denom) * 1e-9;
}();

OSStatus ioProc(AudioObjectID, const AudioTimeStamp* inNow, const AudioBufferList* inData, const AudioTimeStamp*,
                AudioBufferList* outData, const AudioTimeStamp*, void* ctx) {
    Session& s = *static_cast<Session*>(ctx);
    EngineCore& core = *s.core;
    // The HAL's time of this cycle (no wake-up jitter), else when we woke up.
    const UInt64 hostTime =
        inNow && (inNow->mFlags & kAudioTimeStampHostTimeValid) ? inNow->mHostTime : mach_absolute_time();
    const double now = double(hostTime) * kSecondsPerTick;
    const int maxFrames = core.maxFrames();

    int inFrames = 0;
    if (inData && !s.inputs.empty()) inFrames = extractStereo(inData, s.inScratch.data(), maxFrames);

    int frames = (outData && !s.outputs.empty()) ? std::min(outputFrames(outData), maxFrames) : inFrames;

    if (outData) {
        for (UInt32 b = 0; b < outData->mNumberBuffers; ++b)
            if (outData->mBuffers[b].mData) std::memset(outData->mBuffers[b].mData, 0, outData->mBuffers[b].mDataByteSize);
    }

    if (s.master) {
        if (inFrames < frames) std::fill(s.inScratch.begin() + 2 * inFrames, s.inScratch.begin() + 2 * frames, 0.0f);
        const float* direct[MM_NUM_STRIPS] = {nullptr, nullptr, nullptr};
        for (int strip : s.inputs) direct[strip] = s.inScratch.data();
        core.renderMaster(frames, direct, now);
    } else {
        for (int strip : s.inputs) core.pushInput(strip, s.inScratch.data(), inFrames, now);
    }

    if (outData) {
        for (int o : s.outputs) {
            const float* src;
            if (s.master) {
                src = core.bus(EngineCore::busForOutput(o));
            } else {
                core.pullOutput(o, s.outScratch.data(), frames, now);
                src = s.outScratch.data();
            }
            writeStereo(outData, src, frames);
        }
    }
    return noErr;
}

OSStatus sessionListener(AudioObjectID dev, UInt32 n, const AudioObjectPropertyAddress* addrs, void* ctx) {
    auto* s = static_cast<Session*>(ctx);
    for (UInt32 i = 0; i < n; ++i) {
        if (addrs[i].mSelector == kAudioDevicePropertyNominalSampleRate) {
            Float64 r = 0;
            if (getProp(dev, kAudioDevicePropertyNominalSampleRate, r) && r != s->rate) {
                s->changed->store(true);
                notifyChange();
            }
        } else if (addrs[i].mSelector == kAudioDevicePropertyDeviceIsAlive) {
            UInt32 alive = 1;
            if (!getProp(dev, kAudioDevicePropertyDeviceIsAlive, alive) || !alive) {
                s->changed->store(true);
                notifyChange();
            }
        }
    }
    return noErr;
}

const AudioObjectPropertySelector kWatched[] = {kAudioDevicePropertyNominalSampleRate, kAudioDevicePropertyDeviceIsAlive};

// -------------------------------------------------------------- backend ----

class CoreAudioBackend final : public Backend {
public:
    ~CoreAudioBackend() override { stop(); }

    bool start(const Routing& routing, EngineCore& core, BackendStatus& status, std::string& error) override {
        stop();
        status = BackendStatus{};
        inUseChanged_ = false;
        serviceRestartsAtStart_ = g_serviceRestarts;

        // 1. Resolve every role to a device, remembering which object each one was.
        roleUids_ = {routing.inputUid[MM_STRIP_HW1], routing.inputUid[MM_STRIP_HW2], MM_VIRTUAL_INPUT_ENGINE_UID,
                     routing.outputUid[MM_OUT_A1], routing.outputUid[MM_OUT_A2], MM_VIRTUAL_OUTPUT_ENGINE_UID};
        std::array<AudioObjectID, MM_NUM_STRIPS> inDev{};
        std::array<AudioObjectID, MM_NUM_OUTPUTS> outDev{};
        for (size_t i = 0; i < inDev.size(); ++i) {
            inDev[i] = deviceForUid(roleUids_[i]);
            devAtStart_[i] = inDev[i];
        }
        for (size_t o = 0; o < outDev.size(); ++o) {
            outDev[o] = deviceForUid(roleUids_[MM_NUM_STRIPS + o]);
            devAtStart_[MM_NUM_STRIPS + o] = outDev[o];
        }
        if (outDev[MM_OUT_A2] == outDev[MM_OUT_A1]) outDev[MM_OUT_A2] = kAudioObjectUnknown;

        for (auto& d : inDev)
            if (d != kAudioObjectUnknown && (totalChannels(d, kAudioObjectPropertyScopeInput) == 0 ||
                                             !streamsAreFloat32(d, kAudioObjectPropertyScopeInput)))
                d = kAudioObjectUnknown;
        for (auto& d : outDev)
            if (d != kAudioObjectUnknown && (totalChannels(d, kAudioObjectPropertyScopeOutput) == 0 ||
                                             !streamsAreFloat32(d, kAudioObjectPropertyScopeOutput)))
                d = kAudioObjectUnknown;

        // 2. Clock: A1, else the virtual output, else A2.
        AudioObjectID clock = outDev[MM_OUT_A1];
        if (clock == kAudioObjectUnknown) clock = outDev[MM_OUT_B1];
        if (clock == kAudioObjectUnknown) clock = outDev[MM_OUT_A2];
        if (clock == kAudioObjectUnknown) {
            error = "No output available. Choose an A1 device, or install the MacMeeter audio driver.";
            return false;
        }

        // 3. One session per physical device.
        auto sessionFor = [&](AudioObjectID dev) -> Session& {
            for (auto& s : sessions_)
                if (s->dev == dev) return *s;
            sessions_.push_back(std::make_unique<Session>());
            Session& s = *sessions_.back();
            s.dev = dev;
            s.core = &core;
            s.changed = &inUseChanged_;
            s.master = dev == clock;
            s.name = stringProp(dev, kAudioObjectPropertyName);
            return s;
        };
        for (int i = 0; i < MM_NUM_STRIPS; ++i)
            if (inDev[size_t(i)] != kAudioObjectUnknown) sessionFor(inDev[size_t(i)]).inputs.push_back(i);
        for (int o = 0; o < MM_NUM_OUTPUTS; ++o)
            if (outDev[size_t(o)] != kAudioObjectUnknown) sessionFor(outDev[size_t(o)]).outputs.push_back(o);

        // 4. Engine rate comes from the clock device. Bring the virtual devices to the
        //    same rate when we can, so they need no rate conversion.
        Float64 engineRate = 0;
        if (!getProp(clock, kAudioDevicePropertyNominalSampleRate, engineRate) || engineRate <= 0) {
            error = "Could not read the sample rate of the clock device.";
            sessions_.clear();
            return false;
        }
        for (AudioObjectID v : {inDev[MM_STRIP_VIRTUAL], outDev[MM_OUT_B1]}) {
            if (v == kAudioObjectUnknown || v == clock) continue;
            Float64 r = 0;
            if (getProp(v, kAudioDevicePropertyNominalSampleRate, r) && r != engineRate) {
                setProp(v, kAudioDevicePropertyNominalSampleRate, engineRate);
                for (int tries = 0; tries < 50; ++tries) {  // the change is asynchronous
                    std::this_thread::sleep_for(std::chrono::milliseconds(10));
                    if (getProp(v, kAudioDevicePropertyNominalSampleRate, r) && r == engineRate) break;
                }
            }
        }

        // 5. Buffer sizes and rates per device.
        for (auto& sp : sessions_) {
            Session& s = *sp;
            AudioValueRange range{64, 4096};
            getProp(s.dev, kAudioDevicePropertyBufferFrameSizeRange, range);
            const UInt32 want = UInt32(std::clamp(double(routing.bufferFrames), range.mMinimum, range.mMaximum));
            setProp(s.dev, kAudioDevicePropertyBufferFrameSize, want);
            if (!getProp(s.dev, kAudioDevicePropertyBufferFrameSize, s.buffer) || s.buffer == 0) s.buffer = want;
            if (!getProp(s.dev, kAudioDevicePropertyNominalSampleRate, s.rate) || s.rate <= 0) s.rate = engineRate;
        }
        const Session& master = sessionFor(clock);

        // 6. Configure the core.
        std::array<PortConfig, MM_NUM_STRIPS> inCfg{};
        std::array<PortConfig, MM_NUM_OUTPUTS> outCfg{};
        for (auto& sp : sessions_) {
            for (int i : sp->inputs) inCfg[size_t(i)] = {true, sp->master, sp->rate, int(sp->buffer)};
            for (int o : sp->outputs) outCfg[size_t(o)] = {true, sp->master, sp->rate, int(sp->buffer)};
        }
        core.configure(engineRate, int(master.buffer), inCfg, outCfg);
        for (auto& sp : sessions_) {
            sp->inScratch.assign(size_t(core.maxFrames()) * 2, 0.0f);
            sp->outScratch.assign(size_t(core.maxFrames()) * 2, 0.0f);
        }

        // 7. Start IO: clock device last, so the rings are already filling.
        std::stable_sort(sessions_.begin(), sessions_.end(),
                         [](const auto& a, const auto& b) { return !a->master && b->master; });
        for (auto& sp : sessions_) {
            Session& s = *sp;
            if (AudioDeviceCreateIOProcID(s.dev, ioProc, &s, &s.proc) != noErr || !s.proc) {
                error = "Could not open \"" + s.name + "\".";
                stop();
                return false;
            }
            if (AudioDeviceStart(s.dev, s.proc) != noErr) {
                error = "Could not start \"" + s.name + "\". Check microphone permission in System Settings > Privacy & Security.";
                stop();
                return false;
            }
            for (auto sel : kWatched) {
                auto a = addr(sel);
                AudioObjectAddPropertyListener(s.dev, &a, sessionListener, &s);
            }
            s.listening = true;
        }

        status.running = true;
        status.sampleRate = engineRate;
        status.bufferFrames = int(master.buffer);
        status.clockDevice = master.name;
        for (int i = 0; i < MM_NUM_STRIPS; ++i) status.stripConnected[size_t(i)] = inDev[size_t(i)] != kAudioObjectUnknown;
        for (int o = 0; o < MM_NUM_OUTPUTS; ++o) status.outputConnected[size_t(o)] = outDev[size_t(o)] != kAudioObjectUnknown;
        return true;
    }

    void stop() override {
        // Clock first, so nothing is pushed into rings whose readers are gone.
        std::stable_sort(sessions_.begin(), sessions_.end(),
                         [](const auto& a, const auto& b) { return a->master && !b->master; });
        for (auto& sp : sessions_) {
            Session& s = *sp;
            if (s.listening) {
                for (auto sel : kWatched) {
                    auto a = addr(sel);
                    AudioObjectRemovePropertyListener(s.dev, &a, sessionListener, &s);
                }
                s.listening = false;
            }
            if (s.proc) {
                AudioDeviceStop(s.dev, s.proc);
                AudioDeviceDestroyIOProcID(s.dev, s.proc);
                s.proc = nullptr;
            }
        }
        sessions_.clear();
    }

    bool needsRestart() const override {
        const bool changed = inUseChanged_ || g_serviceRestarts != serviceRestartsAtStart_;
        return mm::needsRestart(changed, roleUids_, devAtStart_, deviceForUid);
    }

private:
    std::vector<std::unique_ptr<Session>> sessions_;
    RoleUids roleUids_;
    RoleDevices devAtStart_{};
    std::atomic<bool> inUseChanged_{false};  // set by sessionListener on a CoreAudio thread
    unsigned serviceRestartsAtStart_ = 0;
};

}  // namespace

std::unique_ptr<Backend> makeBackend() { return std::make_unique<CoreAudioBackend>(); }

int listDevices(mm_device_info* out, int maxCount) {
    int n = 0;
    for (AudioObjectID dev : allDevices()) {
        const std::string uid = stringProp(dev, kAudioDevicePropertyDeviceUID);
        if (uid.empty() || isEngineSideUid(uid)) continue;
        UInt32 hidden = 0;
        if (getProp(dev, kAudioDevicePropertyIsHidden, hidden) && hidden) continue;
        if (out && n < maxCount) {
            mm_device_info& d = out[n];
            std::memset(&d, 0, sizeof(d));
            std::strncpy(d.uid, uid.c_str(), MM_STR_LEN - 1);
            std::strncpy(d.name, stringProp(dev, kAudioObjectPropertyName).c_str(), MM_STR_LEN - 1);
            d.input_channels = totalChannels(dev, kAudioObjectPropertyScopeInput);
            d.output_channels = totalChannels(dev, kAudioObjectPropertyScopeOutput);
            Float64 r = 0;
            getProp(dev, kAudioDevicePropertyNominalSampleRate, r);
            d.sample_rate = r;
            d.is_virtual = isVisibleVirtualUid(uid);
        }
        ++n;
    }
    return n;
}

bool driversInstalled() {
    return deviceForUid(MM_VIRTUAL_INPUT_ENGINE_UID) != kAudioObjectUnknown &&
           deviceForUid(MM_VIRTUAL_OUTPUT_ENGINE_UID) != kAudioObjectUnknown;
}

void setDeviceChangeCallback(mm_device_change_fn fn, void* context) {
    std::lock_guard<std::mutex> lock(g_cbMutex);
    g_cbFn = fn;
    g_cbCtx = context;
    if (!g_systemListenerInstalled) {
        for (auto sel : {kAudioHardwarePropertyDevices, kAudioHardwarePropertyServiceRestarted}) {
            auto a = addr(sel);
            AudioObjectAddPropertyListener(kAudioObjectSystemObject, &a, systemListener, nullptr);
        }
        g_systemListenerInstalled = true;
    }
}

}  // namespace mm

#else  // ------------------------------------------- not macOS: stub backend ----

namespace mm {

namespace {
class NullBackend final : public Backend {
public:
    bool start(const Routing&, EngineCore&, BackendStatus& status, std::string& error) override {
        status = BackendStatus{};
        error = "CoreAudio is only available on macOS.";
        return false;
    }
    void stop() override {}
    bool needsRestart() const override { return true; }
};
}  // namespace

std::unique_ptr<Backend> makeBackend() { return std::make_unique<NullBackend>(); }
int listDevices(mm_device_info*, int) { return 0; }
bool driversInstalled() { return false; }
void setDeviceChangeCallback(mm_device_change_fn, void*) {}

}  // namespace mm

#endif
