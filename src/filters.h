#pragma once

#include "rig.h"
#include <algorithm>
#include <array>
#include <cmath>

namespace pb::dsp {

enum class FilterShape { HighPass, LowPass, LowShelf, Peak, HighShelf };

using Coefficients = std::array<float,5>;

// Standard digital biquad sections. Formula reference: https://www.w3.org/TR/audio-eq-cookbook/
inline Coefficients coefficients(FilterShape shape, float hz, float gainDb) noexcept {
    constexpr double pi = 3.14159265358979323846;
    const double angle = 2.0*pi*hz/rate;
    const double c = std::cos(angle), s = std::sin(angle);
    const double a = std::pow(10.0, gainDb/40.0);
    const auto norm = [](double b0,double b1,double b2,double a0,double a1,double a2) {
        return Coefficients{float(b0/a0),float(b1/a0),float(b2/a0),float(a1/a0),float(a2/a0)};
    };
    if (shape==FilterShape::HighPass || shape==FilterShape::LowPass) {
        const double alpha = s * .7071067811865475;
        const double b = (shape==FilterShape::HighPass ? 1.0+c : 1.0-c)/2.0;
        return norm(b,shape==FilterShape::HighPass ? -2.0*b : 2.0*b,b,1.0+alpha,-2.0*c,1.0-alpha);
    }
    if (shape==FilterShape::Peak) {
        const double alpha = s/(2.0*.82);
        return norm(1.0+alpha*a,-2.0*c,1.0-alpha*a,1.0+alpha/a,-2.0*c,1.0-alpha/a);
    }
    const double root = s * std::sqrt(2.0 * a);
    const double plus = a+1.0, minus = a-1.0;
    if (shape==FilterShape::LowShelf)
        return norm(a*(plus-minus*c+root),2.0*a*(minus-plus*c),a*(plus-minus*c-root),
                    plus+minus*c+root,-2.0*(minus+plus*c),plus+minus*c-root);
    return norm(a*(plus+minus*c+root),-2.0*a*(minus+plus*c),a*(plus+minus*c-root),
                plus-minus*c+root,2.0*(minus-plus*c),plus-minus*c-root);
}

class Filter {
    static constexpr int transitionFrames = 192;
    static constexpr float step = 1.0f / transitionFrames;
    Coefficients current{1,0,0,0,0}, target{1,0,0,0,0}, delta{};
    float z1=0,z2=0,mix=0,frequency=0,gain=0;
    bool wanted=false;
    int changing=0;

public:
    void configure(FilterShape shape, float hz, float db, bool enabled) noexcept {
        wanted=enabled;
        if (!enabled || (hz==frequency && db==gain)) return;
        frequency=hz;
        gain=db;
        target=coefficients(shape,hz,db);
        if (mix<=0) { current=target; changing=0; }
        else {
            for (size_t i=0;i<delta.size();++i) delta[i]=(target[i]-current[i])*step;
            changing=transitionFrames;
        }
    }

    bool active() const noexcept { return wanted || mix>0; }

    void reset() noexcept {
        z1=z2=mix=0;
        wanted=false;
        frequency=0;
        changing=0;
    }
    float tick(float x) noexcept {
        if (!active()) return x;
        if (changing) {
            for (size_t i=0;i<current.size();++i) current[i]+=delta[i];
            if (!--changing) current=target;
        }
        if (!wanted) mix=std::max(0.f,mix-step);
        else if (mix<1.f) mix=std::min(1.f,mix+step);
        if (mix==0) { z1=z2=0; return x; }
        const float y=current[0]*x+z1;
        z1=current[1]*x-current[3]*y+z2;
        z2=current[2]*x-current[4]*y;
        return mix==1.f ? y : x+(y-x)*mix;
    }
};

struct EffectCuts {
    Filter beforeLow, beforeHigh, afterLow, afterHigh;
    CutSetting configured{};
    bool enabled=false;

    void configure(const CutSetting& c, bool on) noexcept {
        if (enabled==on && configured==c) return;
        enabled=on;
        configured=c;
        const bool low = on && c.low>0, high = on && c.high>0;
        beforeLow.configure(FilterShape::HighPass,float(c.low),0.f,low && !c.lowAfter);
        beforeHigh.configure(FilterShape::LowPass,float(c.high),0.f,high && !c.highAfter);
        afterLow.configure(FilterShape::HighPass,float(c.low),0.f,low && c.lowAfter);
        afterHigh.configure(FilterShape::LowPass,float(c.high),0.f,high && c.highAfter);
    }

    bool preActive() const noexcept { return beforeLow.active() || beforeHigh.active(); }
    bool postActive() const noexcept { return afterLow.active() || afterHigh.active(); }
    float pre(float x) noexcept { return beforeHigh.tick(beforeLow.tick(x)); }
    float post(float x) noexcept { return afterHigh.tick(afterLow.tick(x)); }
};

struct AmpTone {
    Filter bass, middle, treble;

    void configure(float b,float m,float t,bool on) noexcept {
        bass.configure(FilterShape::LowShelf,125.f,b,on && b!=0);
        middle.configure(FilterShape::Peak,750.f,m,on && m!=0);
        treble.configure(FilterShape::HighShelf,3200.f,t,on && t!=0);
    }
    bool active() const noexcept { return bass.active() || middle.active() || treble.active(); }
    float tick(float x) noexcept { return treble.tick(middle.tick(bass.tick(x))); }
};

} // namespace pb::dsp