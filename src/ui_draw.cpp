#include "ui.h"

#include <algorithm>
#include <cmath>
#include <cwchar>

namespace pb {
namespace {
RECT rect(int x, int y, int w, int h) { return {x,y,x+w,y+h}; }
}

std::wstring decimal(float value, int precision) {
    wchar_t buffer[48]{};
    std::swprintf(buffer, std::size(buffer), L"%.*f", precision, static_cast<double>(value));
    return buffer;
}

double nowSeconds() {
    LARGE_INTEGER counter{}, frequency{};
    QueryPerformanceCounter(&counter);
    QueryPerformanceFrequency(&frequency);
    return static_cast<double>(counter.QuadPart) / static_cast<double>(frequency.QuadPart);
}

int App::logicalX(int x) const { return static_cast<int>((x - ox) / scale); }
int App::logicalY(int y) const { return static_cast<int>((y - oy) / scale); }

RECT App::screenRect(RECT r) const {
    return {ox + lroundf(r.left*scale), oy + lroundf(r.top*scale),
            ox + lroundf(r.right*scale), oy + lroundf(r.bottom*scale)};
}

void App::clearCanvas() {
    if (canvas && oldImage) SelectObject(canvas, oldImage);
    if (image) DeleteObject(image);
    if (canvas) DeleteDC(canvas);
    canvas = nullptr; image = oldImage = nullptr;
}

void App::resize(int width, int height) {
    const float nextScale = std::max(.2f, std::min(float(width)/canvasW, float(height)/canvasH));
    ox = static_cast<int>((width - canvasW * nextScale) * .5f);
    oy = static_cast<int>((height - canvasH * nextScale) * .5f);
    if (!normal || std::abs(nextScale - scale) > .004f) {
        scale = nextScale;
        for (HFONT font : {normal,small,bold,heading}) if (font) DeleteObject(font);
        const auto font = [&](int size, int weight) {
            return CreateFontW(-std::max(8L,lroundf(size*scale)),0,0,0,weight,FALSE,FALSE,FALSE,
                DEFAULT_CHARSET,OUT_DEFAULT_PRECIS,CLIP_DEFAULT_PRECIS,CLEARTYPE_QUALITY,
                DEFAULT_PITCH | FF_DONTCARE,L"Segoe UI");
        };
        normal = font(16,FW_NORMAL);
        small = font(13,FW_NORMAL);
        bold = font(16,FW_SEMIBOLD);
        heading = font(24,FW_SEMIBOLD);
    } else scale = nextScale;
    clearCanvas();
}

void App::fill(RECT r, COLORREF color) {
    auto bounds = screenRect(r);
    HBRUSH brush = CreateSolidBrush(color);
    FillRect(canvas,&bounds,brush);
    DeleteObject(brush);
}

void App::line(int x1,int y1,int x2,int y2,COLORREF color) {
    auto a=screenRect({x1,y1,x2,y2});
    HPEN pen=CreatePen(PS_SOLID,1,color);
    HGDIOBJ old=SelectObject(canvas,pen);
    MoveToEx(canvas,a.left,a.top,nullptr);
    LineTo(canvas,a.right,a.bottom);
    SelectObject(canvas,old);
    DeleteObject(pen);
}

void App::box(RECT r, COLORREF color, COLORREF edge) {
    auto bounds = screenRect(r);
    HBRUSH brush=CreateSolidBrush(color);
    HPEN pen=CreatePen(PS_SOLID,1,edge);
    HGDIOBJ oldBrush=SelectObject(canvas,brush), oldPen=SelectObject(canvas,pen);
    Rectangle(canvas,bounds.left,bounds.top,bounds.right,bounds.bottom);
    SelectObject(canvas,oldPen);
    SelectObject(canvas,oldBrush);
    DeleteObject(pen);
    DeleteObject(brush);
}

void App::label(RECT r,const std::wstring& value,HFONT font,COLORREF color,UINT align) {
    auto bounds=screenRect(r);
    SetBkMode(canvas,TRANSPARENT);
    SetTextColor(canvas,color);
    auto old=SelectObject(canvas,font);
    DrawTextW(canvas,value.c_str(),static_cast<int>(value.size()),&bounds,
              align | DT_SINGLELINE | DT_VCENTER | DT_END_ELLIPSIS | DT_NOPREFIX);
    SelectObject(canvas,old);
}

void App::button(RECT r,int id,const std::wstring& value,bool selected) {
    box(r,selected ? panel : buttonFace,focused == id ? accent : border);
    label(r,value,bold,textMain,DT_CENTER);
    if (selected) line(r.left+1,r.bottom-1,r.right-1,r.bottom-1,accent);
    hits.push_back({r,id});
}
void App::toggle(RECT r,int id,bool on) {
    box(r,panel,focused == id ? accent : border);
    RECT left=r; left.right-=9;
    label(left,on ? L"On" : L"Off",small,on ? textMain : muted,DT_CENTER);
    const int x=r.right-11, y=(r.top+r.bottom)/2;
    fill(rect(x-2,y-2,5,5),on ? accent : border);
    hits.push_back({r,id});
}

namespace {
std::wstring frequencyText(int hz) {
    if (hz==0) return L"Off";
    if (hz<1000) return std::to_wstring(hz)+L" Hz";
    return decimal(hz*.001f,hz<10000?2:1)+L" kHz";
}
}

void App::knob(int x,int y,int width,int id,const std::wstring& title,float low,float high,
              float step,const std::wstring& valueText,bool logHz) {
    const Hit hit{rect(x,y,width,109),id,low,high,step,true,logHz};
    const int cx=x+width/2, cy=y+54;
    constexpr int radius=22;
    const auto bounds=screenRect(rect(cx-radius,cy-radius,2*radius+1,2*radius+1));
    HBRUSH brush=CreateSolidBrush(buttonFace);
    HPEN outline=CreatePen(PS_SOLID,1,focused==id ? accent : border);
    auto oldBrush=SelectObject(canvas,brush), oldPen=SelectObject(canvas,outline);
    Ellipse(canvas,bounds.left,bounds.top,bounds.right,bounds.bottom);
    SelectObject(canvas,oldBrush);
    SelectObject(canvas,oldPen);
    DeleteObject(brush);
    DeleteObject(outline);
    constexpr float rad=.01745329252f;
    const auto contact=[&](float angle,int r) {
        return POINT{cx+lroundf(r*std::cos(angle*rad)),cy+lroundf(r*std::sin(angle*rad))};
    };
    for (const float mark:{-225.f,-157.5f,-90.f,-22.5f,45.f}) {
        const auto a=contact(mark,26), b=contact(mark,29);
        line(a.x,a.y,b.x,b.y,border);
    }
    const float angle=-225.f+270.f*knobPosition(hit);
    const auto a=contact(angle,9), b=contact(angle,18);
    line(a.x,a.y,b.x,b.y,focused==id ? accent : textMain);
    label(rect(x,y,width,21),title,bold,textMain,DT_CENTER);
    label(rect(x,y+83,width,22),valueText,small,textMain,DT_CENTER);
    hits.push_back(hit);
}

void App::parameterKnob(int x,int y,int width,Parameter p) {
    const auto& spec=parameters[p];
    const float value=graph.get(p);
    const int precision=spec.step>=1 ? 0 : (spec.step>=.1f ? 1 : 2);
    std::wstring shown=decimal(value,precision) + (spec.unit[0] ? L" " + std::wstring(spec.unit) : L"");
    if (p==ShimmerPitch1 || p==ShimmerPitch2) {
        if (value==0) shown=L"Off";
        else if (value>0) shown=L"+"+shown;
    }
    knob(x,y,width,cmdKnob+p,spec.name,spec.minimum,spec.maximum,spec.step,shown);
}

void App::drawSlot(int index,int x,int y,int width) {
    const int selectId=cmdSelect+index;
    const bool selected=view==3 && index==selection;
    const auto outer=rect(x,y,width,81);
    box(outer,panel,(focused==selectId || selected) ? accent : border);
    hits.push_back({outer,selectId});
    const auto* info=graph.info(index);
    const std::wstring name=index==ampSlot ? L"NAM Amp" : L"Drive " + std::to_wstring(index+1);
    label(rect(x+12,y+3,width-69,34),name,bold);
    toggle(rect(x+width-52,y+8,42,25),cmdSlotOn+index,info && graph.slot[index].enabled.load());
    line(x+11,y+38,x+width-11,y+38);
    label(rect(x+12,y+40,width-24,20),info ? info->name : L"Load NAM",small,info ? textMain : muted);
    if (info) label(rect(x+12,y+59,width-24,18),info->full ? L"A2 Full" : L"A2 Lite",small,muted);
}

void App::drawEffects() {
    label(rect(28,431,134,31),L"Digital Delay",bold);
    button(rect(166,432,110,31),cmdTap,L"Tap Tempo");
    const std::wstring divisions[]{L"1/8",L"Dotted 1/8",L"1/4",L"Dotted 1/4"};
    button(rect(284,432,133,31),cmdParam+DelayDivision,divisions[static_cast<int>(graph.get(DelayDivision))]);
    button(rect(435,432,111,31),cmdPanel+4,L"Character");
    const Parameter knobs[]{DelayBpm,DelayMix,DelayFeedback,DelayRepeats};
    for (int i=0;i<4;++i) parameterKnob(26+131*i,484,123,knobs[i]);

    label(rect(575,431,105,31),L"Reverb",bold);
    button(rect(676,432,67,31),cmdParam+ReverbMode,L"Hall",!graph.enabled(ReverbMode));
    button(rect(748,432,84,31),cmdParam+ReverbMode+100,L"Shimmer",graph.enabled(ReverbMode));
    button(rect(843,432,184,31),cmdParam+ReverbFromDelay,
           graph.enabled(ReverbFromDelay) ? L"Feed: Amp + Delay" : L"Feed: Amp");
    button(rect(1039,432,111,31),cmdPanel+5,L"Space");
    label(rect(579,595,100,22),L"Kill Dry",small,muted);
    for (int i=0;i<3;++i) parameterKnob(584+185*i,484,164,static_cast<Parameter>(ReverbDecay+i));
    line(560,435,560,619);
}

void App::drawDynamics() {
    label(rect(28,431,180,31),L"Noise Gate",bold);
    toggle(rect(457,435,62,28),cmdParam+GateOn,graph.enabled(GateOn));
    for (const auto& [p,x]:{std::pair{GateThreshold,28},std::pair{GateHold,203},std::pair{GateRelease,378}})
        parameterKnob(x,479,146,p);
    label(rect(575,431,180,31),L"Compressor",bold);
    const bool sustainer=graph.enabled(CompStyle);
    button(rect(897,435,179,28),cmdParam+CompStyle,sustainer ? L"Sustain" : L"Studio");
    toggle(rect(1088,435,62,28),cmdParam+CompOn,graph.enabled(CompOn));
    if (sustainer) {
        for (int i=0;i<3;++i) parameterKnob(584+185*i,479,164,static_cast<Parameter>(CompSustain+i));
    } else {
        for (int i=0;i<5;++i) parameterKnob(576+115*i,479,111,static_cast<Parameter>(CompThreshold+i));
    }
    line(560,435,560,625);
}

void App::drawDelayDetail() {
    label(rect(28,431,240,31),L"Delay Character",bold);
    for (int i=0;i<3;++i) parameterKnob(28+172*i,479,148,static_cast<Parameter>(DelayFilter+i));
    label(rect(575,431,180,31),L"Modulation",bold);
    parameterKnob(633,479,180,DelayModRate);
    parameterKnob(896,479,180,DelayModDepth);
    line(560,435,560,612);
}

void App::drawReverbDetail() {
    label(rect(28,431,180,31),L"Space",bold);
    button(rect(382,433,165,30),cmdParam+ReverbSize,graph.enabled(ReverbSize) ? L"Arena" : L"Concert");
    parameterKnob(78,479,170,ReverbPreDelay);
    parameterKnob(315,479,170,ReverbMod);
    label(rect(575,431,136,31),L"Shimmer",bold);
    const auto mode=static_cast<int>(graph.get(ShimmerMode));
    const std::wstring modes[]{L"Input",L"Regenerate",L"Input + Regen"};
    button(rect(976,433,174,30),cmdParam+ShimmerMode,modes[mode]);
    for (int i=0;i<3;++i) parameterKnob(584+185*i,479,164,static_cast<Parameter>(ShimmerAmount+i));
    line(560,435,560,612);
}

void App::drawLevels() {
    label(rect(28,431,180,31),L"Chorus",bold);
    toggle(rect(457,435,62,28),cmdParam+ChorusOn,graph.enabled(ChorusOn));
    for (int i=0;i<3;++i) parameterKnob(28+172*i,479,148,static_cast<Parameter>(ChorusRate+i));
    label(rect(575,431,180,31),L"Levels",bold);
    const Parameter knobs[]{BoostDb,Volume,MainDb,OutputDb};
    for (int i=0;i<4;++i) parameterKnob(578+144*i,479,137,knobs[i]);
    line(560,435,560,621);
}

void App::drawEditor() {
    const bool amp=selection==ampSlot;
    const auto* capture=graph.info(selection);
    label(rect(28,433,134,32),amp ? L"NAM Amp" : L"Drive "+std::to_wstring(selection+1),bold);
    label(rect(150,433,427,32),capture ? capture->name : L"No capture loaded",normal,muted);
    button(rect(593,433,122,32),cmdLoad,L"Open .nam");
    if (capture) {
        if (capture->hasLite && capture->hasFull)
            button(rect(727,433,129,32),cmdMode,capture->full ? L"Use A2 Lite" : L"Use A2 Full");
        button(rect(868,433,108,32),cmdRemove,L"Unload");
    }
    if (!amp) button(rect(989,433,161,32),cmdDriveCuts,L"Low / High Cut");
    if (!capture) return;
    const auto input=graph.slot[selection].inputDb.load(), output=graph.slot[selection].outputDb.load();
    const int gainX=amp ? 32 : 262;
    const int volumeX=amp ? 940 : 733;
    knob(gainX,481,198,cmdTrimIn,amp ? L"Gain" : L"Input Trim",-30,24,.5f,decimal(input,1)+L" dB");
    if (amp) {
        parameterKnob(259,481,198,AmpBass);
        parameterKnob(486,481,198,AmpMiddle);
        parameterKnob(713,481,198,AmpTreble);
    }
    knob(volumeX,481,198,cmdTrimOut,amp ? L"Volume" : L"Output Trim",-30,24,.5f,decimal(output,1)+L" dB");
}

void App::drawCuts() {
    const auto c=graph.cuts(cutSelection);
    const bool wet=cutSelection==CutsDelay || cutSelection==CutsReverb;
    button(rect(24,433,240,34),cmdCutSelect,cutName(cutSelection)+L"  ▾");
    label(rect(280,433,295,34),wet ? L"Effect signal only" : L"",small,muted);
    const auto location=[&](bool after) {
        return wet ? (after ? L"Return" : L"Send") : (after ? L"After" : L"Before");
    };
    knob(162,472,260,cmdCutLow,L"Low Cut",lowCutMin,lowCutMax,1,frequencyText(c.low),true);
    knob(748,472,260,cmdCutHigh,L"High Cut",highCutMin,highCutMax,1,frequencyText(c.high),true);
    button(rect(217,585,150,33),cmdCutLowPlace,location(c.lowAfter));
    button(rect(803,585,150,33),cmdCutHighPlace,location(c.highAfter));
    line(585,475,585,616);
}

void App::drawStatus() {
    fill(rect(0,630,canvasW,60),background);
    line(24,631,1156,631);
    if (learning != 0 || calibrate != 0 || nowSeconds() < noticeUntil || !audio.running()) {
        label(rect(25,638,1130,37),notice,normal);
        return;
    }
    const auto peak=graph.meter.peakTenthPercent.load();
    const auto over=graph.meter.overruns.load(), dropped=graph.meter.driverOverloads.load();
    const auto gaps=graph.meter.longCallbackGaps.load();
    const bool inputNearFull=graph.meter.inputClips.load()>0, outputClipped=graph.meter.clips.load()>0;
    const auto loaded=std::count_if(graph.slot.begin(),graph.slot.end(),[](const auto& slot) {return slot.enabled.load();});
    const auto input=std::clamp(graph.meter.inputPeakMilli.load(),0,1000);
    const auto output=std::clamp(graph.meter.outputPeakMilli.load(),0,1000);
    label(rect(25,638,525,34),L"NAM "+std::to_wstring(loaded)+L"    Buffer "+
          decimal(graph.meter.useTenthPercent.load()*.1f,1)+L"%    Peak "+
          decimal(peak*.1f,1)+L"%    Overruns "+std::to_wstring(over)+L" / Driver "+std::to_wstring(dropped)+
          L" / Gap "+std::to_wstring(gaps),
          small,(over || dropped || gaps) ? warning : muted);
    label(rect(594,638,32,34),inputNearFull ? L"In !" : L"In",small,inputNearFull ? warning : muted);
    fill(rect(627,651,105,6),border); fill(rect(627,651,input*105/1000,6),inputNearFull ? warning : accent);
    label(rect(760,638,37,34),outputClipped ? L"Out !" : L"Out",small,outputClipped ? warning : muted);
    fill(rect(799,651,105,6),border); fill(rect(799,651,output*105/1000,6),outputClipped ? warning : accent);
    label(rect(921,638,232,34),L"ASIO reported "+decimal(static_cast<float>(audio.reportedLatencyMs()),1)+L" ms",
          small,muted,DT_RIGHT);
}

void App::paint(HDC target,RECT dirtyArea) {
    RECT client{};
    GetClientRect(hwnd,&client);
    if (client.right<=0 || client.bottom<=0) return;
    if (!canvas) {
        canvas=CreateCompatibleDC(target);
        image=CreateCompatibleBitmap(target,client.right,client.bottom);
        if (!canvas || !image) { clearCanvas(); return; }
        oldImage=static_cast<HBITMAP>(SelectObject(canvas,image));
        imageSize={client.right,client.bottom};
        dirtyArea=client;
    }
    if (dirtyArea.top<screenRect(rect(0,630,canvasW,60)).top) {
        hits.clear();
        HBRUSH brush=CreateSolidBrush(background);
        FillRect(canvas,&client,brush);
        DeleteObject(brush);
        label(rect(24,12,480,40),L"Make My Effect",heading);
        const std::wstring rateLabel=probing ? L"ASIO  ·  Round-trip test" :
            audio.running() ? L"ASIO  ·  48 kHz / " + std::to_wstring(audio.frames()) : L"48 kHz  ·  Audio stopped";
        label(rect(539,13,271,38),rateLabel,small,muted,DT_RIGHT);
        button(rect(824,14,102,35),cmdStart,probing ? L"Stop Test" : audio.running() ? L"Stop Audio" : L"Start Audio");
        button(rect(935,14,221,35),cmdAudio,L"Audio Settings");
        line(24,59,1156,59);
        label(rect(24,74,536,36),presetPath.empty() ? L"Untitled rig" :
              presetPath.stem().wstring() + (dirty ? L" *" : L""),bold);
        button(rect(751,74,106,36),cmdOpen,L"Open Preset");
        button(rect(865,74,105,36),cmdSave,L"Save Preset");
        button(rect(978,74,178,36),cmdMidi,learning ? L"Listening..." : L"MIDI Learn");
        label(rect(24,120,225,26),L"Signal chain",small,muted);
        button(rect(978,117,178,29),cmdPage,page ? L"Drives 4–6  ▸  1–3" : L"Drives 1–3  ▸  4–6");
        for (int i=0;i<3;++i) drawSlot(i+page*3,24+i*190,151,174);
        drawSlot(ampSlot,594,151,174);
        for (int i=0;i<5;++i) label(rect(199+i*190,172,14,34),L"›",normal,muted,DT_CENTER);
        box(rect(784,151,174,81),panel);
        label(rect(796,155,109,32),L"Boost",bold);
        toggle(rect(906,159,42,25),cmdParam+BoostOn,graph.enabled(BoostOn));
        label(rect(796,190,135,32),decimal(graph.get(BoostDb),1)+L" dB",normal,muted);
        hits.push_back({rect(784,189,174,43),cmdPanel+2});
        box(rect(974,151,182,81),panel);
        label(rect(986,155,135,32),L"Volume",bold);
        label(rect(986,190,146,32),decimal(graph.get(Volume))+L" %",normal,muted);
        hits.push_back({rect(974,151,182,81),cmdPanel+2});

        line(1065,232,1065,255);
        line(1065,255,67,255);
        line(67,255,67,350);
        const auto route=[&](int y,const std::wstring& caption,const std::wstring& effect,Parameter enable) {
            line(67,y,100,y);
            box(rect(100,y-17,115,34),panel);
            label(rect(100,y-17,115,34),caption,small,textMain,DT_CENTER);
            line(215,y,241,y);
            box(rect(241,y-17,258,34),panel);
            label(rect(251,y-16,170,32),effect,bold);
            toggle(rect(437,y-13,53,26),cmdParam+enable,graph.enabled(enable));
            hits.push_back({rect(241,y-17,193,34),cmdPanel});
        };
        route(298,L"Main",L"Digital Delay",DelayOn);
        route(350,L"Reverb",L"Hall / Shimmer",ReverbOn);
        line(499,298,544,298);
        line(499,350,938,350);
        button(rect(544,281,181,34),cmdPanel+2,L"Main  "+decimal(graph.get(MainDb),1)+L" dB");
        line(725,298,938,298);
        line(938,298,938,350);
        box(rect(926,312,24,24),panel);
        label(rect(926,312,24,24),L"+",small,textMain,DT_CENTER);
        line(950,324,977,324);
        box(rect(977,307,178,34),panel);
        label(rect(977,307,178,34),L"Output",bold,textMain,DT_CENTER);

        line(24,383,1156,383);
        button(rect(24,391,173,33),cmdPanel,L"Delay & Reverb",view==0);
        button(rect(205,391,173,33),cmdPanel+1,L"Gate & Compressor",view==1);
        button(rect(386,391,173,33),cmdPanel+2,L"Chorus & Levels",view==2);
        button(rect(567,391,173,33),cmdPanel+6,L"Effect Cuts",view==6);
        if (view==3) {
            button(rect(748,391,173,33),cmdPanel+3,L"NAM Settings",true);
            drawEditor();
        } else if (view==4) {
            button(rect(748,391,173,33),cmdPanel+4,L"Delay Character",true);
            drawDelayDetail();
        } else if (view==5) {
            button(rect(748,391,173,33),cmdPanel+5,L"Reverb Space",true);
            drawReverbDetail();
        } else if (view==6) drawCuts();
        else if (view==0) drawEffects();
        else if (view==1) drawDynamics();
        else drawLevels();
    }
    drawStatus();
    BitBlt(target,dirtyArea.left,dirtyArea.top,dirtyArea.right-dirtyArea.left,dirtyArea.bottom-dirtyArea.top,
           canvas,dirtyArea.left,dirtyArea.top,SRCCOPY);
}

} // namespace pb