/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Dan Michael
 * Vendored from averagenative/0xFX at 5b248779c96dce6e64d0ed29cfa598014dc4d3c4.
 * See ../../licenses/0xFX-MIT.txt for the complete MIT license.
 */
/*
 * 0xFX — Amp modeling DSP
 *
 * Three-stage signal chain per amp model (Wyldtone DSP revision 0.2):
 *   1. Preamp: cascaded, frequency-shaped soft saturation stages
 *   2. Tone stack: circuit-modeled R/C network (topology per amp model)
 *   3. Power amp: master-driven saturation, compression and supply sag
 *
 * Tone stack topologies:
 *   - Fender TMB: 3rd-order passive R/C network (Yeh et al., DAFX 2006)
 *   - Marshall TMB: Same topology, different component values
 *   - Vox Cut: 1st-order lowpass (treble cut control)
 *   - Tilt EQ: Bass/treble seesaw (single knob)
 *
 * Component values sourced from real amplifier schematics.
 * Transfer functions digitized via bilinear transform.
 */
#include "engine_internal.h"

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

/* ── Waveshaper functions ─────────────────────────────────────── */

/* Soft tube-like clipping — smooth, warm, compresses gracefully */
static inline float waveshape_tanh(float x) {
    return tanhf(x);
}

/* Continuous, genuinely asymmetric soft saturation. Different positive and
 * negative plate limits create even harmonics without a discontinuity or DC
 * at zero input. The first derivative is unity on both sides of zero. */
static inline float waveshape_asym(float x) {
    return x / (1.0f + fabsf(x) * (x >= 0.0f ? 0.80f : 1.35f));
}

/* Smooth saturation for lower-gain voicings. */
static inline float waveshape_atan(float x) {
    return atanf(x) * (2.0f / (float)M_PI);
}

/* Biased smooth triode approximation replaces repeated ideal hard clipping.
 * Remove the idle bias and normalize the small-signal slope. The coupling
 * filters remove the signal-dependent DC component between stages. */
static inline float waveshape_high_gain(float x) {
    const float bias = 0.16f;
    const float idle = 0.1586485f; /* tanh(0.16) */
    return (tanhf(x + bias) - idle) * 1.025822f;
}

/* Matched-z one-pole coupling/voicing filters. Stable at every OS rate. */
static inline float pole_alpha(float frequency, float sr) {
    return -expm1f(-2.0f * (float)M_PI * fminf(frequency, 0.45f * sr) / sr);
}
static inline float onepole_lp(float x, float *state, float alpha) {
    *state += alpha * (x - *state);
    if (fabsf(*state) < 1e-20f) *state = 0.0f;
    return *state;
}
static inline float onepole_hp(float x, float *state, float alpha) {
    return x - onepole_lp(x, state, alpha);
}

/* ── Tone stack topologies ────────────────────────────────────── */

typedef enum {
    TONE_STACK_FENDER_TMB = 0,   /* Fender-style passive TMB R/C network */
    TONE_STACK_MARSHALL_TMB,     /* Marshall-style passive TMB R/C network */
    TONE_STACK_VOX_CUT,          /* Vox-style treble cut control */
    TONE_STACK_TILT,             /* Single-knob tilt EQ */
    TONE_STACK_BASS_ACTIVE,      /* Dedicated bass EQ and split-band preamp */
} tone_stack_topology_t;

/* Component values for the classic passive TMB network, see
 * D. T. Yeh and J. O. Smith, "Discretization of the '59 Fender Bassman
 * Tone Stack", DAFx-2006, Fig. 1:
 * https://www.dafx.de/paper-archive/2006/papers/p_001.pdf
 * The circuit equations below use capacitor voltages as physical states
 * rather than the previous incorrect low-pass transfer function.
 */
typedef struct {
    float R1;    /* Treble pot (ohms) */
    float R2;    /* Bass pot (ohms) */
    float R3;    /* Mid pot (ohms) */
    float R4;    /* Slope resistor (ohms) */
    float C1;    /* Treble cap (farads) */
    float C2;    /* Bass cap (farads) */
    float C3;    /* Mid cap (farads) */
} tmb_components_t;

/* ── Per-model configuration ──────────────────────────────────── */

typedef struct {
    int   num_stages;
    float stage_gains[AMP_MAX_PREAMP_STAGES];
    float (*shaper)(float);
    tone_stack_topology_t tone_topology;
    tmb_components_t      tmb;           /* component values (TMB topologies only) */
    float                 presence_freq; /* presence shelf frequency */
    float                 power_threshold;
} amp_model_config_t;

static const amp_model_config_t amp_configs[FX_AMP_COUNT] = {
    /* Fullerton Clean — inspired by classic American clean amps (silver panel era)
     * Fender Twin Reverb / Deluxe Reverb tone stack
     * Famous mid-scoop at ~400Hz, interactive bass/treble controls */
    [FX_AMP_FULLERTON_CLEAN] = {
        .num_stages = 2,
        .stage_gains = { 3.0f, 2.0f, 0, 0 },
        .shaper = waveshape_tanh,
        .tone_topology = TONE_STACK_FENDER_TMB,
        .tmb = {
            .R1 = 250e3f,  .C1 = 250e-12f,   /* 250k treble pot, 250pF */
            .R2 = 1e6f,    .C2 = 100e-9f,     /* 1M bass pot, 0.1uF */
            .R3 = 25e3f,   .C3 = 47e-9f,      /* 25k mid pot, 0.047uF */
            .R4 = 56e3f,                        /* 56k slope resistor */
        },
        .presence_freq = 5000.0f,
        .power_threshold = 0.85f,
    },
    /* British Crunch — inspired by classic British crunch amps (Plexi)
     * Marshall 1959/JTM45 tone stack
     * More midrange than Fender, warmer top, classic rock voicing */
    [FX_AMP_BRIT_CRUNCH] = {
        .num_stages = 3,
        .stage_gains = { 4.0f, 2.5f, 1.6f, 0 },
        .shaper = waveshape_asym,
        .tone_topology = TONE_STACK_MARSHALL_TMB,
        .tmb = {
            .R1 = 220e3f,  .C1 = 470e-12f,   /* 220k treble, 470pF */
            .R2 = 1e6f,    .C2 = 22e-9f,      /* 1M bass, 0.022uF */
            .R3 = 25e3f,   .C3 = 22e-9f,      /* 25k mid, 0.022uF */
            .R4 = 33e3f,                        /* 33k slope (Plexi value) */
        },
        .presence_freq = 5500.0f,
        .power_threshold = 0.75f,
    },
    /* Southwest Lead — inspired by American high-gain amps (Dual Rectifier)
     * Modified Fender TMB with tighter bass and deeper mid scoop
     * Added mid-shift cap creates the "V-curve" character */
    /* Southwest Lead — Mesa Boogie Dual Rectifier (from schematic RF-1F)
     * Fender-derived TMB with tighter bass, deeper mid scoop.
     * 4 gain stages (V1A, V1B, V2A, V2B), hard clipping. */
    [FX_AMP_SOUTHWEST_LEAD] = {
        .num_stages = 4,
        .stage_gains = { 5.0f, 2.7f, 2.3f, 1.7f },
        .shaper = waveshape_high_gain,
        .tone_topology = TONE_STACK_FENDER_TMB,
        .tmb = {
            .R1 = 250e3f,  .C1 = 500e-12f,    /* 250k treble, 500pF (from schematic) */
            .R2 = 1e6f,    .C2 = 22e-9f,       /* 1M bass, 0.022uF (from schematic — tight bass) */
            .R3 = 25e3f,   .C3 = 22e-9f,       /* 25k mid, 0.022uF (from schematic) */
            .R4 = 39e3f,                         /* 39k slope (from schematic) */
        },
        .presence_freq = 6000.0f,
        .power_threshold = 0.70f,
    },
    /* Essex Chime — inspired by British chime amps (AC30 Top Boost)
     * Vox-style: treble cut control, bright by default, cut darkens
     * NOT a TMB stack — uses a simple first-order lowpass */
    [FX_AMP_ESSEX_CHIME] = {
        .num_stages = 2,
        .stage_gains = { 3.5f, 2.5f, 0, 0 },
        .shaper = waveshape_atan,
        .tone_topology = TONE_STACK_VOX_CUT,
        .tmb = { 0 },  /* not used — Vox uses cut control */
        .presence_freq = 7000.0f,
        .power_threshold = 0.80f,
    },
    /* Tweed Blues — inspired by American tweed-era amps (5F6-A Bassman)
     * Fender TMB with different values — warmer, less scooped than blackface
     * The original Marshall tone stack was derived from this circuit */
    [FX_AMP_TWEED_BLUES] = {
        .num_stages = 2,
        .stage_gains = { 4.0f, 3.0f, 0, 0 },
        .shaper = waveshape_asym,
        .tone_topology = TONE_STACK_FENDER_TMB,
        .tmb = {
            .R1 = 250e3f,  .C1 = 250e-12f,   /* 250k treble, 250pF */
            .R2 = 1e6f,    .C2 = 100e-9f,     /* 1M bass, 0.1uF */
            .R3 = 10e3f,   .C3 = 22e-9f,      /* 10k mid, 0.022uF (warmer mid voicing) */
            .R4 = 56e3f,                        /* 56k slope */
        },
        .presence_freq = 4500.0f,
        .power_threshold = 0.72f,
    },
    /* Meridian High Gain — inspired by American high-gain metal amps (5150/6505)
     * Modified Fender TMB topology — from actual 5150 schematic (lead channel)
     * C1=500pF (lead channel; rhythm uses 250pF), C2=0.022uF, C3=0.022uF
     * 470pF bright cap across volume pot (not modeled in tone stack)
     * Extra gain stages before tone stack for saturated character */
    [FX_AMP_MERIDIAN_HIGH_GAIN] = {
        .num_stages = 4,
        .stage_gains = { 6.0f, 3.0f, 2.5f, 1.9f },
        .shaper = waveshape_high_gain,
        .tone_topology = TONE_STACK_FENDER_TMB,
        .tmb = {
            .R1 = 250e3f,  .C1 = 500e-12f,   /* 250k treble pot, 500pF (lead ch.) */
            .R2 = 1e6f,    .C2 = 22e-9f,      /* 1M bass pot, 0.022uF */
            .R3 = 25e3f,   .C3 = 22e-9f,      /* 25k mid pot, 0.022uF */
            .R4 = 33e3f,                        /* 33k slope resistor */
        },
        .presence_freq = 5000.0f,
        .power_threshold = 0.65f,
    },
    /* Citrus Roar — inspired by British thick/fuzzy crunch amps (Rockerverb)
     * From actual Rockerverb 50 schematic — Marshall-derived TMB topology
     * C2=0.047uF (larger than Marshall = more bass), C1=470pF
     * EL34 power section, warm and authoritative */
    [FX_AMP_CITRUS_ROAR] = {
        .num_stages = 3,
        .stage_gains = { 4.5f, 2.6f, 1.8f, 0 },
        .shaper = waveshape_tanh,
        .tone_topology = TONE_STACK_MARSHALL_TMB,
        .tmb = {
            .R1 = 250e3f,  .C1 = 470e-12f,   /* 250k treble pot, 470pF */
            .R2 = 1e6f,    .C2 = 47e-9f,      /* 1M bass pot, 0.047uF (bigger = more bass) */
            .R3 = 25e3f,   .C3 = 22e-9f,      /* 25k mid pot, 0.022uF */
            .R4 = 39e3f,                        /* 39k slope resistor */
        },
        .presence_freq = 4500.0f,
        .power_threshold = 0.72f,
    },
    /* Citrus Terror — inspired by British low-wattage Class A amps (Tiny Terror)
     * Single "Tone" knob — tilt EQ: dark <-> bright
     * NOT a TMB stack — simple tilt filter */
    /* Citrus Terror — Orange Tiny Terror (from schematic REV 1.1, 2008)
     * 12AX7 preamp, 2x EL84 power (Class A, 7W/15W switchable)
     * Single Tone knob: RC network with 4.7nF HP + 47nF LP through 68k
     * CW=bright, CCW=dark. Modeled as tilt EQ. */
    [FX_AMP_CITRUS_TERROR] = {
        .num_stages = 2,
        .stage_gains = { 4.0f, 3.5f, 0, 0 },
        .shaper = waveshape_asym,  /* Class A asymmetric clipping */
        .tone_topology = TONE_STACK_TILT,
        .tmb = { 0 },
        .presence_freq = 5000.0f,
        .power_threshold = 0.72f,  /* EL84 Class A — breaks up early */
    },
    /* Regent 800 — inspired by classic British rock/metal amps (JCM800)
     * Marshall TMB with slightly brighter voicing than Plexi
     * Mid-forward, punchy, the sound of 80s rock */
    [FX_AMP_REGENT_800] = {
        .num_stages = 2,
        .stage_gains = { 5.0f, 2.8f, 0, 0 },
        .shaper = waveshape_high_gain,
        .tone_topology = TONE_STACK_MARSHALL_TMB,
        .tmb = {
            .R1 = 220e3f,  .C1 = 470e-12f,   /* 220k treble, 470pF */
            .R2 = 1e6f,    .C2 = 22e-9f,      /* 1M bass, 0.022uF */
            .R3 = 25e3f,   .C3 = 22e-9f,      /* 25k mid, 0.022uF */
            .R4 = 33e3f,                        /* 33k slope (JCM800 value) */
        },
        .presence_freq = 5500.0f,
        .power_threshold = 0.73f,
    },
    /* Solar Monolith — inspired by massive clean-to-doom amps (Sunn Model T)
     * Fender-derived TMB with massive low end and extended bass response
     * Huge iron transformers, extreme clean headroom */
    /* Solar Monolith — also based on Sunn Model T schematic
     * Same tone stack as Eclipse Drone but with atan waveshaper
     * for a slightly different saturation character (smoother) */
    [FX_AMP_SOLAR_MONOLITH] = {
        .num_stages = 2,
        .stage_gains = { 3.0f, 2.5f, 0, 0 },
        .shaper = waveshape_atan,
        .tone_topology = TONE_STACK_FENDER_TMB,
        .tmb = {
            .R1 = 250e3f,  .C1 = 250e-12f,    /* from Sunn Model T schematic */
            .R2 = 1e6f,    .C2 = 100e-9f,
            .R3 = 10e3f,   .C3 = 47e-9f,
            .R4 = 56e3f,
        },
        .presence_freq = 4000.0f,
        .power_threshold = 0.90f,
    },
    /* Eclipse Drone — inspired by extreme low-end drone amps
     * Sunn-derived with subsonic emphasis and feedback sustain
     * Extended bass, compressed mids for sustained drone tones */
    /* Eclipse Drone — Sunn Model T schematic (A-6264-1, D-0029)
     * Fender-derived TMB tone stack, 4x 6550 power tubes
     * Actual schematic values: standard Fender Bassman-derived circuit
     * The massive doom character comes from the huge power section,
     * not from exotic tone stack values */
    [FX_AMP_ECLIPSE_DRONE] = {
        .num_stages = 2,
        .stage_gains = { 3.0f, 2.5f, 0, 0 },
        .shaper = waveshape_tanh,
        .tone_topology = TONE_STACK_FENDER_TMB,
        .tmb = {
            .R1 = 250e3f,  .C1 = 250e-12f,    /* 250k treble, 250pF (from schematic) */
            .R2 = 1e6f,    .C2 = 100e-9f,      /* 1M bass, 0.1uF (from schematic) */
            .R3 = 10e3f,   .C3 = 47e-9f,       /* 10k mid, 0.047uF (from schematic) */
            .R4 = 56e3f,                         /* 56k slope (from schematic) */
        },
        .presence_freq = 3500.0f,
        .power_threshold = 0.88f,  /* 4x6550 = massive headroom */
    },
    /* Emerald Ratrod Deluxe — inspired by Fender Hot Rod Deluxe (PR246)
     * Modern Fender circuit (1990s), NOT a vintage Deluxe Reverb:
     * - 3 channels: Clean / Drive / More Drive
     * - 12AX7 preamp with gain + MOSFET/diode clipping on drive channels
     * - 2x 6L6GC power tubes, 40W — more headroom than 6V6 Deluxe Reverb
     * - Fender TMB tone stack but with slightly different values
     * - Drive channel adds hard clipping (asymmetric) for gritty breakup
     * - 3 gain stages: clean 12AX7 + clipped 12AX7 + recovery stage
     * - The "grit" on the gain comes from diode/MOSFET clipping between stages */
    /* Emerald Ratrod Deluxe — Fender Hot Rod Deluxe III (from schematic Rev B)
     * 12AX7 preamp + MOSFET/diode clipping on drive channel
     * 2x 6L6GC power tubes, 40W. TMB tone stack. */
    [FX_AMP_EMERALD_DELUXE] = {
        .num_stages = 3,
        .stage_gains = { 3.5f, 2.8f, 1.6f, 0 },
        .shaper = waveshape_high_gain,
        .tone_topology = TONE_STACK_FENDER_TMB,
        .tmb = {
            .R1 = 250e3f,  .C1 = 250e-12f,    /* 250k treble, 250pF (from schematic) */
            .R2 = 1e6f,    .C2 = 100e-9f,      /* 1M bass, 0.1uF (from schematic) */
            .R3 = 25e3f,   .C3 = 22e-9f,       /* 25k mid, 0.022uF (from schematic — NOT 0.047) */
            .R4 = 56e3f,                         /* 56k slope (from schematic) */
        },
        .presence_freq = 4500.0f,
        .power_threshold = 0.70f,
    },
    /* Original Wyldtone bass voicings; not measured commercial amp clones. */
    [FX_AMP_HERITAGE_300] = {
        .tone_topology = TONE_STACK_BASS_ACTIVE,
        .presence_freq = 3200.0f,
        .power_threshold = 0.85f,
    },
    [FX_AMP_SOLID_800] = {
        .tone_topology = TONE_STACK_BASS_ACTIVE,
        .presence_freq = 4200.0f,
        .power_threshold = 1.85f,
    },
    [FX_AMP_NORDIC_DRIVE] = {
        .tone_topology = TONE_STACK_BASS_ACTIVE,
        .presence_freq = 3500.0f,
        .power_threshold = 1.35f,
    },
};

/* Wyldtone voicings are starting points for listening/tuning, not measured
 * component-by-component amplifier reproductions. Each stage has its own
 * coupling and bandwidth; the tight high-gain models remove more bass
 * BEFORE saturation rather than only darkening the already clipped output.
 */
typedef struct {
    float input_hp, coupling_hp, stage_lp, power_drive, power_lp;
} amp_voicing_t;

static const amp_voicing_t voicing[FX_AMP_COUNT] = {
    [FX_AMP_FULLERTON_CLEAN] = { 24,  18, 14000, 0.78f, 16000 },
    [FX_AMP_BRIT_CRUNCH]    = { 42,  48,  9500, 1.12f, 12000 },
    [FX_AMP_SOUTHWEST_LEAD] = { 58,  78,  8500, 1.12f, 11000 },
    [FX_AMP_ESSEX_CHIME]    = { 35,  28, 12500, 1.00f, 15000 },
    [FX_AMP_TWEED_BLUES]    = { 28,  25, 10000, 1.20f, 12000 },
    [FX_AMP_MERIDIAN_HIGH_GAIN] = { 64, 86, 9000, 1.08f, 11500 },
    [FX_AMP_CITRUS_ROAR]    = { 36,  40,  8500, 1.25f, 10500 },
    [FX_AMP_CITRUS_TERROR]  = { 40,  42, 10000, 1.20f, 12000 },
    [FX_AMP_REGENT_800]     = { 48,  60, 11000, 1.15f, 12500 },
    [FX_AMP_SOLAR_MONOLITH] = { 16,  14, 12000, 0.85f, 14500 },
    [FX_AMP_ECLIPSE_DRONE]  = { 14,  12,  9000, 1.10f, 11000 },
    [FX_AMP_EMERALD_DELUXE] = { 34,  35, 10500, 1.00f, 13500 },
    [FX_AMP_HERITAGE_300]   = { 7,    7,  9000, 1.00f, 12000 },
    [FX_AMP_SOLID_800]      = { 5,    5, 16000, 1.00f, 18000 },
    [FX_AMP_NORDIC_DRIVE]   = { 7,    7, 10000, 1.00f, 14000 },
};

/* Bass amp EQ / drive voicing. These are musically inspired starting
 * points, not circuit-identical SVT/GK/Darkglass emulations. Crossover
 * and drive range are intentionally model-specific. */
typedef struct {
    float split_hz, dirty_lp_hz;
    float bass_hz, mid_hz, mid_q, treble_hz;
    float drive_range, blend_min, blend_range;
    float power_headroom, sag_scale, power_gain;
} bass_voicing_t;

static const bass_voicing_t bass_voicings[3] = {
    /* Heritage: warm upper harmonics, low-mid authority, softer power stage. */
    { 90,  6500,  80,  450, 0.85f, 3500,  6.0f, 0.10f, 0.85f, 0.90f, 0.85f, 1.65f },
    /* Solid: neutral low end, fast response, generous solid-state headroom. */
    { 110, 12500,  70,  800, 0.90f, 5000,  2.0f, 0.00f, 0.45f, 2.80f, 0.12f, 1.70f },
    /* Nordic: high-band dirt on a complementary, un-clipped low-band path. */
    { 180,  7800,  90, 1000, 0.85f, 4200, 18.0f, 0.10f, 0.90f, 2.20f, 0.20f, 1.55f },
};

static bool is_bass_amp(fx_amp_type_t type) {
    return type >= FX_AMP_HERITAGE_300 && type <= FX_AMP_NORDIC_DRIVE;
}
static const bass_voicing_t *bass_voice(fx_amp_type_t type) {
    return &bass_voicings[type - FX_AMP_HERITAGE_300];
}

/* Smooth solid-state current limiting with substantially more headroom
 * than the tube-inspired voicing. Unit slope around zero. */
static inline float bass_solid_shape(float x) {
    return x / sqrtf(1.0f + x * x);
}

/* Original circuit-inspired voicings, not measured hardware replicas.
 * Each stage has its own coupling, bandwidth, knee and saturation law.
 * Tone-stack placement, pre-emphasis and power response vary by amp.
 */
typedef enum { G_TUBE, G_ROUND, G_DIODE } guitar_shape_t;
typedef struct { float hp,lp,knee,bias; guitar_shape_t shape; } guitar_stage_t;
typedef struct {
    float input_pad, first_floor, later_floor;
    int tone_after;
    guitar_stage_t stages[AMP_MAX_PREAMP_STAGES];
    float pre_hz,pre_db,pre_q,post_hz,post_db,post_q,bright_hz,bright_db;
    float recovery,power_knee,sag_scale,sag_attack_ms,sag_release_ms;
    guitar_shape_t power_shape;
} guitar_voice_t;
#define TUBE(h,l,k,b) {h,l,k,b,G_TUBE}
#define ROUND(h,l,k) {h,l,k,0,G_ROUND}
#define DIODE(h,l,k) {h,l,k,0,G_DIODE}
static const guitar_voice_t guitar_voices[FX_AMP_HERITAGE_300] = {
    /* Fullerton: early passive EQ, spacious clean headroom, bright attack. */
    [FX_AMP_FULLERTON_CLEAN] = {
        .input_pad=.50f,.first_floor=.32f,.later_floor=.82f,.tone_after=0,
        .stages={ROUND(26,15500,1.8f),TUBE(22,14000,1.45f,.08f)},
        .pre_hz=2200,.pre_db=1.5f,.pre_q=.65f,.post_hz=700,.post_db=-1.5f,.post_q=.65f,
        .bright_hz=2800,.bright_db=2.5f,
        .recovery=4.5f,.power_knee=1.25f,.sag_scale=.42f,.sag_attack_ms=15,.sag_release_ms=140,.power_shape=G_ROUND,
    },
    /* British Crunch: broad midrange and progressive asymmetric breakup. */
    [FX_AMP_BRIT_CRUNCH] = {
        .input_pad=.50f,.first_floor=.18f,.later_floor=.68f,.tone_after=2,
        .stages={TUBE(48,14000,1.25f,.16f),TUBE(72,9800,.86f,-.21f),ROUND(48,8500,1.35f)},
        .pre_hz=780,.pre_db=3.0f,.pre_q=.75f,.post_hz=950,.post_db=3.0f,.post_q=.85f,
        .bright_hz=2100,.bright_db=3.0f,
        .recovery=4.1f,.power_knee=.72f,.sag_scale=.70f,.sag_attack_ms=10,.sag_release_ms=190,.power_shape=G_TUBE,
    },
    /* Southwest: fuller lows, hollow mids, dark recovery and softer sag. */
    [FX_AMP_SOUTHWEST_LEAD] = {
        .input_pad=.44f,.first_floor=.13f,.later_floor=.62f,.tone_after=3,
        .stages={TUBE(42,13000,1.15f,.12f),TUBE(72,7800,.84f,-.22f),
                 TUBE(90,6500,.80f,.30f),ROUND(36,10500,1.45f)},
        .pre_hz=180,.pre_db=1.5f,.pre_q=.75f,.post_hz=650,.post_db=-4.5f,.post_q=.90f,
        .bright_hz=2200,.bright_db=.8f,
        .recovery=3.8f,.power_knee=.94f,.sag_scale=.90f,.sag_attack_ms=13,.sag_release_ms=240,.power_shape=G_TUBE,
    },
    /* Essex: bright upper mids, tone stack between the two gain stages. */
    [FX_AMP_ESSEX_CHIME] = {
        .input_pad=.50f,.first_floor=.26f,.later_floor=.78f,.tone_after=0,
        .stages={TUBE(42,17000,1.32f,.11f),TUBE(38,14500,.90f,-.13f)},
        .pre_hz=2700,.pre_db=3.8f,.pre_q=.85f,.post_hz=1550,.post_db=1.8f,.post_q=.85f,
        .bright_hz=2300,.bright_db=3.0f,
        .recovery=1.45f,.power_knee=.72f,.sag_scale=.76f,.sag_attack_ms=8,.sag_release_ms=175,.power_shape=G_TUBE,
    },
    /* Tweed: loose lows and early, softer power breakup. */
    [FX_AMP_TWEED_BLUES] = {
        .input_pad=.50f,.first_floor=.25f,.later_floor=.76f,.tone_after=0,
        .stages={TUBE(21,10500,1.15f,.20f),TUBE(24,8200,.78f,-.25f)},
        .pre_hz=280,.pre_db=2.0f,.pre_q=.80f,.post_hz=440,.post_db=3.2f,.post_q=.75f,
        .bright_hz=1900,.bright_db=.4f,
        .recovery=4.6f,.power_knee=.58f,.sag_scale=1.0f,.sag_attack_ms=14,.sag_release_ms=230,.power_shape=G_TUBE,
    },
    /* Meridian: tighten lows BEFORE clipping, upper-mid aggression,
     * alternating sharp/smooth stages and a stiff power supply. */
    [FX_AMP_MERIDIAN_HIGH_GAIN] = {
        .input_pad=.44f,.first_floor=.12f,.later_floor=.66f,.tone_after=3,
        .stages={TUBE(92,15500,1.10f,.12f),TUBE(145,11500,.68f,-.30f),
                 TUBE(170,9500,.70f,.17f),ROUND(68,13000,1.40f)},
        .pre_hz=1100,.pre_db=4.0f,.pre_q=.80f,.post_hz=1400,.post_db=3.5f,.post_q=.95f,
        .bright_hz=2500,.bright_db=2.8f,
        .recovery=3.8f,.power_knee=1.20f,.sag_scale=.24f,.sag_attack_ms=5,.sag_release_ms=85,.power_shape=G_ROUND,
    },
    /* Citrus Roar: thick low mids, darker clipping bandwidth. */
    [FX_AMP_CITRUS_ROAR] = {
        .input_pad=.50f,.first_floor=.18f,.later_floor=.64f,.tone_after=2,
        .stages={TUBE(30,10000,1.12f,.18f),TUBE(38,6800,.70f,-.28f),ROUND(32,7200,1.20f)},
        .pre_hz=340,.pre_db=4.0f,.pre_q=.72f,.post_hz=520,.post_db=3.5f,.post_q=.85f,
        .bright_hz=1800,.bright_db=0,
        .recovery=4.1f,.power_knee=.70f,.sag_scale=.72f,.sag_attack_ms=10,.sag_release_ms=205,.power_shape=G_TUBE,
    },
    /* Citrus Terror: simpler interstage tilt and lively power breakup. */
    [FX_AMP_CITRUS_TERROR] = {
        .input_pad=.50f,.first_floor=.20f,.later_floor=.70f,.tone_after=0,
        .stages={TUBE(55,12000,1.0f,.24f),TUBE(65,9500,.67f,-.18f)},
        .pre_hz=900,.pre_db=2.8f,.pre_q=.85f,.post_hz=1700,.post_db=1.7f,.post_q=.85f,
        .bright_hz=1900,.bright_db=1.0f,
        .recovery=1.55f,.power_knee=.53f,.sag_scale=.85f,.sag_attack_ms=7,.sag_release_ms=160,.power_shape=G_TUBE,
    },
    /* Regent: tight lows, sharper upper mids, less supply droop. */
    [FX_AMP_REGENT_800] = {
        .input_pad=.48f,.first_floor=.14f,.later_floor=.70f,.tone_after=1,
        .stages={TUBE(72,15500,1.2f,.12f),TUBE(110,12000,.70f,-.32f)},
        .pre_hz=1250,.pre_db=4.0f,.pre_q=.90f,.post_hz=1850,.post_db=3.0f,.post_q=.95f,
        .bright_hz=2400,.bright_db=3.2f,
        .recovery=4.0f,.power_knee=.88f,.sag_scale=.40f,.sag_attack_ms=7,.sag_release_ms=120,.power_shape=G_TUBE,
    },
    /* Solar: large, relatively clean iron, low fundamentals and dynamics. */
    [FX_AMP_SOLAR_MONOLITH] = {
        .input_pad=.50f,.first_floor=.33f,.later_floor=.85f,.tone_after=0,
        .stages={ROUND(16,15500,1.9f),ROUND(14,15000,1.65f)},
        .pre_hz=140,.pre_db=2.4f,.pre_q=.80f,.post_hz=260,.post_db=2.0f,.post_q=.75f,
        .bright_hz=2500,.bright_db=.3f,
        .recovery=4.6f,.power_knee=1.50f,.sag_scale=.20f,.sag_attack_ms=15,.sag_release_ms=120,.power_shape=G_ROUND,
    },
    /* Eclipse: dark asymmetric clipping, slow sag and power saturation. */
    [FX_AMP_ECLIPSE_DRONE] = {
        .input_pad=.50f,.first_floor=.23f,.later_floor=.75f,.tone_after=1,
        .stages={TUBE(14,7600,.82f,.24f),TUBE(18,5800,.58f,-.28f)},
        .pre_hz=150,.pre_db=4.2f,.pre_q=.80f,.post_hz=280,.post_db=4.5f,.post_q=.85f,
        .bright_hz=2000,.bright_db=0,
        .recovery=4.3f,.power_knee=.65f,.sag_scale=.95f,.sag_attack_ms=18,.sag_release_ms=260,.power_shape=G_TUBE,
    },
    /* Emerald: clean front stage, diode-like middle and tube recovery. */
    [FX_AMP_EMERALD_DELUXE] = {
        .input_pad=.50f,.first_floor=.20f,.later_floor=.66f,.tone_after=2,
        .stages={ROUND(32,15000,1.5f),DIODE(58,9500,.58f),TUBE(40,13500,1.40f,.10f)},
        .pre_hz=680,.pre_db=1.2f,.pre_q=.85f,.post_hz=2400,.post_db=2.0f,.post_q=.80f,
        .bright_hz=2600,.bright_db=1.5f,
        .recovery=4.0f,.power_knee=1.05f,.sag_scale=.48f,.sag_attack_ms=12,.sag_release_ms=150,.power_shape=G_ROUND,
    },
};
#undef TUBE
#undef ROUND
#undef DIODE
static inline float guitar_shape(float x,float knee,float bias,float idle,float slope,guitar_shape_t shape) {
    const float z=x/knee;
    if(shape==G_ROUND) return x/sqrtf(1.0f+z*z);
    if(shape==G_DIODE) return x/(1.0f+fabsf(z));
    return knee*(tanhf(z+bias)-idle)*slope;
}
static void update_voicing(fx_amp_state_t *amp, float sr) {
    const amp_voicing_t *v = &voicing[amp->type];
    for (int s = 0; s < AMP_MAX_PREAMP_STAGES; ++s) {
        amp->coupling_alpha[s] = pole_alpha(s == 0 ? v->input_hp :
            v->coupling_hp * (1.0f + 0.18f * (s - 1)), sr);
        amp->stage_lp_alpha[s] = pole_alpha(v->stage_lp / (1.0f + 0.12f * s), sr);
    }
    amp->dc_alpha = pole_alpha(8.0f, sr);
    amp->power_lp_alpha = pole_alpha(v->power_lp, sr);
    if (is_bass_amp(amp->type)) {
        const bass_voicing_t *b = bass_voice(amp->type);
        amp->bass_input_alpha = pole_alpha(v->input_hp, sr);
        amp->bass_split_alpha = pole_alpha(b->split_hz, sr);
        amp->bass_dirty_alpha = pole_alpha(b->dirty_lp_hz, sr);
        amp->dc_alpha = pole_alpha(4.0f, sr);
    }
    if (!is_bass_amp(amp->type)) {
        const guitar_voice_t *g=&guitar_voices[amp->type];
        for (int s=0;s<amp_configs[amp->type].num_stages;++s) {
            const guitar_stage_t *stage=&g->stages[s];
            amp->coupling_alpha[s]=pole_alpha(stage->hp,sr);
            amp->stage_lp_alpha[s]=pole_alpha(stage->lp,sr);
            amp->stage_idle[s]=tanhf(stage->bias);
            amp->stage_slope[s]=1.0f/(1.0f-amp->stage_idle[s]*amp->stage_idle[s]);
        }
        fx_biquad_peak(&amp->guitar_pre_focus,g->pre_hz,g->pre_db,g->pre_q,sr);
        fx_biquad_peak(&amp->guitar_post_focus,g->post_hz,g->post_db,g->post_q,sr);
        fx_biquad_highshelf(&amp->guitar_bright,g->bright_hz,g->bright_db,sr);
    }
    amp->voicing_sr = sr;
}

/* Physical TMB RC state-space model, independently derived by KCL from
 * Yeh/Smith Fig. 1. The input source is ideal, output is unloaded, as in
 * the analytical model in the paper. R1 is the treble pot; its wiper only
 * selects output, so the state matrix is independent of treble.
 *
 * Nodes: u=input, a=R4/C2/C3 junction, B=top of treble pot,
 * C=bottom of treble pot, D=mid-pot wiper. Capacitor voltages:
 * v0=u-B, v1=a-C, v2=a-D. Rb=bass+upper mid, Rd=lower mid.
 * KCL gives a, then currents through the three capacitors. */
static void tmb_equations(const tmb_components_t *p, double rb, double rd,
                          double t, const double v[3], double u,
                          double dv[3], double *out) {
    const double g1 = 1.0 / p->R1, g4 = 1.0 / p->R4, gd = 1.0 / rd;
    const double a = ((g1 + g4) * u + g1 * (v[1] - v[0]) + gd * v[2])
                   / (g1 + g4 + gd);
    const double i1 = g1 * (u - v[0] - a + v[1]);
    const double branch = (v[2] - v[1]) / rb;
    dv[0] = i1 / p->C1;
    dv[1] = (branch - i1) / p->C2;
    dv[2] = ((a - v[2]) * gd - branch) / p->C3;
    *out = t * (u - v[0]) + (1.0 - t) * (a - v[1]);
}

/* The trapezoidal (bilinear) integrators preserve capacitor state while
 * the controls move. Solve the 3x3 system only at control-rate updates,
 * not per audio sample. Partial pivoting and double precision avoid the
 * near-unit-circle cancellation of a direct-form third-order polynomial
 * at high oversampling rates. */
static void tmb_compute_coefficients(fx_tone_stack_3rd_t *ts,
                                     const tmb_components_t *p,
                                     double t, double m, double b, double sr) {
    /* 10% resistance at noon, typical audio-taper bass potentiometer. */
    const double l = (pow(81.0, b) - 1.0) / 80.0;
    const double rb = fmax(1.0, l * p->R2 + (1.0 - m) * p->R3);
    const double rd = fmax(1.0, m * p->R3);
    const double h = 0.5 / sr;
    double matrix[3][7] = {{0}};
    for (int j = 0; j < 3; ++j) {
        double v[3] = {0}, dv[3], out;
        v[j] = 1.0;
        tmb_equations(p, rb, rd, t, v, 0.0, dv, &out);
        ts->output_state[j] = out;
        for (int i = 0; i < 3; ++i) matrix[i][j] = (i == j ? 1.0 : 0.0) - h * dv[i];
        matrix[j][3 + j] = 1.0;
    }
    {
        const double zero[3] = {0};
        double dv[3];
        tmb_equations(p, rb, rd, t, zero, 1.0, dv, &ts->output_input);
        for (int i = 0; i < 3; ++i) matrix[i][6] = h * dv[i];
    }
    for (int j = 0; j < 3; ++j) {
        int pivot = j;
        for (int i = j + 1; i < 3; ++i)
            if (fabs(matrix[i][j]) > fabs(matrix[pivot][j])) pivot = i;
        for (int k = j; k < 7; ++k) {
            double tmp = matrix[j][k];
            matrix[j][k] = matrix[pivot][k];
            matrix[pivot][k] = tmp;
        }
        const double diagonal = matrix[j][j];
        /* Positive R/C values imply a nonsingular passive system. */
        for (int k = j; k < 7; ++k) matrix[j][k] /= diagonal;
        for (int i = 0; i < 3; ++i) if (i != j) {
            const double scale = matrix[i][j];
            for (int k = j; k < 7; ++k) matrix[i][k] -= scale * matrix[j][k];
        }
    }
    for (int i = 0; i < 3; ++i) {
        for (int j = 0; j < 3; ++j) ts->transition[i][j] = matrix[i][3 + j];
        ts->input[i] = matrix[i][6];
    }
}

static inline float tone_stack_3rd_process(fx_tone_stack_3rd_t *ts, float in) {
    double v[3], out = ts->output_input * in;
    for (int i = 0; i < 3; ++i)
        v[i] = ts->input[i] * in + ts->transition[i][0] * ts->z[0] +
               ts->transition[i][1] * ts->z[1] + ts->transition[i][2] * ts->z[2];
    for (int i = 0; i < 3; ++i) {
        out += ts->output_state[i] * v[i];
        ts->z[i] = 2.0 * v[i] - ts->z[i];
        if (fabs(ts->z[i]) < 1e-22) ts->z[i] = 0.0;
    }
    if (!isfinite(out) || fabs(out) > 100.0) {
        memset(ts->z, 0, sizeof(ts->z));
        return 0.0f;
    }
    return (float)out;
}

#ifdef WYLDTONE_NATIVE_TEST
/* Native regression hook: isolate the production circuit from saturation. */
float fx_amp_test_tone_sample(fx_amp_state_t *amp, float in) {
    return tone_stack_3rd_process(&amp->tone_stack, in);
}
#endif

static inline double pot(float x) {
    return fmin(0.99, fmax(0.01, x));
}

static void amp_update_tone_stack(fx_amp_state_t *amp, float sr) {
    const amp_model_config_t *cfg = &amp_configs[amp->type];
    const float *p = amp->smooth_params;
    const float bass = p[FX_AMP_PARAM_BASS], mid = p[FX_AMP_PARAM_MID];
    const float treble = p[FX_AMP_PARAM_TREBLE], presence = p[FX_AMP_PARAM_PRESENCE];
    const float cut = p[FX_AMP_PARAM_CUT], tone = p[FX_AMP_PARAM_TONE];
    switch (cfg->tone_topology) {
        case TONE_STACK_FENDER_TMB:
        case TONE_STACK_MARSHALL_TMB:
            tmb_compute_coefficients(&amp->tone_stack, &cfg->tmb,
                pot(treble), pot(mid), pot(bass), sr);
            break;
        case TONE_STACK_VOX_CUT:
            /* Voiced approximation of Top Boost + separate treble Cut,
             * rather than pretending the bass control is modeled elsewhere. */
            fx_biquad_lowshelf(&amp->tone_low, 180.0f, (bass - 0.5f) * 18.0f, sr);
            fx_biquad_peak(&amp->tone_mid, 720.0f, (mid - 0.5f) * 12.0f, 0.8f, sr);
            fx_biquad_highshelf(&amp->tone_high, 2400.0f, (treble - 0.5f) * 18.0f, sr);
            fx_biquad_lowpass(&amp->tone_simple, 1200.0f * powf(15.0f, 1.0f - cut), 0.707f, sr);
            break;
        case TONE_STACK_BASS_ACTIVE: {
            const bass_voicing_t *v = bass_voice(amp->type);
            fx_biquad_lowshelf(&amp->tone_low, v->bass_hz, (bass - 0.5f) * 24.0f, sr);
            fx_biquad_peak(&amp->tone_mid, v->mid_hz, (mid - 0.5f) * 24.0f, v->mid_q, sr);
            fx_biquad_highshelf(&amp->tone_high, v->treble_hz, (treble - 0.5f) * 24.0f, sr);
            break;
        }
        case TONE_STACK_TILT: {
            /* Complementary shelves: real bass/treble seesaw, not a
             * single high shelf mislabeled as tilt. */
            const float tilt = (tone - 0.5f) * 18.0f;
            fx_biquad_lowshelf(&amp->tone_low, 800.0f, -tilt, sr);
            fx_biquad_highshelf(&amp->tone_high, 800.0f, tilt, sr);
            break;
        }
    }
    fx_biquad_highshelf(&amp->presence_filter, cfg->presence_freq,
        (presence - 0.5f) * 16.0f, sr);
    amp->tone_cache[0] = bass;
    amp->tone_cache[1] = mid;
    amp->tone_cache[2] = treble;
    amp->tone_cache[3] = presence;
    amp->tone_cache[4] = cut;
    amp->tone_cache[5] = tone;
    amp->tone_sr = sr;
}

static inline bool tone_params_changed(const fx_amp_state_t *amp, float sr) {
    if (amp->tone_sr != sr) return true;
    const float *p = amp->smooth_params;
    const float current[6] = {p[FX_AMP_PARAM_BASS], p[FX_AMP_PARAM_MID],
        p[FX_AMP_PARAM_TREBLE], p[FX_AMP_PARAM_PRESENCE],
        p[FX_AMP_PARAM_CUT], p[FX_AMP_PARAM_TONE]};
    for (int i = 0; i < 6; ++i)
        if (fabsf(amp->tone_cache[i] - current[i]) > 0.00005f) return true;
    return false;
}

/* ── Init ─────────────────────────────────────────────────────── */

void fx_amp_init(fx_amp_state_t *amp, fx_amp_type_t type) {
    /* Preserve nothing — full reset */
    memset(amp, 0, sizeof(*amp));
    amp->type = type;

    /* Set defaults */
    amp->params[FX_AMP_PARAM_GAIN]     = 0.5f;
    amp->params[FX_AMP_PARAM_VOLUME]   = 0.5f;
    amp->params[FX_AMP_PARAM_BASS]     = 0.5f;
    amp->params[FX_AMP_PARAM_MID]      = 0.5f;
    amp->params[FX_AMP_PARAM_TREBLE]   = 0.5f;
    amp->params[FX_AMP_PARAM_PRESENCE] = 0.5f;
    amp->params[FX_AMP_PARAM_SAG]      = 0.3f;
    amp->params[FX_AMP_PARAM_MASTER]   = 0.5f;
    amp->params[FX_AMP_PARAM_TONE]     = 0.5f;
    amp->params[FX_AMP_PARAM_FEEDBACK] = 0.0f;

    amp->num_stages = amp_configs[type].num_stages;
    amp->sag_voltage = 1.0f;
    amp->power_envelope = 0.0f;
}

/* ── Dedicated bass DSP ────────────────────────────────────────── */

/* The complementary split is deliberately formed as high = input - low.
 * At unity wet gain the paths reconstruct without crossover combing or a
 * delay mismatch. Only the upper band enters the preamp waveshaper.
 * The final bass EQ and power stage act on the reunited signal; extreme
 * Master/Bass settings can still saturate the low end, as intended.
 * Gain is not a hidden low-end level control. */
static inline float process_bass_sample(fx_amp_state_t *amp, float in,
        float power_attack, float power_release, float sag_attack, float sag_release) {
    const bass_voicing_t *v = bass_voice(amp->type);
    const float *p = amp->smooth_params;
    const float gain = p[FX_AMP_PARAM_GAIN];
    const float master = p[FX_AMP_PARAM_MASTER];
    const float volume = p[FX_AMP_PARAM_VOLUME];
    float x = onepole_hp(in, &amp->bass_input_state, amp->bass_input_alpha);
    const float low = onepole_lp(x, &amp->bass_split_state, amp->bass_split_alpha);
    const float high = x - low;
    const float drive = 1.0f + v->drive_range * gain * gain;
    float dirty = high * drive;
    switch (amp->type) {
        case FX_AMP_HERITAGE_300:
            dirty = waveshape_asym(dirty);
            break;
        case FX_AMP_SOLID_800:
            dirty = bass_solid_shape(dirty);
            break;
        case FX_AMP_NORDIC_DRIVE:
            dirty = waveshape_high_gain(dirty);
            break;
        default: break;
    }
    // Partial makeup: more gain produces more harmonics, without an
    // unbounded output jump. Remove signal-dependent DC from dirty only.
    dirty /= sqrtf(drive);
    dirty = onepole_hp(dirty, &amp->bass_dirty_dc, amp->dc_alpha);
    dirty = onepole_lp(dirty, &amp->bass_dirty_lp, amp->bass_dirty_alpha);
    const float blend = v->blend_min + v->blend_range * gain;
    x = low + high + blend * (dirty - high);

    x = fx_biquad_process(&amp->tone_low, x);
    x = fx_biquad_process(&amp->tone_mid, x);
    x = fx_biquad_process(&amp->tone_high, x);
    x = fx_biquad_process(&amp->presence_filter, x);

    // Bass power stages deliberately have different headroom and sag.
    // Solid and Nordic remain clean at ordinary DI levels; Heritage has
    // a softer knee and noticeable supply compression when pushed.
    x *= v->power_gain * master * (0.75f + master);
    const float abs_x = fabsf(x);
    const float env_coeff = abs_x > amp->power_envelope ? power_attack : power_release;
    amp->power_envelope = env_coeff * amp->power_envelope + (1.0f - env_coeff) * abs_x;
    const float threshold = amp_configs[amp->type].power_threshold;
    if (amp->power_envelope > threshold)
        x *= sqrtf(threshold / amp->power_envelope);
    float target = 1.0f - fminf(amp->power_envelope, 1.5f) *
        p[FX_AMP_PARAM_SAG] * v->sag_scale * 0.5f;
    target = fminf(1.0f, fmaxf(0.3f, target));
    const float sag_coeff = target < amp->sag_voltage ? sag_attack : sag_release;
    amp->sag_voltage = sag_coeff * amp->sag_voltage + (1.0f - sag_coeff) * target;
    x *= amp->sag_voltage;
    if (amp->type == FX_AMP_HERITAGE_300) {
        x = v->power_headroom * tanhf(x / v->power_headroom);
    } else {
        x = v->power_headroom * bass_solid_shape(x / v->power_headroom);
    }
    x = onepole_hp(x, &amp->power_dc_state, amp->dc_alpha);
    x = onepole_lp(x, &amp->power_lp_state, amp->power_lp_alpha);
    return isfinite(x) ? x * (2.0f * volume * volume) : 0.0f;
}

/* ── Process ──────────────────────────────────────────────────── */

static inline float guitar_tone(fx_amp_state_t *amp,float x,tone_stack_topology_t topology) {
    if(topology==TONE_STACK_FENDER_TMB||topology==TONE_STACK_MARSHALL_TMB)
        return tone_stack_3rd_process(&amp->tone_stack,x);
    x=fx_biquad_process(&amp->tone_low,x);
    if(topology==TONE_STACK_VOX_CUT) x=fx_biquad_process(&amp->tone_mid,x);
    return fx_biquad_process(&amp->tone_high,x);
}
void fx_amp_process(fx_amp_state_t *amp, float *buf, int n, float sr) {
    const amp_model_config_t *cfg = &amp_configs[amp->type];
    const amp_voicing_t *voice = &voicing[amp->type];
    const bool bass_amp = is_bass_amp(amp->type);
    const guitar_voice_t *g = bass_amp ? NULL : &guitar_voices[amp->type];
    if (amp->voicing_sr != sr) update_voicing(amp, sr);
    if (amp->tone_sr != sr) {
        /* Start a new instance directly at its requested settings; the
         * adapter already crossfades amp-model / OS changes. */
        memcpy(amp->smooth_params, amp->params, sizeof(amp->params));
        amp_update_tone_stack(amp, sr);
        amp->tone_countdown = 0;
    }
    const float param_alpha = -expm1f(-1.0f / (0.012f * sr));
    const int control_interval = (int)fmaxf(1.0f, sr * 0.0005f);
    const float power_attack = expf(-1.0f / (0.002f * sr));
    const float power_release = expf(-1.0f / (0.050f * sr));
    const float sag_attack = expf(-1.0f / ((g ? g->sag_attack_ms*.001f : .010f) * sr));
    const float sag_release = expf(-1.0f / ((g ? g->sag_release_ms*.001f : .200f) * sr));

    for (int i = 0; i < n; ++i) {
        /* Smooth at the actual processing rate, independent of host blocks.
         * Tone matrix/biquads update at 2 kHz only while a control moves. */
        for (int p = 0; p < FX_AMP_PARAM_COUNT; ++p) {
            const float d = amp->params[p] - amp->smooth_params[p];
            amp->smooth_params[p] += fabsf(d) < 0.000001f ? d : param_alpha * d;
        }
        if (amp->tone_countdown <= 0) {
            if (tone_params_changed(amp, sr)) amp_update_tone_stack(amp, sr);
            amp->tone_countdown = control_interval;
        }
        --amp->tone_countdown;
        if (bass_amp) {
            buf[i] = process_bass_sample(amp, buf[i], power_attack, power_release,
                                        sag_attack, sag_release);
            continue;
        }
        const float *p = amp->smooth_params;
        const float gain = p[FX_AMP_PARAM_GAIN];
        const float master = p[FX_AMP_PARAM_MASTER];
        const float volume = p[FX_AMP_PARAM_VOLUME];
        /* Guitar DI reference pad (~6–7 dB). No AGC, no hard input clip.
         * Stages still respond to picking dynamics. */
        float x=fx_biquad_process(&amp->guitar_pre_focus,buf[i]*g->input_pad);
        const float bright=fx_biquad_process(&amp->guitar_bright,x);
        x+=(bright-x)*(1.0f-gain);
        const float first_drive=g->first_floor+(1.0f-g->first_floor)*gain*gain;
        const float later_drive=g->later_floor+(1.0f-g->later_floor)*gain;
        for(int s=0;s<cfg->num_stages;++s) {
            const guitar_stage_t *stage=&g->stages[s];
            x=onepole_hp(x,&amp->coupling_state[s],amp->coupling_alpha[s]);
            x=guitar_shape(x*cfg->stage_gains[s]*(s==0?first_drive:later_drive),
                           stage->knee,stage->bias,amp->stage_idle[s],amp->stage_slope[s],stage->shape);
            x=onepole_hp(x,&amp->dc_block_z1[s],amp->dc_alpha);
            x=onepole_lp(x,&amp->stage_lp_state[s],amp->stage_lp_alpha[s]);
            if(s==g->tone_after) x=guitar_tone(amp,x,cfg->tone_topology);
        }
        if(cfg->tone_topology==TONE_STACK_VOX_CUT)
            x=fx_biquad_process(&amp->tone_simple,x);
        x=fx_biquad_process(&amp->guitar_post_focus,x);
        x=fx_biquad_process(&amp->presence_filter,x);

        if (amp->type == FX_AMP_ECLIPSE_DRONE) {
            const float fb = p[FX_AMP_PARAM_FEEDBACK];
            x += tanhf(amp->feedback_z1) * fb * 0.25f;
            amp->feedback_z1 = tanhf(x) * 0.9f;
        }

        /* Master now drives the nonlinear power stage, rather than only
         * multiplying its output. Volume remains the post-power output trim.
         * This is a reduced virtual-analog model, not an output transformer
         * or complete negative-feedback circuit simulation. */
        x *= g->recovery * voice->power_drive * master * (0.5f + 1.5f * master);
        const float abs_x = fabsf(x);
        const float env_coeff = abs_x > amp->power_envelope ? power_attack : power_release;
        amp->power_envelope = env_coeff * amp->power_envelope + (1.0f - env_coeff) * abs_x;
        const float threshold = cfg->power_threshold;
        if (amp->power_envelope > threshold)
            x *= sqrtf(threshold / amp->power_envelope);

        float target_voltage = 1.0f - fminf(amp->power_envelope, 1.5f) *
            p[FX_AMP_PARAM_SAG] * g->sag_scale * 0.5f;
        target_voltage = fminf(1.0f, fmaxf(0.3f, target_voltage));
        const float sag_coeff = target_voltage < amp->sag_voltage ? sag_attack : sag_release;
        amp->sag_voltage = sag_coeff * amp->sag_voltage + (1.0f - sag_coeff) * target_voltage;
        x = guitar_shape(x * amp->sag_voltage / g->power_knee, 1.0f, 0.0f,
                         0.0f, 1.0f, g->power_shape);
        x = onepole_hp(x, &amp->power_dc_state, amp->dc_alpha);
        x = onepole_lp(x, &amp->power_lp_state, amp->power_lp_alpha);
        /* Fixed post-power calibration leaves headroom for cabinet IRs and
         * the host. Previously full Volume added +6 dB after tanh, so
         * downstream converters could clip even when the amp itself was
         * numerically stable. A linear trim is easier to set by ear.
         * Do not add a limiter or normalize the player's dynamics.
         * Bass voicings retain their separate calibrated output path. */
        buf[i] = isfinite(x) ? x * (0.45f * volume) : 0.0f;
    }
}

/* ── Amp metadata ─────────────────────────────────────────────── */

static const char *amp_type_names[FX_AMP_COUNT] = {
    "Fullerton Clean",
    "British Crunch",
    "Southwest Lead",
    "Essex Chime",
    "Tweed Blues",
    "Meridian High Gain",
    "Citrus Roar",
    "Citrus Terror",
    "Regent 800",
    "Solar Monolith",
    "Eclipse Drone",
    "Emerald Ratrod Deluxe",
    "Heritage 300 (Bass)",
    "Solid 800 (Bass)",
    "Nordic Drive (Bass)",
};

static const char *amp_param_names[FX_AMP_PARAM_COUNT] = {
    "Gain", "Volume", "Bass", "Mid", "Treble",
    "Presence", "Sag", "Master", "Bright", "Cut",
    "Tone", "Feedback",
};

int fx_amp_get_param_count(fx_amp_type_t type) {
    switch (type) {
        case FX_AMP_FULLERTON_CLEAN:    return 7;
        case FX_AMP_BRIT_CRUNCH:        return 8;
        case FX_AMP_SOUTHWEST_LEAD:     return 8;
        case FX_AMP_ESSEX_CHIME:        return 7;
        case FX_AMP_TWEED_BLUES:        return 6;
        case FX_AMP_MERIDIAN_HIGH_GAIN: return 7;
        case FX_AMP_CITRUS_ROAR:        return 5;
        case FX_AMP_CITRUS_TERROR:      return 3;
        case FX_AMP_REGENT_800:         return 7;
        case FX_AMP_SOLAR_MONOLITH:     return 6;
        case FX_AMP_ECLIPSE_DRONE:      return 6;
        case FX_AMP_EMERALD_DELUXE:     return 7;
        case FX_AMP_HERITAGE_300:       return 8;
        case FX_AMP_SOLID_800:          return 8;
        case FX_AMP_NORDIC_DRIVE:       return 8;
        default: return 0;
    }
}

const char *fx_amp_get_param_name(fx_amp_type_t type, fx_amp_param_t param) {
    (void)type;
    if (param < 0 || param >= FX_AMP_PARAM_COUNT) return "?";
    return amp_param_names[param];
}

const char *fx_amp_get_type_name(fx_amp_type_t type) {
    if (type < 0 || type >= FX_AMP_COUNT) return "?";
    return amp_type_names[type];
}
