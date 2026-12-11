// SPDX-License-Identifier: Apache-2.0
#include "../DriveV02.h"
#include <cassert>
#include <cstdio>
#include <limits>
#include <vector>

extern "C" {
void plugin_init(int32_t, int32_t, int32_t);
int32_t plugin_parameter_count();
int32_t plugin_parameter_flags(int32_t);
float plugin_parameter_get(int32_t);
void plugin_parameter_set(int32_t, float);
int32_t plugin_latency_samples();
int32_t plugin_max_latency_samples();
void wyldfx_native_process(float*, float*, int32_t, int32_t);
}

using namespace wyldfx;
using namespace wyldfx::drive02;
constexpr int N = 16384;
constexpr double tau = 6.2831853071795864769;
static int mixIndex() {
    return std::strcmp(wyldfx_parameters()[4].id, "mix") == 0 ? 4 : 5;
}
static std::vector<float> render(std::vector<float> input, float drive,
                                 float os, float mix = 1, int block = 256,
                                 int channels = 1, int rate = 48000) {
    plugin_init(rate, channels, block);
    plugin_parameter_set(0, drive);
    plugin_parameter_set(6, os);
    plugin_parameter_set(mixIndex(), mix);
    std::vector<float> out(input.size());
    const int frames = static_cast<int>(input.size()) / channels;
    for (int i = 0; i < frames; i += block)
        wyldfx_native_process(input.data() + i*channels, out.data() + i*channels,
            std::min(block, frames-i), channels);
    return out;
}
static double residual(const std::vector<float>& y, double hz, int rate = 48000) {
    // Residual after removing the coherent fundamental and DC. Includes
    // harmonics and any aliases; deliberately not a listening-quality score.
    double mean = 0, power = 0, re = 0, im = 0;
    for (int i=N/2; i<N; ++i) {
        const double x=y[i], phase=tau*hz*i/rate;
        mean += x; power += x*x;
        re += x*std::cos(phase); im += x*std::sin(phase);
    }
    const double n=N/2, fundamental=2*(re*re+im*im)/(n*n);
    return std::sqrt(std::max(0.0, power/n-(mean/n)*(mean/n)-fundamental)
        / std::max(fundamental, 1.e-20));
}
int main() {
    plugin_init(48000, 2, 256);
    assert(plugin_parameter_count()==7);
    for (int i=0; i<6; ++i) assert(plugin_parameter_flags(i)==1);
    assert(plugin_parameter_flags(6)==9);
    assert(plugin_parameter_get(6)==1);
    plugin_parameter_set(6,.3f);
    assert(plugin_parameter_get(6)==.5f);
    assert(plugin_latency_samples()==46 && plugin_max_latency_samples()==46);

    for (int factor : {1,2,4}) {
        Path path{}; path.factor=factor;
        int peak=0; float maxValue=0;
        for (int i=0; i<256; ++i) {
            const float y=path.run(i==0?1.0f:0.0f, [](float x){return x;});
            if (std::abs(y)>maxValue) { peak=i;maxValue=std::abs(y); }
        }
        assert(peak==kLatency);
        for (int i=0;i<512;++i)
            path.run(1.0f,[](float x){return x;});
        assert(std::abs(path.run(1.0f,[](float x){return x;})-1)<.001f);
    }
    // A coherent high-frequency sine has no odd harmonics below Nyquist.
    // Residual from a symmetric hard clip measures folded spectral energy.
    std::array<double,3> alias{};
    for (int m=0;m<3;++m) {
        Path path{};path.factor=1<<m;
        std::vector<float> y(N);
        const double hz=1373.0*48000/(N/2);
        for (int i=0;i<N;++i)
            y[i]=path.run(static_cast<float>(std::sin(tau*hz*i/48000)),
                [](float x){return clamp(x*8,-1,1);});
        alias[m]=residual(y,hz);
    }
    assert(alias[2]<alias[0]*.5);
    std::printf("hard-clip alias residual: %.4f / %.4f / %.4f\n",alias[0],alias[1],alias[2]);

    const bool modern=mixIndex()==5;
    std::vector<float> sine(N);
    for (int i=0;i<N;++i) sine[i]=.05f*std::sin(tau*375*i/48000);
    const double low=residual(render(sine,0,1),375);
    const double middle=residual(render(sine,.5f,1),375);
    const double high=residual(render(sine,1,1),375);
    assert(low<.015 && high>(modern?.30:.20) && high>middle && middle>low);
    std::printf("%s residual at 0/50/100%%: %.3f / %.3f / %.3f\n",wyldfx_name(),low,middle,high);

    // Independent stereo paths, exact dry latency, and block continuity.
    std::vector<float> stereo(4096*2);
    for (int i=0;i<4096;++i) stereo[2*i]=.16f*std::sin(tau*173*i/48000);
    for (float os:{0.0f,.5f,1.0f}) {
        const auto dry=render(stereo,.75f,os,0,127,2);
        for (int i=0;i<4096;++i) {
            assert(dry[2*i]==(i<kLatency?0:stereo[2*(i-kLatency)]));
            assert(dry[2*i+1]==0);
        }
        const auto a=render(stereo,.75f,os,1,127,2);
        const auto b=render(stereo,.75f,os,1,512,2);
        for (size_t i=0;i<a.size();++i) {
            assert(std::isfinite(a[i]) && std::abs(a[i]-b[i])<1.e-6f);
            if (i%2) assert(std::abs(a[i])<1.e-7f);
        }
    }
    // Default output level has headroom, including hot input and non-finite
    // sample recovery. Explicit positive Level boosts are not peak limiting.
    for (int rate:{44100,48000,96000}) for (float os:{0.0f,.5f,1.0f}) {
        std::vector<float> hot(4096);
        for (int i=0;i<4096;++i) hot[i]=.9f*std::sin(tau*375*i/rate);
        hot[20]=std::numeric_limits<float>::quiet_NaN();
        for (float gain:{0.0f,.25f,.5f,.75f,1.0f})
            for (float x:render(hot,gain,os,1,128,1,rate))
                assert(std::isfinite(x) && std::abs(x)<1.0f);
    }
    // Rapid oversampling changes complete a bounded fade without changing
    // the reported latency or contaminating the silent stereo channel.
    plugin_init(48000,2,64);
    plugin_parameter_set(0,.8f);
    std::vector<float> switched(stereo.size());
    for (int i=0;i<4096;i+=64) {
        plugin_parameter_set(6,(i/64%3)*.5f);
        wyldfx_native_process(stereo.data()+i*2,switched.data()+i*2,64,2);
        assert(plugin_latency_samples()==46);
    }
    for (size_t i=0;i<switched.size();++i) {
        assert(std::isfinite(switched[i]) && std::abs(switched[i])<1.0f);
        if (i%2) assert(std::abs(switched[i])<1.e-7f);
    }
    std::puts("Drive v0.2 native regression passed.");
}
