#include "preset.h"

#include <algorithm>
#include <fstream>
#include <json.hpp>
#include <stdexcept>

namespace pb {
namespace {
using Json = nlohmann::json;
// Version 1 files reserve six drive positions before the amp and conventional effect cuts.
constexpr int storedAmpSlot = 6;
Json readJson(const fs::path& path) {
    std::ifstream input(path, std::ios::binary | std::ios::ate);
    if (!input || input.tellg() < 1 || input.tellg() > 1024 * 1024)
        throw std::runtime_error("Unreadable or oversized settings file.");
    input.seekg(0);
    return Json::parse(input);
}

void writeJson(const fs::path& path, const Json& data) {
    auto temp = path;
    temp += L".tmp";
    {
        std::ofstream output(temp, std::ios::binary | std::ios::trunc);
        output << data.dump(2) << "\n";
        output.close();
        if (!output) throw std::runtime_error("Could not write the file. Check that the folder is writable.");
    }
    if (!MoveFileExW(temp.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
        DeleteFileW(temp.c_str());
        throw std::runtime_error("Could not replace the file.");
    }
}

std::wstring capturePath(const fs::path& preset, const std::string& value) {
    if (value.empty()) return {};
    const fs::path model(fromUtf8(value));
    return (model.is_relative() ? preset.parent_path() / model : model).lexically_normal().wstring();
}

std::string storedPath(const fs::path& preset, const std::wstring& value) {
    if (value.empty()) return {};
    const fs::path model(value);
    const fs::path relative = model.lexically_relative(preset.parent_path());
    if (!relative.empty() && *relative.begin() != L"..") return toUtf8(relative.wstring());
    return toUtf8(model.wstring());
}
} // namespace

std::wstring fromUtf8(const std::string& text) {
    if (text.empty()) return {};
    const int n = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, text.data(), static_cast<int>(text.size()), nullptr, 0);
    if (n <= 0) return L"Invalid UTF-8 text";
    std::wstring result(n, L'\0');
    MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, text.data(), static_cast<int>(text.size()), result.data(), n);
    return result;
}
std::string toUtf8(const std::wstring& text) {
    if (text.empty()) return {};
    const int n = WideCharToMultiByte(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), nullptr, 0, nullptr, nullptr);
    std::string result(n, '\0');
    if (n) WideCharToMultiByte(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), result.data(), n, nullptr, nullptr);
    return result;
}
RigPreset RigPreset::snapshot(const Graph& graph) {
    RigPreset preset;
    for (int i = 0; i < ParameterCount; ++i) preset.parameter[i] = graph.get(static_cast<Parameter>(i));
    for (int i = 0; i < slotCount; ++i) {
        const auto* capture = graph.info(i);
        const auto& controls = graph.slot[i];
        if (capture) preset.slot[i] = {capture->path, controls.enabled.load(), capture->full,
                                      controls.inputDb.load(), controls.outputDb.load()};
    }
    for (int i=0;i<CutTargetCount;++i) preset.cut[i]=graph.cuts(i);
    return preset;
}
RigPreset RigPreset::read(const fs::path& path) {
    const auto data = readJson(path);
    if (data.value("format", "") != "MakeMyEffect preset" || data.value("version", 0) != 1)
        throw std::runtime_error("This file is not a Make My Effect preset.");
    RigPreset preset;
    const auto& p = data.at("parameters");
    if (!p.is_array()) throw std::runtime_error("Invalid parameter list.");
    for (int i = 0; i < ParameterCount; ++i)
        preset.parameter[i] = static_cast<size_t>(i) < p.size() ? p[i].get<float>() : parameters[i].initial;
    // The original preset had no character or sustainer controls. Keep its behavior on import.
    if (p.size() <= static_cast<size_t>(GateHold)) {
        preset.parameter[GateHold] = 30;
        preset.parameter[GateRelease] *= 2.3025851f;
        preset.parameter[CompStyle] = 0;
        preset.parameter[DelayFilter] = preset.parameter[DelaySmear] = preset.parameter[DelayModDepth] = 0;
        preset.parameter[ReverbPreDelay] = preset.parameter[ReverbMod] = preset.parameter[ShimmerPitch2] = 0;
    }
    const auto& s = data.at("slots");
    if (!s.is_array()) throw std::runtime_error("Invalid model list.");
    for (int i = driveCount; i < storedAmpSlot && static_cast<size_t>(i) < s.size(); ++i) {
        const auto& retired = s.at(i);
        const auto file = retired.is_object() ? retired.find("file") : retired.end();
        if (file != retired.end() && file->is_string() && !file->get_ref<const std::string&>().empty())
            preset.hasRetiredDrives = true;
    }
    for (int i = 0; i < slotCount; ++i) {
        const auto entry = static_cast<size_t>(i == ampSlot ? storedAmpSlot : i);
        if (entry >= s.size()) break;
        const auto& item = s.at(entry);
        preset.slot[i] = {capturePath(path, item.value("file", "")), item.value("enabled", false),
                          item.value("full", false), item.value("input", 0.f), item.value("output", 0.f)};
    }
    if (const auto cuts=data.find("cuts"); cuts!=data.end()) {
        if (!cuts->is_array()) throw std::runtime_error("Invalid effect filter list.");
        for (int i = 0; i < CutTargetCount; ++i) {
            const auto index = static_cast<size_t>(i < CutsGate ? i : i + storedAmpSlot - CutsGate);
            if (index >= cuts->size()) break;
            const auto& entry=cuts->at(index);
            preset.cut[i]={entry.value("low_hz",0),entry.value("high_hz",0),
                           entry.value("low_after",false),entry.value("high_after",true)};
        }
    }
    return preset;
}
void RigPreset::write(const fs::path& path) const {
    Json slots = Json::array();
    for (int i = 0; i < slotCount; ++i) {
        if (i == ampSlot)
            while (slots.size() < storedAmpSlot) slots.push_back(Json::object());
        const auto& item = slot[i];
        slots.push_back({{"file",storedPath(path,item.file)}, {"enabled",item.enabled}, {"full",item.full},
                         {"input",item.input},{"output",item.output}});
    }
    Json cuts=Json::array();
    for (int i = 0; i < CutTargetCount; ++i) {
        if (i == CutsGate)
            while (cuts.size() < storedAmpSlot) cuts.push_back(Json::object());
        const auto& item = cut[i];
        cuts.push_back({{"low_hz",item.low},{"high_hz",item.high},
                        {"low_after",item.lowAfter},{"high_after",item.highAfter}});
    }
    writeJson(path, {{"format","MakeMyEffect preset"},{"version",1},{"slots",slots},
                     {"parameters",parameter},{"cuts",cuts}});
}
void RigPreset::apply(Graph& graph) const {
    // Resolve every changed file before publishing any part of a preset.
    std::array<std::unique_ptr<Capture>, slotCount> captures;
    std::array<bool, slotCount> replace{};
    for (int i = 0; i < slotCount; ++i) {
        const auto& s = slot[i];
        const auto* old = graph.info(i);
        replace[i] = old ? old->path != s.file || old->full != s.full : !s.file.empty();
        if (replace[i] && !s.file.empty()) {
            try { captures[i] = Capture::load(s.file, s.full); }
            catch (const std::exception& problem) {
                throw std::runtime_error(toUtf8(fs::path(s.file).filename().wstring()) + ": " + problem.what());
            }
        }
    }
    for (int i = 0; i < slotCount; ++i) {
        const auto& item = slot[i];
        if (replace[i]) graph.install(i, std::move(captures[i]));
        graph.slot[i].enabled.store(item.enabled && !item.file.empty());
        graph.slot[i].inputDb.store(std::clamp(item.input, -30.0f, 24.0f));
        graph.slot[i].outputDb.store(std::clamp(item.output, -30.0f, 24.0f));
    }
    for (int i = 0; i < ParameterCount; ++i) graph.set(static_cast<Parameter>(i), parameter[i]);
    for (int i=0;i<CutTargetCount;++i) graph.setCuts(i,cut[i]);
}
Settings Settings::read(const fs::path& path) {
    Settings result;
    if (!fs::exists(path)) return result;
    const auto d = readJson(path);
    result.audio.driverId = fromUtf8(d.value("driver", ""));
    result.audio.input = std::clamp(d.value("input", 1), 0, 127);
    result.audio.outputLeft = std::clamp(d.value("left", 0), 0, 127);
    result.audio.outputRight = std::clamp(d.value("right", 1), -1, 127);
    result.audio.requestedFrames = std::clamp(d.value("frames", 256), 16, 16384);
    result.midiDevice = fromUtf8(d.value("midi", ""));
    result.lastPreset = fromUtf8(d.value("preset", ""));
    result.expressionMin = std::clamp(d.value("expression_min", 0), 0, 126);
    result.expressionMax = std::clamp(d.value("expression_max", 127), result.expressionMin + 1, 127);
    const auto mappings = d.value("bindings", Json::array());
    for (const auto& item : mappings) {
        if (result.bindings.size() >= 128) break;
        MidiBinding b{item.value("action",0),item.value("status",0xb0),item.value("channel",0),
                      item.value("data",0),item.value("momentary",false),true};
        if ((b.status == 0x90 || b.status == 0xb0) && b.channel >= 0 && b.channel <= 15 && b.data >= 0 && b.data <= 127)
            result.bindings.push_back(b);
    }
    const auto programs = d.value("programs", Json::array());
    if (programs.is_array())
        for (size_t i = 0; i < std::min(programs.size(), result.programPaths.size()); ++i)
            if (programs[i].is_string()) result.programPaths[i] = fromUtf8(programs[i].get<std::string>());
    return result;
}
void Settings::write(const fs::path& path) const {
    Json mappings = Json::array(), programs = Json::array();
    for (const auto& b : bindings)
        mappings.push_back({{"action",b.action},{"status",b.status},{"channel",b.channel},
                            {"data",b.data},{"momentary",b.momentary}});
    for (const auto& entry : programPaths) programs.push_back(toUtf8(entry));
    writeJson(path, {{"driver",toUtf8(audio.driverId)},{"input",audio.input},{"left",audio.outputLeft},
        {"right",audio.outputRight},{"frames",audio.requestedFrames},{"midi",toUtf8(midiDevice)},
        {"preset",toUtf8(lastPreset)},{"expression_min",expressionMin},{"expression_max",expressionMax},
        {"bindings",mappings},{"programs",programs}});
}
} // namespace pb