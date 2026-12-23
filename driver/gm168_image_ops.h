/* SPDX-License-Identifier: LGPL-2.1-or-later */
/*
 * gm168_image_ops.h — pure, rotationally isotropic ridge preprocessing and
 * pixel-centered 2x Catmull-Rom bicubic upscaling for the Goodix GM168SEC.
 *
 * Kept free of GLib, USB, and device state so unit tests exercise the exact
 * production transforms on deterministic synthetic buffers without large
 * stack allocations (all frame-sized scratch buffers are caller-supplied).
 */
#pragma once

#include <math.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>

/* Lossless 12-bit background subtraction recentering.
 * With raw and bg in [0, 0x0FFF], (raw - bg) spans [-4095, +4095]; adding
 * 0x1000 keeps every difference inside [1, 0x1FFF] without clipping strong
 * wet/high-pressure touches where (bg - raw) exceeds 2048. */
#define GM168_BG_SUB_OFFSET 0x1000
#define GM168_BG_SUB_MAX    0x1FFF

/* Isotropic 2D Gaussian local ridge normalization parameters on the native
 * 80x64 (~19.685 px/mm, ~8..9 px ridge period) grid:
 *   - MEAN_SIGMA = 3.8 px (radius 12) removes DC contact-dome offset and slow
 *     pressure falloff identically across all 0..360 deg ridge orientations.
 *   - VAR_SIGMA  = 4.2 px (radius 13) estimates local RMS ridge energy smoothly.
 *   - EPS        = 28.0 (12-bit ADC counts) Wiener noise-damping floor: keeps
 *     empty-glass thermal noise near neutral 0x80 (tile std-dev < 25) without
 *     hard mask step cliffs while preserving light/dry touches.
 *   - KNEE / GAIN: soft rational S-curve s = z / sqrt(1 + 0.32 * z^2) scaled
 *     by 96.0 utilizes full 8-bit contrast without flat rail saturation. */
#define GM168_ISO_MEAN_SIGMA  3.8
#define GM168_ISO_MEAN_RADIUS 12
#define GM168_ISO_VAR_SIGMA   4.2
#define GM168_ISO_VAR_RADIUS  13
#define GM168_ISO_MAX_RADIUS  13
#define GM168_ISO_NORM_EPS    28.0
#define GM168_ISO_NORM_KNEE   0.32
#define GM168_ISO_NORM_GAIN   96.0

/* Sanity cap on dimensions accepted by pure helpers to prevent size overflow. */
#define GM168_IMAGE_OPS_MAX_DIM 4096

static inline size_t
gm168_iso_gaussian_normalize_scratch_len (int width, int height)
{
    if (width <= 0 || height <= 0 ||
        width > GM168_IMAGE_OPS_MAX_DIM || height > GM168_IMAGE_OPS_MAX_DIM)
        return 0;
    return (size_t) 4 * (size_t) width * (size_t) height;
}

static inline size_t
gm168_resize_2x_bicubic_scratch_len (int src_w, int src_h)
{
    if (src_w <= 0 || src_h <= 0 ||
        src_w > GM168_IMAGE_OPS_MAX_DIM || src_h > GM168_IMAGE_OPS_MAX_DIM)
        return 0;
    return (size_t) src_h * (size_t) src_w * (size_t) 2;
}

/* Lossless FPN background subtraction: recenter (raw - bg) at 0x1000 and clamp
 * to [0, 0x1FFF]. Pass-through copy when bg == NULL. */
static inline int
gm168_bg_subtract_u16 (const uint16_t *raw,
                       const uint16_t *bg,
                       uint16_t       *out,
                       size_t          n)
{
    size_t i;

    if (!raw || !out || n == 0 || n > SIZE_MAX / sizeof (uint16_t))
        return -1;

    if (!bg) {
        if (out != raw)
            memcpy (out, raw, sizeof (uint16_t) * n);
        return 0;
    }

    for (i = 0; i < n; i++) {
        int32_t d = (int32_t) raw[i] - (int32_t) bg[i] + GM168_BG_SUB_OFFSET;
        if (d < 0)
            d = 0;
        if (d > GM168_BG_SUB_MAX)
            d = GM168_BG_SUB_MAX;
        out[i] = (uint16_t) d;
    }
    return 0;
}

static inline int
gm168_reflect101_idx (int idx, int len)
{
    if (len <= 1)
        return 0;
    while (idx < 0 || idx >= len) {
        if (idx < 0)
            idx = -idx;
        if (idx >= len)
            idx = 2 * len - 2 - idx;
    }
    return idx;
}

static inline int
gm168_clamp_idx (int idx, int len)
{
    if (idx < 0)
        return 0;
    if (idx >= len)
        return len - 1;
    return idx;
}

static inline void
gm168_gaussian_blur_sep_f64 (const double *src,
                             double       *dst,
                             double       *tmp,
                             int           width,
                             int           height,
                             double        sigma,
                             int           radius)
{
    double kernel[2 * GM168_ISO_MAX_RADIUS + 1];
    double inv_two_sigma2;
    double ksum = 0.0;
    int d, y, x;

    if (radius < 0 || radius > GM168_ISO_MAX_RADIUS || !(sigma > 0.0))
        return;
    inv_two_sigma2 = 1.0 / (2.0 * sigma * sigma);

    for (d = -radius; d <= radius; d++) {
        double w = exp (-((double) (d * d)) * inv_two_sigma2);
        kernel[d + radius] = w;
        ksum += w;
    }
    for (d = 0; d <= 2 * radius; d++)
        kernel[d] /= ksum;

    for (y = 0; y < height; y++) {
        const double *row_in = src + (size_t) y * (size_t) width;
        double *row_tmp = tmp + (size_t) y * (size_t) width;
        for (x = 0; x < width; x++) {
            double acc = 0.0;
            for (d = -radius; d <= radius; d++) {
                int rx = gm168_reflect101_idx (x + d, width);
                acc += kernel[d + radius] * row_in[rx];
            }
            row_tmp[x] = acc;
        }
    }

    for (y = 0; y < height; y++) {
        double *row_out = dst + (size_t) y * (size_t) width;
        for (x = 0; x < width; x++) {
            double acc = 0.0;
            for (d = -radius; d <= radius; d++) {
                int ry = gm168_reflect101_idx (y + d, height);
                acc += kernel[d + radius] *
                       tmp[(size_t) ry * (size_t) width + (size_t) x];
            }
            row_out[x] = acc;
        }
    }
}

/*
 * Rotationally isotropic 2D Gaussian local ridge normalization + inversion to
 * FPI_IMAGE_COLORS_INVERTED polarity.
 *
 * `scratch` must hold at least gm168_iso_gaussian_normalize_scratch_len(w, h)
 * doubles (4 * w * h). Optional `mask` (NULL in default mode) leaves masked-out
 * pixels at neutral 0x80.
 */
static inline int
gm168_iso_gaussian_normalize (const uint16_t *signal,
                              const uint8_t  *mask,
                              uint8_t        *out,
                              int             width,
                              int             height,
                              double         *scratch)
{
    size_t n, i;
    double *sig_f;
    double *hp_buf;
    double *var_buf;
    double *blur_tmp;
    const double eps2 = GM168_ISO_NORM_EPS * GM168_ISO_NORM_EPS;

    if (!signal || !out || !scratch)
        return -1;
    if (width <= 0 || height <= 0 ||
        width > GM168_IMAGE_OPS_MAX_DIM || height > GM168_IMAGE_OPS_MAX_DIM)
        return -1;

    n = (size_t) width * (size_t) height;
    sig_f    = scratch;
    hp_buf   = scratch + n;
    var_buf  = scratch + 2 * n;
    blur_tmp = scratch + 3 * n;

    for (i = 0; i < n; i++)
        sig_f[i] = (double) signal[i];

    /* Local mean into var_buf temporarily, then store high-pass in hp_buf
     * and squared high-pass in sig_f so only 4 * n doubles are needed. */
    gm168_gaussian_blur_sep_f64 (sig_f, var_buf, blur_tmp, width, height,
                                 GM168_ISO_MEAN_SIGMA, GM168_ISO_MEAN_RADIUS);

    for (i = 0; i < n; i++) {
        double hp = sig_f[i] - var_buf[i];
        hp_buf[i] = hp;
        sig_f[i]  = hp * hp;
    }

    gm168_gaussian_blur_sep_f64 (sig_f, var_buf, blur_tmp, width, height,
                                 GM168_ISO_VAR_SIGMA, GM168_ISO_VAR_RADIUS);

    for (i = 0; i < n; i++) {
        double v_clamped, rms, z, s, mapped;
        int q;

        if (mask && mask[i] == 0) {
            out[i] = 0x80u;
            continue;
        }

        v_clamped = (var_buf[i] > 0.0) ? var_buf[i] : 0.0;
        rms = sqrt (v_clamped + eps2);
        z = hp_buf[i] / rms;
        s = z / sqrt (1.0 + GM168_ISO_NORM_KNEE * z * z);
        mapped = floor (128.0 + GM168_ISO_NORM_GAIN * s + 0.5);
        if (!(mapped >= 0.0))
            q = 0;
        else if (mapped > 255.0)
            q = 255;
        else
            q = (int) mapped;

        out[i] = (uint8_t) (0xFF - q);
    }

    return 0;
}

/*
 * Pixel-center-aligned 2x Catmull-Rom (a = -0.5) bicubic upsampler.
 *
 * Maps destination pixel d in [0, 2*N) to source coordinate (d + 0.5)/2 - 0.5:
 *   - d = 2*k     (x_src = k - 0.25): exact rational taps [-3, 29, 111, -9]/128
 *     at (k - 2, k - 1, k, k + 1)
 *   - d = 2*k + 1 (x_src = k + 0.25): exact rational taps [-9, 111, 29, -3]/128
 *     at (k - 1, k, k + 1, k + 2)
 *
 * Pure integer fixed-point arithmetic (denominators 128 * 128 = 16384):
 * preserves ridge sharpness and eliminates the (+0.25, +0.25) top-left grid
 * shift of uncentered bilinear upsampling. `scratch_i32` must hold at least
 * gm168_resize_2x_bicubic_scratch_len(src_w, src_h) int32_t elements.
 */
static inline int
gm168_resize_2x_bicubic (const uint8_t *src,
                         int            src_w,
                         int            src_h,
                         uint8_t       *out,
                         int32_t       *scratch_i32)
{
    int dst_w, y, k, x;

    if (!src || !out || !scratch_i32)
        return -1;
    if (src_w <= 0 || src_h <= 0 ||
        src_w > GM168_IMAGE_OPS_MAX_DIM || src_h > GM168_IMAGE_OPS_MAX_DIM)
        return -1;

    dst_w = src_w * 2;

    for (y = 0; y < src_h; y++) {
        const uint8_t *srow = src + (size_t) y * (size_t) src_w;
        int32_t *hrow = scratch_i32 + (size_t) y * (size_t) dst_w;

        for (k = 0; k < src_w; k++) {
            int32_t pm2 = srow[gm168_clamp_idx (k - 2, src_w)];
            int32_t pm1 = srow[gm168_clamp_idx (k - 1, src_w)];
            int32_t p0  = srow[k];
            int32_t pp1 = srow[gm168_clamp_idx (k + 1, src_w)];
            int32_t pp2 = srow[gm168_clamp_idx (k + 2, src_w)];

            hrow[2 * k]     = -3 * pm2 + 29 * pm1 + 111 * p0 - 9 * pp1;
            hrow[2 * k + 1] = -9 * pm1 + 111 * p0 + 29 * pp1 - 3 * pp2;
        }
    }

    for (k = 0; k < src_h; k++) {
        const int32_t *rm2 = scratch_i32 + (size_t) gm168_clamp_idx (k - 2, src_h) * (size_t) dst_w;
        const int32_t *rm1 = scratch_i32 + (size_t) gm168_clamp_idx (k - 1, src_h) * (size_t) dst_w;
        const int32_t *r0  = scratch_i32 + (size_t) k * (size_t) dst_w;
        const int32_t *rp1 = scratch_i32 + (size_t) gm168_clamp_idx (k + 1, src_h) * (size_t) dst_w;
        const int32_t *rp2 = scratch_i32 + (size_t) gm168_clamp_idx (k + 2, src_h) * (size_t) dst_w;
        uint8_t *out_even = out + (size_t) (2 * k) * (size_t) dst_w;
        uint8_t *out_odd  = out + (size_t) (2 * k + 1) * (size_t) dst_w;

        for (x = 0; x < dst_w; x++) {
            int32_t ne = -3 * rm2[x] + 29 * rm1[x] + 111 * r0[x] - 9 * rp1[x] + 8192;
            int32_t no = -9 * rm1[x] + 111 * r0[x] + 29 * rp1[x] - 3 * rp2[x] + 8192;
            int32_t ve = (ne <= 0) ? 0 : (ne >> 14);
            int32_t vo = (no <= 0) ? 0 : (no >> 14);

            if (ve > 255)
                ve = 255;
            if (vo > 255)
                vo = 255;

            out_even[x] = (uint8_t) ve;
            out_odd[x]  = (uint8_t) vo;
        }
    }

    return 0;
}
