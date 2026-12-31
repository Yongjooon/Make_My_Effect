#include "preset.h"
#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <iomanip>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <xmmintrin.h>

using namespace pb;
namespace {
using Clock=std::chrono::steady_clock;
constexpr double pi=3.14159265358979323846;

void verify(bool pass,const char* check) {
    if (!pass) throw std::runtime_error(check);
    std::cout<<"PASS  "<<check<<'\n';
}

std::vector<float> render(Graph& rig,const std::vector<float>& input,int block=128) {
    std::vector<float> output(input.size());
    for (size_t pos=0;pos<input.size();pos+=block) {
        const int n=static_cast<int>(std::min(input.size()-pos,static_cast<size_t>(block)));
        rig.process(input.data()+pos,output.data()+pos,n);
    }
    return output;
}
double energy(const std::vector<float>& signal,int start,int end) {
    double sum=0;
    for (int i=start;i<end;++i) sum+=double(signal[i])*signal[i];
    return sum;
}
void checkCapture(const fs::path& model) {
    auto lite=Capture::load(model.wstring(),false);
    auto full=Capture::load(model.wstring(),true);
    std::cout<<"Model: "<<toUtf8(lite->info.name)<<"  "
             <<(lite->info.hasLite?"Lite ":"")<<(full->info.hasFull?"Full":"")<<"\n";
    for (const auto& a:{lite.get(),full.get()}) {
        std::vector<float> source(4096), first(4096), second(4096);
        for (size_t i=0;i<source.size();++i)
            source[i]=.18f*static_cast<float>(std::sin(i*.084)+.23*std::sin(i*.22));
        a->reset();
        for (int i=0;i<4096;i+=64) a->process(source.data()+i,first.data()+i,64);
        a->reset();
        for (int i=0;i<4096;i+=19) a->process(source.data()+i,second.data()+i,std::min(4096-i,19));
        double worst=0;
        for (size_t j=0;j<first.size();++j) {
            if (!std::isfinite(first[j]) || !std::isfinite(second[j])) throw std::runtime_error("Non-finite NAM output");
            worst=std::max(worst,std::abs(double(first[j])-second[j]));
        }
        verify(worst<.0002 && energy(first,512,4096)>1.e-7,
               a->info.full?"A2 Full is finite, audible and block-size independent":
                            "A2 Lite is finite, audible and block-size independent");
    }
}

void checkProbeAndMeters() {
    LatencyProbe probe;
    constexpr int frames=64, lag=213;
    std::array<float,frames> input{},output{};
    std::vector<float> sent(LatencyProbe::captureFrames+frames);
    probe.prepare();
    float loudest=0;
    for (int i=0;i<LatencyProbe::captureFrames;i+=frames) {
        for (int j=0;j<frames;++j)
            input[j]=i+j>=lag ? -.48f*sent[i+j-lag]+.0003f : .0003f;
        probe.process(input.data(),output.data(),frames);
        std::copy(output.begin(),output.end(),sent.begin()+i);
        for (const float y:output) loudest=std::max(loudest,std::abs(y));
    }
    const auto measured=probe.result();
    verify(measured.reliable && measured.detected==4 && measured.samples==lag && measured.spread==0 &&
           std::abs(measured.milliseconds()-4.4375)<1.e-6,
           "round-trip test measures a simulated attenuated, inverted loopback at the right sample");
    input.fill(.90f);
    probe.process(input.data(),output.data(),frames);
    verify(loudest<=.0451f && std::all_of(output.begin(),output.end(),[](float y){return y==0;}),
           "loopback test uses low-level pulses and never returns input to the output");

    probe.prepare();
    input.fill(.0008f);
    for (int i=0;i<LatencyProbe::captureFrames;i+=frames)
        probe.process(input.data(),output.data(),frames);
    verify(!probe.result().reliable,"round-trip test rejects a missing return signal");

    Graph rig;
    input.fill(.9997f);
    rig.process(input.data(),output.data(),frames);
    verify(rig.meter.inputClips.load()==frames && rig.meter.clips.load()==0,
           "input near full scale is counted independently from output clipping");
    input.fill(.8f);
    rig.set(BoostOn,1);
    rig.set(BoostDb,6);
    for (int i=0;i<24;++i) rig.process(input.data(),output.data(),frames);
    verify(rig.meter.inputClips.load()==frames && rig.meter.clips.load()>0,
           "a live gain change updates cached controls and only increments output clips");

    Graph levels;
    input.fill(.5f);
    levels.set(InputLevelDb,-6);
    levels.set(OutputLevelDb,6);
    levels.resetAudio();
    levels.process(input.data(),output.data(),frames);
    verify(std::abs(output.back()-.5f)<1.e-5 && levels.meter.inputPeakMilli.load()==250 &&
           std::abs(levels.meter.outputPeakMilli.load()-500)<=1,
           "input and output faders act at separate points and their meters follow both levels");
    levels.set(OutputLevelDb,muteLevelDb);
    for (int i=0;i<10;++i) levels.process(input.data(),output.data(),frames);
    verify(output.back()==0 && levels.meter.inputPeakMilli.load()==250 && levels.meter.outputPeakMilli.load()==0,
           "output fader mutes after the signal chain without changing the input");
    levels.set(OutputLevelDb,0);
    levels.set(InputLevelDb,muteLevelDb);
    levels.resetAudio();
    input.fill(.9997f);
    levels.process(input.data(),output.data(),frames);
    verify(output.back()==0 && levels.meter.inputPeakMilli.load()==0 && levels.meter.inputClips.load()==frames,
           "input fader mutes the rig while the hardware-input peak counter still detects saturation");
}

void checkEffects() {
    constexpr int pulse=4096;
    std::vector<float> impulse(rate*3);
    impulse[pulse]=.45f;
    {
        Graph dry;
        dry.set(LegacyMainDb,-24);
        dry.set(LegacyOutputDb,-8);
        dry.resetAudio();
        const auto y=render(dry,impulse);
        verify(std::abs(y[pulse]-.45f)<.0001f && energy(y,pulse+1,static_cast<int>(y.size()))<1.e-12,
               "dry path has unity gain and no extra delay even with legacy gain values");
    }
    {
        Graph delay;
        delay.set(DelayOn,1); delay.set(DelayBpm,120); delay.set(DelayMix,100);
        delay.set(DelayFeedback,50); delay.set(DelayRepeats,3);
        delay.set(DelayFilter,0); delay.set(DelayModDepth,0); delay.set(DelaySmear,0);
        delay.resetAudio();
        const auto y=render(delay,impulse);
        verify(std::abs(y[pulse]-.45f)<.001f && std::abs(y[pulse+24000]-.45f)<.001f &&
               std::abs(y[pulse+48000]-.225f)<.001f && std::abs(y[pulse+72000]-.1125f)<.001f &&
               energy(y,pulse+72001,static_cast<int>(y.size()))<1.e-12,
               "digital delay is in tempo and obeys the repeat limit");
        delay.tap(1.0); delay.tap(1.8); delay.tap(2.6);
        verify(std::abs(delay.get(DelayBpm)-75)<.1,"tap tempo averages intervals");
        delay.set(DelayBpm,120);
        delay.set(DelayFilter,62); delay.set(DelayGrit,30); delay.set(DelaySmear,65);
        delay.set(DelayModDepth,20); delay.resetAudio();
        const auto character=render(delay,impulse);
        verify(std::abs(character[pulse]-.45f)<.001f && energy(character,pulse+23000,pulse+26000)>1.e-6 &&
               energy(character,pulse+24010,pulse+26000)>1.e-7,
               "delay character spreads and colors the repeat with an unchanged direct pulse");
    }
    {
        Graph delay, hall, combined;
        for (auto* rig:{&delay,&combined}) {
            rig->set(DelayOn,1); rig->set(DelayMix,100); rig->set(DelayRepeats,1);
            rig->set(DelayFilter,0); rig->set(DelaySmear,0); rig->set(DelayModDepth,0);
        }
        for (auto* rig:{&hall,&combined}) {
            rig->set(ReverbOn,1); rig->set(ReverbMix,100);
        }
        combined.set(LegacyReverbFeed,0); // Old presets used this value to omit echoes from the reverb send.
        delay.resetAudio(); hall.resetAudio(); combined.resetAudio();
        const auto firstMix=render(delay,impulse);
        const auto expected=render(hall,firstMix);
        const auto actual=render(combined,impulse);
        constexpr int firstEcho=pulse+rate/2;
        double maxDifference=0;
        for (size_t i=0;i<actual.size();++i)
            maxDifference=std::max(maxDifference,std::abs(double(actual[i])-expected[i]));
        hall.resetAudio();
        const auto dryReverb=render(hall,impulse);
        double echoReverbEnergy=0;
        for (int i=firstEcho+1;i<firstEcho+rate/3;++i) {
            const double added=actual[i]-dryReverb[i];
            echoReverbEnergy+=added*added;
        }
        verify(std::abs(actual[pulse]-.45f)<.001f && firstMix[firstEcho]>.44f &&
               maxDifference<1.e-6 && echoReverbEnergy>1.e-6,
               "dry and wet-only delay merge first; the merged signal feeds wet-only reverb");

        combined.set(ReverbMix,0);
        combined.resetAudio();
        verify(render(combined,impulse)==firstMix,"reverb fader at zero keeps the first mix");

        combined.set(DelayMix,0);
        combined.set(ReverbMix,100);
        combined.resetAudio();
        verify(render(combined,impulse)==dryReverb,"delay fader at zero removes echoes from both mixes");

        combined.set(DelayMix,100);
        combined.resetAudio();
        render(combined,std::vector<float>(impulse.begin(),impulse.begin()+rate/4));
        combined.set(DelayMix,0);
        combined.set(ReverbMix,0);
        const auto tailMuted=render(combined,impulse);
        verify(std::equal(tailMuted.begin()+256,tailMuted.end(),impulse.begin()+256),
               "both faders reach an exact dry-only mix after the live fade to zero");
    }
    {
        Graph hall, shimmer;
        for (auto* r:{&hall,&shimmer}) {
            r->set(ReverbOn,1); r->set(ReverbMix,100); r->resetAudio();
        }
        shimmer.set(ReverbMode,1);
        const auto a=render(hall,impulse), b=render(shimmer,impulse);
        verify(std::abs(a[pulse]-.45f)<.001f && std::abs(b[pulse]-.45f)<.001f &&
               energy(a,pulse+100,rate)>1.e-6 && energy(b,pulse+100,rate)>1.e-6,
               "hall and shimmer add a wet tail without duplicating the direct pulse");
        std::vector<float> difference(a.size());
        for (size_t i=0;i<a.size();++i) {
            if (!std::isfinite(a[i])||!std::isfinite(b[i])) throw std::runtime_error("Reverb diverged");
            difference[i]=a[i]-b[i];
        }
        verify(energy(difference,pulse,rate)>1.e-7,"shimmer has a separate audible pitch path");
        shimmer.set(ReverbPreDelay,105); shimmer.set(ReverbSize,1);
        shimmer.set(ShimmerPitch1,12); shimmer.set(ShimmerPitch2,-12); shimmer.set(ShimmerMode,2);
        shimmer.resetAudio();
        const auto large=render(shimmer,impulse);
        verify(energy(large,pulse+1,pulse+3500)<1.e-10 && energy(large,pulse+5200,rate)>1.e-6,
               "large hall predelay precedes the dual-voice wet buildup");
        shimmer.set(ReverbPreDelay,18); shimmer.set(ReverbSize,0);
        hall.resetAudio();
        const auto fullWet=render(hall,impulse);
        hall.set(ReverbMix,60);
        hall.resetAudio();
        const auto wetTrim=render(hall,impulse);
        const double wetRatio=energy(wetTrim,pulse+100,rate)/energy(fullWet,pulse+100,rate);
        verify(std::abs(wetTrim[pulse]-.45f)<.001f && std::abs(wetRatio-.36)<.0001,
               "reverb fader changes wet gain without changing the direct pulse");
        shimmer.resetAudio();
        const std::vector<float> trigger(impulse.begin(),impulse.begin()+rate/4);
        render(shimmer,trigger);
        shimmer.set(ReverbOn,0);
        auto tailImpulse=impulse;
        std::fill(tailImpulse.begin(),tailImpulse.end(),0.0f);
        const auto tail=render(shimmer,tailImpulse);
        verify(energy(tail,0,rate/2)>1.e-9,"reverb bypass preserves its existing tail");
    }
    {
        std::vector<float> low(rate), loud(rate);
        for (int i=0;i<rate;++i) {
            const float tone=static_cast<float>(std::sin(2*pi*330*i/rate));
            low[i]=tone*.0001f;
            loud[i]=tone*.4f;
        }
        Graph dynamics;
        dynamics.set(GateOn,1); dynamics.resetAudio();
        auto gated=render(dynamics,low);
        verify(energy(gated,rate/2,rate)<energy(low,rate/2,rate)*.005,"noise gate attenuates low-level input");
        std::vector<float> gating(rate,.001f);
        std::fill(gating.begin(),gating.begin()+rate/5,.15f);
        dynamics.set(GateThreshold,-40); dynamics.set(GateHold,35); dynamics.set(GateRelease,300);
        dynamics.resetAudio();
        const auto fading=render(dynamics,gating);
        verify(fading[rate/5+rate/10]>.0003f && fading[rate/5+rate/10]<.001f &&
               fading[rate*9/10]<.00002f,
               "gate threshold, hold and fade close gradually");
        dynamics.set(CompOn,1); dynamics.set(CompStyle,0); dynamics.set(CompMakeup,0); dynamics.set(GateOn,0);
        dynamics.resetAudio();
        auto compressed=render(dynamics,loud);
        verify(energy(compressed,rate/2,rate)<energy(loud,rate/2,rate)*.6,"compressor reduces above-threshold signal");
        dynamics.set(CompStyle,1); dynamics.set(CompSustain,35); dynamics.set(CompLevel,-12);
        dynamics.resetAudio();
        const auto tight=render(dynamics,loud);
        dynamics.set(CompLevel,0); dynamics.resetAudio();
        const auto lifted=render(dynamics,loud);
        verify(energy(lifted,rate/2,rate)>energy(tight,rate/2,rate)*10,
               "sustainer Level independently adjusts the compressed signal");
        dynamics.set(CompSustain,85); dynamics.resetAudio();
        const auto held=render(dynamics,low);
        verify(energy(held,rate/2,rate)>energy(low,rate/2,rate)*4,
               "sustainer lifts a quiet note when Sustain is raised");
        dynamics.set(CompOn,0); dynamics.set(Volume,0); dynamics.resetAudio();
        auto muted=render(dynamics,loud);
        verify(energy(muted,rate/2,rate)<1.e-9,"volume at heel mutes new signal");
        dynamics.set(VolumeOn,0);
        dynamics.resetAudio();
        const auto volumeBypassed=render(dynamics,loud);
        verify(volumeBypassed==loud,"volume bypass retains the expression position and passes unity gain");
        dynamics.set(VolumeOn,1);
        dynamics.set(Volume,50); dynamics.resetAudio();
        const auto halfway=render(dynamics,loud);
        verify(std::abs(std::sqrt(energy(halfway,rate/2,rate)/energy(loud,rate/2,rate))-1./11)<.001,
               "log volume reaches about -21 dB at half travel");
        dynamics.set(Volume,100); dynamics.set(BoostOn,1); dynamics.set(BoostDb,6);
        dynamics.resetAudio();
        auto boosted=render(dynamics,loud);
        const double ratio=energy(boosted,rate/2,rate)/energy(loud,rate/2,rate);
        verify(ratio>3.92 && ratio<4.03,"post-amp boost adds the selected gain");
        dynamics.set(BoostOn,0); dynamics.set(ChorusOn,1); dynamics.resetAudio();
        auto chorus=render(dynamics,loud);
        verify(energy(chorus,rate/2,rate)>0 &&
               std::abs(energy(chorus,rate/2,rate)-energy(loud,rate/2,rate))>1.0,
               "chorus alters the direct signal using a modulated delay");
    }
}

void checkCutsAndAmp(const fs::path& model) {
    const auto sine=[](double hz,float level) {
        std::vector<float> samples(rate);
        for (int i=0;i<rate;++i) samples[i]=level*static_cast<float>(std::sin(2*pi*hz*i/rate));
        return samples;
    };
    const auto bass=sine(80,.10f), highs=sine(6500,.10f);
    Graph filtered;
    filtered.setCuts(CutsVolume,{500,1500,false,true});
    filtered.resetAudio();
    const auto lowOutput=render(filtered,bass);
    filtered.resetAudio();
    const auto highOutput=render(filtered,highs);
    verify(energy(lowOutput,rate/2,rate)<energy(bass,rate/2,rate)*.01 &&
           energy(highOutput,rate/2,rate)<energy(highs,rate/2,rate)*.01,
           "effect low and high cuts attenuate their intended bands");

    Graph gate;
    gate.set(GateOn,1);
    gate.set(GateThreshold,-33);
    gate.set(GateRelease,60);
    gate.setCuts(CutsGate,{500,0,false,true});
    gate.resetAudio();
    const auto before=render(gate,bass);
    gate.setCuts(CutsGate,{500,0,true,true});
    gate.resetAudio();
    const auto after=render(gate,bass);
    verify(energy(after,rate/2,rate)>1.e-5 &&
           energy(before,rate/2,rate)<energy(after,rate/2,rate)*.01,
           "cut placement can change what the gate detects");

    Graph delay;
    delay.set(DelayOn,1);
    delay.set(DelayMix,100);
    delay.set(DelayFilter,0);
    delay.set(DelaySmear,0);
    delay.set(DelayModDepth,0);
    delay.set(DelayRepeats,1);
    auto burst=highs;
    std::fill(burst.begin()+6000,burst.end(),0.f);
    delay.resetAudio();
    const auto flat=render(delay,burst);
    delay.setCuts(CutsDelay,{0,850,false,true});
    delay.resetAudio();
    const auto wetCut=render(delay,burst);
    verify(std::abs(energy(flat,1000,5999)-energy(wetCut,1000,5999))<1.e-8 &&
           energy(wetCut,26000,29700)<energy(flat,26000,29700)*.005,
           "delay cut affects the wet signal and leaves the direct signal intact");

    delay.setCuts(CutsDelay,{0,850,false,false});
    delay.resetAudio();
    const auto sendCut=render(delay,burst);
    verify(std::abs(energy(burst,1000,5999)-energy(sendCut,1000,5999))<.001 &&
           energy(sendCut,26000,29700)<energy(flat,26000,29700)*.005,
           "send cut is also confined to the delay branch");
    Graph amp;
    amp.install(ampSlot,Capture::load(model.wstring(),false));
    amp.slot[ampSlot].enabled=true;
    const auto changeBand=[&](Parameter p,double hz) {
        const auto signal=sine(hz,.055f);
        amp.set(p,0.f);
        amp.resetAudio();
        const auto a=render(amp,signal);
        amp.set(p,9.f);
        amp.resetAudio();
        const auto b=render(amp,signal);
        amp.set(p,0.f);
        const double base=energy(a,rate/2,rate);
        return base>1.e-12 && energy(b,rate/2,rate)>base*2.f;
    };
    verify(changeBand(AmpBass,80) && changeBand(AmpMiddle,750) && changeBand(AmpTreble,4800),
           "all three amp EQ controls change the loaded NAM sound");
}

void checkPreset(const fs::path& model,const fs::path& temporary) {
    Graph a,b;
    a.install(ampSlot,Capture::load(model.wstring(),false));
    a.slot[ampSlot].enabled=true;
    a.slot[ampSlot].inputDb=-2.5f;
    a.set(DelayBpm,137); a.set(ReverbMode,1); a.set(ReverbMix,38);
    a.set(DelaySmear,42); a.set(ShimmerPitch2,-5); a.set(GateHold,80);
    a.set(AmpBass,4.5f); a.set(AmpMiddle,-3.5f); a.set(AmpTreble,2);
    a.set(InputLevelDb,-4.5f); a.set(OutputLevelDb,-8.f); a.set(VolumeOn,0);
    a.setCuts(CutsDelay,{115,4800,true,false});
    a.setCuts(2,{98,7300,false,true});
    RigPreset::snapshot(a).write(temporary);
    RigPreset::read(temporary).apply(b);
    verify(b.info(ampSlot) && b.info(ampSlot)->path==model.wstring() && b.slot[ampSlot].enabled &&
           b.slot[ampSlot].inputDb==-2.5f && b.get(DelayBpm)==137 && b.get(ReverbMode)==1 && b.get(ReverbMix)==38 &&
           b.get(DelaySmear)==42 && b.get(ShimmerPitch2)==-5 && b.get(GateHold)==80 &&
           b.get(AmpBass)==4.5f && b.get(AmpMiddle)==-3.5f && b.get(AmpTreble)==2 &&
           b.get(InputLevelDb)==-4.5f && b.get(OutputLevelDb)==-8.f && !b.enabled(VolumeOn) &&
           b.cuts(CutsDelay).low==115 && b.cuts(CutsDelay).high==4800 &&
           b.cuts(CutsDelay).lowAfter && !b.cuts(CutsDelay).highAfter && b.cuts(2).high==7300,
           "preset restores model, trims and effects");
    auto broken=RigPreset::snapshot(b);
    broken.slot[ampSlot].file=temporary.wstring()+L".missing.nam";
    broken.parameter[ReverbMix]=90;
    bool failed=false;
    try { broken.apply(b); } catch (const std::exception&) { failed=true; }
    verify(failed && b.info(ampSlot) && b.info(ampSlot)->path==model.wstring() && b.get(ReverbMix)==38,
           "a missing preset capture leaves the active rig intact");

    auto legacyFile=temporary; legacyFile+=L".v1-test";
    {
        std::ofstream legacy(legacyFile,std::ios::binary);
        legacy<<R"({"format":"MakeMyEffect preset","version":1,"slots":[{},{},{},{"file":"drive4.nam"},{"file":"drive5.nam"},{},{"file":"amp.nam"}],"cuts":[{},{},{},{"high_hz":4400},{"high_hz":5500},{},{"low_hz":122}],"parameters":[)";
        for (int i=0;i<GateHold;++i) {
            if (i) legacy<<',';
            legacy<<parameters[i].initial;
        }
        legacy<<"]}";
        legacy.close();
        if (!legacy) throw std::runtime_error("Could not create legacy preset fixture");
    }
    const auto legacy=RigPreset::read(legacyFile);
    verify(legacy.parameter[CompStyle]==0 && legacy.parameter[GateHold]==30 &&
           legacy.parameter[DelaySmear]==0 && legacy.parameter[ShimmerPitch2]==0 &&
           legacy.parameter[AmpTreble]==0 && legacy.cut[CutsDelay].high==0 &&
           legacy.parameter[InputLevelDb]==0 && legacy.parameter[OutputLevelDb]==0 && legacy.parameter[VolumeOn]==1,
           "older presets recover their studio compressor and original control defaults");
    verify(legacy.hasRetiredDrives && fs::path(legacy.slot[3].file).filename()==L"drive4.nam" &&
           fs::path(legacy.slot[ampSlot].file).filename()==L"amp.nam" &&
           legacy.cut[3].high==4400 && legacy.cut[CutsGate].low==122,
           "six-drive presets retain drives 1–4, the amp and the original effect cuts");

    auto settingsFile=temporary; settingsFile+=L".settings-test";
    Settings settings;
    settings.midiDevice=L"Test Controller";
    settings.audio.requestedFrames=128;
    settings.bindings.push_back({2000,0xb0,2,11,false,true});
    settings.programPaths[19]=temporary.wstring();
    settings.write(settingsFile);
    const auto saved=Settings::read(settingsFile);
    verify(saved.midiDevice==settings.midiDevice && saved.audio.requestedFrames==128 &&
           saved.bindings.size()==1 && saved.bindings[0].data==11 &&
           saved.programPaths[19]==temporary.wstring(),"audio settings and MIDI mappings round-trip");
}

void benchmark(const fs::path& amp,const std::vector<fs::path>& drives) {
    Graph rig;
    rig.install(ampSlot,Capture::load(amp.wstring(),false));
    if (rig.info(ampSlot)->full) std::cout<<"Amp capture has no Lite model; using Full.\n";
    if (drives.empty()) std::cout<<"No drive files supplied: independent instances of the amp capture stand in for drives.\n";
    for (int i=0;i<driveCount;++i) {
        const auto& path=drives.empty()?amp:drives[static_cast<size_t>(i)%drives.size()];
        rig.install(i,Capture::load(path.wstring(),false));
        rig.slot[i].inputDb=-3;
        rig.slot[i].outputDb=-4;
        if (rig.info(i)->full) std::cout<<"Drive "<<i+1<<" has no Lite model; using Full.\n";
    }
    for (const auto p:{GateOn,CompOn,BoostOn,ChorusOn,DelayOn,ReverbOn,ReverbMode}) rig.set(p,1);
    rig.set(GateThreshold,-75);
    rig.set(DelayFilter,42); rig.set(DelayGrit,20); rig.set(DelaySmear,32); rig.set(DelayModDepth,25);
    rig.set(DelayRepeats,12); rig.set(DelayBpm,160); rig.set(DelayDivision,0);
    rig.set(ShimmerMode,2); rig.set(ReverbSize,1);
    for (int i=0;i<CutTargetCount;++i) rig.setCuts(i,{90,7000,false,true});
    rig.set(AmpBass,2); rig.set(AmpMiddle,-2); rig.set(AmpTreble,3);
    rig.slot[ampSlot].enabled=true;

    constexpr int blocks=6000, warmupFrames=3*rate;
    std::array<float,256> input{},output{};
    std::vector<double> times(blocks);
    std::cout<<"Offline processing benchmark at 48 kHz. ASIO, USB and thermal effects are excluded.\n";
    std::cout<<"All conventional effects, including shimmer, amp EQ and effect cuts, enabled.\n";
    for (const int activeDrives:{0,1,3,driveCount}) {
        for (int i=0;i<driveCount;++i) rig.slot[i].enabled=i<activeDrives;
        for (const int block:{32,64,128,256}) {
            rig.resetAudio();
            const int warmupBlocks=warmupFrames/block;
            for (int k=0;k<blocks+warmupBlocks;++k) {
                for (int j=0;j<block;++j) {
                    const double n=k*block+j;
                    input[j]=.10f*static_cast<float>(std::sin(n*.073)+.25*std::sin(n*.148));
                }
                const auto start=Clock::now();
                rig.process(input.data(),output.data(),block);
                const auto finish=Clock::now();
                if (k>=warmupBlocks) times[k-warmupBlocks]=std::chrono::duration<double,std::milli>(finish-start).count();
                if (!std::isfinite(output[block-1])) throw std::runtime_error("Non-finite benchmark output");
            }
            const double budget=1000.0*block/rate;
            std::sort(times.begin(),times.end());
            const auto misses=std::count_if(times.begin(),times.end(),[&](double t){return t>budget;});
            std::cout<<activeDrives+1<<" NAM | "<<block<<" frames | p50 "
                     <<std::fixed<<std::setprecision(3)<<times[blocks/2]<<" ms | p99 "
                     <<times[blocks*99/100]<<" ms | p99.9 "<<times[blocks*999/1000]<<" ms | peak "<<times.back()
                     <<" ms | budget "<<budget<<" ms | over "<<misses<<'/'<<blocks<<'\n';
        }
    }
}
} // namespace

int wmain(int argc,wchar_t** argv) {
    if (argc<3) {
        std::cerr<<"Usage: MakeMyEffectCheck --self-test amp.nam report-test.myeffect\n"
                 <<"       MakeMyEffectCheck --benchmark amp.nam [drive1.nam ... drive4.nam]\n";
        return 2;
    }
    try {
        const auto amp=fs::absolute(argv[2]).lexically_normal();
        if (std::wstring(argv[1])==L"--self-test" && argc==4) {
            checkCapture(amp);
            checkProbeAndMeters();
            checkEffects();
            checkCutsAndAmp(amp);
            checkPreset(amp,fs::absolute(argv[3]));
        } else if (std::wstring(argv[1])==L"--benchmark" && argc<=3+driveCount) {
            std::vector<fs::path> drive;
            for (int i=3;i<argc;++i) drive.emplace_back(argv[i]);
            _mm_setcsr(_mm_getcsr() | 0x8040); // Match the ASIO callback's handling of subnormals.
            benchmark(amp,drive);
        } else return 2;
        return 0;
    } catch(const std::exception& e) {
        std::cerr<<"FAIL: "<<e.what()<<'\n';
        return 1;
    }
}