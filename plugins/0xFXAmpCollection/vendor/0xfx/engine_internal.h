/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Dan Michael
 * Narrow, derived 0xFX engine_internal.h header for standalone amp DSP.
 * Original: https://github.com/averagenative/0xFX (commit 5b248779c96dce6e64d0ed29cfa598014dc4d3c4)
 * See ../../licenses/0xFX-MIT.txt. No original 0xFX host/GUI/IR/FFT dependencies.
 */
#ifndef WYLDTONE_0XFX_AMP_INTERNAL_H
#define WYLDTONE_0XFX_AMP_INTERNAL_H
#include <stdbool.h>
#include <stdint.h>
#include <stddef.h>
#include <string.h>
#include <math.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    FX_AMP_FULLERTON_CLEAN = 0,
    FX_AMP_BRIT_CRUNCH,
    FX_AMP_SOUTHWEST_LEAD,
    FX_AMP_ESSEX_CHIME,
    FX_AMP_TWEED_BLUES,
    FX_AMP_MERIDIAN_HIGH_GAIN,
    FX_AMP_CITRUS_ROAR,
    FX_AMP_CITRUS_TERROR,
    FX_AMP_REGENT_800,
    FX_AMP_SOLAR_MONOLITH,
    FX_AMP_ECLIPSE_DRONE,
    FX_AMP_EMERALD_DELUXE,
    // Append only: existing guitar model choice indices remain stable.
    FX_AMP_HERITAGE_300,
    FX_AMP_SOLID_800,
    FX_AMP_NORDIC_DRIVE,
    FX_AMP_COUNT
} fx_amp_type_t;

typedef enum {
    FX_AMP_PARAM_GAIN = 0,
    FX_AMP_PARAM_VOLUME,
    FX_AMP_PARAM_BASS,
    FX_AMP_PARAM_MID,
    FX_AMP_PARAM_TREBLE,
    FX_AMP_PARAM_PRESENCE,
    FX_AMP_PARAM_SAG,
    FX_AMP_PARAM_MASTER,
    FX_AMP_PARAM_BRIGHT,
    FX_AMP_PARAM_CUT,
    FX_AMP_PARAM_TONE,
    FX_AMP_PARAM_FEEDBACK,
    FX_AMP_PARAM_COUNT
} fx_amp_param_t;

typedef struct {
    double b0,b1,b2,a1,a2;
    double z1,z2;
} fx_biquad_t;

#define AMP_MAX_PREAMP_STAGES 4
#define AMP_TONE_BANDS 3

typedef struct {
    // Trapezoidal physical capacitor states and precomputed 3x3 solve.
    double transition[3][3], input[3];
    double output_state[3], output_input;
    double z[3];
} fx_tone_stack_3rd_t;

typedef struct {
    fx_amp_type_t type;
    float params[FX_AMP_PARAM_COUNT];
    float dc_block_z1[AMP_MAX_PREAMP_STAGES];
    float coupling_state[AMP_MAX_PREAMP_STAGES], stage_lp_state[AMP_MAX_PREAMP_STAGES];
    float coupling_alpha[AMP_MAX_PREAMP_STAGES], stage_lp_alpha[AMP_MAX_PREAMP_STAGES];
    float power_dc_state, power_lp_state, power_lp_alpha, dc_alpha, voicing_sr;
    float smooth_params[FX_AMP_PARAM_COUNT];
    // Guitar stage-specific plate bias and pre/post voicing.
    float stage_idle[AMP_MAX_PREAMP_STAGES], stage_slope[AMP_MAX_PREAMP_STAGES];
    fx_biquad_t guitar_pre_focus, guitar_post_focus, guitar_bright;
    // Dedicated bass path: complementary split, dirty-band voicing, power.
    float bass_input_state, bass_split_state, bass_dirty_dc, bass_dirty_lp;
    float bass_input_alpha, bass_split_alpha, bass_dirty_alpha;
    int tone_countdown;
    int num_stages;
    fx_tone_stack_3rd_t tone_stack;
    fx_biquad_t tone_simple, tone_low, tone_mid, tone_high;
    fx_biquad_t presence_filter;
    float tone_sr;
    float tone_cache[6];
    float power_envelope;
    float sag_voltage;
    float feedback_z1;
} fx_amp_state_t;

void fx_amp_init(fx_amp_state_t* amp, fx_amp_type_t type);
void fx_amp_process(fx_amp_state_t* amp, float* buf, int n, float sr);
#ifdef WYLDTONE_NATIVE_TEST
float fx_amp_test_tone_sample(fx_amp_state_t* amp, float in);
#endif
int fx_amp_get_param_count(fx_amp_type_t type);
const char* fx_amp_get_param_name(fx_amp_type_t type, fx_amp_param_t param);
const char* fx_amp_get_type_name(fx_amp_type_t type);

void fx_biquad_lowshelf(fx_biquad_t* bq, float freq, float gain_db, float sr);
void fx_biquad_highshelf(fx_biquad_t* bq, float freq, float gain_db, float sr);
void fx_biquad_peak(fx_biquad_t* bq, float freq, float gain_db, float q, float sr);
void fx_biquad_highpass(fx_biquad_t* bq, float freq, float q, float sr);
void fx_biquad_lowpass(fx_biquad_t* bq, float freq, float q, float sr);

static inline float fx_biquad_process(fx_biquad_t* bq, float in) {
    double out = bq->b0 * in + bq->z1;
    bq->z1 = bq->b1 * in - bq->a1 * out + bq->z2;
    bq->z2 = bq->b2 * in - bq->a2 * out;
    if (bq->z1 > -1e-15f && bq->z1 < 1e-15f) bq->z1 = 0.0f;
    if (bq->z2 > -1e-15f && bq->z2 < 1e-15f) bq->z2 = 0.0f;
    return (float)out;
}

#ifdef __cplusplus
} /* extern "C" */
#endif
#endif
