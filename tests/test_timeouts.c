/* SPDX-License-Identifier: LGPL-2.1-or-later */
/*
 * Standalone compile-time + runtime contract check for the GM168 timeout,
 * lifecycle, and capture-policy headers. Pure C11, no GLib, no -lm: all
 * inputs are deterministic synthetic buffers (no real frames, no device
 * constants beyond the layout macros under test).
 */
#include <stdint.h>
#include <stdio.h>
#include "gm168_lifecycle.h"
#include "gm168_timeouts.h"
#include "gm168_capture_policy.h"

_Static_assert (GM168_USB_RX_TIMEOUT_MS       == 2000, "RX default");
_Static_assert (GM168_USB_RX_SHORT_TIMEOUT_MS == 1000, "RX short");
_Static_assert (GM168_USB_RX_LONG_TIMEOUT_MS  == 3000, "RX long");
_Static_assert (GM168_USB_TX_TIMEOUT_MS       == 2000, "TX");
_Static_assert (GM168_WAKEUP_DELAY_MS         == 50,   "wakeup");
_Static_assert (GM168_TLS_PUMP_DELAY_MS       == 10,   "TLS pump");
_Static_assert (GM168_REARM_DELAY_MS          == 150,  "rearm");
_Static_assert (GM168_CAPTURE_SETTLE_MS       == 150,  "capture settle retuned 220 -> 150 for fast taps");
_Static_assert (GM168_CAPTURE_SETTLE_MIN_MS   < GM168_CAPTURE_SETTLE_MS &&
                GM168_CAPTURE_SETTLE_MS       < GM168_CAPTURE_SETTLE_MAX_MS,
                "capture settle inside env clamp range");
_Static_assert (GM168_WAIT_LIFT_POLL_MS       == 300,  "lift poll");
_Static_assert (GM168_WAIT_LIFT_MAX_REARMS    == 8,    "lift retries");
_Static_assert (GM168_REARM_DEADLINE_MS       == 6000, "rearm deadline");
_Static_assert (GM168_USB_RX_RETRY_LIMIT      == 60,   "RX retries");
_Static_assert (GM168_TLS_RETRY_LIMIT         == 60,   "TLS retries");
_Static_assert (GM168_SUSPEND_JUMP_MS         == 1000, "suspend gap threshold");
_Static_assert (GM168_INIT_BG_RETRY_MIN_BUDGET_MS == 1200, "INIT_BG retry budget floor");
_Static_assert (GM168_INIT_DEADLINE_MS > GM168_INIT_BG_RETRY_MIN_BUDGET_MS,
                "INIT deadline must exceed INIT_BG retry budget floor");

/* Background acceptance boundary: averaged dark frames below this mean are
 * rejected by the INIT BG loop. */
_Static_assert (GM168_BG_MIN_MEAN_DEFAULT == 2500, "BG min mean retuned 2200 -> 2500");

/* Pre-stretch block-local raw rank constants and conservative signal floor. */
_Static_assert (GM168_RAW_RANK_BLOCK_PX   == 8,   "raw rank block size");
_Static_assert (GM168_RAW_RANK_MAX_BLOCKS == 256, "raw rank max block cap");
_Static_assert (GM168_RAW_RANK_MIN_DEFAULT == 400, "raw rank conservative floor");

#define TEST_W 80
#define TEST_H 64

static int failures = 0;

static void
check (int cond, const char *what)
{
    if (!cond) {
        fprintf (stderr, "FAIL: %s\n", what);
        failures++;
    }
}

static void
test_dual_policy (void)
{
    /* Post-quality alone determines usability; raw ranks must not rescue a
     * rejected frame or hide a usable zero-rank frame. */
    check (gm168_dual_pick (50.0f, 0.0f, 100.0f, 0.0f) == 1,
           "dual: q2<=0 -> #1");
    check (gm168_dual_pick (50.0f, -1.0f, 100.0f, 0.0f) == 1,
           "dual: q2<0 -> #1");
    check (gm168_dual_pick (0.0f, 40.0f, 0.0f, 0.0f) == 2,
           "dual: usable zero-rank #2 beats rejected #1");
    check (gm168_dual_pick (40.0f, 0.0f, 0.0f, 250000.0f) == 1,
           "dual: rejected high-rank #2 cannot beat usable #1");
    check (gm168_dual_pick (0.0f, 0.0f, 0.0f, 0.0f) == 1,
           "dual: both zero -> #1");

    /* Equal raw ranks, including two usable zero ranks, prefer settled #2. */
    check (gm168_dual_pick (50.0f, 50.0f, 100.0f, 100.0f) == 2,
           "dual: rank tie -> #2");
    check (gm168_dual_pick (50.0f, 40.0f, 0.0f, 0.0f) == 2,
           "dual: usable zero-rank tie -> #2");

    /* 0.80 rank margin: at/above -> #2, clearly below -> #1. */
    check (gm168_dual_pick (50.0f, 50.0f, 100.0f, 80.0f) == 2,
           "dual: rank2 == 0.80*rank1 -> #2");
    check (gm168_dual_pick (50.0f, 50.0f, 100.0f, 81.0f) == 2,
           "dual: rank2 > margin -> #2");
    check (gm168_dual_pick (50.0f, 50.0f, 100.0f, 79.0f) == 1,
           "dual: rank2 just below margin -> #1");
    check (gm168_dual_pick (50.0f, 50.0f, 100.0f, 10.0f) == 1,
           "dual: clear #1 rank win");
    check (gm168_dual_pick (50.0f, 50.0f, 10.0f, 100.0f) == 2,
           "dual: clear #2 rank win");

    /* NaN quality is unusable; NaN ranks degrade to a zero-rank tie. */
    check (gm168_dual_pick (0.0f / 0.0f, 40.0f, 100.0f, 0.0f) == 2,
           "dual: NaN q1 -> #2");
    check (gm168_dual_pick (40.0f, 0.0f / 0.0f, 0.0f, 100.0f) == 1,
           "dual: NaN q2 -> #1");
    check (gm168_dual_pick (40.0f, 40.0f, 0.0f / 0.0f, 0.0f / 0.0f) == 2,
           "dual: NaN ranks -> zero-rank tie");

    /* A rejected post-stretch frame cannot outrank a usable candidate. */
    check (gm168_effective_rank (0.0f, 250000.0f) == 0.0f,
           "rank: post-quality zero suppresses raw rank");
    check (gm168_effective_rank (80.0f, 0.0f) == 0.0f,
           "rank: raw zero has no ordering rank");
    check (gm168_effective_rank (80.0f, 250000.0f) == 250000.0f,
           "rank: usable frame preserves raw rank");
}

static void
fill_const_n (unsigned short *buf, int n, unsigned short v)
{
    for (int i = 0; i < n; i++)
        buf[i] = v;
}

static void
fill_const (unsigned short *buf, unsigned short v)
{
    fill_const_n (buf, TEST_W * TEST_H, v);
}

static void
test_raw_rank (void)
{
    static unsigned short raw[TEST_W * TEST_H];
    static unsigned short bg[TEST_W * TEST_H];
    static unsigned short large_raw[96 * 72];
    static unsigned short large_bg[96 * 72];
    static unsigned short scaled_raw[256 * 200];
    static unsigned short scaled_bg[256 * 200];
    static unsigned short tiny_raw[10 * 10];
    static unsigned short tiny_bg[10 * 10];
    static const int sine8[8] = { 0, 28, 40, 28, 0, -28, -40, -28 };
    float flat, ridge, h_ridge, sat, nobg, degenerate;
    float step_only, gradient, full_uniform, half_edge, edge_55, diag_edge;
    float weak_noise, light_ridge, dry_corner_ridge;

    fill_const (bg, 2200);

    /* NULL input */
    check (gm168_raw_rank (NULL, bg, TEST_W, TEST_H) == 0.0f,
           "rank: NULL raw -> 0");

    /* flat raw == bg: no ridge content, must rank below any structured frame */
    fill_const (raw, 2200);
    flat = gm168_raw_rank (raw, bg, TEST_W, TEST_H);
    check (flat == 0.0f, "rank: flat raw==bg -> 0");

    /* ridge-like: alternating +/- 500 around the bg in the central crop.
     * Each 8x8 block contains 4 columns of +500 and 4 of -500 -> var = 500^2. */
    for (int y = 0; y < TEST_H; y++)
        for (int x = 0; x < TEST_W; x++)
            raw[y * TEST_W + x] =
                (unsigned short) (2200 + ((x / 4) % 2 ? 500 : -500));
    ridge = gm168_raw_rank (raw, bg, TEST_W, TEST_H);
    check (ridge == 250000.0f, "rank: vertical ridge-like raw variance == 500^2");
    check (flat < ridge, "rank: flat raw==bg below ridge-like");

    /* horizontal ridge-like pattern behaves symmetrically */
    for (int y = 0; y < TEST_H; y++)
        for (int x = 0; x < TEST_W; x++)
            raw[y * TEST_W + x] =
                (unsigned short) (2200 + ((y / 4) % 2 ? 500 : -500));
    h_ridge = gm168_raw_rank (raw, bg, TEST_W, TEST_H);
    check (h_ridge == 250000.0f, "rank: horizontal ridge-like raw variance == 500^2");

    /* saturated raw frame rejected regardless of structure */
    fill_const (raw, 0x0fff);
    sat = gm168_raw_rank (raw, bg, TEST_W, TEST_H);
    check (sat == 0.0f, "rank: saturated raw -> 0");
    fill_const (raw, 0x0000);
    check (gm168_raw_rank (raw, bg, TEST_W, TEST_H) == 0.0f,
           "rank: zero-clamped raw -> 0");

    /* saturated central crop with structured surroundings still rejected */
    fill_const (raw, 2200);
    for (int y = 0; y < TEST_H; y++)
        for (int x = 0; x < TEST_W; x++)
            if (x >= 16 && x < 64 && y >= 8 && y < 56)
                raw[y * TEST_W + x] = 0x0fff;
    check (gm168_raw_rank (raw, bg, TEST_W, TEST_H) == 0.0f,
           "rank: saturated central crop -> 0");

    /* bg == NULL: ranked on raw directly, still monotonic */
    fill_const (raw, 2200);
    nobg = gm168_raw_rank (raw, NULL, TEST_W, TEST_H);
    check (nobg == 0.0f, "rank: flat raw without bg -> 0");
    for (int y = 0; y < TEST_H; y++)
        for (int x = 0; x < TEST_W; x++)
            raw[y * TEST_W + x] =
                (unsigned short) (2200 + ((x / 4) % 2 ? 500 : -500));
    check (gm168_raw_rank (raw, NULL, TEST_W, TEST_H) > nobg,
           "rank: ridge-like without bg above flat");

    /* Pure DC contact step edge (empty glass vs flat finger contact offset,
     * step straddling block column x=38) has no ridge content -> 0. */
    for (int y = 0; y < TEST_H; y++)
        for (int x = 0; x < TEST_W; x++)
            raw[y * TEST_W + x] = (unsigned short) (x < 38 ? 2200 : 1300);
    step_only = gm168_raw_rank (raw, bg, TEST_W, TEST_H);
    check (step_only == 0.0f, "rank: pure contact step edge without ridges -> 0");
    check (gm168_raw_rank (raw, NULL, TEST_W, TEST_H) == 0.0f,
           "rank: pure contact step edge without bg -> 0");

    /* Exact 30% saturation boundary on the 48x48=2304 central crop:
     * 691 saturated pixels (29.99%) still score > 0; 692 (30.03%) return 0. */
    for (int y = 0; y < TEST_H; y++)
        for (int x = 0; x < TEST_W; x++)
            raw[y * TEST_W + x] =
                (unsigned short) (2200 + ((x / 4) % 2 ? 500 : -500));
    {
        int sat_count = 0;
        for (int y = 8; y < 56 && sat_count < 691; y++) {
            for (int x = 16; x < 64 && sat_count < 691; x++) {
                raw[y * TEST_W + x] = 0x0fff;
                sat_count++;
            }
        }
    }
    check (gm168_raw_rank (raw, bg, TEST_W, TEST_H) > 0.0f,
           "rank: 691/2304 (<=30%) saturated pixels remain rankable");
    raw[22 * TEST_W + 35] = 0x0000; /* 692/2304 > 30% */
    check (gm168_raw_rank (raw, bg, TEST_W, TEST_H) == 0.0f,
           "rank: 692/2304 (>30%) saturated pixels rejected");

    /* Slow illumination / hover gradient across central crop is suppressed by
     * per-block mean subtraction well below the signal floor. */
    for (int y = 0; y < TEST_H; y++)
        for (int x = 0; x < TEST_W; x++)
            raw[y * TEST_W + x] = (unsigned short) (1900 + x * 8);
    gradient = gm168_raw_rank (raw, bg, TEST_W, TEST_H);
    check (gradient < (float) GM168_RAW_RANK_MIN_DEFAULT,
           "rank: slow linear shading gradient suppressed below signal floor");

    /* Partial/edge contact step vs uniform full-sensor ridges:
     * Full sensor uniform +/-200 ridges (var = 40000) must decisively outscore
     * partial-edge touches with a -900 contact step and +/-250 ridges. */
    for (int y = 0; y < TEST_H; y++)
        for (int x = 0; x < TEST_W; x++)
            raw[y * TEST_W + x] =
                (unsigned short) (1800 + ((x / 4) % 2 ? 200 : -200));
    full_uniform = gm168_raw_rank (raw, bg, TEST_W, TEST_H);
    check (full_uniform == 40000.0f, "rank: uniform +/-200 full ridges == 40000");

    /* 50% empty (+/-12 noise) + 50% finger (-900 contact step + +/-250 ridges) */
    for (int y = 0; y < TEST_H; y++) {
        for (int x = 0; x < TEST_W; x++) {
            int noise = ((x + y) % 2) ? 12 : -12;
            int rdelta = ((x / 4) % 2) ? 250 : -250;
            raw[y * TEST_W + x] = (unsigned short) (x < 40 ? 2200 + noise
                                                           : 1300 + rdelta);
        }
    }
    half_edge = gm168_raw_rank (raw, bg, TEST_W, TEST_H);
    check (half_edge < (float) GM168_RAW_RANK_MIN_DEFAULT,
           "rank: 50% empty / 50% finger collapsed to noise floor");
    check (half_edge < full_uniform,
           "rank: half-edge step below full-sensor ridges");
    check (gm168_dual_pick (50.0f, 50.0f, half_edge, full_uniform) == 2,
           "dual: settled full-sensor frame #2 beats half-edge frame #1");

    /* 46% empty (+/-12 noise) + boundary step at x=38 + 54% finger (+/-250) */
    for (int y = 0; y < TEST_H; y++) {
        for (int x = 0; x < TEST_W; x++) {
            int noise = ((x + y) % 2) ? 12 : -12;
            int rdelta = ((x / 4) % 2) ? 250 : -250;
            raw[y * TEST_W + x] = (unsigned short) (x < 38 ? 2200 + noise
                                                           : 1300 + rdelta);
        }
    }
    edge_55 = gm168_raw_rank (raw, bg, TEST_W, TEST_H);
    check (edge_55 < full_uniform,
           "rank: 54% partial-edge with step below full-sensor ridges");
    check (gm168_dual_pick (50.0f, 50.0f, edge_55, full_uniform) == 2,
           "dual: settled full-sensor frame #2 beats partial-step frame #1");
    check (gm168_dual_pick (50.0f, 50.0f, full_uniform, edge_55) == 1,
           "dual: settled full-sensor frame #1 beats lifting partial frame #2");

    /* Diagonal half-sensor edge with -900 step + +/-250 ridges */
    for (int y = 0; y < TEST_H; y++) {
        for (int x = 0; x < TEST_W; x++) {
            int noise = ((x + y) % 2) ? 12 : -12;
            int rdelta = ((x / 4) % 2) ? 250 : -250;
            raw[y * TEST_W + x] = (unsigned short) (x + y < 72 ? 2200 + noise
                                                               : 1300 + rdelta);
        }
    }
    diag_edge = gm168_raw_rank (raw, bg, TEST_W, TEST_H);
    check (diag_edge < full_uniform,
           "rank: diagonal partial-edge step below full-sensor ridges");
    check (gm168_dual_pick (50.0f, 50.0f, diag_edge, full_uniform) == 2,
           "dual: settled full-sensor frame #2 beats diagonal partial frame #1");

    /* Weak-noise frame (~144 variance, matching ~143 live noise frames) must
     * fail gm168_raw_signal_ok() so stretch cannot promote it into fake q=81. */
    for (int y = 0; y < TEST_H; y++)
        for (int x = 0; x < TEST_W; x++)
            raw[y * TEST_W + x] =
                (unsigned short) (2200 + (((x * 3 + y * 5) & 1) ? 12 : -12));
    weak_noise = gm168_raw_rank (raw, bg, TEST_W, TEST_H);
    check (weak_noise > 0.0f && weak_noise < (float) GM168_RAW_RANK_MIN_DEFAULT,
           "rank: ~144 weak noise stays positive yet below raw floor");
    check (gm168_raw_signal_ok (weak_noise, (float) GM168_RAW_RANK_MIN_DEFAULT) == 0,
           "signal_ok: ~144 weak noise rejected by default floor");
    /* If driver forces q=0 on weak noise while real #2 passes, #2 wins;
     * if both fail the signal floor (q=0, q=0), driver drops the pair. */
    check (gm168_dual_pick (0.0f, 50.0f, weak_noise, full_uniform) == 2,
           "dual: gated weak-noise #1 yields to usable #2");
    check (gm168_dual_pick (50.0f, 0.0f, full_uniform, weak_noise) == 1,
           "dual: usable #1 beats gated weak-noise #2");

    /* Synthetic light/dry touches: +/-32 square ridges (var=1024) and
     * +/-40 sinusoidal ridges with 25% dry noise corners (~468) both pass. */
    for (int y = 0; y < TEST_H; y++)
        for (int x = 0; x < TEST_W; x++)
            raw[y * TEST_W + x] =
                (unsigned short) (2100 + ((x / 4) % 2 ? 32 : -32));
    light_ridge = gm168_raw_rank (raw, bg, TEST_W, TEST_H);
    check (light_ridge == 1024.0f, "rank: light +/-32 ridge == 1024");
    check (gm168_raw_signal_ok (light_ridge, (float) GM168_RAW_RANK_MIN_DEFAULT) == 1,
           "signal_ok: light +/-32 ridge passes default floor");

    for (int y = 0; y < TEST_H; y++) {
        for (int x = 0; x < TEST_W; x++) {
            /* Top-left 9 of 36 crop blocks (x < 40 && y < 32) have +/-12 dry
             * noise; remaining 27 blocks carry +/-40 sinusoidal ridges. */
            if (x < 40 && y < 32) {
                raw[y * TEST_W + x] =
                    (unsigned short) (2200 + (((x + y) & 1) ? 12 : -12));
            } else {
                raw[y * TEST_W + x] =
                    (unsigned short) (2100 + sine8[x & 7]);
            }
        }
    }
    dry_corner_ridge = gm168_raw_rank (raw, bg, TEST_W, TEST_H);
    check (gm168_raw_signal_ok (dry_corner_ridge, (float) GM168_RAW_RANK_MIN_DEFAULT) == 1,
           "signal_ok: +/-40 sinusoidal ridges with 25% dry crop pass floor");

    /* Predicate boundary and NaN / disable cases */
    check (gm168_raw_signal_ok ((float) GM168_RAW_RANK_MIN_DEFAULT,
                                (float) GM168_RAW_RANK_MIN_DEFAULT) == 1,
           "signal_ok: exact threshold passes");
    check (gm168_raw_signal_ok ((float) GM168_RAW_RANK_MIN_DEFAULT - 0.5f,
                                (float) GM168_RAW_RANK_MIN_DEFAULT) == 0,
           "signal_ok: below threshold rejected");
    check (gm168_raw_signal_ok (0.0f, (float) GM168_RAW_RANK_MIN_DEFAULT) == 0,
           "signal_ok: zero rank rejected under active floor");
    check (gm168_raw_signal_ok (0.0f, 0.0f) == 1,
           "signal_ok: min_rank==0 disables floor for zero rank");
    check (gm168_raw_signal_ok (weak_noise, 0.0f) == 1,
           "signal_ok: min_rank==0 disables floor for weak noise");
    check (gm168_raw_signal_ok (-1.0f, 0.0f) == 0,
           "signal_ok: negative rank rejected even with floor disabled");
    check (gm168_raw_signal_ok (0.0f / 0.0f, (float) GM168_RAW_RANK_MIN_DEFAULT) == 0,
           "signal_ok: NaN raw_rank rejected");
    check (gm168_raw_signal_ok (0.0f / 0.0f, 0.0f) == 0,
           "signal_ok: NaN raw_rank rejected when floor disabled");
    check (gm168_raw_signal_ok (1000.0f, 0.0f / 0.0f) == 0,
           "signal_ok: NaN min_rank fails closed");

    /* Non-8-multiple geometry (96x72 -> crop 58x54 -> 7x6 centered 8x8 blocks) */
    fill_const_n (large_bg, 96 * 72, 2200);
    for (int y = 0; y < 72; y++)
        for (int x = 0; x < 96; x++)
            large_raw[y * 96 + x] =
                (unsigned short) (2200 + ((x / 4) % 2 ? 500 : -500));
    check (gm168_raw_rank (large_raw, large_bg, 96, 72) == 250000.0f,
           "rank: non-8-multiple crop handles centered 8x8 blocks");

    /* Large geometry exceeding GM168_RAW_RANK_MAX_BLOCKS at 8x8 (256x200 ->
     * crop 154x150 -> 19x18=342 > 256) scales block step cleanly in 8px units */
    fill_const_n (scaled_bg, 256 * 200, 2200);
    for (int y = 0; y < 200; y++)
        for (int x = 0; x < 256; x++)
            scaled_raw[y * 256 + x] =
                (unsigned short) (2200 + ((x / 4) % 2 ? 500 : -500));
    check (gm168_raw_rank (scaled_raw, scaled_bg, 256, 200) == 250000.0f,
           "rank: oversized crop scales block size within block cap");

    /* Tiny crop (< 8 px): falls back cleanly to single-crop variance */
    fill_const_n (tiny_bg, 10 * 10, 2200);
    for (int y = 0; y < 10; y++)
        for (int x = 0; x < 10; x++)
            tiny_raw[y * 10 + x] =
                (unsigned short) (2200 + ((x % 2) ? 100 : -100));
    check (gm168_raw_rank (tiny_raw, tiny_bg, 10, 10) == 10000.0f,
           "rank: tiny <8px crop fallback computes valid variance");

    /* finite metric on every path: !(v > 0) rejects NaN as well */
    fill_const (raw, 2200);
    degenerate = gm168_raw_rank (raw, bg, 0, TEST_H);
    check (degenerate == 0.0f, "rank: degenerate width -> 0");
    check (gm168_raw_rank (raw, bg, TEST_W, TEST_H) >= 0.0f,
           "rank: result finite");
}

static void
test_lifecycle_policy (void)
{
    /* Only a live REARM with the device still present may delay cancellation.
     * This exact predicate gates both io_cancellable and deferred DEINIT. */
    check (gm168_should_drain_rearm (1, 0) == 1, "drain: live rearm -> 1");
    check (gm168_should_drain_rearm (0, 0) == 0, "drain: inactive rearm -> 0");
    check (gm168_should_drain_rearm (1, 1) == 0, "drain: dead device -> 0");
    check (gm168_should_drain_rearm (0, 1) == 0, "drain: inactive dead -> 0");

    /* System suspend gap detection via CLOCK_BOOTTIME - CLOCK_MONOTONIC. */
    check (gm168_suspend_gap_detected (0, 0, 50000, GM168_SUSPEND_JUMP_MS) == 0,
           "suspend: no baseline -> 0");
    check (gm168_suspend_gap_detected (1, 100, 5000, 0) == 0,
           "suspend: zero threshold -> 0");
    check (gm168_suspend_gap_detected (1, 100, 5000, -1) == 0,
           "suspend: negative threshold -> 0");
    check (gm168_suspend_gap_detected (1, 5000, 5000, GM168_SUSPEND_JUMP_MS) == 0,
           "suspend: zero delta -> 0");
    check (gm168_suspend_gap_detected (1, 5000, 4900, GM168_SUSPEND_JUMP_MS) == 0,
           "suspend: negative jitter -> 0");
    check (gm168_suspend_gap_detected (1, 5000, 5999, GM168_SUSPEND_JUMP_MS) == 0,
           "suspend: below threshold -> 0");
    check (gm168_suspend_gap_detected (1, 5000, 6000, GM168_SUSPEND_JUMP_MS) == 1,
           "suspend: exact threshold -> 1");
    check (gm168_suspend_gap_detected (1, 5000, 45000, GM168_SUSPEND_JUMP_MS) == 1,
           "suspend: sleep jump -> 1");
    check (gm168_suspend_gap_detected (1, -2000, -1001, GM168_SUSPEND_JUMP_MS) == 0,
           "suspend: negative offset below threshold -> 0");
    check (gm168_suspend_gap_detected (1, -2000, -1000, GM168_SUSPEND_JUMP_MS) == 1,
           "suspend: negative offset exact threshold -> 1");
    check (gm168_suspend_gap_detected (1, INT64_MIN, INT64_MAX, GM168_SUSPEND_JUMP_MS) == 1,
           "suspend: full int64 span -> 1");
    check (gm168_suspend_gap_detected (1, INT64_MAX, INT64_MIN, GM168_SUSPEND_JUMP_MS) == 0,
           "suspend: reversed int64 span -> 0");

    /* Fast-path eligibility requires every invariant simultaneously. */
    check (gm168_can_use_fast_path (1, 1, 1, 0, 0) == 1, "fast_path: all clear -> 1");
    check (gm168_can_use_fast_path (0, 1, 1, 0, 0) == 0, "fast_path: no TLS -> 0");
    check (gm168_can_use_fast_path (1, 0, 1, 0, 0) == 0, "fast_path: no BG -> 0");
    check (gm168_can_use_fast_path (1, 1, 0, 0, 0) == 0, "fast_path: invalidated -> 0");
    check (gm168_can_use_fast_path (1, 1, 1, 1, 0) == 0, "fast_path: device dead -> 0");
    check (gm168_can_use_fast_path (1, 1, 1, 0, 1) == 0, "fast_path: suspended -> 0");

    /* REARM_WAIT_LIFT skip & immediate-abort rules for deferred DEINIT. */
    check (gm168_should_skip_wait_lift (0, 0, 0) == 0, "skip_wait_lift: normal -> 0");
    check (gm168_should_skip_wait_lift (1, 0, 0) == 1, "skip_wait_lift: deinit_pending -> 1");
    check (gm168_should_skip_wait_lift (0, 1, 0) == 1, "skip_wait_lift: retry -> 1");
    check (gm168_should_skip_wait_lift (0, 0, 1) == 1, "skip_wait_lift: fdt_rearm_only -> 1");
    check (gm168_should_skip_wait_lift (1, 1, 1) == 1, "skip_wait_lift: all -> 1");

    check (gm168_should_abort_wait_lift_now (1, 0, 1) == 1,
           "abort_wait_lift: active REARM in wait_lift -> 1");
    check (gm168_should_abort_wait_lift_now (0, 0, 1) == 0,
           "abort_wait_lift: REARM inactive -> 0");
    check (gm168_should_abort_wait_lift_now (1, 1, 1) == 0,
           "abort_wait_lift: device dead -> 0");
    check (gm168_should_abort_wait_lift_now (1, 0, 0) == 0,
           "abort_wait_lift: before wait_lift -> 0");

    /* Fast-path preservation on REARM exit. */
    check (gm168_rearm_preserves_fast_path (0, 0, 0, 0) == 1,
           "rearm_fast_path: clean armed exit -> 1");
    check (gm168_rearm_preserves_fast_path (1, 0, 0, 0) == 0,
           "rearm_fast_path: error -> 0");
    check (gm168_rearm_preserves_fast_path (0, 1, 0, 0) == 0,
           "rearm_fast_path: consumed_touch -> 0");
    check (gm168_rearm_preserves_fast_path (0, 0, 1, 0) == 0,
           "rearm_fast_path: fdt_disarmed_at_cap -> 0");
    check (gm168_rearm_preserves_fast_path (0, 0, 0, 1) == 0,
           "rearm_fast_path: suspend_invalidated -> 0");

    /* INIT_BG retry and FDT re-arm deadline budget gates. */
    check (gm168_init_bg_has_budget (0, 3, 1200, GM168_INIT_BG_RETRY_MIN_BUDGET_MS) == 1,
           "init_bg_budget: exact floor -> 1");
    check (gm168_init_bg_has_budget (2, 3, 5000, GM168_INIT_BG_RETRY_MIN_BUDGET_MS) == 1,
           "init_bg_budget: last allowed retry -> 1");
    check (gm168_init_bg_has_budget (3, 3, 5000, GM168_INIT_BG_RETRY_MIN_BUDGET_MS) == 0,
           "init_bg_budget: retries exhausted -> 0");
    check (gm168_init_bg_has_budget (0, 3, 1199, GM168_INIT_BG_RETRY_MIN_BUDGET_MS) == 0,
           "init_bg_budget: below budget floor -> 0");
    check (gm168_init_bg_has_budget (0, 3, 0, GM168_INIT_BG_RETRY_MIN_BUDGET_MS) == 0,
           "init_bg_budget: zero budget -> 0");
    check (gm168_init_bg_has_budget (0, 3, -50, GM168_INIT_BG_RETRY_MIN_BUDGET_MS) == 0,
           "init_bg_budget: negative budget -> 0");

    check (gm168_init_bg_can_rearm (0, 8, 1200, GM168_INIT_BG_RETRY_MIN_BUDGET_MS) == 1,
           "init_bg_rearm: exact floor -> 1");
    check (gm168_init_bg_can_rearm (7, 8, 2500, GM168_INIT_BG_RETRY_MIN_BUDGET_MS) == 1,
           "init_bg_rearm: last allowed rearm -> 1");
    check (gm168_init_bg_can_rearm (8, 8, 5000, GM168_INIT_BG_RETRY_MIN_BUDGET_MS) == 0,
           "init_bg_rearm: rearm cap reached -> 0");
    check (gm168_init_bg_can_rearm (0, 8, 1199, GM168_INIT_BG_RETRY_MIN_BUDGET_MS) == 0,
           "init_bg_rearm: below budget floor -> 0");
    check (gm168_init_bg_can_rearm (0, 8, 0, GM168_INIT_BG_RETRY_MIN_BUDGET_MS) == 0,
           "init_bg_rearm: zero budget -> 0");
    check (gm168_init_bg_can_rearm (0, 8, -50, GM168_INIT_BG_RETRY_MIN_BUDGET_MS) == 0,
           "init_bg_rearm: negative budget -> 0");
}

int
main (void)
{
    test_lifecycle_policy ();
    test_dual_policy ();
    test_raw_rank ();

    if (failures != 0) {
        fprintf (stderr, "gm168 timeout/lifecycle/capture-policy contract: %d FAILURE(S)\n",
                 failures);
        return 1;
    }

    puts ("gm168 timeout/lifecycle/capture-policy contract: OK");
    return 0;
}
