#pragma once

#include "rig.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <vector>

namespace pb {

struct LatencyResult {
    int samples=0, spread=0, detected=0;
    bool reliable=false;
    double milliseconds() const noexcept { return 1000.0*samples/rate; }
};

class LatencyProbe {
public:
    static constexpr int captureFrames=rate*2;
    static constexpr int maxLag=rate/4;

    void prepare() {
        received.assign(captureFrames,0.f);
        stimulus.assign(captureFrames,0.f);
        // A short, band-limited, low-level sequence is easy to detect after AD/DA conversion.
        uint32_t bits=0x52ca4937;
        float smooth=0;
        for (int i=0;i<pulseFrames;++i) {
            bits^=bits<<13;
            bits^=bits>>17;
            bits^=bits<<5;
            smooth+=.38f*((bits&1 ? 1.f : -1.f)-smooth);
            const float fade=std::min({1.f,i/12.f,(pulseFrames-1-i)/12.f});
            pulse[i]=.045f*smooth*fade;
        }
        for (const int at:starts)
            std::copy(pulse.begin(),pulse.end(),stimulus.begin()+at);
        cursor=0;
        complete.store(false,std::memory_order_relaxed);
    }

    void process(const float* in, float* out, int count) noexcept {
        // Test mode never monitors the incoming signal back to the outputs.
        const int n=std::min(count,captureFrames-cursor);
        if (n>0) {
            std::memcpy(received.data()+cursor,in,static_cast<size_t>(n)*sizeof(float));
            std::memcpy(out,stimulus.data()+cursor,static_cast<size_t>(n)*sizeof(float));
            cursor+=n;
        }
        std::fill(out+n,out+count,0.f);
        if (cursor==captureFrames) complete.store(true,std::memory_order_release);
    }

    bool done() const noexcept { return complete.load(std::memory_order_acquire); }

    LatencyResult result() const noexcept {
        LatencyResult r;
        if (!done()) return r;
        double pulseEnergy=0;
        for (const float v:pulse) pulseEnergy+=double(v)*v;
        std::array<int,starts.size()> lags{};
        lags.fill(maxLag+1);
        for (const int at:starts) {
            double best=.60;
            int found=-1;
            for (int lag=0;lag<=maxLag;++lag) {
                const auto* captured=received.data()+at+lag;
                double dot=0, energy=0;
                for (int j=0;j<pulseFrames;++j) {
                    const float y=captured[j];
                    dot+=double(y)*pulse[j];
                    energy+=double(y)*y;
                }
                if (!std::isfinite(dot) || !std::isfinite(energy) || energy<pulseFrames*1.e-8) continue;
                const double score=std::abs(dot)/std::sqrt(energy*pulseEnergy);
                if (score>best) { best=score; found=lag; }
            }
            if (found>=0) lags[r.detected++]=found;
        }
        if (r.detected==0) return r;
        std::sort(lags.begin(),lags.end());
        r.samples=lags[r.detected/2];
        r.spread=lags[r.detected-1]-lags[0];
        r.reliable=r.detected>=3 && r.spread<=12;
        return r;
    }

private:
    static constexpr int pulseFrames=255;
    static constexpr std::array<int,4> starts{12000,31000,50000,69000};
    std::vector<float> stimulus, received;
    std::array<float,pulseFrames> pulse{};
    int cursor=0;
    std::atomic<bool> complete{false};
};

} // namespace pb