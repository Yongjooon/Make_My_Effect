#include "asio_host.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <limits>
#include <xmmintrin.h>

namespace pb {

std::atomic<AudioHost*> AudioHost::target{nullptr};
namespace {

bool supported(ASIOSampleType type) noexcept {
    return type == ASIOSTFloat32LSB || type == ASIOSTFloat64LSB || type == ASIOSTInt32LSB ||
           type == ASIOSTInt24LSB || type == ASIOSTInt16LSB || type == ASIOSTInt32LSB16 ||
           type == ASIOSTInt32LSB18 || type == ASIOSTInt32LSB20 || type == ASIOSTInt32LSB24;
}

int bits(ASIOSampleType t) noexcept {
    switch (t) {
        case ASIOSTInt32LSB16: return 16;
        case ASIOSTInt32LSB18: return 18;
        case ASIOSTInt32LSB20: return 20;
        case ASIOSTInt32LSB24: return 24;
        default: return 32;
    }
}

int32_t signedBits(uint32_t code, int width) noexcept {
    const uint32_t sign = 1u << (width - 1);
    const uint32_t mask = width == 32 ? 0xffffffffu : (1u << width) - 1;
    return static_cast<int32_t>(((code & mask) ^ sign) - sign);
}

void unpack(const void* raw, ASIOSampleType type, float* out, int n) noexcept {
    if (type == ASIOSTFloat32LSB) {
        std::memcpy(out, raw, n * sizeof(float));
    } else if (type == ASIOSTFloat64LSB) {
        const auto* in = static_cast<const double*>(raw);
        for (int i = 0; i < n; ++i) out[i] = static_cast<float>(in[i]);
    } else if (type == ASIOSTInt16LSB) {
        const auto* in = static_cast<const int16_t*>(raw);
        for (int i = 0; i < n; ++i) out[i] = in[i] * (1.0f / 32768);
    } else if (type == ASIOSTInt24LSB) {
        const auto* b = static_cast<const unsigned char*>(raw);
        for (int i = 0; i < n; ++i, b += 3) {
            const uint32_t word = b[0] | (uint32_t(b[1]) << 8) | (uint32_t(b[2]) << 16);
            out[i] = signedBits(word, 24) * (1.0f / 8388608);
        }
    } else {
        const auto* in = static_cast<const uint32_t*>(raw);
        const int width = bits(type);
        const float scale = 1.f / static_cast<float>(uint64_t{1} << (width - 1));
        for (int i = 0; i < n; ++i) out[i] = signedBits(in[i], width) * scale;
    }
}

void pack(const float* in, ASIOSampleType type, void* raw, int n) noexcept {
    if (type == ASIOSTFloat32LSB) {
        std::memcpy(raw, in, n * sizeof(float));
    } else if (type == ASIOSTFloat64LSB) {
        auto* out = static_cast<double*>(raw);
        for (int i = 0; i < n; ++i) out[i] = in[i];
    } else if (type == ASIOSTInt16LSB) {
        auto* out = static_cast<int16_t*>(raw);
        for (int i = 0; i < n; ++i) out[i] = static_cast<int16_t>(in[i] * 32767);
    } else if (type == ASIOSTInt24LSB) {
        auto* b = static_cast<unsigned char*>(raw);
        for (int i = 0; i < n; ++i, b += 3) {
            const auto code = static_cast<uint32_t>(static_cast<int32_t>(in[i] * 8388607));
            b[0] = static_cast<unsigned char>(code);
            b[1] = static_cast<unsigned char>(code >> 8);
            b[2] = static_cast<unsigned char>(code >> 16);
        }
    } else {
        auto* out = static_cast<int32_t*>(raw);
        const double scale = static_cast<double>((uint64_t{1} << (bits(type) - 1)) - 1);
        for (int i = 0; i < n; ++i) out[i] = static_cast<int32_t>(in[i] * scale);
    }
}

std::wstring registryText(HKEY key, const wchar_t* name) {
    wchar_t value[512]{};
    DWORD size = sizeof(value);
    if (RegGetValueW(key, nullptr, name, RRF_RT_REG_SZ, nullptr, value, &size) != ERROR_SUCCESS) return {};
    return value;
}

int nearestSize(long minimum, long maximum, long preferred, long granularity, int request) {
    int best = 0;
    if (minimum < 1 || maximum < minimum) return 0;
    for (int n = std::max(16L, minimum); n <= std::min(16384L, maximum); ++n) {
        const bool candidate = granularity == -1 ? (n & (n - 1)) == 0 :
                               granularity > 0 ? (n - minimum) % granularity == 0 : n == preferred;
        if (candidate && (!best || std::abs(n - request) < std::abs(best - request) ||
            (std::abs(n - request) == std::abs(best - request) && n > best))) best = n;
    }
    return best;
}
} // namespace

std::vector<Driver> drivers() {
    std::vector<Driver> found;
    for (auto base : {HKEY_LOCAL_MACHINE, HKEY_CURRENT_USER}) {
        HKEY key = nullptr;
        if (RegOpenKeyExW(base, L"SOFTWARE\\ASIO", 0, KEY_READ | KEY_WOW64_64KEY, &key) != ERROR_SUCCESS)
            continue;
        for (DWORD i = 0;; ++i) {
            wchar_t name[256]{};
            DWORD length = 256;
            const LONG result = RegEnumKeyExW(key, i, name, &length, nullptr, nullptr, nullptr, nullptr);
            if (result == ERROR_NO_MORE_ITEMS) break;
            if (result != ERROR_SUCCESS) continue;
            HKEY child = nullptr;
            if (RegOpenKeyExW(key, name, 0, KEY_READ, &child) != ERROR_SUCCESS) continue;
            auto id = registryText(child, L"CLSID");
            auto description = registryText(child, L"Description");
            RegCloseKey(child);
            if (!id.empty() && std::none_of(found.begin(), found.end(), [&](const Driver& d) {
                return _wcsicmp(d.id.c_str(), id.c_str()) == 0;
            })) found.push_back({description.empty() ? name : description, std::move(id)});
        }
        RegCloseKey(key);
    }
    return found;
}

bool AudioHost::fail(const wchar_t* reason) {
    close();
    message = reason;
    return false;
}

bool AudioHost::load(HWND handle, const AudioConfig& config) {
    window = handle;
    CLSID clsid{};
    if (FAILED(CLSIDFromString(config.driverId.c_str(), &clsid)))
        return fail(L"Select a 64-bit ASIO driver in Settings → Audio Setup.");
    const auto hr = CoCreateInstance(clsid, nullptr, CLSCTX_INPROC_SERVER, clsid, reinterpret_cast<void**>(&device));
    if (FAILED(hr) || !device) return fail(L"Could not load the ASIO driver. Check the driver installation.");
    if (!device->init(handle)) return fail(L"ASIO driver could not open. Connect the interface and close other audio hosts.");
    return true;
}

bool AudioHost::open(HWND handle, const AudioConfig& config, LatencyProbe* test) {
    close();
    message.clear();
    if (!load(handle, config)) return false;

    ASIOSampleRate sampleRate = 0;
    if (device->getSampleRate(&sampleRate) != ASE_OK || std::abs(sampleRate - rate) > .5) {
        if (device->setSampleRate(rate) != ASE_OK ||
            device->getSampleRate(&sampleRate) != ASE_OK || std::abs(sampleRate - rate) > .5)
            return fail(L"Set the interface to 48 kHz in its driver panel, then try again.");
    }
    long nIn = 0, nOut = 0, minimum = 0, maximum = 0, preferred = 0, granularity = 0;
    if (device->getChannels(&nIn, &nOut) != ASE_OK || nIn < 1 || nOut < 1 ||
        device->getBufferSize(&minimum, &maximum, &preferred, &granularity) != ASE_OK)
        return fail(L"The ASIO driver did not supply usable channel and buffer information.");
    inputs = nIn;
    outputs = nOut;
    if (test && (config.input<0 || config.input>=inputs || config.outputLeft<0 || config.outputLeft>=outputs))
        return fail(L"The selected line input or output is unavailable.");
    probe=test;
    input = std::clamp(config.input, 0, inputs - 1);
    left = std::clamp(config.outputLeft, 0, outputs - 1);
    right = probe || config.outputRight < 0 || config.outputRight >= outputs || config.outputRight == left ?
            -1 : config.outputRight;
    bufferFrames = nearestSize(minimum, maximum, preferred, granularity, config.requestedFrames);
    if (!bufferFrames) return fail(L"No supported ASIO buffer size was found.");
    channelCount = right >= 0 ? 3 : 2;
    buffers = {};
    buffers[0].isInput = ASIOTrue;
    buffers[0].channelNum = input;
    buffers[1].channelNum = left;
    buffers[2].channelNum = right;
    for (int i = 0; i < channelCount; ++i) {
        ASIOChannelInfo info{};
        info.channel = buffers[i].channelNum;
        info.isInput = buffers[i].isInput;
        if (device->getChannelInfo(&info) != ASE_OK || !supported(info.type))
            return fail(L"Unsupported ASIO sample format on the selected channel.");
        formats[i] = info.type;
    }
    in.resize(bufferFrames);
    out.resize(bufferFrames);
    if (probe) probe->prepare();
    else {
        graph.resetAudio();
        graph.meter.clear();
    }
    LARGE_INTEGER frequency{};
    QueryPerformanceFrequency(&frequency);
    clockFrequency=std::max<int64_t>(1,frequency.QuadPart);
    budgetTicks=std::max<int64_t>(1,clockFrequency*bufferFrames/rate);
    longGapTicks=budgetTicks+std::max(budgetTicks/2,clockFrequency/2500);
    lastCallback=0;
    callbacks = { bufferSwitch, sampleRateChanged, asioMessage, bufferTime };
    if (device->createBuffers(buffers.data(), channelCount, bufferFrames, &callbacks) != ASE_OK)
        return fail(L"ASIO could not create the buffers. Try the driver's buffer panel or another buffer size.");
    created = true;
    for (int i = 0; i < channelCount; ++i)
        if (!buffers[i].buffers[0] || !buffers[i].buffers[1])
            return fail(L"The ASIO driver returned missing buffers.");
    refreshLatency();
    outputReady = device->outputReady() == ASE_OK;
    target.store(this, std::memory_order_release);
    if (device->start() != ASE_OK) return fail(L"ASIO could not start the stream.");
    started = true;
    return true;
}

void AudioHost::close() {
    if (device) {
        if (started) device->stop();
        auto* expected = this;
        target.compare_exchange_strong(expected, nullptr, std::memory_order_acq_rel);
        if (created) device->disposeBuffers();
        device->Release();
    }
    device = nullptr;
    started = created = outputReady = false;
    probe=nullptr;
    inputLatency = outputLatency = 0;
    graph.collect(true);
}

void AudioHost::refreshLatency() {
    if (device && created) device->getLatencies(&inputLatency, &outputLatency);
}

bool AudioHost::driverPanel(HWND handle, const AudioConfig& config) {
    const bool wasRunning = started;
    close();
    if (!load(handle, config)) return false;
    const bool ok = device->controlPanel() == ASE_OK;
    close();
    if (wasRunning && !open(handle, config)) return false;
    if (!ok) message = L"The driver panel could not be opened.";
    return ok;
}

void AudioHost::bufferSwitch(long which, ASIOBool) {
    if (auto* host = target.load(std::memory_order_acquire)) host->render(which);
}
ASIOTime* AudioHost::bufferTime(ASIOTime* time, long which, ASIOBool direct) {
    bufferSwitch(which, direct);
    return time;
}
void AudioHost::sampleRateChanged(ASIOSampleRate sampleRate) {
    if (auto* host = target.load(std::memory_order_acquire); host && std::abs(sampleRate - rate) > .5)
        PostMessageW(host->window, audioResetMessage, 0, 0);
}
long AudioHost::asioMessage(long selector, long value, void*, double*) {
    auto* host = target.load(std::memory_order_acquire);
    switch (selector) {
        case kAsioSelectorSupported:
            return value == kAsioResetRequest || value == kAsioResyncRequest || value == kAsioLatenciesChanged ||
                   value == kAsioSupportsTimeInfo || value == kAsioEngineVersion || value == kAsioOverload;
        case kAsioEngineVersion: return 2;
        case kAsioSupportsTimeInfo: return 1;
        case kAsioOverload:
            if (host && !host->probe) host->graph.meter.driverOverloads.fetch_add(1, std::memory_order_relaxed);
            return 1;
        case kAsioResyncRequest:
            if (host && !host->probe) host->graph.meter.driverOverloads.fetch_add(1, std::memory_order_relaxed);
            return 1;
        case kAsioResetRequest:
        case kAsioLatenciesChanged:
            if (host) PostMessageW(host->window, audioResetMessage, selector == kAsioLatenciesChanged ? 1 : 0, 0);
            return 1;
        default: return 0;
    }
}

void AudioHost::render(long which) noexcept {
    if (which < 0 || which > 1) return;
    LARGE_INTEGER first{}, last{};
    QueryPerformanceCounter(&first);
    const unsigned mode = _mm_getcsr();
    constexpr unsigned flushSubnormals=0x8040;
    const bool restoreMode=(mode & flushSubnormals)!=flushSubnormals;
    if (restoreMode) _mm_setcsr(mode | flushSubnormals);

    const void* inputBuffer=buffers[0].buffers[which];
    const float* input=static_cast<const float*>(inputBuffer);
    if (formats[0]!=ASIOSTFloat32LSB) {
        unpack(inputBuffer,formats[0],in.data(),bufferFrames);
        input=in.data();
    }
    void* mainOutput=buffers[1].buffers[which];
    const bool directOutput=formats[1]==ASIOSTFloat32LSB;
    float* output=directOutput ? static_cast<float*>(mainOutput) : out.data();
    if (probe) probe->process(input,output,bufferFrames);
    else graph.process(input,output,bufferFrames);
    if (!directOutput) pack(output,formats[1],mainOutput,bufferFrames);
    for (int i=2;i<channelCount;++i)
        pack(output,formats[i],buffers[i].buffers[which],bufferFrames);

    if (restoreMode) _mm_setcsr(mode);
    if (outputReady) device->outputReady();
    if (probe) return;
    QueryPerformanceCounter(&last);
    auto& meter=graph.meter;
    const auto gap=first.QuadPart-lastCallback;
    if (lastCallback && gap>0) {
        const auto scaled=std::min(gap,clockFrequency*10)*1000000;
        auto peak=meter.longestCallbackUs.load(std::memory_order_relaxed);
        if (scaled>=(static_cast<int64_t>(peak)+1)*clockFrequency) {
            const auto us=static_cast<unsigned>(scaled/clockFrequency);
            meter.longestCallbackUs.compare_exchange_strong(peak,us,std::memory_order_relaxed);
        }
        if (gap>longGapTicks) meter.longCallbackGaps.fetch_add(1,std::memory_order_relaxed);
    }
    lastCallback=first.QuadPart;
    const auto elapsed = std::max<int64_t>(0, last.QuadPart - first.QuadPart);
    const int usage = static_cast<int>(std::min<int64_t>(100000, 1000 * elapsed / budgetTicks));
    graph.meter.useTenthPercent.store(usage, std::memory_order_relaxed);
    auto peak = graph.meter.peakTenthPercent.load(std::memory_order_relaxed);
    if (usage > peak) graph.meter.peakTenthPercent.compare_exchange_strong(peak, usage, std::memory_order_relaxed);
    if (elapsed > budgetTicks) graph.meter.overruns.fetch_add(1, std::memory_order_relaxed);
}
} // namespace pb