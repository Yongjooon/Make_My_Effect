#include "ui.h"

#include <commdlg.h>
#include <algorithm>
#include <cmath>
#include <fstream>

namespace pb {
namespace {

void item(HMENU menu, UINT id, const std::wstring& title, bool checked = false, bool enabled = true) {
    AppendMenuW(menu, MF_STRING | (checked ? MF_CHECKED : 0) | (enabled ? 0 : MF_GRAYED), id, title.c_str());
}
void submenu(HMENU root, HMENU child, const wchar_t* title) {
    AppendMenuW(root, MF_POPUP, reinterpret_cast<UINT_PTR>(child), title);
}
void separator(HMENU root) { AppendMenuW(root,MF_SEPARATOR,0,nullptr); }
UINT show(HWND hwnd, HMENU menu, int x, int y) {
    POINT position{x,y};
    ClientToScreen(hwnd,&position);
    const auto choice=TrackPopupMenuEx(menu,TPM_RETURNCMD | TPM_RIGHTBUTTON,position.x,position.y,hwnd,nullptr);
    DestroyMenu(menu);
    return choice;
}
fs::path dialog(HWND hwnd,const wchar_t* title,const wchar_t* filter,const wchar_t* suffix,bool save) {
    wchar_t name[4096]{};
    OPENFILENAMEW form{};
    form.lStructSize=sizeof(form);
    form.hwndOwner=hwnd;
    form.lpstrFile=name;
    form.nMaxFile=static_cast<DWORD>(std::size(name));
    form.lpstrFilter=filter;
    form.lpstrTitle=title;
    form.lpstrDefExt=suffix;
    form.Flags=OFN_NOCHANGEDIR | OFN_PATHMUSTEXIST |
               (save ? OFN_OVERWRITEPROMPT : OFN_FILEMUSTEXIST);
    const BOOL result=save ? GetSaveFileNameW(&form) : GetOpenFileNameW(&form);
    return result ? fs::path(name) : fs::path{};
}
struct MidiPort { UINT id; std::wstring name; };
std::vector<MidiPort> midiPorts() {
    std::vector<MidiPort> ports;
    for (UINT i=0;i<midiInGetNumDevs();++i) {
        MIDIINCAPSW cap{};
        if (midiInGetDevCapsW(i,&cap,sizeof(cap))==MMSYSERR_NOERROR) ports.push_back({i,cap.szPname});
    }
    return ports;
}
constexpr std::array<Parameter,8> effectActions{GateOn,CompOn,BoostOn,VolumeOn,ChorusOn,DelayOn,ReverbOn,ReverbMode};
std::wstring midiBindingName(int status,int channel,int number) {
    return (status==0xb0 ? L"CC " : L"Note ")+std::to_wstring(number)+L" · Ch "+std::to_wstring(channel+1);
}
std::wstring driverName(const AudioConfig& config) {
    for (const auto& driver:drivers()) if (driver.id==config.driverId) return driver.name;
    return L"None";
}
} // namespace

App::App(std::filesystem::path appFolder)
    : audio(graph), folder(std::move(appFolder)), settingsPath(folder/L"MakeMyEffect.settings.json") {}

App::~App() {
    if (midi) { midiInStop(midi); midiInReset(midi); midiInClose(midi); }
    clearCanvas();
    for (HFONT font : {normal,small,bold,heading}) if (font) DeleteObject(font);
}

void App::flash(std::wstring text) {
    notice=std::move(text);
    noticeUntil=nowSeconds()+7.5;
    const auto r=screenRect({0,630,canvasW,canvasH});
    InvalidateRect(hwnd,&r,FALSE);
}

void App::saveSettings() {
    settings.lastPreset=presetPath.wstring();
    try { settings.write(settingsPath); }
    catch(const std::exception& e) { flash(fromUtf8(e.what())); }
}

void App::initial() {
    try { settings=Settings::read(settingsPath); }
    catch(const std::exception& e) { flash(fromUtf8(e.what())); }
    if (!settings.lastPreset.empty()) loadPreset(settings.lastPreset,true);
    if (!settings.midiDevice.empty() && !openMidi(settings.midiDevice))
        flash(L"Saved MIDI input is unavailable. Select it again in Settings → MIDI Setup.");
    if (settings.audio.driverId.empty()) {
        const auto list=drivers();
        if (!list.empty()) {
            const auto yamaha=std::find_if(list.begin(),list.end(),[](const Driver& candidate) {
                auto lower=candidate.name;
                CharLowerBuffW(lower.data(),static_cast<DWORD>(lower.size()));
                return lower.find(L"yamaha")!=std::wstring::npos || lower.find(L"ur22")!=std::wstring::npos;
            });
            settings.audio.driverId=(yamaha==list.end()?list.front():*yamaha).id;
        }
    }
    if (!startingFile.empty()) {
        auto extension=fs::path(startingFile).extension().wstring();
        CharLowerBuffW(extension.data(),static_cast<DWORD>(extension.size()));
        if (extension==L".nam") {
            try {
                graph.install(ampSlot,Capture::load(startingFile,false));
                graph.slot[ampSlot].enabled.store(true);
            } catch(const std::exception& e) { flash(fromUtf8(e.what())); }
        } else loadPreset(startingFile);
    }
}

void App::startAudio() {
    if (audio.running()) return;
    if (settings.audio.driverId.empty()) { flash(L"No 64-bit ASIO drivers found. Connect your interface and install its driver."); return; }
    try {
        if (audio.open(hwnd,settings.audio)) {
            if (audio.frames()!=settings.audio.requestedFrames) {
                flash(L"Driver opened "+std::to_wstring(audio.frames())+L" samples (requested "+
                      std::to_wstring(settings.audio.requestedFrames)+L"). Check the driver control panel.");
            } else {
                flash(driverName(settings.audio)+L"  ·  48 kHz / "+std::to_wstring(audio.frames())+
                      L"  ·  Input "+std::to_wstring(audio.inputIndex()+1));
            }
            saveSettings();
        } else flash(audio.message);
    } catch(const std::exception& e) {
        audio.close();
        flash(fromUtf8(e.what()));
    }
    InvalidateRect(hwnd,nullptr,FALSE);
}

void App::chooseSettings() {
    if (probing) return;
    const auto all=drivers();
    const auto ports=midiPorts();
    HMENU menu=CreatePopupMenu(), audioSetup=CreatePopupMenu(), midiSetup=CreatePopupMenu(),
          devices=CreatePopupMenu(), in=CreatePopupMenu(), left=CreatePopupMenu(), right=CreatePopupMenu(),
          sizes=CreatePopupMenu(), midiInput=CreatePopupMenu();
    constexpr UINT midiPortBase=3000;
    const size_t driverCount=std::min<size_t>(all.size(),512);
    const size_t portCount=std::min<size_t>(ports.size(),500);
    if (!driverCount) item(devices,1,L"No 64-bit ASIO drivers found",false,false);
    for (size_t i=0;i<driverCount;++i)
        item(devices,1000+static_cast<UINT>(i),all[i].name,settings.audio.driverId==all[i].id);
    submenu(audioSetup,devices,L"ASIO driver");
    for (int i=0;i<std::clamp(audio.inputCount(),2,32);++i)
        item(in,200+i,L"Input "+std::to_wstring(i+1),i==settings.audio.input);
    submenu(audioSetup,in,L"Guitar input");
    item(right,400,L"Off",settings.audio.outputRight<0);
    for (int i=0;i<std::clamp(audio.outputCount(),2,32);++i) {
        item(left,300+i,L"Output "+std::to_wstring(i+1),i==settings.audio.outputLeft);
        item(right,401+i,L"Output "+std::to_wstring(i+1),i==settings.audio.outputRight);
    }
    submenu(audioSetup,left,L"Main output");
    submenu(audioSetup,right,L"Duplicate mono to");
    constexpr int sizeOptions[]{32,64,128,256,512,1024,2048};
    for (UINT i=0;i<std::size(sizeOptions);++i)
        item(sizes,500+i,std::to_wstring(sizeOptions[i])+L" samples",sizeOptions[i]==settings.audio.requestedFrames);
    submenu(audioSetup,sizes,L"Buffer size");
    separator(audioSetup);
    item(audioSetup,2,L"Open driver control panel",false,!settings.audio.driverId.empty());
    item(audioSetup,3,L"Reset performance counters",false,audio.running());
    item(audioSetup,4,L"Save performance report");
    item(audioSetup,5,L"Measure round trip...",false,!settings.audio.driverId.empty());
    submenu(menu,audioSetup,L"Audio Setup");

    item(midiInput,midiPortBase,L"None",settings.midiDevice.empty());
    for (size_t i=0;i<portCount;++i)
        item(midiInput,midiPortBase+1+static_cast<UINT>(i),ports[i].name,settings.midiDevice==ports[i].name);
    submenu(midiSetup,midiInput,L"MIDI input");
    item(midiSetup,targetProgram,L"Bind Program Change to saved preset",false,!presetPath.empty() && !dirty);
    separator(midiSetup);
    item(midiSetup,10,L"Calibrate expression heel");
    item(midiSetup,11,L"Calibrate expression toe");
    item(midiSetup,12,L"Reset expression range");
    item(midiSetup,13,L"Cancel Learn",false,learning || calibrate);
    item(midiSetup,14,L"Clear MIDI bindings",false,!settings.bindings.empty() ||
         std::any_of(settings.programPaths.begin(),settings.programPaths.end(),[](const auto& entry){return !entry.empty();}));
    submenu(menu,midiSetup,L"MIDI Setup");

    const auto location=screenRect({919,50,919,50});
    const auto id=show(hwnd,menu,location.left,location.top);
    if (!id) return;
    if (id>=midiPortBase && id<=midiPortBase+portCount) {
        learning=calibrate=0;
        const auto name=id==midiPortBase ? std::wstring{} : ports[id-midiPortBase-1].name;
        if (openMidi(name)) { flash(name.empty() ? L"MIDI disabled." : name); saveSettings(); }
        else flash(L"Could not open the selected MIDI input.");
    } else if (id==targetProgram) beginMidiLearn(targetProgram);
    else if (id>=10 && id<=14) {
        learning=calibrate=0;
        if (id==10 || id==11) {
            if (!midi) flash(L"Choose a MIDI input in Settings.");
            else {
                calibrate=static_cast<int>(id);
                flash(id==10 ? L"Move the learned expression pedal to heel and send a value." :
                               L"Move the learned expression pedal to toe and send a value.");
            }
        } else if (id==12) {
            settings.expressionMin=0; settings.expressionMax=127;
            saveSettings(); flash(L"Expression range reset.");
        } else if (id==13) flash(L"MIDI Learn cancelled.");
        else if (MessageBoxW(hwnd,L"Clear all MIDI mappings and program assignments?",L"MIDI Setup",
                             MB_YESNO | MB_DEFBUTTON2 | MB_ICONQUESTION) == IDYES) {
            settings.bindings.clear();
            settings.programPaths.fill({});
            saveSettings(); flash(L"MIDI mappings cleared.");
        }
    } else if (id==2) {
        if (!audio.driverPanel(hwnd,settings.audio)) flash(audio.message);
    } else if (id==3) { graph.meter.clear(); flash(L"Performance counters reset."); }
    else if (id==4) writeReport();
    else if (id==5) beginLatencyTest();
    else {
        if (id>=1000 && id<1000+driverCount) settings.audio.driverId=all[id-1000].id;
        else if (id>=200 && id<232) settings.audio.input=static_cast<int>(id)-200;
        else if (id>=300 && id<332) settings.audio.outputLeft=static_cast<int>(id)-300;
        else if (id>=400 && id<433) settings.audio.outputRight=static_cast<int>(id)-401;
        else if (id>=500 && id<500+std::size(sizeOptions)) settings.audio.requestedFrames=sizeOptions[id-500];
        else return;
        if (audio.running()) { audio.close(); startAudio(); }
        else { flash(driverName(settings.audio)+L" selected."); saveSettings(); }
    }
    InvalidateRect(hwnd,nullptr,FALSE);
}

void App::beginLatencyTest() {
    if (probing || settings.audio.driverId.empty()) return;
    audio.close();
    InvalidateRect(hwnd,nullptr,FALSE);
    const auto lineOut=std::to_wstring(settings.audio.outputLeft+1);
    const auto prompt=L"Connect ASIO line output "+lineOut+
        L" to line input 1 with a line cable.\n"
        L"Mute your speakers. Set UR22C MIX fully to DAW and turn off Loopback in dspMixFx.\n\n"
        L"This plays a quiet test signal for about 2 seconds. Guitar monitoring is stopped during the test.";
    if (MessageBoxW(hwnd,prompt.c_str(),L"Measure Round Trip",MB_OKCANCEL|MB_ICONINFORMATION|MB_DEFBUTTON2)!=IDOK) {
        flash(L"Audio stopped. Disconnect the test cable before starting the guitar rig.");
        return;
    }
    auto testConfig=settings.audio;
    testConfig.input=0;
    testConfig.outputRight=-1;
    try {
        if (!audio.open(hwnd,testConfig,&latencyProbe)) {
            flash(audio.message);
            return;
        }
    } catch(const std::exception& e) {
        audio.close();
        flash(fromUtf8(e.what()));
        return;
    }
    probing=true;
    probeDeadline=nowSeconds()+7;
    flash(L"Measuring round-trip latency...");
    InvalidateRect(hwnd,nullptr,FALSE);
}

void App::stopLatencyTest(const wchar_t* noticeText) {
    if (!probing) return;
    probing=false;
    audio.close();
    flash(noticeText);
    InvalidateRect(hwnd,nullptr,FALSE);
}

void App::pollLatencyTest() {
    if (!probing) return;
    if (!latencyProbe.done()) {
        if (nowSeconds()>probeDeadline)
            stopLatencyTest(L"Test timed out. Disconnect the test cable before restarting.");
        return;
    }
    const int frames=audio.frames();
    const auto reported=audio.reportedLatencyMs();
    probing=false;
    audio.close();
    const auto measured=latencyProbe.result();
    std::wstring body;
    if (measured.reliable) {
        lastLatencyCheck=driverName(settings.audio)+L" / 48 kHz / "+std::to_wstring(frames)+L" frames: "+
                          decimal(static_cast<float>(measured.milliseconds()),2)+L" ms, "+
                          std::to_wstring(measured.detected)+L" pulses, spread "+
                          std::to_wstring(measured.spread)+L" samples";
        body=L"Measured "+decimal(static_cast<float>(measured.milliseconds()),2)+L" ms round trip at "+
             std::to_wstring(frames)+L" samples / 48 kHz.\n"
             L"Driver report: "+decimal(static_cast<float>(reported),2)+L" ms.\n";
    } else {
        lastLatencyCheck=L"Unconfirmed ("+std::to_wstring(measured.detected)+L" matching pulses)";
        body=L"No consistent return signal. Check the line cable and line input level; the selected interface mode or loopback routing may also affect the test.\n";
    }
    body+=L"\nDisconnect the test cable before starting the guitar rig.";
    flash(measured.reliable ? L"Round trip "+decimal(static_cast<float>(measured.milliseconds()),2)+
          L" ms. Disconnect the test cable before starting audio." :
          L"Measurement unavailable. Disconnect the test cable before starting audio.");
    InvalidateRect(hwnd,nullptr,FALSE);
    MessageBoxW(hwnd,body.c_str(),L"Measure Round Trip",MB_OK|MB_ICONINFORMATION);
}

bool App::openMidi(const std::wstring& name) {
    if (midi) {
        midiInStop(midi); midiInReset(midi); midiInClose(midi);
        midi=nullptr;
    }
    if (name.empty()) { settings.midiDevice.clear(); return true; }
    for (const auto& port:midiPorts()) {
        if (port.name!=name) continue;
        if (midiInOpen(&midi,port.id,reinterpret_cast<DWORD_PTR>(hwnd),0,CALLBACK_WINDOW)!=MMSYSERR_NOERROR) {
            midi=nullptr;
            return false;
        }
        if (midiInStart(midi)!=MMSYSERR_NOERROR) {
            midiInClose(midi); midi=nullptr; return false;
        }
        settings.midiDevice=name;
        return true;
    }
    return false;
}

int App::selectedMidiTarget() const noexcept {
    if (effect==Effect::Capture) return selection==ampSlot ? targetAmp : targetSlot+selection;
    const auto parameter=effectPower(effect);
    return parameter==ParameterCount ? 0 : targetParam+parameter;
}

void App::beginMidiLearn(int target,bool followsSwitch) {
    if (!target) return;
    calibrate=0;
    if (learning==target && momentary==followsSwitch) {
        learning=0;
        flash(L"MIDI Learn cancelled.");
    } else if (!midi) {
        flash(L"Choose a MIDI input in Settings → MIDI Setup.");
    } else {
        learning=target;
        momentary=followsSwitch;
        if (target==targetProgram) flash(L"Send a MIDI Program Change to assign this preset.");
        else if (target==targetVolume) flash(L"Move the expression pedal to learn its MIDI CC.");
        else if (followsSwitch) flash(L"Send the footswitch On value. High is On, low is Off.");
        else flash(L"Press the footswitch to assign it.");
    }
    InvalidateRect(hwnd,nullptr,FALSE);
}

void App::chooseMidiOptions() {
    const int target=selectedMidiTarget();
    if (!target) return;
    HMENU menu=CreatePopupMenu();
    const auto mapped=std::find_if(settings.bindings.begin(),settings.bindings.end(),
                                  [target](const MidiBinding& binding) { return binding.action==target; });
    if (mapped!=settings.bindings.end()) {
        item(menu,0,midiBindingName(mapped->status,mapped->channel,mapped->data),false,false);
        separator(menu);
    }
    item(menu,1,L"Learn direct On/Off");
    int secondary=0;
    if (effect==Effect::Volume) { secondary=targetVolume; item(menu,2,L"Learn expression (CC)"); }
    if (effect==Effect::Delay) { secondary=targetTap; item(menu,2,L"Learn tap tempo"); }
    if (effect==Effect::Reverb) { secondary=targetParam+ReverbMode; item(menu,2,L"Learn Hall / Shimmer"); }
    if (mapped!=settings.bindings.end()) item(menu,3,L"Remove On/Off mapping");
    const auto location=screenRect({679,444,679,444});
    const auto id=show(hwnd,menu,location.left,location.top);
    if (id==1) beginMidiLearn(target,true);
    else if (id==2) beginMidiLearn(secondary);
    else if (id==3) {
        std::erase_if(settings.bindings,[target](const MidiBinding& binding) { return binding.action==target; });
        if (learning==target) learning=0;
        saveSettings();
        flash(L"MIDI mapping removed.");
        InvalidateRect(hwnd,nullptr,FALSE);
    }
}

void App::actionMidi(int action,int value,bool hold) {
    bool changed=false;
    if (action==targetVolume) {
        const float step=100.f/static_cast<float>(settings.expressionMax-settings.expressionMin);
        changed=graph.set(Volume,(value-settings.expressionMin)*step);
    } else if (action==targetTap) {
        const float tempo=graph.get(DelayBpm);
        graph.tap(nowSeconds());
        changed=graph.get(DelayBpm)!=tempo;
    } else if (action==targetAmp || (action>=targetSlot && action<targetSlot+driveCount)) {
        const int index=action==targetAmp ? ampSlot : action-targetSlot;
        if (graph.info(index)) {
            auto& enabled=graph.slot[index].enabled;
            const bool next=hold ? value>=64 : !enabled.load();
            changed=enabled.exchange(next)!=next;
        }
    } else if (action>=targetParam && action<targetParam+ParameterCount) {
        const auto p=static_cast<Parameter>(action-targetParam);
        if (std::find(effectActions.begin(),effectActions.end(),p)!=effectActions.end())
            changed=graph.set(p,hold ? value>=64 : !graph.enabled(p));
    }
    if (!changed) return;
    dirty=true;
    // Continuous CC updates reach the DSP immediately, with a separate visual refresh.
    if (action==targetVolume) {
        if (midiPaintPending) return;
        midiPaintPending=SetTimer(hwnd,3,33,nullptr)!=0;
        if (midiPaintPending) return;
    }
    InvalidateRect(hwnd,nullptr,FALSE);
}

void App::midiMessage(DWORD packed) {
    const int status=(packed&0xf0), channel=(packed&0xf), data=(packed>>8)&0x7f, value=(packed>>16)&0x7f;
    if (status==0xc0) {
        if (learning==targetProgram) {
            settings.programPaths[data]=presetPath.wstring();
            learning=0;
            flash(L"Assigned preset to program "+std::to_wstring(data)+L".");
            saveSettings();
            InvalidateRect(hwnd,nullptr,FALSE);
        } else if (!learning && !settings.programPaths[data].empty()) loadPreset(settings.programPaths[data]);
        return;
    }
    if (status!=0xb0 && status!=0x90 && status!=0x80) return;
    const int type=status==0x80 ? 0x90 : status;
    const int amount=status==0x80 ? 0 : value;
    if (calibrate && status==0xb0) {
        const bool expression=std::any_of(settings.bindings.begin(),settings.bindings.end(),[&](const auto& b) {
            return b.action==targetVolume && b.channel==channel && b.data==data && b.status==status;
        });
        if (!expression) return;
        if (calibrate==10) settings.expressionMin=std::min(value,settings.expressionMax-1);
        else settings.expressionMax=std::max(value,settings.expressionMin+1);
        calibrate=0;
        saveSettings();
        flash(L"Expression range: "+std::to_wstring(settings.expressionMin)+L"–"+std::to_wstring(settings.expressionMax));
        return;
    }
    if (learning) {
        if (learning==targetProgram || (learning==targetVolume && status!=0xb0) ||
            (learning!=targetVolume && amount<64)) return;
        settings.bindings.erase(std::remove_if(settings.bindings.begin(),settings.bindings.end(),[&](const MidiBinding& binding) {
            return binding.action==learning || (binding.status==type && binding.channel==channel && binding.data==data);
        }),settings.bindings.end());
        settings.bindings.push_back({learning,type,channel,data,momentary,false});
        if (learning==targetVolume) actionMidi(targetVolume,amount,false);
        learning=0;
        saveSettings(); flash(L"MIDI mapped: "+midiBindingName(type,channel,data));
        InvalidateRect(hwnd,nullptr,FALSE);
        return;
    }
    for (auto& b:settings.bindings) {
        if (b.status!=type || b.channel!=channel || b.data!=data) continue;
        if (b.action==targetVolume || b.momentary) actionMidi(b.action,amount,b.momentary);
        else if (amount<64) b.armed=true;
        else if (b.armed) { b.armed=false; actionMidi(b.action,amount,false); }
    }
}

void App::loadCapture(int slot,bool changeMode) {
    const auto* old=graph.info(slot);
    if (changeMode && (!old || !old->hasLite || !old->hasFull)) return;
    const auto name=changeMode ? fs::path(old->path) :
        dialog(hwnd,L"Open NAM capture",L"NAM capture (*.nam)\0*.nam\0All files\0*.*\0",L"nam",false);
    if (name.empty()) return;
    try {
        const bool enabled=changeMode ? graph.slot[slot].enabled.load() : true;
        auto model=Capture::load(name.wstring(),changeMode && !old->full);
        const auto label=model->info.full ? L"A2 Full loaded." : L"A2 Lite loaded.";
        graph.install(slot,std::move(model));
        graph.slot[slot].enabled.store(enabled);
        dirty=true;
        flash(label);
    } catch(const std::exception& error) {
        flash(fromUtf8(error.what()));
        MessageBoxW(hwnd,fromUtf8(error.what()).c_str(),L"Could not load NAM",MB_OK | MB_ICONWARNING);
    }
    InvalidateRect(hwnd,nullptr,FALSE);
}

bool App::loadPreset(const fs::path& file,bool quiet) {
    try {
        const auto preset=RigPreset::read(file);
        preset.apply(graph);
        presetPath=file;
        dirty=false;
        if (!quiet) saveSettings();
        if (preset.hasRetiredDrives) flash(L"Preset loaded. This board uses drives 1–4.");
        else if (!quiet) flash(L"Preset loaded.");
        InvalidateRect(hwnd,nullptr,FALSE);
        return true;
    } catch(const std::exception& e) {
        flash(fromUtf8(e.what()));
        if (!quiet) MessageBoxW(hwnd,fromUtf8(e.what()).c_str(),L"Could not load preset",MB_OK | MB_ICONWARNING);
        return false;
    }
}
void App::openPreset() {
    const auto selected=dialog(hwnd,L"Open pedalboard preset",L"Pedalboard preset (*.myeffect)\0*.myeffect\0",L"myeffect",false);
    if (!selected.empty()) loadPreset(selected);
}
void App::savePreset() {
    const auto location=screenRect({1040,112,1040,112});
    HMENU menu=CreatePopupMenu();
    item(menu,1,L"Save",false,!presetPath.empty());
    item(menu,2,L"Save As...");
    const UINT choice=show(hwnd,menu,location.left,location.top);
    if (!choice) return;
    const auto file=choice==1 ? presetPath :
        dialog(hwnd,L"Save pedalboard preset",L"Pedalboard preset (*.myeffect)\0*.myeffect\0",L"myeffect",true);
    if (file.empty()) return;
    try {
        RigPreset::snapshot(graph).write(file);
        presetPath=file;
        dirty=false;
        saveSettings();
        flash(L"Preset saved.");
    } catch(const std::exception& e) { flash(fromUtf8(e.what())); }
    InvalidateRect(hwnd,nullptr,FALSE);
}

void App::writeReport() {
    const auto file=dialog(hwnd,L"Save performance report",L"Text report (*.txt)\0*.txt\0",L"txt",true);
    if (file.empty()) return;
    std::ofstream out(file,std::ios::binary);
    out<<"Make My Effect / live performance report\n"
       <<"Driver: "<<toUtf8(driverName(settings.audio))<<"\n"
       <<"Sample rate: "<<rate<<"\n"
       <<"Requested buffer: "<<settings.audio.requestedFrames<<"\n"
       <<"Last opened buffer: "<<audio.frames()<<"\n"
       <<"Stream running: "<<audio.running()<<"\n"
       <<"ASIO-reported latency (ms, input / output / total while open): "
       <<audio.reportedInputMs()<<" / "<<audio.reportedOutputMs()<<" / "<<audio.reportedLatencyMs()<<"\n"
       <<"Last hardware loopback: "<<toUtf8(lastLatencyCheck.empty()?L"Not run":lastLatencyCheck)<<"\n"
       <<"Peak processing / buffer time (%): "<<graph.meter.peakTenthPercent.load()*.1<<"\n"
       <<"App overruns: "<<graph.meter.overruns.load()<<"\n"
       <<"Driver overload/resync notices: "<<graph.meter.driverOverloads.load()<<"\n"
       <<"Long callback gaps: "<<graph.meter.longCallbackGaps.load()<<"\n"
       <<"Longest callback gap (ms): "<<graph.meter.longestCallbackUs.load()*.001<<"\n"
       <<"Input near full-scale samples: "<<graph.meter.inputClips.load()<<"\n"
       <<"Clipped output samples: "<<graph.meter.clips.load()<<"\n";
    for (int i=0;i<slotCount;++i) if (const auto* model=graph.info(i))
        out<<(i==ampSlot?"Amp ":"Drive "+std::to_string(i+1)+" ")
           <<(graph.slot[i].enabled.load()?"On ":"Off ")<<(model->full?"A2 Full ":"A2 Lite ")
           <<toUtf8(model->name)<<"\n";
    out.close();
    flash(out ? L"Performance report saved." : L"Could not save the performance report.");
}

Parameter effectPower(Effect effect) noexcept {
    switch (effect) {
        case Effect::Gate: return GateOn;
        case Effect::Compressor: return CompOn;
        case Effect::Boost: return BoostOn;
        case Effect::Volume: return VolumeOn;
        case Effect::Chorus: return ChorusOn;
        case Effect::Delay: return DelayOn;
        case Effect::Reverb: return ReverbOn;
        default: return ParameterCount;
    }
}

int App::selectedCutTarget() const noexcept {
    switch (effect) {
        case Effect::Capture: return selection < driveCount ? selection : -1;
        case Effect::Gate: return CutsGate;
        case Effect::Compressor: return CutsCompressor;
        case Effect::Boost: return CutsBoost;
        case Effect::Volume: return CutsVolume;
        case Effect::Chorus: return CutsChorus;
        case Effect::Delay: return CutsDelay;
        case Effect::Reverb: return CutsReverb;
        default: return -1;
    }
}

void App::selectEffect(Effect kind) {
    if (effect != kind) controlPage=ControlPage::Controls;
    effect=kind;
}

void App::selectCapture(int index) {
    if (selection != index) controlPage=ControlPage::Controls;
    selection=index;
    selectEffect(Effect::Capture);
}

float App::controlValue(int id) const {
    if (id==cmdTrimIn) return graph.slot[selection].inputDb.load();
    if (id==cmdTrimOut) return graph.slot[selection].outputDb.load();
    if (id==cmdCutLow) return static_cast<float>(graph.cuts(selectedCutTarget()).low);
    if (id==cmdCutHigh) return static_cast<float>(graph.cuts(selectedCutTarget()).high);
    return graph.get(static_cast<Parameter>(id-cmdKnob));
}

float App::controlPosition(const Hit& hit) const {
    const float value=controlValue(hit.id);
    if (!hit.logHz) return std::clamp((value-hit.low)/(hit.high-hit.low),0.f,1.f);
    if (value<=0) return 0;
    constexpr float detent=.06f;
    return detent+(1.f-detent)*std::clamp(std::log(value/hit.low)/std::log(hit.high/hit.low),0.f,1.f);
}

void App::setControl(const Hit& hit,float position,int direction) {
    if (!hit.adjustable) return;
    const float current=controlValue(hit.id);
    float value=0;
    if (hit.logHz) {
        constexpr float detent=.06f;
        constexpr float wheelFactor=1.0594631f;
        if (direction>0) value=current<=0 ? hit.low : std::min(hit.high,std::round(current*wheelFactor));
        else if (direction<0) value=current<=hit.low ? 0 : std::max(hit.low,std::round(current/wheelFactor));
        else if (position>detent)
            value=std::round(hit.low*std::pow(hit.high/hit.low,
                         (std::min(position,1.f)-detent)/(1.f-detent)));
    } else {
        const float raw=direction ? current+direction*hit.step :
            hit.low+(hit.high-hit.low)*std::clamp(position,0.f,1.f);
        value=std::clamp(hit.low+std::round((raw-hit.low)/hit.step)*hit.step,hit.low,hit.high);
    }
    if (std::abs(value-current)<.0001f) return;
    if (hit.id==cmdTrimIn) graph.slot[selection].inputDb.store(value);
    else if (hit.id==cmdTrimOut) graph.slot[selection].outputDb.store(value);
    else if (hit.id==cmdCutLow || hit.id==cmdCutHigh) {
        auto c=graph.cuts(selectedCutTarget());
        if (hit.id==cmdCutLow) c.low=static_cast<int>(value);
        else c.high=static_cast<int>(value);
        graph.setCuts(selectedCutTarget(),c);
    } else graph.set(static_cast<Parameter>(hit.id-cmdKnob),value);
    dirty=true;
    InvalidateRect(hwnd,nullptr,FALSE);
}

void App::resetControl(const Hit& hit) {
    if (hit.logHz) {
        setControl(hit,0);
        return;
    }
    const float value=hit.id==cmdTrimIn || hit.id==cmdTrimOut ? 0.f :
                      parameters[hit.id-cmdKnob].initial;
    setControl(hit,(value-hit.low)/(hit.high-hit.low));
}

void App::dispatch(int id) {
    if (id==cmdOpen) openPreset();
    else if (id==cmdSave) savePreset();
    else if (id==cmdSettings) chooseSettings();
    else if (id==cmdMidiLearn) beginMidiLearn(selectedMidiTarget());
    else if (id==cmdMidiOptions) chooseMidiOptions();
    else if (id==cmdStart) {
        if (probing) stopLatencyTest(L"Test stopped. Disconnect the test cable before restarting.");
        else if (audio.running()) { audio.close(); flash(L"Audio stopped."); }
        else startAudio();
    } else if (id==cmdTap) { graph.tap(nowSeconds()); dirty=true; }
    else if (id>=cmdEffect && id<cmdEffect+static_cast<int>(Effect::Count))
        selectEffect(static_cast<Effect>(id-cmdEffect));
    else if (id>=cmdEffectOn && id<cmdEffectOn+static_cast<int>(Effect::Count)) {
        const auto kind=static_cast<Effect>(id-cmdEffectOn);
        const auto parameter=effectPower(kind);
        if (parameter!=ParameterCount) {
            selectEffect(kind);
            graph.set(parameter,!graph.enabled(parameter));
            dirty=true;
        }
    } else if (id==cmdControls) controlPage=ControlPage::Controls;
    else if (id==cmdDetail && (effect==Effect::Delay || effect==Effect::Reverb)) controlPage=ControlPage::Detail;
    else if (id==cmdCuts && selectedCutTarget()>=0) controlPage=ControlPage::Cuts;
    else if ((id==cmdCutLowPlace || id==cmdCutHighPlace) && selectedCutTarget()>=0) {
        auto c=graph.cuts(selectedCutTarget());
        if (id==cmdCutLowPlace) c.lowAfter=!c.lowAfter;
        else c.highAfter=!c.highAfter;
        graph.setCuts(selectedCutTarget(),c);
        dirty=true;
    }
    else if (id>=cmdSelect && id<cmdSelect+slotCount) selectCapture(id-cmdSelect);
    else if (id>=cmdSlotOn && id<cmdSlotOn+slotCount) {
        const int index=id-cmdSlotOn;
        selectCapture(index);
        if (graph.info(index)) {
            graph.slot[index].enabled.store(!graph.slot[index].enabled.load()); dirty=true;
        } else loadCapture(index,false);
    } else if (id==cmdLoad || id==cmdMode) loadCapture(selection,id==cmdMode);
    else if (id==cmdRemove) { graph.install(selection,nullptr); dirty=true; }
    else if (id==cmdParam+ReverbMode+100) { graph.set(ReverbMode,1); dirty=true; }
    else if (id>=cmdParam && id<cmdParam+ParameterCount) {
        const auto p=static_cast<Parameter>(id-cmdParam);
        if (p==DelayDivision) graph.set(p,static_cast<float>((static_cast<int>(graph.get(p))+1)%4));
        else if (p==ShimmerMode) graph.set(p,static_cast<float>((static_cast<int>(graph.get(p))+1)%3));
        else if (p==ReverbMode) graph.set(p,0);
        else graph.set(p,!graph.enabled(p));
        dirty=true;
    }
    InvalidateRect(hwnd,nullptr,FALSE);
}
} // namespace pb