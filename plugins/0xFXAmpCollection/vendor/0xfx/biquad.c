/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Dan Michael
 * Vendored from averagenative/0xFX at 5b248779c96dce6e64d0ed29cfa598014dc4d3c4.
 * See ../../licenses/0xFX-MIT.txt for the complete MIT license.
 */
/*
 * 0xFX — Biquad filter coefficient calculations
 *
 * Standard RBJ Audio EQ Cookbook formulas.
 * Processing is inline in engine_internal.h (fx_biquad_process).
 */
#include "engine_internal.h"

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

void fx_biquad_lowpass(fx_biquad_t *bq, float freq, float q, float sr) {
    double w0 = 2.0 * M_PI * fmin((double)freq, 0.45 * sr) / sr;
    double sinw = sin(w0);
    double cosw = cos(w0);
    double alpha = sinw / (2.0f * q);
    double a0 = 1.0f + alpha;

    bq->b0 = ((1.0f - cosw) / 2.0f) / a0;
    bq->b1 = (1.0f - cosw) / a0;
    bq->b2 = ((1.0f - cosw) / 2.0f) / a0;
    bq->a1 = (-2.0f * cosw) / a0;
    bq->a2 = (1.0f - alpha) / a0;
}

void fx_biquad_highpass(fx_biquad_t *bq, float freq, float q, float sr) {
    double w0 = 2.0 * M_PI * fmin((double)freq, 0.45 * sr) / sr;
    double sinw = sin(w0);
    double cosw = cos(w0);
    double alpha = sinw / (2.0f * q);
    double a0 = 1.0f + alpha;

    bq->b0 = ((1.0f + cosw) / 2.0f) / a0;
    bq->b1 = (-(1.0f + cosw)) / a0;
    bq->b2 = ((1.0f + cosw) / 2.0f) / a0;
    bq->a1 = (-2.0f * cosw) / a0;
    bq->a2 = (1.0f - alpha) / a0;
}

void fx_biquad_peak(fx_biquad_t *bq, float freq, float gain_db, float q, float sr) {
    double A = pow(10.0f, gain_db / 40.0f);
    double w0 = 2.0 * M_PI * fmin((double)freq, 0.45 * sr) / sr;
    double sinw = sin(w0);
    double cosw = cos(w0);
    double alpha = sinw / (2.0f * q);
    double a0 = 1.0f + alpha / A;

    bq->b0 = (1.0f + alpha * A) / a0;
    bq->b1 = (-2.0f * cosw) / a0;
    bq->b2 = (1.0f - alpha * A) / a0;
    bq->a1 = (-2.0f * cosw) / a0;
    bq->a2 = (1.0f - alpha / A) / a0;
}

void fx_biquad_lowshelf(fx_biquad_t *bq, float freq, float gain_db, float sr) {
    double A = pow(10.0f, gain_db / 40.0f);
    double w0 = 2.0 * M_PI * fmin((double)freq, 0.45 * sr) / sr;
    double sinw = sin(w0);
    double cosw = cos(w0);
    double alpha = sinw / 2.0f * sqrt((A + 1.0f / A) * (1.0f / 0.707f - 1.0f) + 2.0f);
    double sqA = 2.0f * sqrt(A) * alpha;
    double a0 = (A + 1.0f) + (A - 1.0f) * cosw + sqA;

    bq->b0 = (A * ((A + 1.0f) - (A - 1.0f) * cosw + sqA)) / a0;
    bq->b1 = (2.0f * A * ((A - 1.0f) - (A + 1.0f) * cosw)) / a0;
    bq->b2 = (A * ((A + 1.0f) - (A - 1.0f) * cosw - sqA)) / a0;
    bq->a1 = (-2.0f * ((A - 1.0f) + (A + 1.0f) * cosw)) / a0;
    bq->a2 = ((A + 1.0f) + (A - 1.0f) * cosw - sqA) / a0;
}

void fx_biquad_highshelf(fx_biquad_t *bq, float freq, float gain_db, float sr) {
    double A = pow(10.0f, gain_db / 40.0f);
    double w0 = 2.0 * M_PI * fmin((double)freq, 0.45 * sr) / sr;
    double sinw = sin(w0);
    double cosw = cos(w0);
    double alpha = sinw / 2.0f * sqrt((A + 1.0f / A) * (1.0f / 0.707f - 1.0f) + 2.0f);
    double sqA = 2.0f * sqrt(A) * alpha;
    double a0 = (A + 1.0f) - (A - 1.0f) * cosw + sqA;

    bq->b0 = (A * ((A + 1.0f) + (A - 1.0f) * cosw + sqA)) / a0;
    bq->b1 = (-2.0f * A * ((A - 1.0f) + (A + 1.0f) * cosw)) / a0;
    bq->b2 = (A * ((A + 1.0f) + (A - 1.0f) * cosw - sqA)) / a0;
    bq->a1 = (2.0f * ((A - 1.0f) - (A + 1.0f) * cosw)) / a0;
    bq->a2 = ((A + 1.0f) - (A - 1.0f) * cosw - sqA) / a0;
}
