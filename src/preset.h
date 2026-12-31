#pragma once
#include "asio_host.h"
#include <filesystem>

namespace pb {
namespace fs = std::filesystem;

struct SlotSetting {
    std::wstring file;
    bool enabled = false, full = false;
    float input = 0, output = 0;
};

struct RigPreset {
    bool hasRetiredDrives = false;
    std::array<float, ParameterCount> parameter{};
    std::array<SlotSetting, slotCount> slot;
    std::array<CutSetting, CutTargetCount> cut{};
    static RigPreset snapshot(const Graph& graph);
    static RigPreset read(const fs::path& path);
    void write(const fs::path& path) const;
    void apply(Graph& graph) const;
};

struct MidiBinding {
    int action = 0, status = 0xb0, channel = 0, data = 0;
    bool momentary = false;
    bool armed = true;
};

struct Settings {
    AudioConfig audio;
    std::wstring midiDevice, lastPreset;
    int expressionMin = 0, expressionMax = 127;
    std::vector<MidiBinding> bindings;
    std::array<std::wstring, 128> programPaths;
    static Settings read(const fs::path& path);
    void write(const fs::path& path) const;
};

std::wstring fromUtf8(const std::string& text);
std::string toUtf8(const std::wstring& text);
} // namespace pb