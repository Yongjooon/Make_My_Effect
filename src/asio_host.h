#pragma once
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <iasiodrv.h>
#include "rig.h"

namespace pb {

struct Driver {
    std::wstring name, id;
};

struct AudioConfig {
    std::wstring driverId;
    int input = 1, outputLeft = 0, outputRight = 1, requestedFrames = 256;
};

std::vector<Driver> drivers();
constexpr UINT audioResetMessage = WM_APP + 50;

class AudioHost {
public:
    explicit AudioHost(Graph& graph) : graph(graph) {}
    ~AudioHost() { close(); }
    bool open(HWND window, const AudioConfig& config);
    void close();
    void refreshLatency();
    bool driverPanel(HWND window, const AudioConfig& config);
    bool running() const noexcept { return started; }
    int frames() const noexcept { return bufferFrames; }
    int inputCount() const noexcept { return inputs; }
    int outputCount() const noexcept { return outputs; }
    int inputIndex() const noexcept { return input; }
    int leftIndex() const noexcept { return left; }
    int rightIndex() const noexcept { return right; }
    double reportedLatencyMs() const noexcept { return (double(inputLatency) + outputLatency) * 1000 / rate; }
    std::wstring message;

private:
    bool load(HWND window, const AudioConfig& config);
    bool fail(const wchar_t* reason);
    void render(long which) noexcept;
    static void bufferSwitch(long which, ASIOBool);
    static ASIOTime* bufferTime(ASIOTime* time, long which, ASIOBool);
    static void sampleRateChanged(ASIOSampleRate);
    static long asioMessage(long selector, long value, void*, double*);
    static std::atomic<AudioHost*> target;

    Graph& graph;
    HWND window = nullptr;
    IASIO* device = nullptr;
    bool created = false, started = false, outputReady = false;
    int bufferFrames = 0, inputs = 0, outputs = 0;
    int input = 0, left = 0, right = -1, channelCount = 0;
    long inputLatency = 0, outputLatency = 0;
    int64_t budgetTicks = 1;
    std::array<ASIOBufferInfo, 3> buffers{};
    std::array<ASIOSampleType, 3> formats{};
    ASIOCallbacks callbacks{};
    std::vector<float> in, out;
};
} // namespace pb