#include "rig.h"
#include "filters.h"

#include <algorithm>
#include <cmath>
#include <utility>

namespace pb {

const std::array<ParameterSpec, ParameterCount> parameters{{
    {L"Gate", L"", 0, 0, 1, 1}, {L"Threshold", L"dB", -56, -90, -15, 1}, {L"Fade", L"ms", 230, 30, 1200, 5},
    {L"Compressor", L"", 0, 0, 1, 1}, {L"Threshold", L"dB", -22, -50, 0, 1}, {L"Ratio", L":1", 3, 1, 12, .1f},
    {L"Attack", L"ms", 12, 1, 80, 1}, {L"Release", L"ms", 110, 20, 800, 5}, {L"Makeup", L"dB", 2, 0, 18, .5f},
    {L"Boost", L"", 0, 0, 1, 1}, {L"Boost", L"dB", 3, 0, 18, .5f}, {L"Volume", L"%", 100, 0, 100, 1},
    {L"Chorus", L"", 0, 0, 1, 1}, {L"Rate", L"Hz", .55f, .1f, 4, .05f},
    {L"Depth", L"ms", 2, .3f, 5, .1f}, {L"Mix", L"%", 22, 0, 100, 1},
    {L"Delay", L"", 0, 0, 1, 1}, {L"Tempo", L"BPM", 120, 40, 240, 1}, {L"Division", L"", 2, 0, 3, 1},
    {L"Wet Mix", L"%", 25, 0, 100, 1}, {L"Feedback", L"%", 45, 0, 93, 1}, {L"Repeat limit", L"", 8, 1, 12, 1},
    {L"Reverb", L"", 0, 0, 1, 1}, {L"Mode", L"", 0, 0, 1, 1}, {L"Decay", L"s", 3.2f, .35f, 16, .05f},
    {L"Tone", L"%", 50, 0, 100, 1}, {L"Wet Mix", L"%", 28, 0, 100, 1}, {L"Legacy reverb feed", L"", 1, 0, 1, 1},
    {L"Legacy main gain", L"dB", 0, -24, 6, .5f}, {L"Legacy output gain", L"dB", 0, -40, 6, .5f},
    {L"Hold", L"ms", 35, 0, 200, 5},
    {L"Style", L"", 1, 0, 1, 1}, {L"Sustain", L"%", 50, 0, 100, 1},
    {L"Attack", L"%", 42, 0, 100, 1}, {L"Level", L"dB", 0, -18, 12, .5f},
    {L"Filter", L"%", 14, 0, 100, 1}, {L"Grit", L"%", 0, 0, 100, 1},
    {L"Smear", L"%", 10, 0, 100, 1}, {L"Mod Rate", L"Hz", .52f, .1f, 4, .05f},
    {L"Mod Depth", L"%", 7, 0, 100, 1},
    {L"Pre-delay", L"ms", 18, 0, 150, 1}, {L"Mod", L"%", 20, 0, 100, 1},
    {L"Room", L"", 0, 0, 1, 1}, {L"Amount", L"%", 48, 0, 100, 1},
    {L"Voice 1", L"st", 12, -12, 24, 1}, {L"Voice 2", L"st", 7, -12, 24, 1},
    {L"Source", L"", 1, 0, 2, 1},
    {L"Bass", L"dB", 0, -12, 12, .5f}, {L"Middle", L"dB", 0, -12, 12, .5f},
    {L"Treble", L"dB", 0, -12, 12, .5f},
    {L"Input Level", L"dB", 0, muteLevelDb, 6, .5f}, {L"Output Level", L"dB", 0, muteLevelDb, 6, .5f},
    {L"Volume pedal", L"", 1, 0, 1, 1},
}};

namespace {
constexpr float pi = 3.14159265358979323846f;
constexpr float gainSmoothing = .0042f;
constexpr float bypassStep = 1.0f / 240;
constexpr float divisions[]{.5f, .75f, 1.0f, 1.5f};

float db(float value) noexcept { return std::exp2(value * .1660964047f); }
float levelGain(float value) noexcept { return value<=muteLevelDb ? 0.f : db(value); }
float lerp(float a, float b, float mix) noexcept { return a + mix * (b - a); }
float clean(float x) noexcept { return std::isfinite(x) ? std::clamp(x, -32.0f, 32.0f) : 0.0f; }
float follow(float timeMs) noexcept { return 1.0f - std::exp(-1000.0f / (rate * timeMs)); }
float ramp(float current, float target, float step) noexcept {
    return current + std::clamp(target - current, -step, step);
}

template <size_t Size>
struct Ring {
    static_assert((Size & (Size - 1)) == 0);
    std::vector<float> data = std::vector<float>(Size);
    size_t next = 0;
    int available = 0;

    void reset() noexcept { next = 0; available = 0; }
    void push(float x) noexcept {
        data[next] = x;
        next = (next + 1) & (Size - 1);
        if (available < static_cast<int>(Size)) ++available;
    }
    float read(int ago) const noexcept {
        return ago <= available ? data[(next - static_cast<size_t>(ago)) & (Size - 1)] : 0.0f;
    }
    float read(float ago) const noexcept {
        const int i = static_cast<int>(ago);
        return lerp(read(i), read(i + 1), ago - static_cast<float>(i));
    }
};

struct AllPass {
    Ring<512> ring;
    int length;
    explicit AllPass(int length) : length(length) {}
    float tick(float input) noexcept {
        constexpr float g = .56f;
        const float old = ring.read(length);
        const float result = old - input * g;
        ring.push(input + result * g);
        return result;
    }
};

struct DigitalDelay {
    Ring<1 << 21> ring;
    AllPass smear1{113}, smear2{293};
    int current = rate / 2, previous = rate / 2, tail = 0, tailFrames = 0;
    float transition = 1, feed = 0, phase = 0;
    float modDepth = 0, modRate = 0, dirt = 0, scatter = 0, filter = 0, cachedColor = -1;
    float toneMix = 0, dirtDrive = 1, dirtLevel = 1;
    std::array<float, 12> gains{}, low{}, high{}, lp{}, hp{};
    float gainFeedback=-1.f;
    int gainCount=0;

    void reset() noexcept {
        ring.reset();
        smear1.ring.reset();
        smear2.ring.reset();
        low.fill(0);
        high.fill(0);
        tail = 0;
        phase = feed = 0;
        transition = 1;
    }

    void prepare(bool on, int count, int samples, float feedback,
                 float color, float grit, float smear, float hz, float depth) noexcept {
        if ((on || tail > 0) && samples != current) {
            previous = transition < .5f ? previous : current;
            current = samples;
            transition = 0;
        }
        tailFrames = std::max(current, previous) * count + rate / 12;
        filter = color * .01f;
        toneMix = std::min(1.f, 3.f * filter);
        dirt = grit * .01f;
        dirtDrive = 1.f + 6.f * dirt;
        dirtLevel = 1.f + 1.8f * dirt;
        scatter = smear * .01f;
        modRate = hz / rate;
        modDepth = depth * .01f * (rate * .004f);
        if (gainFeedback!=feedback || gainCount!=count) {
            float gain = 1;
            for (int i = 0; i < count; ++i) {
                gains[i] = gain;
                gain *= feedback;
            }
            gainFeedback=feedback;
            gainCount=count;
        }
        if (filter != cachedColor) {
            if (cachedColor <= 0) { low.fill(0); high.fill(0); }
            // Later repeats lose more top end. The upper part of the knob thins bass.
            for (int i = 0; i < 12 && filter > 0; ++i) {
                const float wear = 1.f + .15f * i * filter;
                const float mid = std::min(1.f, filter * 2.f);
                const float top = std::max(0.f, filter * 2.f - 1.f);
                const float cut = (lerp(19000.f, 4100.f, mid) + 2500.f * top) / wear;
                const float bass = 18.f + 410.f * top * wear;
                lp[i] = 1.f - std::exp(-2 * pi * cut / rate);
                hp[i] = 1.f - std::exp(-2 * pi * bass / rate);
            }
            cachedColor = filter;
        }
    }

    float tick(float input, bool on, int count) noexcept {
        if (!on && tail == 0) return 0;
        if (on) tail = tailFrames;
        else if (--tail == 0) { reset(); return 0; }
        feed = ramp(feed, on ? 1.f : 0.f, bypassStep);
        float sway = 0;
        if (modDepth > 0) {
            phase += modRate;
            if (phase >= 1) phase -= 1;
            const float t = 1.f - 4.f * std::abs(phase - .5f);
            sway = t * (1.5f - .5f * t * t) * modDepth;
        }
        float echo = 0;
        const bool fading = transition < 1;
        for (int i = 0; i < count; ++i) {
            const int samples = current * (i + 1);
            const float offset = (i & 1) ? -sway : sway;
            const auto read = [&](int ago) {
                return modDepth > 0 ? ring.read(float(ago) + offset) : ring.read(ago);
            };
            float tap = read(samples);
            if (fading) tap = lerp(read(previous * (i + 1)), tap, transition);
            if (filter > 0) {
                low[i] += lp[i] * (tap - low[i]);
                high[i] += hp[i] * (low[i] - high[i]);
                tap = lerp(tap, low[i] - high[i], toneMix);
            }
            const float repeat = gains[i] * tap;
            if (dirt > 0) {
                const float driven = repeat * dirtDrive;
                const float saturated = driven / (1.f + std::abs(driven));
                echo += lerp(repeat, saturated, dirt) / dirtLevel;
            } else echo += repeat;
        }
        if (fading) transition = std::min(1.f, transition + 1.f / 1440);
        ring.push(input * feed);
        if (scatter > 0) {
            const float soft = smear2.tick(smear1.tick(echo));
            echo = lerp(echo, soft, .75f * scatter);
        }
        return echo;
    }
};

struct PitchVoice {
    Ring<4096> ring;
    float phase = 0, low = 0, bright = 0;
    float ratio = 1, step = 0;
    int semitones = 0;
    bool active = false;

    void configure(int pitch) noexcept {
        active = pitch != 0;
        if (pitch == semitones) return;
        semitones = pitch;
        if (!active) reset();
        ratio = std::exp2(pitch / 12.f);
        step = std::abs(ratio - 1.f) / 1536.f;
    }
    void reset() noexcept {
        ring.reset();
        phase = low = bright = 0;
    }
    float tick(float input) noexcept {
        if (!active) return 0;
        constexpr float span = 1536.f;
        phase += step;
        if (phase >= 1) phase -= 1;
        const float other = phase < .5f ? phase + .5f : phase - .5f;
        const auto read = [&](float p) { return ring.read(48.f + span * (ratio > 1 ? 1.f - p : p)); };
        const float triangle = 1.f - std::abs(2 * phase - 1);
        const float window = triangle * triangle * (3.f - 2.f * triangle);
        const float shifted = lerp(read(other), read(phase), window);
        ring.push(input);
        low += .019f * (shifted - low);
        bright += .27f * (shifted - low - bright);
        return bright;
    }
};

struct Hall {
    static constexpr std::array<int, 8> lengths{1427, 1669, 1907, 2179, 2473, 2791, 3167, 3583};
    static constexpr std::array<float, 8> signs{1, -1, 1, 1, -1, 1, -1, -1};
    std::array<Ring<8192>, 8> lines;
    Ring<8192> predelay;
    std::array<float, 8> low{}, feedback{};
    AllPass early1{157}, early2{271}, early3{421};
    PitchVoice pitch1, pitch2;
    float feed = 0, shimmerMix = 0, phase = 0, space = 0, pre = 0;
    float size = 0, delay = 0, damping = .3f, modulation = 0, amount = .5f;
    float cachedDecay = -1, cachedTone = -1, cachedSize = -1;
    bool inputPitch = false, tankPitch = true;
    int tail = 0, tailFrames = 0;

    void prepare(float seconds, float tone, float ms, float mod, bool arena, float blend,
                 int first, int second, int mode) noexcept {
        size = arena ? 1.f : 0.f;
        delay = ms * (rate * .001f);
        modulation = mod * .045f;
        amount = blend * .01f;
        inputPitch = mode != 1;
        tankPitch = mode != 0;
        pitch1.configure(first);
        pitch2.configure(second);
        if (cachedDecay != seconds || cachedSize != size) {
            for (int i = 0; i < 8; ++i)
                feedback[i] = std::exp(-6.907755f * lengths[i] * (1.f + .45f * size) / (rate * seconds));
            tailFrames = static_cast<int>((seconds * 1.55f + 1.1f) * rate);
            cachedDecay = seconds;
            cachedSize = size;
        }
        if (cachedTone != tone) {
            damping = 1.f - std::exp(-2 * pi * (950.f + tone * 74.f) / rate);
            cachedTone = tone;
        }
    }

    void clear() noexcept {
        for (auto& line : lines) line.reset();
        predelay.reset();
        early1.ring.reset();
        early2.ring.reset();
        early3.ring.reset();
        pitch1.reset();
        pitch2.reset();
        low.fill(0);
        phase = 0;
        space = size;
        pre = delay;
    }

    float tick(float input, bool on, bool shimmer) noexcept {
        if (!on && tail == 0) return 0;
        if (on) tail = tailFrames;
        else if (--tail == 0) { clear(); return 0; }
        feed = ramp(feed, on ? 1.f : 0.f, bypassStep);
        shimmerMix = ramp(shimmerMix, shimmer ? amount : 0.f, 1.f / 1920);
        space = lerp(space, size, .0008f);
        pre = lerp(pre, delay, .004f);
        input *= feed;
        const float early = pre < 1 ? lerp(input, predelay.read(1), pre) : predelay.read(pre);
        predelay.push(input);
        const float diffused = early3.tick(early2.tick(early1.tick(early)));
        constexpr float phaseStep = .53f / rate;
        phase += phaseStep;
        if (phase >= 1) phase -= 1;
        std::array<float, 8> y{};
        float wetHall = 0;
        for (int i = 0; i < 8; ++i) {
            float ph = phase + i * .125f;
            if (ph >= 1) ph -= 1;
            const float wave = 1.f - 4.f * std::abs(ph - .5f);
            const float t = lengths[i] * (1.f + .45f * space) + wave * modulation;
            const float read = lines[i].read(t);
            low[i] += damping * (read - low[i]);
            y[i] = low[i];
            wetHall += signs[(i+3)&7] * y[i] * .255f;
        }
        float octaveWet = 0;
        if (shimmerMix > 0 && (pitch1.active || pitch2.active)) {
            const float excitation = (tankPitch ? wetHall : 0.f) + (inputPitch ? .55f * diffused : 0.f);
            const float voiceGain = pitch1.active && pitch2.active ? .68f : 1.f;
            octaveWet = (pitch1.tick(excitation) + pitch2.tick(excitation)) * voiceGain * shimmerMix;
        } else if (pitch1.ring.available || pitch2.ring.available) {
            pitch1.reset();
            pitch2.reset();
        }
        // Orthogonal feedback spreads each reflection across the tank without boosting energy.
        const auto butterfly=[&y](int i,int j) {
            const float a=y[i], b=y[j];
            y[i]=a+b;
            y[j]=a-b;
        };
        for (int i=0;i<8;i+=2) butterfly(i,i+1);
        for (int base=0;base<8;base+=4) {
            butterfly(base,base+2);
            butterfly(base+1,base+3);
        }
        for (int i=0;i<4;++i) butterfly(i,i+4);
        const float regen = tankPitch ? shimmerMix : 0.f;
        const float injection = .20f * diffused + .058f * octaveWet;
        for (int i = 0; i < 8; ++i) {
            const float decay = feedback[i] * (1.f - .20f * regen);
            lines[i].push(.353553391f * decay * y[i] + signs[i] * injection);
        }
        return wetHall + .51f * octaveWet;
    }
};

struct SlotAudio {
    Capture* previous = nullptr;
    bool needsReset = false;
    float mix = 0, input = 1, output = 1, inDb = 0, outDb = 0, inTarget = 1, outTarget = 1;
};

struct BlockControls {
    uint64_t revision=UINT64_MAX;
    std::array<float,ParameterCount> p{};
    bool gate=false, comp=false, chorus=false, delay=false, reverb=false, sustainMode=false, volumeOn=true;
    int holdFrames=0, repeats=0, delaySamples=0;
    float gateOpen=1, gateClosed=.71f, gateRelease=0, compAttack=0, compRelease=0;
    float compThreshold=0, compSlope=0, makeup=1, boost=1, volume=1, chMix=0, delayMix=0, reverbMix=0;
    float inputLevel=1, outputLevel=1, chorusRate=0, chorusDepth=0;

    void refresh(const std::array<std::atomic<float>,ParameterCount>& values,uint64_t version) noexcept {
        if (revision==version) return;
        revision=version;
        for (int i=0;i<ParameterCount;++i) p[i]=values[i].load(std::memory_order_relaxed);
        gate=p[GateOn]>=.5f;
        comp=p[CompOn]>=.5f;
        chorus=p[ChorusOn]>=.5f;
        delay=p[DelayOn]>=.5f;
        reverb=p[ReverbOn]>=.5f;
        gateOpen=gate ? db(p[GateThreshold]) : 1.f;
        gateClosed=gateOpen*.71f;
        holdFrames=static_cast<int>(p[GateHold]*(rate*.001f));
        // Fade represents a 20 dB gain transition, with a smooth remaining tail.
        gateRelease=gate ? follow(p[GateRelease]/2.3025851f) : 0;
        sustainMode=p[CompStyle]>=.5f;
        const float sustain=p[CompSustain]*.01f;
        const float pick=p[CompPickAttack]*.01f;
        compAttack=comp ? follow(sustainMode ? 1.5f+38.f*pick*pick : p[CompAttack]) : 0;
        compRelease=comp ? follow(sustainMode ? 85.f+255.f*sustain : p[CompRelease]) : 0;
        compThreshold=sustainMode ? -13.f-32.f*sustain : p[CompThreshold];
        compSlope=1.f-1.f/(sustainMode ? 2.f+5.f*sustain : p[CompRatio]);
        makeup=comp ? db(sustainMode ? p[CompLevel]+1.f+13.f*sustain : p[CompMakeup]) : 1;
        boost=p[BoostOn]>=.5f ? db(p[BoostDb]) : 1;
        // Audio taper, exact heel mute and unity at toe: about -21 dB at midpoint.
        volumeOn=p[VolumeOn]>=.5f;
        volume=volumeOn ? std::expm1(p[Volume]*.04605170186f)/99.f : 1.f;
        inputLevel=levelGain(p[InputLevelDb]);
        outputLevel=levelGain(p[OutputLevelDb]);
        chMix=chorus ? p[ChorusMix]*.01f : 0;
        chorusRate=p[ChorusRate]/rate;
        chorusDepth=p[ChorusDepth];
        delayMix=p[DelayMix]*.01f;
        reverbMix=p[ReverbMix]*.01f;
        repeats=static_cast<int>(p[DelayRepeats]);
        delaySamples=static_cast<int>(rate*60.f*divisions[static_cast<int>(p[DelayDivision])]/p[DelayBpm]);
    }
};

} // namespace

struct Graph::State {
    BlockControls controls;
    std::array<SlotAudio, slotCount> capture;
    std::array<dsp::EffectCuts, CutTargetCount> cutFilters;
    dsp::AmpTone ampTone;
    DigitalDelay delay;
    Hall reverb;
    Ring<2048> chorus;
    float chorusPhase = 0, chorusWet = 0;
    float gateEnvelope = 0, gateGain = 1;
    int gateHold = 0;
    bool gateOpen = false;
    float compEnvelope = 0, compGain = 1, compTarget = 1, compBass = 0;
    unsigned compCounter = 0;
    float boost = 1, volume = 1, delayReturn = 0, reverbReturn = 0;
    float inputLevel = 1, outputLevel = 1;
};

void Readout::clear() noexcept {
    useTenthPercent = 0; peakTenthPercent = 0; inputPeakMilli = 0; outputPeakMilli = 0;
    overruns=0; driverOverloads=0; clips=0; inputClips=0;
    longCallbackGaps=0; longestCallbackUs=0;
}
Graph::Graph() : state(std::make_unique<State>()) {
    for (int i = 0; i < ParameterCount; ++i) values[i] = parameters[i].initial;
    for (int i = 0; i < CutTargetCount; ++i) setCuts(i, {});
}
Graph::~Graph() = default;

float Graph::get(Parameter p) const noexcept { return values[p].load(std::memory_order_relaxed); }
bool Graph::set(Parameter p, float value) noexcept {
    if (!std::isfinite(value)) return false;
    const auto& spec=parameters[p];
    const float adjusted=std::clamp(value,spec.minimum,spec.maximum);
    if (values[p].exchange(adjusted,std::memory_order_relaxed)==adjusted) return false;
    parameterVersion.fetch_add(1,std::memory_order_release);
    return true;
}

CutSetting Graph::cuts(int target) const noexcept {
    if (target < 0 || target >= CutTargetCount) return {};
    const auto value = cutValues[target].load(std::memory_order_relaxed);
    return {static_cast<int>(value & 0xffff), static_cast<int>((value >> 16) & 0xffff),
            (value & (uint64_t{1} << 32)) != 0, (value & (uint64_t{1} << 33)) != 0};
}

void Graph::setCuts(int target, CutSetting setting) noexcept {
    if (target < 0 || target >= CutTargetCount) return;
    const auto hz = [](int value,int low,int high) {
        return static_cast<uint64_t>(value <= 0 ? 0 : std::clamp(value,low,high));
    };
    const uint64_t packed = hz(setting.low,lowCutMin,lowCutMax) |
                            (hz(setting.high,highCutMin,highCutMax) << 16) |
                            (uint64_t{setting.lowAfter} << 32) | (uint64_t{setting.highAfter} << 33);
    cutValues[target].store(packed,std::memory_order_relaxed);
}

void Graph::tap(double seconds) noexcept {
    const double delta = seconds - lastTap;
    lastTap = seconds;
    if (delta < .24 || delta > 1.65) {
        if (delta > 1.65) taps = 0;
        return;
    }
    tapIntervals[taps++ % tapIntervals.size()] = delta;
    const auto count = std::min<unsigned>(taps, tapIntervals.size());
    double sum = 0;
    for (unsigned i = 0; i < count; ++i) sum += tapIntervals[i];
    set(DelayBpm, static_cast<float>(60 * count / sum));
}

const CaptureInfo* Graph::info(int index) const noexcept {
    return owned[index] ? &owned[index]->info : nullptr;
}
void Graph::install(int index, std::unique_ptr<Capture> incoming) {
    // Keep the previously published model alive until any in-flight callback has completed.
    if (owned[index]) retired.reserve(retired.size() + 1);
    auto old = std::move(owned[index]);
    owned[index] = std::move(incoming);
    active[index].store(owned[index].get(), std::memory_order_release);
    if (old) retired.push_back({std::move(old), completed.load(std::memory_order_acquire) + 2});
    if (!owned[index]) slot[index].enabled.store(false, std::memory_order_relaxed);
}
void Graph::collect(bool stopped) {
    const auto done = completed.load(std::memory_order_acquire);
    retired.erase(std::remove_if(retired.begin(), retired.end(), [&](const auto& item) {
        return stopped || done >= item.after;
    }), retired.end());
}
void Graph::resetAudio() noexcept {
    auto& s = *state;
    for (int i = 0; i < slotCount; ++i) {
        s.capture[i] = SlotAudio{};
        if (owned[i]) owned[i]->reset();
    }
    s.cutFilters = {};
    s.ampTone = {};
    s.chorus.reset(); s.chorusWet = 0; s.chorusPhase = 0;
    s.delay.reset();
    s.reverb.clear(); s.reverb.tail = 0; s.reverb.feed = 0; s.reverb.shimmerMix = 0;
    s.gateEnvelope = s.compEnvelope = s.compBass = 0;
    s.gateHold = 0; s.gateOpen = false; s.gateGain = s.compGain = s.compTarget = 1;
    s.boost = 1; s.volume = 1;
    s.delayReturn = get(DelayMix)*.01f;
    s.reverbReturn = get(ReverbMix)*.01f;
    s.inputLevel = levelGain(get(InputLevelDb));
    s.outputLevel = levelGain(get(OutputLevelDb));
    collect(true);
}

void Graph::process(const float* input, float* output, int frames) noexcept {
    auto& s = *state;
    // The ASIO callback reuses derived control values until a user setting changes.
    auto& controls=s.controls;
    controls.refresh(values,parameterVersion.load(std::memory_order_acquire));
    const auto& p=controls.p;
    const bool gate=controls.gate, comp=controls.comp, chorus=controls.chorus;
    const bool delay=controls.delay, reverb=controls.reverb, sustainMode=controls.sustainMode;
    const int repeats=controls.repeats, delaySamples=controls.delaySamples, holdFrames=controls.holdFrames;
    const float gateOpen=controls.gateOpen, gateClosed=controls.gateClosed, gateRelease=controls.gateRelease;
    const float compAttack=controls.compAttack, compRelease=controls.compRelease;
    const float compThreshold=controls.compThreshold, compSlope=controls.compSlope, makeup=controls.makeup;
    const float boost=controls.boost, volume=controls.volume, chMix=controls.chMix;
    const float delayMix=controls.delayMix, reverbMix=controls.reverbMix;
    const float inputLevel=controls.inputLevel, outputLevel=controls.outputLevel;
    if (delay || s.delay.tail)
        s.delay.prepare(delay, repeats, delaySamples, p[DelayFeedback] * .01f, p[DelayFilter],
                        p[DelayGrit], p[DelaySmear], p[DelayModRate], p[DelayModDepth]);
    if (reverb || s.reverb.tail)
        s.reverb.prepare(p[ReverbDecay], p[ReverbTone], p[ReverbPreDelay], p[ReverbMod],
                         p[ReverbSize] >= .5f, p[ShimmerAmount], static_cast<int>(p[ShimmerPitch1]),
                         static_cast<int>(p[ShimmerPitch2]), static_cast<int>(p[ShimmerMode]));

    std::array<Capture*, slotCount> models{};
    std::array<bool, slotCount> on{};
    std::array<float, slotCount> inTrim{}, outTrim{};
    for (int i = 0; i < slotCount; ++i) {
        models[i] = active[i].load(std::memory_order_acquire);
        on[i] = slot[i].enabled.load(std::memory_order_relaxed);
        if (models[i] && (on[i] || s.capture[i].mix > 0)) {
            auto& st=s.capture[i];
            const float inputDb=slot[i].inputDb.load(std::memory_order_relaxed);
            const float outputDb=slot[i].outputDb.load(std::memory_order_relaxed);
            if (st.inDb!=inputDb) { st.inDb=inputDb; st.inTarget=db(inputDb); }
            if (st.outDb!=outputDb) { st.outDb=outputDb; st.outTarget=db(outputDb); }
            inTrim[i]=st.inTarget;
            outTrim[i]=st.outTarget;
        }
    }

    auto& eq = s.cutFilters;
    for (int i = 0; i < driveCount; ++i)
        eq[i].configure(cuts(i),models[i] && (on[i] || s.capture[i].mix>0));
    eq[CutsGate].configure(cuts(CutsGate),gate);
    eq[CutsCompressor].configure(cuts(CutsCompressor),comp);
    eq[CutsBoost].configure(cuts(CutsBoost),p[BoostOn]>=.5f);
    eq[CutsVolume].configure(cuts(CutsVolume),controls.volumeOn);
    eq[CutsChorus].configure(cuts(CutsChorus),chorus);
    eq[CutsDelay].configure(cuts(CutsDelay),delay || s.delay.tail>0);
    eq[CutsReverb].configure(cuts(CutsReverb),reverb || s.reverb.tail>0);
    s.ampTone.configure(p[AmpBass],p[AmpMiddle],p[AmpTreble],
                        models[ampSlot] && (on[ampSlot] || s.capture[ampSlot].mix>0));

    std::array<bool,CutTargetCount> pre{}, post{};
    for (int i = 0; i < CutTargetCount; ++i) {
        pre[i]=eq[i].preActive();
        post[i]=eq[i].postActive();
    }
    const bool ampEqActive=s.ampTone.active();
    float inPeak = 0, outPeak = 0;
    unsigned clipped=0, clippedInput=0;
    for (int offset = 0; offset < frames; offset += sliceSize) {
        const int n = std::min(sliceSize, frames - offset);
        std::array<float, sliceSize> signal, trimmed, modeled;
        for (int j = 0; j < n; ++j) {
            float x = clean(input[offset + j]);
            clippedInput+=std::abs(x)>=.999f;
            if (s.inputLevel!=inputLevel) s.inputLevel=ramp(s.inputLevel,inputLevel,bypassStep);
            x*=s.inputLevel;
            inPeak=std::max(inPeak,std::abs(x));
            if (pre[CutsGate]) x=eq[CutsGate].pre(x);
            if (gate) {
                const float level = std::abs(x);
                s.gateEnvelope = lerp(s.gateEnvelope, level, level > s.gateEnvelope ? .04f : .0009f);
                if (s.gateEnvelope >= gateOpen) s.gateOpen = true;
                if (s.gateOpen && s.gateEnvelope >= gateClosed) s.gateHold = holdFrames;
                else if (s.gateHold > 0) --s.gateHold;
                else s.gateOpen = false;
                const float target = s.gateOpen ? 1.f : 0.f;
                s.gateGain = lerp(s.gateGain, target, target > s.gateGain ? .016f : gateRelease);
            } else s.gateGain = lerp(s.gateGain, 1.f, gainSmoothing);
            x *= s.gateGain;
            if (post[CutsGate]) x=eq[CutsGate].post(x);
            if (pre[CutsCompressor]) x=eq[CutsCompressor].pre(x);
            if (comp) {
                float detector = x;
                if (sustainMode) {
                    s.compBass += .0065f * (x - s.compBass);
                    detector -= .85f * s.compBass;
                }
                const float square = detector * detector;
                s.compEnvelope = lerp(s.compEnvelope, square, square > s.compEnvelope ? compAttack : compRelease);
                if ((s.compCounter++ & 7) == 0) {
                    const float over = 3.0102999566f * std::log2(std::max(s.compEnvelope, 1.0e-12f)) - compThreshold;
                    const float knee = std::clamp(over + 3.f, 0.f, 6.f);
                    const float effective = knee * knee / 12.f + std::max(0.f, over - 3.f);
                    s.compTarget = db(-effective * compSlope) * makeup;
                }
            } else s.compTarget = 1;
            s.compGain = lerp(s.compGain, s.compTarget, gainSmoothing);
            x *= s.compGain;
            signal[j] = post[CutsCompressor] ? eq[CutsCompressor].post(x) : x;
        }

        for (int i = 0; i < slotCount; ++i) {
            auto& st = s.capture[i];
            auto* model = models[i];
            if (st.previous != model) {
                st.previous = model;
                st.needsReset = false; // The loader and resetAudio prewarm new histories off the callback.
                st.mix = 0; st.input = inTrim[i]; st.output = outTrim[i];
            }
            if (!model || (!on[i] && st.mix <= 0)) continue;
            if (on[i] && st.mix <= 0 && st.needsReset) model->reset();
            st.needsReset = true;
            const float mixTarget=on[i] ? 1.f : 0.f;
            const bool fading=st.mix!=mixTarget;
            const bool drive=i<driveCount;
            const bool drivePre=drive && pre[i], drivePost=drive && post[i];
            const bool smoothingInput=lerp(st.input,inTrim[i],gainSmoothing)!=st.input;
            const bool smoothingOutput=lerp(st.output,outTrim[i],gainSmoothing)!=st.output;
            for (int j = 0; j < n; ++j) {
                if (smoothingInput) st.input=lerp(st.input,inTrim[i],gainSmoothing);
                const float sent=drivePre ? eq[i].pre(signal[j]) : signal[j];
                trimmed[j] = sent * st.input;
            }
            model->process(trimmed.data(), modeled.data(), n);
            for (int j = 0; j < n; ++j) {
                if (fading) st.mix=ramp(st.mix,mixTarget,bypassStep);
                if (smoothingOutput) st.output=lerp(st.output,outTrim[i],gainSmoothing);
                float x=clean(modeled[j]);
                if (drivePost) x=eq[i].post(x);
                if (!drive && ampEqActive) x=s.ampTone.tick(x);
                signal[j] = lerp(signal[j], x * st.output, st.mix);
            }
        }
        for (int j = 0; j < n; ++j) {
            s.boost = lerp(s.boost, boost, gainSmoothing);
            s.volume = lerp(s.volume, volume, gainSmoothing);
            float x = signal[j];
            if (pre[CutsBoost]) x=eq[CutsBoost].pre(x);
            x *= s.boost;
            if (post[CutsBoost]) x=eq[CutsBoost].post(x);
            if (pre[CutsVolume]) x=eq[CutsVolume].pre(x);
            x *= s.volume;
            if (post[CutsVolume]) x=eq[CutsVolume].post(x);
            if (pre[CutsChorus]) x=eq[CutsChorus].pre(x);
            if (chorus || s.chorusWet > .0001f) {
                s.chorusWet = lerp(s.chorusWet, chMix, gainSmoothing);
                s.chorusPhase += controls.chorusRate;
                if (s.chorusPhase >= 1) s.chorusPhase -= 1;
                const float triangle = 1.f - 4.f * std::abs(s.chorusPhase - .5f);
                const float tap = (13.f + controls.chorusDepth * triangle) * (rate / 1000.f);
                const float delayed = s.chorus.read(tap);
                s.chorus.push(x);
                x = lerp(x, delayed, s.chorusWet * .65f);
            } else s.chorus.reset();
            if (post[CutsChorus]) x=eq[CutsChorus].post(x);
            const float delaySend=pre[CutsDelay] ? eq[CutsDelay].pre(x) : x;
            float delayWet=s.delay.tick(delaySend,delay,repeats);
            if (post[CutsDelay]) delayWet=eq[CutsDelay].post(delayWet);
            s.delayReturn=ramp(s.delayReturn,delayMix,bypassStep);
            const float postDelay=x+delayWet*s.delayReturn;

            const float reverbSend=pre[CutsReverb] ? eq[CutsReverb].pre(postDelay) : postDelay;
            float reverbWet=s.reverb.tick(reverbSend,reverb,p[ReverbMode]>=.5f);
            if (post[CutsReverb]) reverbWet=eq[CutsReverb].post(reverbWet);
            s.reverbReturn=ramp(s.reverbReturn,reverbMix,bypassStep);
            if (s.outputLevel!=outputLevel) s.outputLevel=ramp(s.outputLevel,outputLevel,bypassStep);
            const float sample = clean((postDelay+reverbWet*s.reverbReturn)*s.outputLevel);
            outPeak = std::max(outPeak, std::abs(sample));
            if (std::abs(sample) > 1.f) ++clipped;
            output[offset + j] = std::clamp(sample, -1.f, 1.f);
        }
    }
    meter.inputPeakMilli.store(static_cast<int>(inPeak * 1000), std::memory_order_relaxed);
    meter.outputPeakMilli.store(static_cast<int>(outPeak * 1000), std::memory_order_relaxed);
    if (clipped) meter.clips.fetch_add(clipped, std::memory_order_relaxed);
    if (clippedInput) meter.inputClips.fetch_add(clippedInput,std::memory_order_relaxed);
    completed.fetch_add(1, std::memory_order_release);
}

} // namespace pb