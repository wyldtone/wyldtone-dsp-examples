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

// Coherent one-second DFT of a test tone and its harmonics. No external
// libraries or FFT windows; measure after state/envelope warm-up.
struct BassMeasurement { double fundamental, thd; };
static BassMeasurement bass_measure(fx_amp_type_t model, float rate, int hz,
        float gain, float amplitude, float other = 0.0f, float bass = 0.5f,
        float mid = 0.5f, float treble = 0.5f) {
    fx_amp_state_t a;
    fx_amp_init(&a, model);
    a.params[FX_AMP_PARAM_GAIN] = gain;
    a.params[FX_AMP_PARAM_MASTER] = 0.55f;
    a.params[FX_AMP_PARAM_VOLUME] = 0.8f;
    a.params[FX_AMP_PARAM_SAG] = 0.2f;
    a.params[FX_AMP_PARAM_BASS] = bass;
    a.params[FX_AMP_PARAM_MID] = mid;
    a.params[FX_AMP_PARAM_TREBLE] = treble;
    const int samples = int(rate);
    constexpr int n = 127;
    std::array<double, 8> re{}, im{};
    for (int start = 0; start < 2*samples; start += n) {
        float buf[n];
        const int count = std::min(n, 2*samples-start);
        for (int i=0;i<count;++i) {
            const double t = double(start+i)/rate;
            buf[i] = amplitude * std::sin(2*pi*hz*t) + other*std::sin(2*pi*719*t);
        }
        fx_amp_process(&a,buf,count,rate);
        for (int i=0;i<count;++i) {
            assert(std::isfinite(buf[i]));
            if (start+i < samples) continue;
            const double phase = 2*pi*hz*double(start+i)/rate;
            for (int k=1;k<=8;++k) {
                re[k-1] += buf[i]*std::cos(k*phase);
                im[k-1] += buf[i]*std::sin(k*phase);
            }
        }
    }
    const double fundamental = 2*std::hypot(re[0],im[0])/samples;
    double harmonics=0;
    for (int k=1;k<8;++k) harmonics += re[k]*re[k]+im[k]*im[k];
    assert(fundamental > 1e-6);
    return {fundamental, 2*std::sqrt(harmonics)/samples/fundamental};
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

    // Bass fundamentals close to B0 (30.87 Hz), E1 (41.20 Hz), and A2.
    // Use coherent integer Hz to measure fundamental/THD separately. Test
    // the actual amp output, before any external cabinet IR.
    for (float rate : {44100.0f, 48000.0f, 192000.0f}) {
        for (int m=FX_AMP_HERITAGE_300;m<=FX_AMP_NORDIC_DRIVE;++m) {
            const auto model=static_cast<fx_amp_type_t>(m);
            const auto b=bass_measure(model, rate, 31, 0.2f, 0.06f);
            const auto e=bass_measure(model, rate, 41, 0.2f, 0.06f);
            const auto a=bass_measure(model, rate, 110, 0.2f, 0.06f);
            const auto driven=bass_measure(model, rate, 41, 1.0f, 0.1f);
            const auto mixed=bass_measure(model, rate, 41, 1.0f, 0.1f, 0.15f);
            std::printf("%s %.0f Hz: B0/A2 %.2f dB; E1/A2 %.2f dB; low+high E1 change %.2f dB\n",
                fx_amp_get_type_name(model),rate,20*std::log10(b.fundamental/a.fundamental),
                20*std::log10(e.fundamental/a.fundamental),20*std::log10(mixed.fundamental/driven.fundamental));
            // No guitar-style steep bass roll-off; adding an upper-band
            // signal at high gain must not collapse the bass fundamental.
            assert(b.fundamental > a.fundamental*0.70);
            assert(e.fundamental > a.fundamental*0.75);
            assert(mixed.fundamental > driven.fundamental*0.75);
        }
    }
    const auto solid=bass_measure(FX_AMP_SOLID_800,48000,110,0.2f,0.15f);
    const auto nordic_clean=bass_measure(FX_AMP_NORDIC_DRIVE,48000,719,0.15f,0.15f);
    const auto nordic_dirty=bass_measure(FX_AMP_NORDIC_DRIVE,48000,719,1.0f,0.15f);
    std::printf("Solid clean THD %.3f%%; Nordic clean %.3f%% -> dirty %.3f%%\n",
        solid.thd*100,nordic_clean.thd*100,nordic_dirty.thd*100);
    assert(solid.thd < 0.03);
    assert(nordic_dirty.thd > 0.04 && nordic_dirty.thd > 3*nordic_clean.thd);
    for (int m=FX_AMP_HERITAGE_300;m<=FX_AMP_NORDIC_DRIVE;++m) {
        const auto model=static_cast<fx_amp_type_t>(m);
        const auto bass_cut=bass_measure(model,48000,41,0.2f,0.04f,0,0.0f);
        const auto bass_boost=bass_measure(model,48000,41,0.2f,0.04f,0,1.0f);
        const auto mid_cut=bass_measure(model,48000,600,0.2f,0.04f,0,0.5f,0.0f);
        const auto mid_boost=bass_measure(model,48000,600,0.2f,0.04f,0,0.5f,1.0f);
        const auto treble_cut=bass_measure(model,48000,6000,0.2f,0.04f,0,0.5f,0.5f,0.0f);
        const auto treble_boost=bass_measure(model,48000,6000,0.2f,0.04f,0,0.5f,0.5f,1.0f);
        assert(bass_boost.fundamental > bass_cut.fundamental*3);
        assert(mid_boost.fundamental > mid_cut.fundamental*2);
        assert(treble_boost.fundamental > treble_cut.fundamental*2);
    }

    // Loudness-independent guitar fingerprints: ratios and harmonic
    // content rather than comparing absolute output volume alone.
    struct Fingerprint { double low,mid,high,thd; };
    std::array<Fingerprint,FX_AMP_HERITAGE_300> fingerprints{};
    for(int m=0;m<FX_AMP_HERITAGE_300;++m) {
        const auto model=static_cast<fx_amp_type_t>(m);
        auto probe=[&](int hz,float amplitude) {
            return bass_measure(model,48000,hz,.65f,amplitude);
        };
        const double ref=probe(440,.035f).fundamental;
        auto relative=[&](int hz){return 20*std::log10(probe(hz,.035f).fundamental/ref);};
        const auto dirty=probe(440,.24f);
        fingerprints[m]={relative(100),relative(1000),relative(3000),dirty.thd};
        const auto v=fingerprints[m];
        std::printf("Guitar voice %s: 100/440 %.2f dB; 1k/440 %.2f dB; 3k/440 %.2f dB; THD %.2f%%\n",
            fx_amp_get_type_name(model),v.low,v.mid,v.high,v.thd*100);
    }
    auto separated=[&](int a,int b){
        const auto x=fingerprints[a],y=fingerprints[b];
        const double tonal=std::max({std::abs(x.low-y.low),std::abs(x.mid-y.mid),std::abs(x.high-y.high)});
        const double harmonic=std::abs(x.thd-y.thd);
        assert(tonal>2.0 || harmonic>.035);
    };
    separated(FX_AMP_SOUTHWEST_LEAD,FX_AMP_MERIDIAN_HIGH_GAIN);
    separated(FX_AMP_BRIT_CRUNCH,FX_AMP_REGENT_800);
    separated(FX_AMP_FULLERTON_CLEAN,FX_AMP_TWEED_BLUES);
    separated(FX_AMP_SOLAR_MONOLITH,FX_AMP_ECLIPSE_DRONE);
    separated(FX_AMP_CITRUS_ROAR,FX_AMP_CITRUS_TERROR);
    const auto sw=fingerprints[FX_AMP_SOUTHWEST_LEAD], me=fingerprints[FX_AMP_MERIDIAN_HIGH_GAIN];
    assert(me.low-me.mid < sw.low-sw.mid-2.0);

    // The reported guitar problem occurred while sweeping Gain to 100%.
    // Exercise realistic polyphonic, decaying transients and a very hot
    // input instead of only a steady high-frequency sine. Check output
    // headroom and continuous sound with max Master and Volume, with no
    // downstream IR/gain. All guitar voicings must remain safe.
    for (float rate : {44100.0f, 48000.0f, 192000.0f}) {
        for (int m=0;m<FX_AMP_HERITAGE_300;++m) {
            fx_amp_state_t amp;
            fx_amp_init(&amp, static_cast<fx_amp_type_t>(m));
            amp.params[FX_AMP_PARAM_MASTER]=1.0f;
            amp.params[FX_AMP_PARAM_VOLUME]=1.0f;
            constexpr int n=127;
            float buf[n];
            double peak=0.0, early=0.0, late=0.0, last=0.0, largest_step=0.0;
            int early_n=0, late_n=0;
            const int blocks=int(rate*2.0/n);
            for (int b=0;b<blocks;++b) {
                amp.params[FX_AMP_PARAM_GAIN]=std::min(1.0f, 1.5f*b/blocks);
                for (int i=0;i<n;++i) {
                    const double t=double(b*n+i)/rate;
                    // Repeated pick attacks and ringing fifths; no silence
                    // inserted by the test. Last third remains full gain.
                    const double env=0.22+0.78*std::exp(-std::fmod(t,0.2)*9.0);
                    buf[i]=float(env*(0.30*std::sin(2*pi*82*t)
                         +0.22*std::sin(2*pi*123*t)
                         +0.12*std::sin(2*pi*247*t)
                         +0.06*std::sin(2*pi*987*t)));
                }
                fx_amp_process(&amp,buf,n,rate);
                for (float v : buf) {
                    assert(std::isfinite(v));
                    peak=std::max(peak,double(std::abs(v)));
                    largest_step=std::max(largest_step,std::abs(v-last));
                    last=v;
                    if (b>blocks/8&&b<blocks/4) {early+=v*v; ++early_n;}
                    if (b>blocks*3/4) {late+=v*v; ++late_n;}
                }
            }
            const double early_rms=std::sqrt(early/early_n), late_rms=std::sqrt(late/late_n);
            std::printf("Guitar gain sweep %s %.0f Hz: peak %.3f, low %.5f, full %.5f, max step %.3f\n",
                fx_amp_get_type_name(static_cast<fx_amp_type_t>(m)),rate,peak,early_rms,late_rms,largest_step);
            assert(peak<0.90);
            assert(late_rms>0.001 && late_rms>early_rms*0.6);
            assert(largest_step<0.80);
        }
    }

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
