/* SPDX-License-Identifier: LGPL-2.1-or-later */
/*
 * Goodix GM168SEC cancellation and fast-path lifecycle policy.
 *
 * Kept free of USB and libfprint types so the standalone timeout/lifecycle
 * contract test exercises the exact predicates used by the driver.
 */
#pragma once

#include <stdint.h>

/* Minimum CLOCK_BOOTTIME - CLOCK_MONOTONIC jump (ms) treated as a system
 * suspend/resume cycle that invalidates the sensor's cached fast path. */
#define GM168_SUSPEND_JUMP_MS 1000

/* Minimum remaining INIT SSM deadline budget (ms) required to enter another
 * INIT_BG retry or FDT re-arm cycle instead of failing cleanly. */
#define GM168_INIT_BG_RETRY_MIN_BUDGET_MS 1200

/* A client may cancel immediately after an early verify-match while the
 * post-capture REARM is still restoring FDT. Preserve that SSM only while it
 * can make progress; capture/recovery and a physically removed device still
 * take the immediate cancellation path. */
static inline int
gm168_should_drain_rearm (int rearm_active, int device_dead)
{
    return rearm_active && !device_dead;
}

/* Detect system suspend via a monotonic jump in (CLOCK_BOOTTIME -
 * CLOCK_MONOTONIC). Uses unsigned subtraction after ordering checks to avoid
 * signed overflow UB on extreme inputs. */
static inline int
gm168_suspend_gap_detected (int have_baseline,
                            int64_t baseline_offset_ms,
                            int64_t current_offset_ms,
                            int64_t threshold_ms)
{
    if (!have_baseline || threshold_ms <= 0 ||
        current_offset_ms <= baseline_offset_ms)
        return 0;

    return ((uint64_t) current_offset_ms - (uint64_t) baseline_offset_ms) >=
           (uint64_t) threshold_ms;
}

/* Fast-path reuse across dev_deactivate/dev_activate is valid only when TLS,
 * background reference, FDT-armed lifecycle state, live device presence, and
 * non-suspended clock checks all agree. */
static inline int
gm168_can_use_fast_path (int tls_ready,
                         int bg_ready,
                         int fast_path_valid,
                         int device_dead,
                         int suspend_detected)
{
    return tls_ready && bg_ready && fast_path_valid &&
           !device_dead && !suspend_detected;
}

/* REARM_WAIT_LIFT skips the lift-wait loop on deferred DEINIT, quality-gate
 * retry (finger intentionally still down), or final FDT-rearm-only exit. */
static inline int
gm168_should_skip_wait_lift (int deinit_pending,
                             int retry,
                             int fdt_rearm_only)
{
    return deinit_pending || retry || fdt_rearm_only;
}

/* Once REARM is already waiting in REARM_WAIT_LIFT (FDT already armed), a
 * deferred DEINIT can cancel io_cancellable immediately rather than waiting
 * 150..5550 ms for lift. */
static inline int
gm168_should_abort_wait_lift_now (int rearm_active,
                                  int device_dead,
                                  int wait_lift_in_progress)
{
    return rearm_active && !device_dead && wait_lift_in_progress;
}

/* Fast-path reuse after REARM requires clean completion with FDT still armed
 * and no system suspend invalidation in flight. */
static inline int
gm168_rearm_preserves_fast_path (int error_present,
                                 int consumed_touch,
                                 int fdt_disarmed_at_cap,
                                 int suspend_invalidated)
{
    return !error_present && !consumed_touch &&
           !fdt_disarmed_at_cap && !suspend_invalidated;
}

/* INIT_BG retry gate: bounded by both retry count and remaining INIT SSM
 * budget so resting-finger failures report clearly before the watchdog. */
static inline int
gm168_init_bg_has_budget (int retry_count,
                          int max_retries,
                          int64_t remaining_ms,
                          int64_t min_budget_ms)
{
    return retry_count < max_retries && remaining_ms >= min_budget_ms;
}

/* INIT_BG_WAIT_LIFT FDT re-arm gate: bounded by both REARM_32 cap and
 * remaining INIT SSM budget. */
static inline int
gm168_init_bg_can_rearm (int rearm_count,
                         int max_rearms,
                         int64_t remaining_ms,
                         int64_t min_budget_ms)
{
    return rearm_count < max_rearms && remaining_ms >= min_budget_ms;
}
