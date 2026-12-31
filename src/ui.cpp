#include "ui.h"

#include <dwmapi.h>
#include <shellapi.h>
#include <windowsx.h>
#include <algorithm>
#include <fstream>
#include <cwchar>

namespace pb {

LRESULT App::message(UINT event,WPARAM wp,LPARAM lp) {
    switch (event) {
        case WM_SIZE:
            if (wp!=SIZE_MINIMIZED) { resize(LOWORD(lp),HIWORD(lp)); InvalidateRect(hwnd,nullptr,FALSE); }
            return 0;
        case WM_ERASEBKGND: return 1;
        case WM_GETMINMAXINFO: {
            auto* limits=reinterpret_cast<MINMAXINFO*>(lp);
            limits->ptMinTrackSize={760,469};
            return 0;
        }
        case WM_PAINT: {
            PAINTSTRUCT ps{};
            HDC target=BeginPaint(hwnd,&ps);
            paint(target,ps.rcPaint);
            EndPaint(hwnd,&ps);
            return 0;
        }
        case WM_TIMER: {
            if (wp==3) {
                KillTimer(hwnd,3);
                midiPaintPending=false;
                InvalidateRect(hwnd,nullptr,FALSE);
            } else if (wp==2) {
                const bool active=audio.running() && !probing;
                if (active || metersRunning) {
                    const auto input=screenRect(inputMeterArea), output=screenRect(outputMeterArea);
                    const auto dsp=screenRect(dspUsageArea);
                    InvalidateRect(hwnd,&input,FALSE);
                    InvalidateRect(hwnd,&output,FALSE);
                    InvalidateRect(hwnd,&dsp,FALSE);
                }
                metersRunning=active;
            } else {
                if (probing) pollLatencyTest();
                graph.collect(!audio.running());
                const auto status=screenRect(statusArea);
                if (audio.running()) InvalidateRect(hwnd,&status,FALSE);
            }
            return 0;
        }
        case WM_LBUTTONDOWN: {
            SetFocus(hwnd);
            const POINT pt{logicalX(GET_X_LPARAM(lp)),logicalY(GET_Y_LPARAM(lp))};
            const auto hit=std::find_if(hits.rbegin(),hits.rend(),[&](const Hit& h){return PtInRect(&h.rect,pt);});
            if (hit==hits.rend()) return 0;
            focused=hit->id;
            picked=*hit;
            SetCapture(hwnd);
            if (picked.adjustable) {
                dragging=true;
                if (picked.fader) setControl(picked,picked.faderPositionAt(pt.y));
                else {
                    grabX=pt.x;
                    grabY=pt.y;
                    grabPosition=controlPosition(picked);
                }
            }
            InvalidateRect(hwnd,nullptr,FALSE);
            return 0;
        }
        case WM_MOUSEMOVE:
            if (dragging) {
                const int x=logicalX(GET_X_LPARAM(lp)), y=logicalY(GET_Y_LPARAM(lp));
                const auto position=picked.fader ? picked.faderPositionAt(y) :
                    grabPosition+(grabY-y+(x-grabX)*.55f)/150.f;
                setControl(picked,position);
            }
            return 0;
        case WM_LBUTTONDBLCLK: {
            const POINT pt{logicalX(GET_X_LPARAM(lp)),logicalY(GET_Y_LPARAM(lp))};
            const auto hit=std::find_if(hits.rbegin(),hits.rend(),[&](const Hit& h){return PtInRect(&h.rect,pt);});
            if (hit!=hits.rend() && hit->adjustable) resetControl(*hit);
            else return message(WM_LBUTTONDOWN,wp,lp);
            return 0;
        }
        case WM_LBUTTONUP: {
            const Hit action=picked;
            const bool wasDragging=dragging;
            picked={};
            dragging=false;
            if (GetCapture()==hwnd) ReleaseCapture();
            const POINT pt{logicalX(GET_X_LPARAM(lp)),logicalY(GET_Y_LPARAM(lp))};
            if (!wasDragging && action.id && PtInRect(&action.rect,pt)) dispatch(action.id);
            return 0;
        }
        case WM_CAPTURECHANGED:
            picked={};
            dragging=false;
            return 0;
        case WM_MOUSEWHEEL: {
            POINT p{GET_X_LPARAM(lp),GET_Y_LPARAM(lp)};
            ScreenToClient(hwnd,&p);
            const POINT logical{logicalX(p.x),logicalY(p.y)};
            for (const auto& h:hits) if (h.adjustable && PtInRect(&h.rect,logical)) {
                setControl(h,0,GET_WHEEL_DELTA_WPARAM(wp)>0?1:-1);
                break;
            }
            return 0;
        }
        case WM_KEYDOWN: {
            const auto selected=std::find_if(hits.begin(),hits.end(),[&](const Hit& h){return h.id==focused;});
            if (wp==VK_TAB && !hits.empty()) {
                const int change=(GetKeyState(VK_SHIFT)&0x8000)?-1:1;
                const int n=static_cast<int>(hits.size());
                const int index=selected==hits.end() ? (change<0?0:-1) : static_cast<int>(selected-hits.begin());
                focused=hits[(index+change+n)%n].id;
                InvalidateRect(hwnd,nullptr,FALSE);
            } else if ((wp==VK_SPACE || wp==VK_RETURN) && selected!=hits.end() && !selected->adjustable) dispatch(focused);
            else if ((wp==VK_LEFT || wp==VK_RIGHT || wp==VK_UP || wp==VK_DOWN) && selected!=hits.end() && selected->adjustable)
                setControl(*selected,0,(wp==VK_LEFT || wp==VK_DOWN)?-1:1);
            else if ((wp==VK_HOME || wp==VK_END) && selected!=hits.end() && selected->fader)
                setControl(*selected,wp==VK_END ? 1.f : 0.f);
            else if (wp==VK_HOME && selected!=hits.end() && selected->adjustable) resetControl(*selected);
            else if (wp=='T' && !(GetKeyState(VK_CONTROL)&0x8000)) dispatch(cmdTap);
            else if (wp=='S' && (GetKeyState(VK_CONTROL)&0x8000)) savePreset();
            else if (wp=='O' && (GetKeyState(VK_CONTROL)&0x8000)) openPreset();
            else if (wp==VK_ESCAPE && (learning || calibrate)) {
                learning=calibrate=0;
                flash(L"MIDI Learn cancelled.");
                InvalidateRect(hwnd,nullptr,FALSE);
            }
            return 0;
        }
        case WM_DROPFILES: {
            const auto drop=reinterpret_cast<HDROP>(wp);
            POINT point{};
            DragQueryPoint(drop,&point);
            point={logicalX(point.x),logicalY(point.y)};
            int index=ampSlot;
            const auto found=std::find_if(hits.begin(),hits.end(),[&](const Hit& h) {
                return h.id>=cmdSelect && h.id<cmdSelect+slotCount && PtInRect(&h.rect,point);
            });
            if (found!=hits.end()) index=found->id-cmdSelect;
            const auto n=DragQueryFileW(drop,0,nullptr,0);
            std::wstring filename(n+1,L'\0');
            DragQueryFileW(drop,0,filename.data(),n+1);
            DragFinish(drop);
            filename.resize(n);
            if (filename.empty()) return 0;
            auto suffix=fs::path(filename).extension().wstring();
            CharLowerBuffW(suffix.data(),static_cast<DWORD>(suffix.size()));
            if (suffix==L".myeffect") loadPreset(filename);
            else if (suffix==L".nam") try {
                graph.install(index,Capture::load(filename,false));
                graph.slot[index].enabled.store(true);
                selectCapture(index); dirty=true;
                flash(L"NAM capture loaded.");
            } catch(const std::exception& e) { flash(fromUtf8(e.what())); }
            InvalidateRect(hwnd,nullptr,FALSE);
            return 0;
        }
        case MM_MIM_DATA:
            if (reinterpret_cast<HMIDIIN>(wp)==midi) midiMessage(static_cast<DWORD>(lp));
            return 0;
        case audioResetMessage:
            if (wp==1) audio.refreshLatency();
            else if (probing) stopLatencyTest(L"Driver reset during test. Disconnect the test cable before restarting.");
            else if (audio.running()) { audio.close(); startAudio(); }
            return 0;
        case WM_CLOSE:
            if (dirty && MessageBoxW(hwnd,L"Close this rig with unsaved changes?",L"Make My Effect",
                                    MB_YESNO | MB_DEFBUTTON2 | MB_ICONQUESTION)!=IDYES) return 0;
            audio.close();
            saveSettings();
            DestroyWindow(hwnd);
            return 0;
        case WM_DESTROY:
            KillTimer(hwnd,1);
            KillTimer(hwnd,2);
            KillTimer(hwnd,3);
            PostQuitMessage(0);
            return 0;
        default: return DefWindowProcW(hwnd,event,wp,lp);
    }
}
namespace {

LRESULT CALLBACK windowProc(HWND window,UINT m,WPARAM w,LPARAM l) {
    auto* app=reinterpret_cast<App*>(GetWindowLongPtrW(window,GWLP_USERDATA));
    if (m==WM_NCCREATE) {
        app=static_cast<App*>(reinterpret_cast<CREATESTRUCTW*>(l)->lpCreateParams);
        app->hwnd=window;
        SetWindowLongPtrW(window,GWLP_USERDATA,reinterpret_cast<LONG_PTR>(app));
    }
    return app ? app->message(m,w,l) : DefWindowProcW(window,m,w,l);
}

bool snapshot(App& app,const fs::path& path = {});

// Render the native layout offscreen so the release can be checked without an audio device.
bool checkUi(App& app) {
    const auto packet=[](int status,int key,int value) {
        return static_cast<DWORD>(status | (key<<8) | (value<<16));
    };
    app.settings.bindings.push_back({targetVolume,0xb0,1,11,false,true});
    app.settings.bindings.push_back({targetParam+BoostOn,0x90,1,42,false,true});
    app.settings.bindings.push_back({targetParam+ReverbOn,0xb0,1,21,true,true});
    app.midiMessage(packet(0xb0,11,0)); // Other MIDI channel must be ignored.
    if (app.graph.get(Volume)!=100) return false;
    app.midiMessage(packet(0xb1,11,0));
    if (app.graph.get(Volume)!=0) return false;
    app.midiMessage(packet(0xb1,11,127));
    if (app.graph.get(Volume)!=100) return false;
    app.midiMessage(packet(0x91,42,127));
    app.midiMessage(packet(0x91,42,127));
    if (!app.graph.enabled(BoostOn)) return false;
    app.midiMessage(packet(0x81,42,0));
    app.midiMessage(packet(0x91,42,127));
    if (app.graph.enabled(BoostOn)) return false;
    app.midiMessage(packet(0xb1,21,127));
    if (!app.graph.enabled(ReverbOn)) return false;
    app.midiMessage(packet(0xb1,21,0));
    if (app.graph.enabled(ReverbOn)) return false;
    const auto has=[&](int id) {
        return std::any_of(app.hits.begin(),app.hits.end(),[&](const Hit& hit){return hit.id==id;});
    };
    if (!snapshot(app) || !has(cmdSelect+3) || !has(cmdSelect+ampSlot) ||
        has(cmdSelect+slotCount) || !has(cmdLoad)) return false;
    const auto open=[&](Effect effect) {
        const int id=cmdEffect+static_cast<int>(effect);
        if (!has(id)) return false;
        app.dispatch(id);
        return snapshot(app);
    };
    if (!open(Effect::Gate) || !has(cmdKnob+GateThreshold) || has(cmdKnob+CompSustain) ||
        !has(cmdMidiLearn) || app.selectedMidiTarget()!=targetParam+GateOn) return false;
    if (!open(Effect::Compressor) || !has(cmdKnob+CompSustain) || has(cmdKnob+GateThreshold)) return false;
    app.dispatch(cmdParam+CompStyle);
    if (!snapshot(app) || !has(cmdKnob+CompThreshold)) return false;
    if (!open(Effect::Delay) || !has(cmdTap) || has(cmdKnob+DelayMix) || has(cmdKnob+ReverbDecay)) return false;
    app.dispatch(cmdDetail);
    if (!snapshot(app) || !has(cmdKnob+DelayFilter) || has(cmdTap)) return false;
    if (!open(Effect::Reverb) || !has(cmdKnob+ReverbDecay) || has(cmdKnob+ReverbMix) ||
        has(cmdKnob+DelayFilter)) return false;
    app.dispatch(cmdParam+ReverbMode+100);
    app.dispatch(cmdDetail);
    app.dispatch(cmdParam+ReverbSize);
    app.dispatch(cmdParam+ShimmerMode);
    if (!snapshot(app) || !has(cmdKnob+ShimmerPitch2) || !app.graph.enabled(ReverbSize) ||
        app.graph.get(ShimmerMode)!=2) return false;
    const auto hasOnlyFader=[&](Parameter parameter) {
        const Hit* fader=nullptr;
        for (const auto& hit:app.hits) if (hit.adjustable) {
            if (fader || !hit.fader || hit.id!=cmdKnob+parameter) return false;
            fader=&hit;
        }
        if (!fader || has(cmdMidiLearn)) return false;
        const auto screen=app.screenRect(fader->rect);
        const int x=(screen.left+screen.right)/2;
        app.message(WM_LBUTTONDOWN,0,MAKELPARAM(x,screen.bottom-2));
        app.message(WM_LBUTTONUP,0,MAKELPARAM(x,screen.bottom-2));
        if (app.graph.get(parameter)!=parameters[parameter].minimum) return false;
        app.message(WM_KEYDOWN,VK_END,0);
        return app.graph.get(parameter)==parameters[parameter].maximum;
    };
    if (!open(Effect::DelayReturn) || !hasOnlyFader(DelayMix) || app.graph.get(ReverbMix)!=28) return false;
    if (!open(Effect::ReverbReturn) || !hasOnlyFader(ReverbMix) || app.graph.get(DelayMix)!=100) return false;
    if (!open(Effect::Input) || !hasOnlyFader(InputLevelDb) || app.graph.get(OutputLevelDb)!=0) return false;
    if (!open(Effect::Output) || !hasOnlyFader(OutputLevelDb) || app.graph.get(InputLevelDb)!=6) return false;
    if (!open(Effect::Volume) || !has(cmdMidiLearn) || app.selectedMidiTarget()!=targetParam+VolumeOn) return false;

    wchar_t tempDirectory[MAX_PATH]{}, tempSettings[MAX_PATH]{};
    const DWORD tempLength=GetTempPathW(MAX_PATH,tempDirectory);
    if (!tempLength || tempLength>=MAX_PATH || !GetTempFileNameW(tempDirectory,L"mme",0,tempSettings)) return false;
    const auto oldSettings=app.settingsPath;
    app.settingsPath=tempSettings;
    app.learning=app.selectedMidiTarget();
    app.momentary=false;
    app.midiMessage(packet(0xb2,33,0));
    const bool ignoredRelease=app.learning==targetParam+VolumeOn;
    app.midiMessage(packet(0xb2,33,127));
    app.settingsPath=oldSettings;
    DeleteFileW(tempSettings);
    if (!ignoredRelease || app.learning) return false;
    app.midiMessage(packet(0xb2,33,0));
    app.midiMessage(packet(0xb2,33,127));
    if (app.graph.enabled(VolumeOn) || app.graph.get(Volume)!=100) return false;
    app.midiMessage(packet(0xb2,33,0));
    app.midiMessage(packet(0xb2,33,127));
    if (!app.graph.enabled(VolumeOn)) return false;

    app.dispatch(cmdEffectOn+static_cast<int>(Effect::Gate));
    if (!app.graph.enabled(GateOn) || app.effect!=Effect::Gate || app.controlPage!=ControlPage::Controls) return false;
    app.dispatch(cmdSelect+2);
    app.dispatch(cmdCuts);
    if (app.controlPage!=ControlPage::Cuts || app.selectedCutTarget()!=2 ||
        !snapshot(app) || !has(cmdCutLow) || has(cmdKnob+GateThreshold)) return false;
    app.dispatch(cmdCutLowPlace);
    const Hit low{{},cmdCutLow,float(lowCutMin),float(lowCutMax),1,true,true};
    app.setControl(low,.70f);
    if (app.graph.cuts(2).low<400 || !app.graph.cuts(2).lowAfter) return false;
    app.resetControl(low);
    const Hit treble{{},cmdKnob+AmpTreble,-12,12,.5f,true,false};
    app.setControl(treble,.75f);
    return app.graph.cuts(2).low==0 && app.graph.get(AmpTreble)==6.f;
}
bool snapshot(App& app,const fs::path& path) {
    RECT client{};
    GetClientRect(app.hwnd,&client);
    const int width=client.right, height=client.bottom;
    BITMAPINFO info{};
    info.bmiHeader.biSize=sizeof(BITMAPINFOHEADER);
    info.bmiHeader.biWidth=width;
    info.bmiHeader.biHeight=-height;
    info.bmiHeader.biPlanes=1;
    info.bmiHeader.biBitCount=32;
    void* data=nullptr;
    HDC target=CreateCompatibleDC(nullptr);
    HBITMAP bitmap=CreateDIBSection(target,&info,DIB_RGB_COLORS,&data,nullptr,0);
    if (!target || !bitmap) {
        if (bitmap) DeleteObject(bitmap);
        if (target) DeleteDC(target);
        return false;
    }
    auto old=SelectObject(target,bitmap);
    app.resize(width,height);
    app.paint(target,client);
    GdiFlush();
    BITMAPFILEHEADER head{};
    head.bfType=0x4d42;
    head.bfOffBits=sizeof(head)+sizeof(info.bmiHeader);
    head.bfSize=head.bfOffBits+width*height*4;
    bool written=true;
    if (!path.empty()) {
        std::ofstream out(path,std::ios::binary);
        out.write(reinterpret_cast<const char*>(&head),sizeof(head));
        out.write(reinterpret_cast<const char*>(&info.bmiHeader),sizeof(info.bmiHeader));
        out.write(static_cast<const char*>(data),width*height*4);
        out.close();
        written=static_cast<bool>(out);
    }
    SelectObject(target,old);
    DeleteObject(bitmap); DeleteDC(target);
    return written;
}
} // namespace
} // namespace pb

int WINAPI wWinMain(HINSTANCE instance,HINSTANCE,PWSTR,int show) {
    using namespace pb;
    const HRESULT com=CoInitializeEx(nullptr,COINIT_APARTMENTTHREADED);
    if (FAILED(com)) {
        MessageBoxW(nullptr,L"Could not initialize the ASIO host.",L"Make My Effect",MB_OK|MB_ICONERROR);
        return 1;
    }
    int exitCode=0;
    {
        SetProcessDPIAware();
        wchar_t path[32768]{};
        const auto copied=GetModuleFileNameW(nullptr,path,static_cast<DWORD>(std::size(path)));
        const auto folder=copied ? fs::path(path).parent_path() : fs::current_path();
        App app(folder);
        app.instance=instance;
        int argc=0;
        auto* args=CommandLineToArgvW(GetCommandLineW(),&argc);
        fs::path screenshot;
        const bool uiCheck=args && argc==2 && std::wcscmp(args[1],L"--ui-check")==0;
        if (args && argc>2 && std::wcscmp(args[1],L"--snapshot")==0) screenshot=args[2];
        else if (args && argc>1 && !uiCheck) app.startingFile=args[1];
        if (args) LocalFree(args);
        constexpr wchar_t className[]=L"MakeMyEffect.MainWindow";
        WNDCLASSW cls{};
        cls.style=CS_DBLCLKS;
        cls.lpfnWndProc=windowProc;
        cls.hInstance=instance;
        cls.hCursor=LoadCursorW(nullptr,IDC_ARROW);
        cls.hIcon=LoadIconW(nullptr,IDI_APPLICATION);
        cls.lpszClassName=className;
        if (!RegisterClassW(&cls)) { CoUninitialize(); return 1; }
        const int w=std::min(1210,GetSystemMetrics(SM_CXSCREEN)-38);
        const int h=std::min(745,GetSystemMetrics(SM_CYSCREEN)-74);
        HWND wnd=CreateWindowExW(0,className,L"Make My Effect — by jooncode",WS_OVERLAPPEDWINDOW,
                CW_USEDEFAULT,CW_USEDEFAULT,w,h,nullptr,nullptr,instance,&app);
        if (!wnd) { CoUninitialize(); return 1; }
        if (uiCheck || !screenshot.empty()) {
            exitCode=(uiCheck ? checkUi(app) : snapshot(app,screenshot)) ? 0 : 1;
            DestroyWindow(wnd);
        } else {
            const BOOL dark=TRUE;
            DwmSetWindowAttribute(wnd,20,&dark,sizeof(dark));
            DragAcceptFiles(wnd,TRUE);
            app.initial();
            SetTimer(wnd,1,350,nullptr);
            SetTimer(wnd,2,100,nullptr);
            ShowWindow(wnd,show);
            UpdateWindow(wnd);
            MSG msg{};
            while (GetMessageW(&msg,nullptr,0,0)>0) { TranslateMessage(&msg); DispatchMessageW(&msg); }
            exitCode=static_cast<int>(msg.wParam);
        }
    }
    CoUninitialize();
    return exitCode;
}