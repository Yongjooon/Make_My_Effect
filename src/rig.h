#pragma once

#include <array>
#include <atomic>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace pb {

constexpr int rate = 48000;
constexpr int sliceSize = 64;
constexpr float muteLevelDb = -48.f;
constexpr int driveCount = 4;
constexpr int ampSlot = driveCount;
constexpr int slotCount = driveCount + 1;

struct CaptureInfo {
    std::wstring path, name;
    bool full = false;
    bool hasLite = false, hasFull = false;
    bool ampCab = false, pedal = false;
};

class Capture {
public:
    static std::unique_ptr<Capture> load(const std::wstring& path, bool preferFull);
    virtual ~Capture() = default;
    virtual void process(const float* input, float* output, int count) noexcept = 0;
    virtual void reset() noexcept = 0;
    CaptureInfo info;
};

enum Parameter {
    GateOn, GateThreshold, GateRelease,
    CompOn, CompThreshold, CompRatio, CompAttack, CompRelease, CompMakeup,
    BoostOn, BoostDb, Volume, ChorusOn, ChorusRate, ChorusDepth, ChorusMix,
    DelayOn, DelayBpm, DelayDivision, DelayMix, DelayFeedback, DelayRepeats,
    ReverbOn, ReverbMode, ReverbDecay, ReverbTone, ReverbMix, LegacyReverbFeed, // Retain the preset index.
    LegacyMainDb, LegacyOutputDb, // Keep the positions of later preset parameters.
    GateHold, CompStyle, CompSustain, CompPickAttack, CompLevel,
    DelayFilter, DelayGrit, DelaySmear, DelayModRate, DelayModDepth,
    ReverbPreDelay, ReverbMod, ReverbSize, ShimmerAmount, ShimmerPitch1, ShimmerPitch2, ShimmerMode,
    AmpBass, AmpMiddle, AmpTreble,
    InputLevelDb, OutputLevelDb, VolumeOn,
    ParameterCount
};

struct ParameterSpec {
    const wchar_t* name;
    const wchar_t* unit;
    float initial, minimum, maximum, step;
};

extern const std::array<ParameterSpec, ParameterCount> parameters;

struct EditableSlot {
    std::atomic<bool> enabled{false};
    std::atomic<float> inputDb{0}, outputDb{0};
};

enum CutTarget : int {
    CutsGate = driveCount, CutsCompressor, CutsBoost, CutsVolume,
    CutsChorus, CutsDelay, CutsReverb, CutTargetCount
};

constexpr int lowCutMin = 20, lowCutMax = 3200;
constexpr int highCutMin = 400, highCutMax = 20000;

struct CutSetting {
    int low = 0, high = 0;
    bool lowAfter = false, highAfter = true;

    bool operator==(const CutSetting&) const = default;
};

struct Readout {
    std::atomic<int> useTenthPercent{0}, peakTenthPercent{0};
    std::atomic<int> inputPeakMilli{0}, outputPeakMilli{0};
    std::atomic<unsigned> overruns{0}, driverOverloads{0}, clips{0}, inputClips{0};
    std::atomic<unsigned> longCallbackGaps{0}, longestCallbackUs{0};
    void clear() noexcept;
};

class Graph {
public:
    Graph();
    ~Graph();
    Graph(const Graph&) = delete;
    Graph& operator=(const Graph&) = delete;
    std::array<EditableSlot, slotCount> slot;
    Readout meter;

    float get(Parameter p) const noexcept;
    bool set(Parameter p, float value) noexcept;
    bool enabled(Parameter p) const noexcept { return get(p) >= 0.5f; }
    void tap(double seconds) noexcept;
    CutSetting cuts(int target) const noexcept;
    void setCuts(int target, CutSetting setting) noexcept;

    const CaptureInfo* info(int index) const noexcept;
    void install(int index, std::unique_ptr<Capture> capture);
    void collect(bool stopped);
    void resetAudio() noexcept;
    void process(const float* input, float* output, int frames) noexcept;

private:
    struct State;
    struct Retired {
        std::unique_ptr<Capture> capture;
        uint64_t after;
    };
    std::unique_ptr<State> state;
    std::array<std::atomic<float>, ParameterCount> values;
    std::atomic<uint64_t> parameterVersion{0};
    std::array<std::atomic<uint64_t>, CutTargetCount> cutValues{};
    std::array<std::atomic<Capture*>, slotCount> active{};
    std::array<std::unique_ptr<Capture>, slotCount> owned;
    std::vector<Retired> retired;
    std::atomic<uint64_t> completed{0};
    double lastTap = -10.0;
    std::array<double, 4> tapIntervals{};
    unsigned taps = 0;
};

} // namespace pb
