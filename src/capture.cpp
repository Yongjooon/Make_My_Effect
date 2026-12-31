#include "rig.h"

#include <cmath>
#include <filesystem>
#include <fstream>
#include <stdexcept>
#include <json.hpp>
#include <nam_a2lite.h>
#include <nam_a2full.h>

namespace pb {
namespace {
using Json = nlohmann::json;

class Lite final : public Capture {
    nam_a2lite_weights_t weights{};
    nam_a2lite_state_t state{};
    nam_a2lite_t engine{};

public:
    explicit Lite(const std::vector<float>& data) {
        if (nam_a2lite_load_weights(&weights, data.data(), static_cast<int>(data.size())) != 0)
            throw std::runtime_error("Invalid A2 Lite weights.");
        nam_a2lite_init(&engine, &weights, &state);
        nam_a2lite_prewarm(&engine);
    }
    void process(const float* input, float* output, int count) noexcept override {
        nam_a2lite_process(&engine, &input, &output, count);
    }
    void reset() noexcept override { nam_a2lite_prewarm(&engine); }
};

class Full final : public Capture {
    nam_a2full_weights_t weights{};
    nam_a2full_state_t state{};
    nam_a2full_t engine{};

public:
    explicit Full(const std::vector<float>& data) {
        if (nam_a2full_load_weights(&weights, data.data(), static_cast<int>(data.size())) != 0)
            throw std::runtime_error("Invalid A2 Full weights.");
        nam_a2full_init(&engine, &weights, &state);
        nam_a2full_prewarm(&engine);
    }
    void process(const float* input, float* output, int count) noexcept override {
        nam_a2full_process(&engine, &input, &output, count);
    }
    void reset() noexcept override { nam_a2full_prewarm(&engine); }
};

bool off(const Json& value) {
    return value.is_null() || value == false ||
           (value.is_object() && value.value("active", false) == false);
}

// Weight count alone cannot distinguish WaveNet architectures.
int a2Channels(const Json& model, int containerRate) {
    if (model.value("architecture", "") != "WaveNet" || model.value("sample_rate", containerRate) != rate)
        return 0;
    const auto& cfg = model.at("config");
    const auto& layers = cfg.at("layers");
    if (!layers.is_array() || layers.size() != 1 || !off(cfg.value("head", Json{}))) return 0;
    const auto& layer = layers.at(0);
    const int c = layer.value("channels", 0);
    if ((c != 3 && c != 8) || layer.value("bottleneck", c) != c ||
        layer.value("input_size", 0) != 1 || layer.value("condition_size", 0) != 1 ||
        layer.value("groups_input", 1) != 1 || layer.value("groups_input_mixin", 1) != 1) return 0;
    const auto& head = layer.at("head");
    if (head.value("out_channels", 0) != 1 || head.value("kernel_size", 0) != 16 ||
        !head.value("bias", false) || !off(layer.value("head1x1", Json{}))) return 0;
    const auto mix = layer.value("layer1x1", Json::object());
    if (!mix.is_object() || !mix.value("active", false) || mix.value("groups", 1) != 1) return 0;
    constexpr std::array<int, 23> dilations{1,3,7,17,41,101,239,1,3,7,17,41,101,239,1,13,1,3,7,17,41,101,239};
    if (layer.at("dilations") != Json(dilations)) return 0;
    const auto& kernels = layer.at("kernel_sizes");
    if (!kernels.is_array() || kernels.size() != dilations.size()) return 0;
    for (size_t i = 0; i < kernels.size(); ++i)
        if (kernels[i] != (i == 14 || i == 15 ? 15 : 6)) return 0;
    const auto isActivation = [](const Json& a) {
        return a.is_object() && a.value("type", "") == "LeakyReLU" &&
               std::abs(a.value("negative_slope", 0.0) - 0.01) < 0.000001;
    };
    const auto& a = layer.at("activation");
    if (a.is_array()) {
        if (a.size() != dilations.size()) return 0;
        for (const auto& item : a) if (!isActivation(item)) return 0;
    } else if (!isActivation(a)) return 0;
    const auto gates = layer.value("gating_mode", Json("none"));
    if (gates.is_array()) {
        if (gates.size() != dilations.size()) return 0;
        for (const auto& g : gates) if (g != "none") return 0;
    } else if (gates != "none") return 0;
    for (const auto* key : {"conv_pre_film", "conv_post_film", "input_mixin_pre_film",
                           "input_mixin_post_film", "activation_pre_film", "activation_post_film",
                           "layer1x1_post_film", "head1x1_post_film"})
        if (!off(layer.value(key, Json{}))) return 0;
    const auto& w = model.at("weights");
    return w.is_array() && w.size() == (c == 3 ? 1871u : 12146u) ? c : 0;
}
}

std::unique_ptr<Capture> Capture::load(const std::wstring& path, bool preferFull) {
    const std::filesystem::path file(path);
    std::ifstream stream(file, std::ios::binary | std::ios::ate);
    if (!stream) throw std::runtime_error("Could not open the NAM file.");
    if (stream.tellg() <= 0 || stream.tellg() > 16 * 1024 * 1024)
        throw std::runtime_error("NAM file is empty or larger than 16 MB.");
    stream.seekg(0);
    const auto root = Json::parse(stream);
    const auto metadata = root.value("metadata", Json{});
    const auto gear = metadata.is_object() ? metadata.value("gear_type", "") : "";
    const int r = root.value("sample_rate", rate);
    const Json* lite = nullptr;
    const Json* full = nullptr;
    const auto inspect = [&](const Json& model) {
        const int c = a2Channels(model, r);
        if (c == 3 && !lite) lite = &model;
        if (c == 8 && !full) full = &model;
    };
    if (root.value("architecture", "") == "SlimmableContainer") {
        const auto& models = root.at("config").at("submodels");
        if (!models.is_array()) throw std::runtime_error("Invalid NAM container.");
        for (const auto& entry : models) inspect(entry.at("model"));
    } else {
        inspect(root);
    }
    const Json* chosen = preferFull && full ? full : lite ? lite : full;
    if (!chosen)
        throw std::runtime_error("Unsupported model. Choose a standard 48 kHz NAM A2 Lite or A2 Full capture.");
    const auto& weights = chosen->at("weights");
    std::vector<float> data;
    data.reserve(weights.size());
    for (const auto& weight : weights) {
        if (!weight.is_number()) throw std::runtime_error("NAM weights must be numeric.");
        const auto f = weight.get<float>();
        if (!std::isfinite(f)) throw std::runtime_error("NAM contains non-finite weights.");
        data.push_back(f);
    }
    std::unique_ptr<Capture> result;
    if (chosen == full) result = std::make_unique<Full>(data);
    else result = std::make_unique<Lite>(data);
    result->info = { path, file.stem().wstring(), chosen == full, lite != nullptr, full != nullptr,
                     gear == "amp_cab" || gear == "amp-cab", gear == "pedal" };
    return result;
}
}
