/* SPDX-License-Identifier: LGPL-2.1-or-later */
/*
 * gm168_capture_policy.h — pure capture-selection policy for the GM168
 * quality gate: conservative dual-frame picking, block-local pre-stretch
 * raw ranking score, and a conservative pre-stretch signal floor.
 *
 * Kept free of GLib, libfprint, and libm so the standalone contract test
 * (tests/test_timeouts.c) exercises the exact helpers the driver uses, with
 * deterministic synthetic buffers only.
 *
 * Invariants:
 *   - Raw ranks <= 0 mean "no rank" (flat, pure step edge, NULL, or
 *     saturated input); gm168_raw_rank() itself never calls into the
 *     post-stretch gate.
 *   - The raw rank is in uncalibrated 12-bit variance units and must never
 *     be compared against GM168_QUALITY_THRESH (that gate stays on the
 *     post-stretch std-dev in gm168_quality_metric in goodix_gm168.c).
 *   - When a background frame is available, gm168_raw_signal_ok() enforces
 *     a separate pre-stretch signal floor (GM168_RAW_RANK_MIN_DEFAULT) so
 *     weak ~143-level noise frames are not stretched into fake quality.
 *   - No sqrt / libm calls: block variance is returned as-is.
 */
#pragma once

#include <stdint.h>
#include <stddef.h>

/* ---- Background capture gate ------------------------------------------- */

/* Provisional minimum mean 12-bit level of an averaged dark frame accepted
 * as the background reference. Retuned 2200 -> 2500 after owner-observed
 * partial-contact backgrounds passed the old gate on one device. This is not
 * a cross-device calibration. Override via $GM168_BG_MIN_MEAN when validating
 * other hardware (see gm168_bg_min_mean()). */
#define GM168_BG_MIN_MEAN_DEFAULT 2500

/* ---- Dual-capture selection --------------------------------------------- */

/*
 * Pick between dual frame #1 and frame #2. Post-stretch quality determines
 * usability; the pre-stretch raw rank only orders two usable frames.
 * Conservative: the settled second frame wins unless the first clearly beats
 * it.
 *
 *   q2 <= 0               -> 1  (second unusable: take first)
 *   q1 <= 0 && q2 > 0     -> 2  (first unusable: take second)
 *   rank2 >= 0.80 * rank1 -> 2  (includes ties: settled frame wins)
 *   otherwise             -> 1  (clear first-frame win)
 *
 * NaN quality is treated as unusable. A zero raw rank is valid for a usable
 * frame and ties another zero rank; it must not be confused with q == 0.
 * The returned value is only 1 or 2 and implies no ownership.
 */
static inline int
gm168_dual_pick (float q1, float q2, float rank1, float rank2)
{
    if (!(q2 > 0.0f))
        return 1;
    if (!(q1 > 0.0f))
        return 2;
    if (!(rank1 >= 0.0f))
        rank1 = 0.0f;
    if (!(rank2 >= 0.0f))
        rank2 = 0.0f;
    /* Express the 0.80 margin as 4/5 to avoid a rounded 0.80f constant.
     * At the representable 100/80 test boundary the second frame wins. */
    if (rank2 * 5.0f >= rank1 * 4.0f)
        return 2;
    return 1;
}

/* A high raw variance must not rescue a frame rejected by the post-stretch
 * saturation/quality gate. The driver keeps such frames only for the existing
 * all-zero fallback, with an effective selection rank of zero. */
static inline float
gm168_effective_rank (float post_quality, float raw_rank)
{
    return (post_quality > 0.0f && raw_rank > 0.0f) ? raw_rank : 0.0f;
}

/* ---- Pre-stretch raw rank & signal floor -------------------------------- */

/* Raw 12-bit saturation limits. Values clamped at either rail by the ADC
 * carry no ridge information. */
#define GM168_RAW_SAT_LOW   0x0000u
#define GM168_RAW_SAT_HIGH  0x0fffu

/* Fraction of central-crop pixels allowed to sit on a saturation rail
 * before the whole frame is rejected (mirrors the 30% post-stretch gate in
 * gm168_quality_metric()). */
#define GM168_RAW_RANK_SAT_LIMIT 0.30f

/* Non-overlapping local block geometry for gm168_raw_rank().
 * On the native 80x64 sensor, the central crop (x: [16, 64), y: [8, 56))
 * is 48x48, which partitions cleanly into a 6x6 grid of 8x8 blocks (36
 * blocks total). Each 8x8 block spans ~0.41 mm (~1 full fingerprint ridge
 * period at ~19.685 px/mm) so real ridges yield full local variance while
 * global contact-edge steps and slow shading gradients are suppressed. */
#define GM168_RAW_RANK_BLOCK_PX   8
#define GM168_RAW_RANK_MAX_BLOCKS 256

/*
 * Provisional pre-stretch minimum raw-rank floor in 12-bit variance units
 * (for use when self->background != NULL; overridable via $GM168_RAW_RANK_MIN,
 * with <= 0 disabling the check).
 *
 * Calibration against synthetic 12-bit ADC spans (8x8 block-local variance):
 *   - Observed weak/noise frames: var ~ 143 (RMS ~ 12 ADC counts); even
 *     uniform [-25, +25] ADC noise (50 counts p-p) has var = 208.3, and
 *     lower-half block aggregation keeps pure white noise tightly below 250.
 *   - Light/dry finger touches: synthetic ridges of just 60..100 ADC counts
 *     peak-to-peak (+/-30..50 counts, vs 400..800 on normal 20k..75k touches)
 *     produce sinusoidal var = 450..1250 (square var = 900..2500). Even with
 *     25% of the central crop dry/weak, +/-40 sinusoidal ridges yield a
 *     lower-half mean of ~470.
 *   - Floor 400 (RMS 20 ADC counts) leaves ~2.8x headroom above ~143 noise
 *     while preserving light/dry touches and remaining 50x below the 20k
 *     normal floor. This is a provisional single-device estimate, not a
 *     cross-device calibration.
 */
#define GM168_RAW_RANK_MIN_DEFAULT 400

/*
 * Pre-stretch signal floor predicate.
 *   - min_rank <= 0.0f disables the floor while still rejecting negative or
 *     NaN raw_rank values.
 *   - min_rank > 0.0f requires raw_rank >= min_rank (NaN fails closed).
 * Returns 1 when the signal passes, 0 otherwise.
 */
static inline int
gm168_raw_signal_ok (float raw_rank, float min_rank)
{
    if (min_rank <= 0.0f)
        return raw_rank >= 0.0f;
    return raw_rank >= min_rank;
}

static inline double
gm168_crop_block_var (const uint16_t *raw,
                      const uint16_t *bg,
                      int             width,
                      int             bx,
                      int             by,
                      int             bw,
                      int             bh)
{
    double sum = 0.0;
    double sse = 0.0;
    double mean;
    size_t block_n = (size_t) bw * (size_t) bh;
    int y, x;

    for (y = by; y < by + bh; y++) {
        for (x = bx; x < bx + bw; x++) {
            size_t i = (size_t) y * (size_t) width + (size_t) x;
            sum += bg ? (double) ((int32_t) raw[i] - (int32_t) bg[i])
                      : (double) raw[i];
        }
    }

    mean = sum / (double) block_n;

    for (y = by; y < by + bh; y++) {
        for (x = bx; x < bx + bw; x++) {
            size_t i = (size_t) y * (size_t) width + (size_t) x;
            double d = (bg ? (double) ((int32_t) raw[i] - (int32_t) bg[i])
                           : (double) raw[i]) - mean;
            sse += d * d;
        }
    }

    return sse / (double) block_n;
}

static inline void
gm168_sort_doubles (double *vals, size_t n)
{
    size_t i;

    for (i = 1; i < n; i++) {
        double v = vals[i];
        size_t j = i;
        while (j > 0 && vals[j - 1] > v) {
            vals[j] = vals[j - 1];
            j--;
        }
        vals[j] = v;
    }
}

/*
 * Relative ranking score of a freshly decoded 12-bit raw frame, computed
 * BEFORE the envelope stretch so the aggressive per-pixel normalisation
 * cannot bias the comparison. Used for dual-capture ordering and (when bg is
 * present) the conservative gm168_raw_signal_ok() noise floor.
 *
 * Math (block-local lower-half mean):
 *   1. Inspect the central crop (x: [width/5, width - width/5),
 *      y: [height/8, height - height/8)). If > 30% of crop pixels sit on a
 *      12-bit rail (<= 0x0000 or >= 0x0FFF), return 0.0f.
 *   2. Partition the central crop into centered non-overlapping 8x8 blocks
 *      (6x6 = 36 blocks on 80x64; step scales in multiples of 8 only if a
 *      larger geometry would exceed GM168_RAW_RANK_MAX_BLOCKS, or falls back
 *      to a single block if the crop is narrower/shorter than 8 px).
 *   3. In each block, compute population variance of (raw - bg) (or raw
 *      directly when bg == NULL) after subtracting THAT block's own mean.
 *      Local mean subtraction removes global contact-step offsets between
 *      empty glass and finger, as well as slow hover/shading gradients.
 *   4. Sort the block variances ascending v[0] <= ... <= v[n-1] and return
 *      the mean of the lower half v[0 .. max(1, n/2) - 1] (lowest 18 of 36
 *      blocks on 80x64):
 *        - Boundary-step blocks (high variance across the finger edge) fall
 *          into the upper half and are excluded completely.
 *        - Half-empty / partial touches (<= 50% ridge coverage) have all
 *          lower-half blocks on empty glass and collapse toward noise/0.
 *        - Partial touches covering 50%..100% scale smoothly as (2f - 1)*V
 *          without a discontinuous cliff and cannot outscore uniform
 *          full-sensor ridges of comparable contrast, while averaging 18
 *          blocks tolerates isolated dry spots or pores.
 *
 * The result is always finite (12/16-bit bounded inputs, double two-pass
 * accumulation) and never compared against GM168_QUALITY_THRESH.
 */
static inline float
gm168_raw_rank (const uint16_t *raw,
                const uint16_t *bg,
                int             width,
                int             height)
{
    int x0, x1, y0, y1, crop_w, crop_h;
    int bw, bh, nx, ny, ox, oy;
    size_t crop_n, sat = 0, n_blocks = 0, keep, b;
    double block_vars[GM168_RAW_RANK_MAX_BLOCKS];
    double acc = 0.0, agg;
    int y, x, gy, gx;

    if (!raw || width <= 0 || height <= 0)
        return 0.0f;

    x0 = width / 5;
    x1 = width - width / 5;
    y0 = height / 8;
    y1 = height - height / 8;
    crop_w = x1 - x0;
    crop_h = y1 - y0;
    if (crop_w <= 0 || crop_h <= 0)
        return 0.0f;

    crop_n = (size_t) crop_w * (size_t) crop_h;

    for (y = y0; y < y1; y++) {
        for (x = x0; x < x1; x++) {
            size_t i = (size_t) y * (size_t) width + (size_t) x;
            uint16_t v = raw[i];
            if (v <= GM168_RAW_SAT_LOW || v >= GM168_RAW_SAT_HIGH)
                sat++;
        }
    }

    if ((double) sat / (double) crop_n > (double) GM168_RAW_RANK_SAT_LIMIT)
        return 0.0f;

    if (crop_w < GM168_RAW_RANK_BLOCK_PX || crop_h < GM168_RAW_RANK_BLOCK_PX) {
        agg = gm168_crop_block_var (raw, bg, width, x0, y0, crop_w, crop_h);
        if (!(agg > 0.0))
            return 0.0f;
        return (float) agg;
    }

    bw = GM168_RAW_RANK_BLOCK_PX;
    bh = GM168_RAW_RANK_BLOCK_PX;
    while ((size_t) (crop_w / bw) * (size_t) (crop_h / bh) >
           GM168_RAW_RANK_MAX_BLOCKS) {
        if (crop_w / bw >= crop_h / bh && bw <= crop_w - GM168_RAW_RANK_BLOCK_PX)
            bw += GM168_RAW_RANK_BLOCK_PX;
        else if (bh <= crop_h - GM168_RAW_RANK_BLOCK_PX)
            bh += GM168_RAW_RANK_BLOCK_PX;
        else
            break;
    }

    nx = crop_w / bw;
    ny = crop_h / bh;
    if (nx <= 0 || ny <= 0)
        return 0.0f;

    /* Center the non-overlapping block grid inside the central crop. */
    ox = x0 + (crop_w - nx * bw) / 2;
    oy = y0 + (crop_h - ny * bh) / 2;

    for (gy = 0; gy < ny && n_blocks < GM168_RAW_RANK_MAX_BLOCKS; gy++) {
        for (gx = 0; gx < nx && n_blocks < GM168_RAW_RANK_MAX_BLOCKS; gx++) {
            block_vars[n_blocks++] =
                gm168_crop_block_var (raw, bg, width,
                                      ox + gx * bw, oy + gy * bh, bw, bh);
        }
    }

    if (n_blocks == 0)
        return 0.0f;

    gm168_sort_doubles (block_vars, n_blocks);
    keep = (n_blocks > 1) ? (n_blocks / 2) : 1;
    for (b = 0; b < keep; b++)
        acc += block_vars[b];
    agg = acc / (double) keep;

    /* agg <= 0 covers flat/step-only frames; !(agg > 0) catches any NaN. */
    if (!(agg > 0.0))
        return 0.0f;
    return (float) agg;
}
