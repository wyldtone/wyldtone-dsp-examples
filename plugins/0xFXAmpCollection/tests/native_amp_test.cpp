// SPDX-License-Identifier: Apache-2.0
// Native test runs the same MIT 0xFX C99 source as the WAP build.
#include <algorithm>
#include <cassert>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include "../vendor/0xfx/engine_internal.h"
#include <cstring>

extern "C" {
void plugin_init(int32_t rate, int32_t channels, int32_t frames);
int32_t plugin_name(int32_t buffer, int32_t capacity);
int32_t plugin_buffer_ptr();
void plugin_process(int32_t buffer, int32_t sample_count);
int32_t plugin_latency_samples();
int32_t plugin_max_latency_samples();
int32_t plugin_parameter_count();
int32_t plugin_parameter_flags(int32_t index);
float plugin_parameter_get(int32_t index);
float plugin_parameter_max(int32_t index);
float plugin_parameter_min(int32_t index);
float plugin_parameter_default(int32_t index);
void plugin_parameter_set(int32_t index, float value);
int32_t plugin_parameter_choice(int32_t param, int32_t choice, int32_t dst, int32_t capacity);
int32_t plugin_pending_events();
float* wyldtone_amp_native_audio_buffer();
}

int main() {
    constexpr int frames = 512;
    constexpr int channels = 2;
    constexpr float pi = 3.14159265358979323846f;
    plugin_init(48000, channels, frames);
    assert(plugin_parameter_count() == 14);
    assert(plugin_parameter_min(13) == -18.0f && plugin_parameter_max(13) == 6.0f);
    assert(plugin_parameter_default(13) == 0.0f && plugin_parameter_get(13) == 0.75f);
    assert(plugin_parameter_max(0) == FX_AMP_COUNT - 1);
    assert(std::strcmp(fx_amp_get_type_name(FX_AMP_HERITAGE_300), "Heritage 300 (Bass)") == 0);
    assert(std::strcmp(fx_amp_get_type_name(FX_AMP_SOLID_800), "Solid 800 (Bass)") == 0);
    assert(std::strcmp(fx_amp_get_type_name(FX_AMP_NORDIC_DRIVE), "Nordic Drive (Bass)") == 0);
    assert(plugin_max_latency_samples() == 46);
    assert(plugin_latency_samples() == 0);
    assert(plugin_parameter_flags(12) == (1 | 8)); // Oversampling choice
    assert(plugin_parameter_get(12) == 0.0f); // Old presets remain 1x
    assert(plugin_parameter_flags(0) == (1 | 8)); // Choice/Automatable
    assert(plugin_parameter_flags(1) == 1); // Gain/Automatable
    float* samples = wyldtone_amp_native_audio_buffer();
    float baseline = 0.0f;
    for (int model = 0; model < FX_AMP_COUNT; ++model) {
        plugin_parameter_set(0, static_cast<float>(model) / float(FX_AMP_COUNT - 1));
        assert(std::abs(plugin_parameter_get(0) - model / float(FX_AMP_COUNT - 1)) < 1e-5f);
        float level = 0.0f;
        for (int pass = 0; pass < 4; ++pass) {
            for (int f = 0; f < frames; ++f) {
                const float tone = std::sin(2 * pi * 110.0f * (f + pass * frames) / 48000.0f);
                samples[f * channels] = tone * 0.05f;
                samples[f * channels + 1] = tone * 0.025f;
            }
            plugin_process(plugin_buffer_ptr(), frames * channels);
            for (int f = 0; f < frames * channels; ++f) {
                assert(std::isfinite(samples[f]));
                assert(std::abs(samples[f]) <= 8.0f);
                level += std::abs(samples[f]);
            }
        }
        assert(level > 1e-3f && "Amp model must produce non-silent output");
        if (model == 0) baseline = level;
        std::printf("model %d: sum %.4f\n", model, level);
    }
    assert(baseline > 0.0f);

    // Regression for upstream Sag bug: previously the envelope was compared
    // to the supply voltage, which could keep Sag permanently inactive.
    auto steadyLevel = [&](float sag) {
        plugin_init(48000, channels, frames);
        plugin_parameter_set(1, 0.85f); // Gain
        plugin_parameter_set(2, 0.80f); // Volume
        plugin_parameter_set(7, sag);   // Sag
        plugin_parameter_set(8, 0.70f); // Master
        double sum = 0.0;
        int measured = 0;
        for (int pass = 0; pass < 120; ++pass) {
            for (int frame = 0; frame < frames; ++frame) {
                const float x = 0.35f * std::sin(
                    2.0f * pi * 110.0f * (frame + pass * frames) / 48000.0f);
                samples[frame * 2] = x;
                samples[frame * 2 + 1] = x * 0.75f;
            }
            plugin_process(plugin_buffer_ptr(), frames * channels);
            if (pass >= 100) {
                for (int i = 0; i < frames * channels; ++i) {
                    assert(std::isfinite(samples[i]));
                    sum += std::abs(samples[i]);
                    ++measured;
                }
            }
        }
        return sum / measured;
    };
    const double noSag = steadyLevel(0.0f);
    const double fullSag = steadyLevel(1.0f);
    assert(noSag > 0.00001 && "Fullerton Clean must produce output");
    std::printf("Sag A/B level: %.7f vs %.7f\n", noSag, fullSag);
    assert(std::abs(noSag - fullSag) > noSag * 0.001 &&
           "Sag must measurably change a sustained, non-clipped signal");

    // Stress-test the historically problematic rates and models using the
    // native DSP path and the actual WAP adapter at every oversampling mode.
    for (int rate : {44100, 48000, 88200, 96000, 176400, 192000}) {
        for (int model = 0; model < FX_AMP_COUNT; ++model) {
            for (int os = 0; os < 3; ++os) {
                plugin_init(rate, channels, frames);
                plugin_parameter_set(0, float(model) / float(FX_AMP_COUNT - 1));
                plugin_parameter_set(1, 1.0f);
                plugin_parameter_set(12, float(os) / 2.0f);
                assert(plugin_latency_samples() == (os == 0 ? 0 : os == 1 ? 31 : 46));
                double mean = 0.0;
                double energy = 0.0;
                constexpr int blocks = 170;
                for (int pass = 0; pass < blocks; ++pass) {
                    for (int f = 0; f < frames; ++f) {
                        double position = double(f + pass * frames);
                        float tone = float(0.2 * std::sin(2.0 * pi * 2053.0 *
                                                        position / rate));
                        samples[f * 2] = tone;
                        samples[f * 2 + 1] = tone * 0.37f;
                    }
                    plugin_process(plugin_buffer_ptr(), frames * channels);
                    if (pass >= 100) {
                        for (int f = 0; f < frames; ++f) {
                            const double v = samples[f * 2];
                            assert(std::isfinite(v));
                            assert(std::abs(v) <= 8.0);
                            mean += v;
                            energy += v * v;
                        }
                    }
                }
                const double count = double(blocks - 100) * frames;
                mean /= count;
                const double rms = std::sqrt(energy / count);
                if (!(rms > 1e-5 && std::abs(mean) < 0.25)) {
                    std::fprintf(stderr,
                        "Samplerate stability failure: rate=%d model=%d os=%d rms=%g dc=%g\\n",
                        rate, model, os, rms, mean);
                    return 1;
                }
            }
        }
    }
    // Input trim is applied ahead of all nonlinear stages; at a quiet
    // level, changing from 0 to -12 dB must reduce output approximately
    // proportionally. Both stereo channels share the smoothed trim law.
    auto trimLevel=[&](float trim){
        plugin_init(48000,channels,frames);
        plugin_parameter_set(1,0.25f);
        plugin_parameter_set(13,trim);
        double e=0; int n=0;
        for(int pass=0;pass<70;++pass){
            for(int i=0;i<frames;++i){
                const float x=.015f*std::sin(2*pi*440*(pass*frames+i)/48000.0f);
                samples[2*i]=x;samples[2*i+1]=x;
            }
            plugin_process(plugin_buffer_ptr(),frames*channels);
            if(pass>=60)for(int i=0;i<frames*channels;++i){e+=samples[i]*samples[i];++n;}
        }
        return std::sqrt(e/n);
    };
    const double trimUnity=trimLevel(.75f), trimDown=trimLevel(.25f);
    assert(trimUnity>1e-5 && trimDown/trimUnity>.22 && trimDown/trimUnity<.29);

    // Verify headroom *after* the real WAP adapter and its FIR filters,
    // where oversampling/downsampling can otherwise introduce extra peaks.
    for (int rate : {44100, 48000, 96000}) {
        for (int model=0;model<FX_AMP_HERITAGE_300;++model) {
            for (int os=0;os<3;++os) {
                plugin_init(rate, channels, frames);
                plugin_parameter_set(0,float(model)/float(FX_AMP_COUNT-1));
                plugin_parameter_set(1,0.0f); // Gain sweep below
                plugin_parameter_set(2,1.0f); // Maximum Volume
                plugin_parameter_set(8,1.0f); // Maximum Master
                plugin_parameter_set(12,float(os)/2.0f);
                plugin_parameter_set(13,1.0f); // worst-case +6 dB input trim
                double peak=0.0, final_energy=0.0;
                int final_count=0;
                const int passes=128;
                for (int pass=0;pass<passes;++pass) {
                    plugin_parameter_set(1,std::min(1.0f,1.5f*pass/passes));
                    for (int f=0;f<frames;++f) {
                        const double t=double(pass*frames+f)/rate;
                        const float env=float(0.25+0.75*std::exp(-std::fmod(t,0.2)*9.0));
                        const float x=env*float(0.30*std::sin(2*pi*82*t)+
                            0.22*std::sin(2*pi*123*t)+0.12*std::sin(2*pi*247*t)+
                            0.06*std::sin(2*pi*987*t));
                        samples[f*2]=x;
                        samples[f*2+1]=x*0.71f;
                    }
                    plugin_process(plugin_buffer_ptr(),frames*channels);
                    for (int i=0;i<frames*channels;++i) {
                        const double v=samples[i];
                        assert(std::isfinite(v));
                        peak=std::max(peak,std::abs(v));
                        if(pass>passes*3/4){final_energy+=v*v;++final_count;}
                    }
                }
                const double rms=std::sqrt(final_energy/final_count);
                if (!(peak<0.90 && rms>0.001)) {
                    std::fprintf(stderr,"Gain sweep failed: rate=%d model=%d os=%d peak=%g rms=%g\n",rate,model,os,peak,rms);
                    return 1;
                }
                if(rate==48000 && model==FX_AMP_SOUTHWEST_LEAD)
                    std::printf("Southwest Lead full Gain / Master / Volume at %dx: peak %.4f, final RMS %.4f\n",
                        1<<os,peak,rms);
            }
        }
    }
    std::puts("Amp Collection: native all-model smoke test passed");
    return 0;
}
