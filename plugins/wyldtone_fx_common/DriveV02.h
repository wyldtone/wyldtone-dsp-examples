// SPDX-License-Identifier: Apache-2.0
#pragma once
#include "Dsp.h"
// Reuse the Wyldtone-authored half-band FIR from Amp Collection. The
// third-party amplifier circuits are not part of this effect.
#include "../0xFXAmpCollection/oversampling.h"

namespace wyldfx::drive02 {
constexpr int kLatency = 46;
constexpr int kFade = 256;
inline constexpr const char* kOversamplingChoices[] = {"Off (1x)", "2x", "4x"};

inline int factor(float value) {
    const int choice = static_cast<int>(std::lround(clamp(value, 0, 2)));
    return choice == 0 ? 1 : choice == 1 ? 2 : 4;
}

// Integer delay with exact sample alignment, including a zero-delay path.
struct Delay {
    std::array<float, 64> samples{};
    unsigned index = 0;
    float run(float x, unsigned delay) {
        const float y = delay ? samples[(index + 64u - delay) & 63u] : x;
        samples[index] = x;
        index = (index + 1u) & 63u;
        return y;
    }
};

struct Path {
    amp_os::State os{};
    Delay pad{};
    int factor = 1;
    template<class Shape> float run(float x, const Shape& shape) {
        float y;
        if (factor == 1) y = shape(x);
        else {
            float a, b;
            os.first.up(x, a, b);
            if (factor == 2) y = os.first.down(shape(a), shape(b));
            else {
                float aa, ab, ba, bb;
                os.second.up(a, aa, ab);
                const float sa = os.second.down(shape(aa), shape(ab));
                os.second.up(b, ba, bb);
                const float sb = os.second.down(shape(ba), shape(bb));
                y = os.first.down(sa, sb);
            }
        }
        return pad.run(y, kLatency - amp_os::latencySamples(factor));
    }
};

// All modes have 46 frames of latency. This also aligns the old and new
// paths during a bounded, allocation-free transition without a graph edit.
struct AlignedShaper {
    Path active{}, previous{};
    int selected = 0, fadeLeft = 0;
    template<class Shape> float run(float x, int requested, const Shape& shape) {
        if (!selected) {
            active.factor = requested;
            selected = requested;
        } else if (requested != selected && !fadeLeft) {
            previous = active;
            active = Path{};
            active.factor = requested;
            selected = requested;
            fadeLeft = kFade;
        }
        const float wet = active.run(x, shape);
        if (!fadeLeft) return wet;
        const float old = previous.run(x, shape);
        const float mix = 1.0f - static_cast<float>(fadeLeft - 1) / kFade;
        --fadeLeft;
        return crossfade(old, wet, mix);
    }
};

struct Controls {
    float gain = 1, second = 1, bias = 0, center = 0, hardness = 0;
    float scale = 1, level = 1, mix = 1;
    void approach(const Controls& t, float alpha) {
        gain += alpha * (t.gain - gain);
        second += alpha * (t.second - second);
        bias += alpha * (t.bias - bias);
        center += alpha * (t.center - center);
        hardness += alpha * (t.hardness - hardness);
        scale += alpha * (t.scale - scale);
        level += alpha * (t.level - level);
        mix += alpha * (t.mix - mix);
    }
};

inline Controls warmControls(float drive, float asym, float level, float mix) {
    Controls t;
    t.gain = db_to_linear(4.0f + 40.0f * std::pow(drive, .82f));
    t.bias = asym * .30f;
    t.center = std::tanh(t.bias);
    // Fixed gain-dependent makeup, not an AGC or output limiter.
    t.scale = .30f + .70f / (1.0f + .10f * (t.gain - 1.0f));
    t.level = level; t.mix = mix;
    return t;
}

inline Controls modernControls(float gain, float level, float mix) {
    Controls t;
    t.gain = db_to_linear(7.0f + 34.0f * std::pow(gain, .80f));
    t.second = 1.25f + 3.75f * gain;
    t.bias = .045f;
    t.center = std::tanh(t.bias);
    t.hardness = .25f + .70f * gain;
    t.scale = .27f + .73f / (1.0f + .10f * (t.gain * t.second - 1.0f));
    t.level = level; t.mix = mix;
    return t;
}

template<bool Modern> inline float shape(float x, const Controls& t) {
    const float s = std::tanh(t.gain * x + t.bias) - t.center;
    if constexpr (Modern) {
        const float z = t.second * s;
        return t.scale * crossfade(std::tanh(z), clamp(z, -1.0f, 1.0f), t.hardness);
    } else {
        return t.scale * s;
    }
}

struct Channel {
    OnePoleHP tight{};
    OnePoleLP pre{}, post{};
    DcBlock dc{};
    AlignedShaper shaper{};
    Delay dry{};
};

template<bool Modern> struct Processor {
    float sr = 48000, smoothing = .004f;
    Channel channels[2]{};
    Controls smooth{};
    bool initialized = false;

    void prepare(int rate) {
        sr = static_cast<float>(std::max(rate, 8000));
        smoothing = 1.0f - smooth_alpha(5, sr);
        initialized = false;
        for (auto& c : channels) {
            c = Channel{};
            c.dc.prepare(sr, 12);
        }
    }

    void process(const float* in, float* out, int frames, int count) {
        if (frames <= 0 || count < 1 || count > 2) return;
        const float drive = wyldfx_parameter(0) * .01f;
        const float tone = wyldfx_parameter(Modern ? 2 : 1) * .01f;
        const float tight = wyldfx_parameter(Modern ? 1 : 2) * .01f;
        const float level = db_to_linear(wyldfx_parameter(Modern ? 4 : 3));
        const float mix = wyldfx_parameter(Modern ? 5 : 4) * .01f;
        const float body = Modern ? wyldfx_parameter(3) * .0042f : 0.0f;
        const int requested = factor(wyldfx_parameter(6));
        const Controls target = Modern ? modernControls(drive, level, mix)
            : warmControls(drive, wyldfx_parameter(5) * .01f, level, mix);
        if (!initialized) { smooth = target; initialized = true; }
        for (int c = 0; c < count; ++c) {
            channels[c].tight.set(Modern ? 45 + 380*tight*tight : 42 + 260*tight*tight, sr);
            channels[c].pre.set(Modern ? 8500 : 7800, sr);
            channels[c].post.set(Modern ? 1700 + 10500*tone : 1800 + 9200*tone, sr);
        }
        for (int f = 0; f < frames; ++f) {
            smooth.approach(target, smoothing);
            for (int c = 0; c < count; ++c) {
                auto& ch = channels[c];
                const int j = f*count+c;
                const float x = finite_sample(in[j]);
                const float safe = clamp(x, -8, 8);
                const float pre = ch.pre.run(crossfade(ch.tight.run(safe), safe, body));
                const float wet = ch.shaper.run(pre, requested,
                    [&](float s) { return shape<Modern>(s, smooth); });
                const float y = ch.dc.run(ch.post.run(wet)) * smooth.level;
                out[j] = finite_sample(crossfade(ch.dry.run(x, kLatency), y, smooth.mix));
            }
        }
    }
};
} // namespace wyldfx::drive02
