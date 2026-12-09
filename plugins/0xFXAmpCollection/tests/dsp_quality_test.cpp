// SPDX-License-Identifier: Apache-2.0
// Tests production C DSP without the WAP adapter; adapter tests remain separate.
#include "../vendor/0xfx/engine_internal.h"
#include <cassert>
#include <cmath>
#include <cstdio>
#include <algorithm>
#include <array>

constexpr double pi = 3.14159265358979323846;
static double circuit_db(float rate, float frequency) {
    fx_amp_state_t amp;
    fx_amp_init(&amp, FX_AMP_FULLERTON_CLEAN);
    float zero = 0.0f;
    fx_amp_process(&amp, &zero, 1, rate);
    double e = 0, reference = 0;
    for (int i = 0; i < int(rate); ++i) {
        const float x = std::sin(2.0*pi*frequency*i/rate);
        const float y = fx_amp_test_tone_sample(&amp, x);
        assert(std::isfinite(y));
        if (i >= rate/2) { e += y*y; reference += x*x; }
    }
    return 10.0*std::log10(e/reference);
}

static double level(fx_amp_state_t& amp, float rate, float hz, float amplitude) {
    constexpr int n = 127;
    float buf[n];
    const int blocks = int(rate / n * 0.55);
    double sum = 0; int count = 0;
    for (int b = 0; b < blocks; ++b) {
        for (int i = 0; i < n; ++i)
            buf[i] = amplitude * std::sin(2.0*pi*hz*(b*n+i)/rate);
        fx_amp_process(&amp, buf, n, rate);
        if (b >= blocks/2) for (float v : buf) {
            assert(std::isfinite(v)); sum += v*v; ++count;
        }
    }
    return std::sqrt(sum/count);
}

int main() {
    // Independent analytical reference from the Yeh/Smith transfer function,
    // Fullerton component values, t=m=0.5, electrical bass pot l=0.1;
    // bilinear frequency warping at 48 kHz included.
    const std::array<float, 4> freqs{100,400,4000,8000};
    const std::array<double, 4> golden{-6.96,-13.34,-5.59,-4.64};
    for (size_t i = 0; i < freqs.size(); ++i) {
        const double db = circuit_db(48000, freqs[i]);
        std::printf("Fullerton tone stack %.0f Hz: %.3f dB (reference %.2f)\n", freqs[i], db, golden[i]);
        assert(std::abs(db - golden[i]) < 0.35);
    }
    // Real mid scoop must persist at high oversampled rates.
    assert(circuit_db(768000, 400) < circuit_db(768000, 100) - 4.0);
    assert(circuit_db(768000, 400) < circuit_db(768000, 4000) - 4.0);

    fx_amp_state_t vox;
    fx_amp_init(&vox, FX_AMP_ESSEX_CHIME);
    const double open = level(vox, 48000, 4000, 0.05f);
    vox.params[FX_AMP_PARAM_CUT] = 1.0f;
    const double closed = level(vox, 48000, 4000, 0.05f);
    std::printf("Essex Cut %.7f -> %.7f\n", open, closed);
    assert(open > 1e-6 && closed < open * 0.35);
    vox.params[FX_AMP_PARAM_CUT] = 0.0f;
    vox.params[FX_AMP_PARAM_BASS] = 0.0f;
    const double low = level(vox, 48000, 100, 0.04f);
    vox.params[FX_AMP_PARAM_BASS] = 1.0f;
    const double high = level(vox, 48000, 100, 0.04f);
    assert(high > low * 1.8);

    // Master must change dynamic response, not merely scale output.
    auto compression = [](float master) {
        fx_amp_state_t a;
        fx_amp_init(&a, FX_AMP_FULLERTON_CLEAN);
        a.params[FX_AMP_PARAM_GAIN] = 0.8f;
        a.params[FX_AMP_PARAM_MASTER] = master;
        a.params[FX_AMP_PARAM_SAG] = 0.0f;
        const double quiet = level(a, 48000, 110, 0.035f);
        const double loud = level(a, 48000, 110, 0.35f);
        assert(quiet > 1e-7);
        return loud / quiet;
    };
    const double clean = compression(0.25f), driven = compression(0.95f);
    std::printf("Master dynamic ratio %.4f -> %.4f\n", clean, driven);
    assert(driven < clean * 0.99);

    // All voicings, extreme control movement, high internal sample rates,
    // silence recovery. Test continuous blocks with changing tone controls.
    for (float rate : {44100.0f, 192000.0f, 768000.0f}) {
        for (int model=0; model<FX_AMP_COUNT; ++model) {
            fx_amp_state_t a;
            fx_amp_init(&a, static_cast<fx_amp_type_t>(model));
            constexpr int n=256;
            float buf[n];
            const int blocks=int(rate*0.25/n);
            double previous=0;
            for (int b=0;b<blocks;++b) {
                if (b%7==0) {
                    const float p=(b%14==0)?0.0f:1.0f;
                    a.params[FX_AMP_PARAM_GAIN]=p;
                    a.params[FX_AMP_PARAM_BASS]=p;
                    a.params[FX_AMP_PARAM_MID]=1.0f-p;
                    a.params[FX_AMP_PARAM_TREBLE]=p;
                    a.params[FX_AMP_PARAM_CUT]=p;
                    a.params[FX_AMP_PARAM_TONE]=p;
                    a.params[FX_AMP_PARAM_PRESENCE]=1.0f-p;
                    a.params[FX_AMP_PARAM_MASTER]=p;
                    a.params[FX_AMP_PARAM_VOLUME]=0.7f;
                }
                for(int i=0;i<n;++i) buf[i]=0.2f*std::sin(2*pi*123.0*(b*n+i)/rate);
                fx_amp_process(&a,buf,n,rate);
                for(float v:buf) {
                    assert(std::isfinite(v) && std::abs(v)<3.0f);
                    assert(std::abs(v-previous)<1.5);
                    previous=v;
                }
            }
            // Let coupling capacitors and the sag envelope settle.
            for(int b=0;b<int(rate*0.6/n);++b) {
                std::fill_n(buf,n,0.0f);
                fx_amp_process(&a,buf,n,rate);
            }
            for(float v:buf) assert(std::isfinite(v) && std::abs(v)<0.0001f);
        }
    }
    std::puts("Amp DSP quality regression passed (not a listening test)");
}
