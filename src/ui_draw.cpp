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
    RECT left=r; left.right-=12;
    label(left,on ? L"On" : L"Off",small,on ? textMain : muted,DT_CENTER);
    const int x=r.right-8, y=(r.top+r.bottom)/2;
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
    const float angle=-225.f+270.f*controlPosition(hit);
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
    const bool selected=effect==Effect::Capture && index==selection;
    const auto outer=rect(x,y,width,70);
    box(outer,panel,(focused==selectId || selected) ? accent : border);
    hits.push_back({outer,selectId});
    const auto* info=graph.info(index);
    const std::wstring name=index==ampSlot ? L"Amp" : L"Drive " + std::to_wstring(index+1);
    label(rect(x+9,y+4,width-54,25),name,bold,selected ? accent : textMain);
    toggle(rect(x+width-42,y+6,35,23),cmdSlotOn+index,info && graph.slot[index].enabled.load());
    line(x+9,y+32,x+width-9,y+32);
    label(rect(x+9,y+34,width-18,19),info ? info->name : L"Load NAM",small,info ? textMain : muted);
    if (info) label(rect(x+9,y+51,width-18,17),info->full ? L"A2 Full" : L"A2 Lite",small,muted);
}

void App::drawEffectCard(Effect kind,int x,int y,int width,const wchar_t* caption,const std::wstring& value) {
    const int id=cmdEffect+static_cast<int>(kind);
    const bool selected=effect==kind;
    const auto r=rect(x,y,width,54);
    box(r,panel,(selected || focused==id) ? accent : border);
    hits.push_back({r,id});
    const auto power=effectPower(kind);
    const bool toggleable=power!=ParameterCount;
    label(rect(x+10,y+3,width-(toggleable ? 57 : 20),25),caption,bold,selected ? accent : textMain);
    label(rect(x+10,y+28,width-20,20),value,small,muted);
    if (toggleable) toggle(rect(x+width-42,y+6,35,23),cmdEffectOn+static_cast<int>(kind),graph.enabled(power));
}

void App::drawEndpoint(Effect kind,int x,int y,const wchar_t* text) {
    const int id=cmdEffect+static_cast<int>(kind);
    const bool selected=kind==effect;
    const auto outer=rect(x-14,y-14,28,28);
    const auto bounds=screenRect(outer);
    auto brush=CreateSolidBrush(buttonFace);
    auto pen=CreatePen(PS_SOLID,1,(selected || focused==id) ? accent : border);
    const auto oldBrush=SelectObject(canvas,brush), oldPen=SelectObject(canvas,pen);
    Ellipse(canvas,bounds.left,bounds.top,bounds.right,bounds.bottom);
    SelectObject(canvas,oldBrush);
    SelectObject(canvas,oldPen);
    DeleteObject(brush);
    DeleteObject(pen);
    label(outer,text,small,selected ? accent : textMain,DT_CENTER);
    hits.push_back({outer,id});
}

void App::drawSignalChain() {
    label(rect(112,117,210,29),L"Signal chain",small,muted);
    const auto wire=[&](int x1,int y1,int x2,int y2) { line(x1,y1,x2,y2,RGB(76,82,81)); };
    const auto arrow=[&](int start,int end,int y) {
        wire(start,y,end,y);
        wire(end-4,y-3,end,y);
        wire(end-4,y+3,end,y);
    };
    constexpr int firstX=130, pitch=135, width=126, captureY=151, captureCenter=186;
    constexpr int inputNode=112, outputNode=1064;
    constexpr int firstPostX=112, postPitch=144, postWidth=128, mainY=281, wetY=352;
    constexpr int delaySplit=541, delaySum=735, reverbSplit=765, reverbSum=986, sumRadius=16;
    constexpr int delayX=555, delayWidth=157, reverbX=782, reverbWidth=178;
    wire(inputMeterArea.right,captureCenter,inputNode-14,captureCenter);
    arrow(inputNode+14,firstX,captureCenter);
    drawEndpoint(Effect::Input,inputNode,captureCenter,L"In");
    for (int i=0;i<driveCount+2;++i) {
        const int x=firstX+i*pitch;
        arrow(x+width,x+pitch,captureCenter);
    }
    const int ampCenter=firstX+(driveCount+2)*pitch+width/2;
    wire(ampCenter,captureY+70,ampCenter,236);
    wire(ampCenter,236,104,236);
    wire(104,236,104,mainY);
    arrow(104,firstPostX,mainY);
    for (int i=0;i<2;++i) {
        const int x=firstPostX+i*postPitch;
        arrow(x+postWidth,x+postPitch,mainY);
    }
    arrow(firstPostX+2*postPitch+postWidth,delaySum-sumRadius,mainY);
    wire(delaySplit,mainY,delaySplit,wetY);
    arrow(delaySplit,delayX,wetY);
    wire(delayX+delayWidth,wetY,delaySum,wetY);
    wire(delaySum,wetY,delaySum,mainY+sumRadius);

    arrow(delaySum+sumRadius,reverbSum-sumRadius,mainY);
    wire(reverbSplit,mainY,reverbSplit,wetY);
    arrow(reverbSplit,reverbX,wetY);
    wire(reverbX+reverbWidth,wetY,reverbSum,wetY);
    wire(reverbSum,wetY,reverbSum,mainY+sumRadius);
    arrow(reverbSum+sumRadius,outputNode-14,mainY);
    wire(outputNode+14,mainY,outputMeterArea.left,mainY);
    drawEndpoint(Effect::Output,outputNode,mainY,L"Out");

    label(rect(delayX,mainY-25,90,23),L"Dry",small,muted);
    label(rect(reverbX,mainY-25,135,23),L"Dry + Delay",small,muted);
    for (const int x:{delaySplit,reverbSplit}) fill(rect(x-2,mainY-2,5,5),RGB(76,82,81));
    for (const auto& [x,kind]:{std::pair{delaySum,Effect::DelayReturn},std::pair{reverbSum,Effect::ReverbReturn}}) {
        const auto node=rect(x-sumRadius,mainY-sumRadius,2*sumRadius,2*sumRadius);
        button(node,cmdEffect+static_cast<int>(kind),L"+",effect==kind);
    }

    drawEffectCard(Effect::Gate,firstX,captureY+8,width,L"Gate",decimal(graph.get(GateThreshold))+L" dB");
    drawEffectCard(Effect::Compressor,firstX+pitch,captureY+8,width,L"Comp",graph.enabled(CompStyle) ? L"Sustain" : L"Studio");
    for (int i=0;i<slotCount;++i)
        drawSlot(i,firstX+(i+2)*pitch,captureY,width);
    drawEffectCard(Effect::Boost,firstPostX,mainY-27,postWidth,L"Boost",decimal(graph.get(BoostDb),1)+L" dB");
    drawEffectCard(Effect::Volume,firstPostX+postPitch,mainY-27,postWidth,L"Volume",decimal(graph.get(Volume))+L" %");
    drawEffectCard(Effect::Chorus,firstPostX+2*postPitch,mainY-27,postWidth,L"Chorus",decimal(graph.get(ChorusMix))+L" % mix");
    drawEffectCard(Effect::Delay,delayX,wetY-27,delayWidth,L"Delay",decimal(graph.get(DelayBpm))+L" BPM · Kill Dry");
    drawEffectCard(Effect::Reverb,reverbX,wetY-27,reverbWidth,L"Reverb",
                   graph.enabled(ReverbMode) ? L"Shimmer · Kill Dry" : L"Hall · Kill Dry");
}

void App::drawParameterRow(std::initializer_list<Parameter> knobs) {
    const int width=std::min(180,900/static_cast<int>(knobs.size()));
    int x=(canvasW-width*static_cast<int>(knobs.size()))/2;
    for (const auto p:knobs) {
        parameterKnob(x,495,width,p);
        x+=width;
    }
}

void App::drawEffectControls() {
    switch (effect) {
        case Effect::Gate:
            drawParameterRow({GateThreshold,GateHold,GateRelease});
            break;
        case Effect::Compressor: {
            const bool sustainer=graph.enabled(CompStyle);
            button(rect(130,458,125,29),cmdParam+CompStyle,sustainer ? L"Sustain" : L"Studio");
            if (sustainer) drawParameterRow({CompSustain,CompPickAttack,CompLevel});
            else drawParameterRow({CompThreshold,CompRatio,CompAttack,CompRelease,CompMakeup});
            break;
        }
        case Effect::Boost: drawParameterRow({BoostDb}); break;
        case Effect::Volume: drawParameterRow({Volume}); break;
        case Effect::Chorus: drawParameterRow({ChorusRate,ChorusDepth,ChorusMix}); break;
        case Effect::Delay: {
            constexpr const wchar_t* divisions[]{L"1/8",L"Dotted 1/8",L"1/4",L"Dotted 1/4"};
            button(rect(130,458,112,29),cmdTap,L"Tap Tempo");
            button(rect(250,458,135,29),cmdParam+DelayDivision,divisions[static_cast<int>(graph.get(DelayDivision))]);
            drawParameterRow({DelayBpm,DelayFeedback,DelayRepeats});
            break;
        }
        case Effect::Reverb:
            button(rect(130,458,66,29),cmdParam+ReverbMode,L"Hall",!graph.enabled(ReverbMode));
            button(rect(204,458,96,29),cmdParam+ReverbMode+100,L"Shimmer",graph.enabled(ReverbMode));
            drawParameterRow({ReverbDecay,ReverbTone});
            break;
        case Effect::DelayReturn: drawFader(DelayMix); break;
        case Effect::ReverbReturn: drawFader(ReverbMix); break;
        case Effect::Input: drawFader(InputLevelDb); break;
        case Effect::Output: drawFader(OutputLevelDb); break;
        case Effect::Capture: drawCaptureControls(); break;
        case Effect::Count: break;
    }
}

void App::drawDelayDetail() {
    drawParameterRow({DelayFilter,DelayGrit,DelaySmear,DelayModRate,DelayModDepth});
}

void App::drawReverbDetail() {
    button(rect(130,458,115,29),cmdParam+ReverbSize,graph.enabled(ReverbSize) ? L"Arena" : L"Concert");
    if (graph.enabled(ReverbMode)) {
        constexpr const wchar_t* modes[]{L"Input",L"Regenerate",L"Input + Regen"};
        button(rect(253,458,162,29),cmdParam+ShimmerMode,modes[static_cast<int>(graph.get(ShimmerMode))]);
        drawParameterRow({ReverbPreDelay,ReverbMod,ShimmerAmount,ShimmerPitch1,ShimmerPitch2});
    } else drawParameterRow({ReverbPreDelay,ReverbMod});
}

void App::drawCaptureControls() {
    const bool amp=selection==ampSlot;
    const auto* capture=graph.info(selection);
    button(rect(130,458,116,29),cmdLoad,L"Open .nam");
    if (!capture) return;
    if (capture->hasLite && capture->hasFull)
        button(rect(256,458,132,29),cmdMode,capture->full ? L"Use A2 Lite" : L"Use A2 Full");
    button(rect(398,458,84,29),cmdRemove,L"Unload");
    label(rect(496,458,542,29),capture->name,normal,muted);
    const auto input=graph.slot[selection].inputDb.load(), output=graph.slot[selection].outputDb.load();
    knob(amp ? 140 : 410,495,180,cmdTrimIn,amp ? L"Gain" : L"Input Trim",-30,24,.5f,decimal(input,1)+L" dB");
    if (amp) {
        parameterKnob(320,495,180,AmpBass);
        parameterKnob(500,495,180,AmpMiddle);
        parameterKnob(680,495,180,AmpTreble);
    }
    knob(amp ? 860 : 590,495,180,cmdTrimOut,amp ? L"Volume" : L"Output Trim",-30,24,.5f,decimal(output,1)+L" dB");
}

void App::drawCuts(int target) {
    const auto c=graph.cuts(target);
    const bool wet=target==CutsDelay || target==CutsReverb;
    if (wet) label(rect(130,456,264,25),L"Effect signal only",small,muted);
    const auto location=[&](bool after) {
        return wet ? (after ? L"Return" : L"Send") : (after ? L"After" : L"Before");
    };
    knob(390,474,188,cmdCutLow,L"Low Cut",lowCutMin,lowCutMax,1,frequencyText(c.low),true);
    knob(602,474,188,cmdCutHigh,L"High Cut",highCutMin,highCutMax,1,frequencyText(c.high),true);
    button(rect(427,583,114,27),cmdCutLowPlace,location(c.lowAfter));
    button(rect(639,583,114,27),cmdCutHighPlace,location(c.highAfter));
}

void App::drawFader(Parameter parameter) {
    constexpr int center=canvasW/2;
    const auto& spec=parameters[parameter];
    const bool dbLevel=parameter==InputLevelDb || parameter==OutputLevelDb;
    const Hit hit{rect(center-33,459,66,133),cmdKnob+parameter,spec.minimum,spec.maximum,spec.step,true,false,true};
    const int top=hit.rect.top+Hit::trackInset;
    const int bottom=hit.rect.bottom-Hit::trackInset;
    const int y=bottom-lroundf((bottom-top)*controlPosition(hit));
    fill(rect(center-3,top,6,bottom-top),background);
    if (y<bottom) fill(rect(center-2,y,4,bottom-y),accent);
    const auto mark=[&](float value,const wchar_t* text) {
        const int tick=bottom-lroundf((bottom-top)*(value-hit.low)/(hit.high-hit.low));
        line(center+25,tick,center+31,tick,border);
        label(rect(center+38,tick-9,144,18),text,small,muted);
    };
    const float value=graph.get(parameter);
    std::wstring shown;
    if (dbLevel) {
        mark(muteLevelDb,L"Mute");
        mark(-24,L"-24 dB");
        mark(0,L"0 dB");
        shown=value<=muteLevelDb ? L"Mute" : decimal(value,1)+L" dB";
    } else {
        mark(0,parameter==DelayMix ? L"0% · Dry only" : L"0% · Dry + Delay");
        mark(50,L"50%");
        mark(100,L"100%");
        shown=decimal(value)+L"%";
    }
    const auto handle=rect(center-20,y-7,40,15);
    box(handle,buttonFace,focused==hit.id ? accent : muted);
    line(center-11,y,center+11,y,accent);
    label(rect(center-42,594,84,18),shown,small,textMain,DT_CENTER);
    hits.push_back(hit);
}

void App::drawControlPanel() {
    box(rect(112,405,954,215),panel);
    constexpr const wchar_t* names[]{L"NAM",L"Noise Gate",L"Compressor",L"Boost",L"Volume",L"Chorus",
                                      L"Digital Delay",L"Reverb",L"Delay Wet Return",L"Reverb Wet Return",
                                      L"Input Level",L"Output Level"};
    std::wstring title=names[static_cast<int>(effect)];
    if (effect==Effect::Capture)
        title=selection==ampSlot ? L"NAM Amp" : L"Drive "+std::to_wstring(selection+1);
    label(rect(130,413,400,32),title,heading);
    const int midiTarget=selectedMidiTarget();
    if (midiTarget) {
        button(rect(555,415,116,28),cmdMidiLearn,learning==midiTarget ? L"Listening…" : L"MIDI Learn",
               learning==midiTarget);
        button(rect(679,415,26,28),cmdMidiOptions,L"▾");
    }
    const auto cutTarget=selectedCutTarget();
    const bool details=effect==Effect::Delay || effect==Effect::Reverb;
    if (cutTarget>=0) {
        button(rect(921,415,129,28),cmdCuts,L"Low / High Cut",controlPage==ControlPage::Cuts);
        const int controlsX=details ? 711 : 811;
        button(rect(controlsX,415,102,28),cmdControls,L"Controls",controlPage==ControlPage::Controls);
    }
    if (details)
        button(rect(821,415,92,28),cmdDetail,effect==Effect::Delay ? L"Character" : L"Space",
               controlPage==ControlPage::Detail);
    line(129,450,1049,450);
    if (controlPage==ControlPage::Cuts) drawCuts(cutTarget);
    else if (controlPage==ControlPage::Detail && effect==Effect::Delay) drawDelayDetail();
    else if (controlPage==ControlPage::Detail && effect==Effect::Reverb) drawReverbDetail();
    else drawEffectControls();
}

void App::drawMeter(RECT area,bool input) {
    const auto& meter=graph.meter;
    const int milli=audio.running() && !probing ? (input ? meter.inputPeakMilli.load() : meter.outputPeakMilli.load()) : 0;
    const bool flagged=input ? meter.inputClips.load()>0 : meter.clips.load()>0;
    const int x=area.left;
    constexpr int barTop=176, barHeight=360, barWidth=15;
    constexpr int floorDb=-60;
    const auto db=milli>0 ? 20.f*std::log10(milli*.001f) : static_cast<float>(floorDb);
    const int level=lroundf((std::clamp(db,static_cast<float>(floorDb),0.f)-floorDb)*barHeight/-floorDb);
    box(area,panel);
    label(rect(x,135,72,27),input ? L"Input" : L"Output",bold,textMain,DT_CENTER);
    fill(rect(x+15,barTop,barWidth,barHeight),background);
    if (level>0)
        fill(rect(x+15,barTop+barHeight-level,barWidth,level),db>=-3 ? warning : accent);
    for (const int mark:{0,-12,-24,-36,-48,-60}) {
        const int y=barTop-mark*barHeight/-floorDb;
        line(x+32,y,x+38,y,border);
        label(rect(x+40,y-9,27,18),std::to_wstring(mark),small,muted);
    }
    label(rect(x,549,72,23),milli>0 ? decimal(db,1)+L" dBFS" : L"— dBFS",small,textMain,DT_CENTER);
    if (flagged) label(rect(x,577,72,24),input ? L"PEAK" : L"CLIP",small,warning,DT_CENTER);
}

void App::drawDspUsage() {
    const bool active=audio.running() && !probing;
    const int usage=active ? graph.meter.useTenthPercent.load(std::memory_order_relaxed) : 0;
    const std::wstring text=active ? L"DSP "+decimal(usage*.1f,1)+L"%" : L"DSP —";
    box(dspUsageArea,panel);
    label(dspUsageArea,text,bold,usage>=1000 ? warning : active ? textMain : muted,DT_CENTER);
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
    const auto loaded=std::count_if(graph.slot.begin(),graph.slot.end(),[](const auto& slot) {return slot.enabled.load();});
    label(rect(25,638,525,34),L"NAM "+std::to_wstring(loaded)+L"    Buffer "+
          decimal(graph.meter.useTenthPercent.load()*.1f,1)+L"%    Peak "+
          decimal(peak*.1f,1)+L"%    Overruns "+std::to_wstring(over)+L" / Driver "+std::to_wstring(dropped)+
          L" / Gap "+std::to_wstring(gaps),
          small,(over || dropped || gaps) ? warning : muted);
    label(rect(921,638,232,34),L"ASIO reported "+decimal(static_cast<float>(audio.reportedLatencyMs()),1)+L" ms",
          small,muted,DT_RIGHT);
}

void App::paint(HDC target,RECT dirtyArea) {
    RECT client{};
    GetClientRect(hwnd,&client);
    if (client.right<=0 || client.bottom<=0) return;
    const bool newCanvas=!canvas;
    if (newCanvas) {
        canvas=CreateCompatibleDC(target);
        image=CreateCompatibleBitmap(target,client.right,client.bottom);
        if (!canvas || !image) { clearCanvas(); return; }
        oldImage=static_cast<HBITMAP>(SelectObject(canvas,image));
        imageSize={client.right,client.bottom};
        dirtyArea=client;
    }
    const auto header=screenRect({0,0,dspUsageArea.left,59});
    const auto presetRow=screenRect({0,59,canvasW,112});
    const auto center=screenRect({97,112,1083,statusArea.top});
    if (newCanvas || RectVisible(target,&header) || RectVisible(target,&presetRow) || RectVisible(target,&center)) {
        hits.clear();
        HBRUSH brush=CreateSolidBrush(background);
        FillRect(canvas,&client,brush);
        DeleteObject(brush);
        label(rect(24,12,480,40),L"Make My Effect",heading);
        const std::wstring rateLabel=probing ? L"ASIO  ·  Round-trip test" :
            audio.running() ? L"ASIO  ·  48 kHz / " + std::to_wstring(audio.frames()) : L"48 kHz  ·  Audio stopped";
        label(rect(520,13,274,38),rateLabel,small,muted,DT_RIGHT);
        button(rect(806,14,102,35),cmdStart,probing ? L"Stop Test" : audio.running() ? L"Stop Audio" : L"Start Audio");
        button(rect(919,14,116,35),cmdSettings,L"Settings");
        line(24,59,1156,59);
        label(rect(24,74,536,36),presetPath.empty() ? L"Untitled rig" :
              presetPath.stem().wstring() + (dirty ? L" *" : L""),bold);
        button(rect(920,74,112,36),cmdOpen,L"Open Preset");
        button(rect(1040,74,116,36),cmdSave,L"Save Preset");
        drawSignalChain();
        drawControlPanel();
    }
    const auto inputBounds=screenRect(inputMeterArea), outputBounds=screenRect(outputMeterArea);
    const auto dspBounds=screenRect(dspUsageArea), statusBounds=screenRect(statusArea);
    if (newCanvas || RectVisible(target,&dspBounds)) drawDspUsage();
    if (newCanvas || RectVisible(target,&inputBounds)) drawMeter(inputMeterArea,true);
    if (newCanvas || RectVisible(target,&outputBounds)) drawMeter(outputMeterArea,false);
    if (newCanvas || RectVisible(target,&statusBounds)) drawStatus();
    BitBlt(target,dirtyArea.left,dirtyArea.top,dirtyArea.right-dirtyArea.left,dirtyArea.bottom-dirtyArea.top,
           canvas,dirtyArea.left,dirtyArea.top,SRCCOPY);
}

} // namespace pb