# State Machines and Transport Guarantees

All USB operations in `driver/goodix_gm168.c` execute asynchronously via `libfprint` `FpiSsm` sequential state machines on the GLib owner context. This document details every state machine, packet ACK rule, generation/cancellation guard, watchdog deadline, and recovery boundary.

## Overview of State Machines

| State Machine | Trigger | Deadline (`driver/gm168_timeouts.h`) | Completion Handler | Purpose |
|---|---|---|---|---|
| `INIT` (`init_run_state`) | `dev_activate()` slow path | `10000 ms` (`GM168_INIT_DEADLINE_MS`) | `init_completed()` | Wakeup, reset, version, pre-TLS PSK check/recovery, TLS handshake, register setup, 5-frame dark BG capture, initial FDT arm |
| `CAP` (`capture_run_state`) | `poll_cb()` touch + settle delay (or retry/dual #2) | `2000 ms` (`GM168_CAPTURE_DEADLINE_MS`) | `capture_completed()` | Scan trigger (`0x20`), budget-bounded `EP_IN` receive, `B0`/`B2` TLS decryption, quality gate, dual-capture orchestration, and early `gm168_submit_capture()` before `REARM` |
| `REARM` (`rearm_run_state`) | `capture_completed()` (after usable submit, zero-quality drop, retry, or capture error) | `6000 ms` (`GM168_REARM_DEADLINE_MS`) | `rearm_completed()` | Dual `0x34` discharge, settle delay, `0xAE` IRQ arm, `0x32` FDT setup, bounded `wait_lift` finger-release loop; clears `capture_submitted` and reports finger-off when submitted |
| `RECOVER` (`recover_run_state`) | `rearm_completed()` when `REARM` fails or ends with disarmed FDT | `5000 ms` (`GM168_RECOVER_DEADLINE_MS`) | `recover_completed()` | Mid-session level-2 sensor recovery (`0x60` → `0xAE` → `0x32` → REARM chain → optional `RECOVER_WAIT_LIFT`) preserving active TLS, cached BG, and `capture_submitted` |
| `DEINIT` (`deinit_run_state`) | `dev_deactivate()` immediately, or `rearm_completed()` with `deinit_pending` | `3000 ms` (`GM168_DEINIT_DEADLINE_MS`) | `deinit_completed()` | Completes deactivation cleanly without issuing `0xD6` power-off so TLS state survives across enroll stages; active `REARM` drains first on non-suspended cancellation and fast-aborts `REARM_WAIT_LIFT` once FDT is already armed |

## `INIT` State Machine

```mermaid
stateDiagram-v2
    [*] --> INIT_WAKEUP : Slow path in dev_activate()
    INIT_WAKEUP --> INIT_WAKEUP_DELAY : 0x11 TX
    INIT_WAKEUP_DELAY --> INIT_RESET : 50 ms
    INIT_RESET --> INIT_RESET_ACK : 0x60 (01 00)
    INIT_RESET_ACK --> INIT_VERSION : ACK 00/01/03
    INIT_VERSION --> INIT_VERSION_ACK : 0x20 (empty)
    INIT_VERSION_ACK --> INIT_PSK_GATE : ACK 00/01/03

    INIT_PSK_GATE --> INIT_PSK_HASH_SEND : Both psk.bin & ENOENT paths

    INIT_PSK_HASH_SEND --> INIT_PSK_HASH_RECV : 0xE4 tag 0xbb020001 (32 B)
    INIT_PSK_HASH_RECV --> INIT_TLS_START : psk_loaded && hash match
    INIT_PSK_HASH_RECV --> INIT_PSK_READ_SEND : !psk_loaded && non-zero hash OK
    INIT_PSK_HASH_RECV --> Failed : mismatch / invalid / zero sentinel

    INIT_PSK_READ_SEND --> INIT_PSK_READ_RECV : 0xE4 tag 0xbb010002 (<=256 B)
    INIT_PSK_READ_RECV --> INIT_PSK_READ_SEND : NEED_MORE & reads < 16
    INIT_PSK_READ_RECV --> INIT_TLS_START : DPAPI+TLV valid & SHA256 match
    INIT_PSK_READ_RECV --> Failed : DPAPI/TLV/HMAC/IV/hash/budget error

    INIT_TLS_START --> INIT_TLS_START_ACK : 0xD0 (00 00)
    INIT_TLS_START_ACK --> INIT_TLS_RX
    INIT_TLS_RX --> INIT_TLS_DELAY : RX B0 fed to OpenSSL
    INIT_TLS_RX --> INIT_TLS_RX : RX timeout (!tls_done)
    INIT_TLS_DELAY --> INIT_TLS_TX_PULL : 10 ms
    INIT_TLS_TX_PULL --> INIT_TLS_TX_PULL : TX B0 flight (out_n > 0)
    INIT_TLS_TX_PULL --> INIT_TLS_RX : out_n == 0 && !tls_done
    INIT_TLS_TX_PULL --> INIT_SET_PARAM : tls_done == TRUE
    INIT_TLS_RX --> INIT_SET_PARAM : tls_done == TRUE
    INIT_TLS_RX --> Failed : tls_error from SSL_accept
    INIT_TLS_TX_PULL --> Failed : tls_error from SSL_accept

    INIT_SET_PARAM --> INIT_SET_PARAM_ACK : 0x90 (256 B)
    INIT_SET_PARAM_ACK --> INIT_DEL_TMPL_1
    INIT_DEL_TMPL_1 --> INIT_DEL_TMPL_1_ACK : 0xC4 (01 00)
    INIT_DEL_TMPL_1_ACK --> INIT_DEL_TMPL_2
    INIT_DEL_TMPL_2 --> INIT_DEL_TMPL_2_ACK : 0xC4 (01 00)
    INIT_DEL_TMPL_2_ACK --> INIT_SESSION
    INIT_SESSION --> INIT_SESSION_ACK : 0x60 (01 00)
    INIT_SESSION_ACK --> INIT_D6_POST
    INIT_D6_POST --> INIT_D6_POST_ACK : 0xD6 (00 00)
    INIT_D6_POST --> INIT_ARM : Skip 0xD6 if bg_retry_count > 0
    INIT_D6_POST_ACK --> INIT_ARM
    INIT_ARM --> INIT_ARM_ACK : 0xAE (00 01 00)
    INIT_ARM_ACK --> INIT_FDT
    INIT_FDT --> INIT_FDT_ACK : 0x32 (35 B)
    INIT_FDT_ACK --> INIT_BG_TRIG

    INIT_BG_TRIG --> INIT_BG_RX : 0x20 capture trigger
    INIT_BG_RX --> INIT_BG_PROCESS : any non-empty USB RX
    INIT_BG_RX --> INIT_BG_REARM_34_1 : non-timeout RX error (skip BG)
    INIT_BG_PROCESS --> INIT_BG_RX : img_len < 10564 B
    INIT_BG_PROCESS --> INIT_BG_LOOP_CHECK : decoded frame accumulated
    INIT_BG_LOOP_CHECK --> INIT_BG_TRIG : bg_frames_captured < 5
    INIT_BG_LOOP_CHECK --> INIT_BG_REARM_34_1 : 5 frames averaged & mean >= min_mean
    INIT_BG_LOOP_CHECK --> INIT_BG_REARM_34_1 : bg_mean < min_mean (sets bg_waiting_lift)

    INIT_BG_REARM_34_1 --> INIT_BG_REARM_34_2 : 0x34 + ACK (x2)
    INIT_BG_REARM_34_2 --> INIT_BG_REARM_DELAY : 150 ms
    INIT_BG_REARM_DELAY --> INIT_BG_REARM_AE : 0xAE + ACK
    INIT_BG_REARM_AE --> INIT_BG_REARM_32 : 0x32 + ACK
    INIT_BG_REARM_32 --> INIT_BG_WAIT_LIFT : 0x32/0x02 sets bg_wait_lift_consumed or init_touch_pending
    INIT_BG_WAIT_LIFT --> [*] : !bg_waiting_lift -> init_completed
    INIT_BG_WAIT_LIFT --> INIT_BG_REARM_32 : FDT consumed & budget >= 1200 ms (<= 8 rearms or cap)
    INIT_BG_WAIT_LIFT --> INIT_SESSION : 3 quiet polls / explicit lift / cap & budget OK -> retry BG
    INIT_BG_WAIT_LIFT --> Failed : rem_ms < 1200 ms (or <= poll_ms + 50) -> remove finger from sensor
```

### Why PSK Recovery Lives Before TLS (and Why TLS Failure Never Triggers Recovery)

1. **Pre-TLS dependency**: `goodix_gm168_tls_init()` registers `psk_server_cb()` (`driver/goodix_tls.c`), which reads the 32-byte `goodix_gm168_psk` buffer as soon as the sensor sends its TLS `ClientHello` after `INIT_TLS_START` (`0xD0`). Both loading `psk.bin` and recovering from `0xE4` (`0xbb020001` + `0xbb010002`) therefore run in `INIT_PSK_GATE` **before** `0xD0` is ever sent.
2. **Pre-TLS cryptographic proof**: before `INIT_TLS_START` runs, the active key (whether loaded from `psk.bin` or recovered from `0xbb010002` + `0xbb010003`) has **already** matched the sensor's fresh `0xbb020001` SHA-256 reply in constant time (`CRYPTO_memcmp`).
3. **Why TLS failure never invokes recovery**: if `SSL_accept()` subsequently fails, the PSK is already known to match the MCU's `0xbb020001` digest. A failure at that stage indicates an OpenSSL provider/cipher-policy mismatch (e.g., missing `OPENSSL_CONF` for legacy `PSK-AES128-CBC-SHA256` on Fedora 45), a stale MCU TLS state from an unreset prior session, or USB framing loss—none of which can be fixed by re-reading `0xE4`. Falling back to recovery after TLS failure would also violate the fail-closed policy when an existing `psk.bin` mismatches.
4. **Handshake error propagation**: `on_tls_done()` stores the handshake `GError` in `self->tls_error` and cancels the current I/O wait. The INIT callbacks consume that saved error before their generic cancellation handling, so activation fails promptly with the TLS cause rather than the INIT watchdog. No PSK recovery is attempted.

## `CAP`, `REARM`, `RECOVER`, and `DEINIT` State Machines

```mermaid
stateDiagram-v2
    state "Touch Polling (EP_IN 0x83)" as POLL
    state "Capture Settle Timer (150 ms default)" as SETTLE

    POLL --> SETTLE : A0 touch (echo=0x32, status=0x02)
    SETTLE --> CAP_TRIG : capture_after_settle_cb() (no finger-present yet)

    state CAP {
        [*] --> CAP_TRIG
        CAP_TRIG --> CAP_RX : 0x20 scan trigger
        CAP_RX --> CAP_PROCESS : USB RX received
        CAP_RX --> CAP_RX : Timeout #1
        CAP_RX --> CAP_TRIG : Consecutive timeout == 2 (re-trigger)
        CAP_PROCESS --> CAP_RX : img_len < 10564 B
        CAP_PROCESS --> [*] : img_len >= 10564 B -> capture_completed()
    }

    CAP --> CAP_TRIG : Dual #1 complete -> start Dual #2 (no REARM)
    CAP --> REARM_34_1 : Quality-gate retry (rd->retry = TRUE)
    CAP --> REARM_34_1 : Usable best (q > 0) -> gm168_submit_capture() before REARM
    CAP --> REARM_34_1 : Zero-quality dual / fallback -> drop FpImage (capture_submitted = FALSE)
    CAP --> REARM_34_1 : Capture error (no candidate) -> save rd->err

    state REARM {
        [*] --> REARM_34_1
        REARM_34_1 --> REARM_34_1_ACK : 0x34
        REARM_34_1_ACK --> REARM_34_2
        REARM_34_2 --> REARM_34_2_ACK : 0x34
        REARM_34_2_ACK --> REARM_DELAY
        REARM_DELAY --> REARM_AE : 150 ms (submit/drop) / 200 ms (retry)
        REARM_AE --> REARM_AE_ACK : 0xAE
        REARM_AE_ACK --> REARM_32
        REARM_32 --> REARM_32_ACK : 0x32
        REARM_32_ACK --> REARM_WAIT_LIFT : 0x32/0x02 sets consumed_touch (+ fdt_disarmed_at_cap if cap)
        REARM_WAIT_LIFT --> [*] : deinit_pending || rd->retry || rd->fdt_rearm_only || lift detected
        REARM_WAIT_LIFT --> REARM_32 : FDT touch consumed (rearm32_count < 8 & !deinit_pending)
    }

    REARM --> DEINIT : rearm_completed() & deinit_pending (success/error/watchdog; preserves fast path only if FDT armed)
    REARM --> CAP_TRIG : rearm_completed() with rd->retry == TRUE
    REARM --> [*] : rearm_completed() & capture_submitted -> finger_status(FALSE)
    REARM --> POLL : rearm_completed() & !capture_submitted & !rd->err
    REARM --> Failed : rearm_completed() & rd->err -> session_error()
    REARM --> RECOVER : rearm_completed(error || disarmed FDT) -> escalate (preserves capture_submitted)

    state RECOVER {
        [*] --> RECOVER_SESSION : 0x60 -> 0xAE -> 0x32 -> 0x34x2 -> 150ms -> 0xAE -> 0x32
        RECOVER_SESSION --> RECOVER_WAIT_LIFT : 0x32/0x02 consumed_touch & !capture_error & !fdt_rearm_only
        RECOVER_WAIT_LIFT --> [*] : lift / rearm32 <= 8 / cap (fails if FDT stays disarmed)
    }

    RECOVER --> [*] : RECOVER OK && capture_submitted -> finger_status(FALSE)
    RECOVER --> POLL : RECOVER OK && !capture_submitted && !capture_error
    RECOVER --> Failed : capture_error present or RECOVER failed -> session_error()

    state DEINIT {
        [*] --> DEINIT_POWER : Completes immediately (no 0xD6 power-off)
    }
```

### Key `CAP` / `REARM` / `RECOVER` Mechanics

- **Overlapped early submission (`gm168_submit_capture()`)**:
  - `capture_after_settle_cb()` does **not** call `fpi_image_device_report_finger_status(TRUE)` after the settle delay. The settle default was retuned back `220 ms` → `150 ms` (`GM168_CAPTURE_SETTLE_MS`, provisional on one owner device after live log analysis showed `220 ms` pushed dual frame #2 to ~`293 ms` during fast taps, clamp `100..2000` via `$GM168_CAPTURE_SETTLE_MS`); `GM168_WAIT_LIFT_POLL_DEFAULT_MS = 150` is unchanged.
  - Once `capture_completed()` obtains a usable frame (`quality > 0.0f`), `gm168_submit_capture()` sets `self->capture_submitted = TRUE`, calls `report_finger_status(TRUE)` and `fpi_image_device_image_captured()`, and then launches `start_rearm_ssm()`.
  - Because `image_captured()` runs before `REARM`, `GTask` SIGFM extraction and verify/identify matching can complete concurrently while `REARM` runs the capacitive discharge (`0x34`) and `wait_lift` loop. Overlap responsiveness is independent of `GM168_CAPTURE_SETTLE_MS` (`150 ms` default).
  - `dev_change_state(FPI_IMAGE_DEVICE_STATE_AWAIT_FINGER_OFF)` only clears `self->active_state = FALSE` and does **not** report finger-off (reporting it there would deactivate and cancel the active `REARM` SSM). Only `rearm_completed()` or `recover_completed()` clears `self->capture_submitted` and emits `report_finger_status(FALSE)`.
- **Zero-quality discard (no false-FDT retries)**:
  - If both dual frames have `quality == 0.0f` (or a mid-retry error fallback has `quality == 0.0f`), `capture_completed()` unrefs and discards the `FpImage`, keeps `self->capture_submitted == FALSE`, and runs `start_rearm_ssm(self, NULL)` without calling `report_finger_status(TRUE)`, `image_captured()`, or `retry_scan()`. No libfprint retry or verify attempt is consumed, and `rearm_completed()` resumes `start_polling()` since the core never left `AWAIT_FINGER_ON`.
  - Capture errors without a usable frame still pass `rd->err` through `REARM`/`RECOVER` and terminate with `fpi_image_device_session_error()`.
- **Quality/rank candidate selection and pre-stretch noise floor (`driver/gm168_capture_policy.h`)**: best-of-N keep remains ordered by post-stretch `quality`, preserving the accept/retry invariant when a later frame crosses `GM168_QUALITY_THRESH`. When `self->background != NULL`, `capture_completed()` gates post-stretch quality through `gm168_raw_signal_ok(r, min_rank)` (`GM168_RAW_RANK_MIN_DEFAULT = 400`, overridable via `$GM168_RAW_RANK_MIN` in `0..16777216`, `0` disables): frames below the pre-stretch floor force effective `q = 0.0f` and `rank = gm168_effective_rank(q, r) = 0.0f`, so weak noise (~143 variance) cannot be stretched into fake quality and instead feeds cleanly into the existing `0.0f` retry/dual/drop path without displacing higher-quality candidates or leaking `FpImage` refs (bypassed when `self->background == NULL`). `gm168_raw_rank()` computes **block-local** population variance over centered non-overlapping `8x8` blocks inside the central crop (`GM168_RAW_RANK_BLOCK_PX = 8`, `6x6 = 36` blocks on `80x64`, capped at `GM168_RAW_RANK_MAX_BLOCKS = 256`), subtracting each block's own mean and returning the mean of the **lower half** of sorted block variances (`18/36` blocks on `80x64`) with a `> 30%` 12-bit saturation rejection. `gm168_dual_pick()` checks effective post-quality for usability, then prefers the settled second frame unless the first clearly wins (`rank2 * 5 < rank1 * 4`); two usable zero ranks tie in favor of frame #2, while a rejected zero-quality frame cannot win. The raw rank is never compared against `GM168_QUALITY_THRESH`. While `dual_in_second` is set and frame #1 is usable (`dual_pending_quality > 0.0f`), `capture_completed()` accepts immediately after frame #2 instead of spending an extra rearm retry.
- **Budget-bounded `CAP_RX`**: each `CAP_RX` USB read uses `min(GM168_USB_RX_SHORT_TIMEOUT_MS, max(50, GM168_CAPTURE_BUDGET_MS - elapsed_ms))` (`1000 ms` max, `600 ms` total touch budget, `50 ms` floor) so a quiet sensor cannot stall past the budget.
- **Re-trigger on consecutive timeouts**: after `GM168_CAP_RX_RETRIG_AFTER` (`2`) consecutive `CAP_RX` timeouts, `capture_rx_cb()` jumps back to `CAP_TRIG` once in case the sensor dropped the scan trigger.
- **1-byte framing resync**: in `CAP_PROCESS`, encountering an unknown packet type byte drops **only 1 byte** from `self->stitch_buf` rather than wiping the whole buffer, preserving trailing valid packets.
- **TLS record drain and packet ownership**: after each `B0`/`B2` feed, `gm168_tls_drain()` reads the first record with the bounded socketpair wait and then drains all already-available records without sleeping. The consumed wire packet is removed from `stitch_buf` before `CAP` can complete, while any unprocessed tail remains buffered.
- **Background short-read progress and `INIT_BG_WAIT_LIFT` budget gating**: every non-empty `INIT_BG_RX` transfer advances to `INIT_BG_PROCESS`; a residual wire tail smaller than `10564` bytes can therefore complete a partially decoded frame. A non-timeout USB error skips BG and enters the normal rearm chain instead of re-listening until the watchdog. When `bg_mean < min_mean`, `gm168_init_bg_has_budget()` requires both `bg_retry_count < max_retries` (`GM168_BG_RETRIES_DEFAULT = 7`, clamped `0..10` via `$GM168_BG_RETRIES`, raised from `3`) and `rem_ms >= GM168_INIT_BG_RETRY_MIN_BUDGET_MS` (`1200 ms`) before entering `INIT_BG_REARM_34_1`. Inside `INIT_BG_WAIT_LIFT`:
  - Entry checks `rem_ms < GM168_INIT_BG_RETRY_MIN_BUDGET_MS || rem_ms <= (gint64) poll_ms + 50` via `gm168_fail_init_bg_budget()`, and the cap-bypass `bg_wait_lift_rearm_only` jump to `INIT_SESSION` likewise enforces `rem_ms < GM168_INIT_BG_RETRY_MIN_BUDGET_MS`.
  - If `bg_wait_lift_consumed` is clear, `init_bg_wait_lift_cb()` requires `GM168_INIT_BG_QUIET_POLLS` (`3`) consecutive timed-out polls (or an explicit non-touch `0x32` FDT packet) before jumping back to `INIT_SESSION` to retry dark background capture.
  - Both `bg_wait_lift_rearm32` re-arms (`gm168_init_bg_can_rearm()`) and quiet-poll continuations check remaining `INIT` deadline budget against `GM168_INIT_BG_RETRY_MIN_BUDGET_MS` (`1200 ms`) and `poll_ms + 50 ms`, failing cleanly with `"remove finger from sensor"` instead of tripping the generic `10000 ms` `INIT` watchdog when a finger stays on the pad.
- **Recovery completion contract and `RECOVER_WAIT_LIFT`**: `REARM` and `RECOVER` do not store an `FpImage` in `RearmData` or `RecoverData`; instead, `RECOVER` preserves `self->capture_submitted` (and any saved `rd->capture_error`) across escalation. If `REARM` finishes normally (not `deinit_pending` and not `retry`) with `rd->fdt_disarmed_at_cap || rd->consumed_touch`, `rearm_completed()` invalidates the fast path and escalates to `start_recover_ssm()` instead of polling on a disarmed FDT. Inside `RECOVER`, if `RECOVER_32_ACK` saw `0x32/0x02` (`rd->consumed_touch`, with no `capture_error` and `!rd->fdt_rearm_only`), `RECOVER_WAIT_LIFT` (`recover_wait_lift_cb()`, `gm168_recover_rearm_or_fail()`) watches for lift and re-arms `RECOVER_32` up to `GM168_WAIT_LIFT_MAX_REARMS` (`8`) while `rem_ms >= poll_ms + 300`. If `RECOVER` fails, `recover_completed()` invalidates the fast path and surfaces `fpi_image_device_session_error()` (superseding any older capture error). If `RECOVER` succeeds:
  - if `rd->capture_error` is present, it invalidates the fast path and surfaces `fpi_image_device_session_error()`;
  - else if `rd->fdt_disarmed_at_cap || rd->consumed_touch`, it invalidates the fast path and fails the session (`FP_DEVICE_ERROR_GENERAL`, `"Sensor FDT remained triggered during recovery — remove finger from sensor"`);
  - else (`self->fast_path_valid = !self->suspend_invalidated`), if `self->capture_submitted` is `TRUE` (usable frame already submitted before `REARM`), it clears `capture_submitted` and reports `fpi_image_device_report_finger_status(img_dev, FALSE)`;
  - otherwise (`!capture_submitted` and no `capture_error`, such as a discarded zero-quality touch or an unsubmitted retry), the core is still in `AWAIT_FINGER_ON`, so `recover_completed()` resumes `start_polling()` directly without emitting a libfprint retry.
- **Terminal USB/cancellation handling**: `FP_DEVICE_ERROR_REMOVED` bypasses fallback and recovery, and `G_IO_ERROR_CANCELLED` exits quietly without escalating to `RECOVER`. A recovery failure takes precedence over any older saved capture error.
- **Bounded `wait_lift_cb()`**: polls `EP_IN` with `gm168_wait_lift_poll_ms()` (`150 ms` default, configurable `50..1000 ms` via `$GM168_WAIT_LIFT_POLL_MS`).
  - If the finger stays on or quick-taps during `wait_lift` or `REARM_32_ACK`, FDT fires (`echo=0x32, status=0x02`) and sets `rd->consumed_touch = TRUE`. On the subsequent timeout or explicit FDT lift (when `!deinit_pending`), `wait_lift_handle_finger_gone()` jumps back to `REARM_32` to re-arm FDT (otherwise `start_polling()` would listen on a disarmed FDT).
  - Re-arms are capped at `GM168_WAIT_LIFT_MAX_REARMS` (`8`), after which `rd->fdt_rearm_only = TRUE` triggers one final `REARM_32` and exits `REARM_WAIT_LIFT` immediately via `gm168_should_skip_wait_lift()`. If `0x32/0x02` fires again during that cap-bypass `REARM_32_ACK`, `rd->fdt_disarmed_at_cap = TRUE` is recorded so `rearm_completed()` escalates to `RECOVER` instead of reporting a healthy armed exit.
  - `wait_lift_cb()` checks `gm168_ssm_deadline_expired()` **on every callback** (not only on state transitions) so continuous finger holding cannot loop indefinitely without hitting `GM168_REARM_DEADLINE_MS` (`6000 ms`).

## ACK Semantics (`0x00`, `0x01`, `0x03`) and Coalesced Packets

### Two `A0` Response Shapes

`ack_cb()` in `driver/goodix_gm168.c` handles both `A0` response layouts emitted by Goodix firmware:

1. **Inner-`0xB0`-marked ACK** (`packet_len >= 10 && packet[4] == GOODIX_GM168_PKT_TLS` (`0xB0`)):
   - `echo_cmd = packet[7]`, `status = packet[8]`.
   - Seen on `GFUSB` firmware (and as the immediate ACK preceding `0xE4` data responses).
2. **Direct-echo `A0` packet** decoded via `goodix_gm168_decode_ack()` (`driver/goodix_proto.c`):
   - `echo_cmd = packet[4]`, `status = packet[7]`, optional `extra = packet + 8` of length `inner_len - 5`.
   - Also carries `0x34` dark baseline readings (`gm168_calibrate_fdt()` extracts 6 channels from bytes `11..22` when `status == 0x00`) and `0x32` touch notifications (`status == 0x02`).

### Accepted ACK Status Codes

| Constant | Byte | Meaning | Behavior in `ack_cb()` |
|---|---:|---|---|
| `GOODIX_GM168_STATUS_OK` | `0x00` | Command succeeded | Advances SSM if `echo == expected_ack_cmd` |
| `GOODIX_GM168_STATUS_BUSY` | `0x01` | Immediate ACK / busy flag | Accepted by `ack_cb()`; in `0xE4` probes, `find_b0_ack()` triggers at most 1 continuation read |
| `GOODIX_GM168_STATUS_MORE` | `0x03` | `GFUSB` continuation flag (more response packets follow) | Accepted by `ack_cb()` and `find_b0_ack()` (`GFUSB_GM168SEC_APP_10036` emits `0x03` during init) |
| `GOODIX_GM168_STATUS_TOUCH` | `0x02` | Finger detected (on `echo=0x32`) | When `expected_ack_cmd == GOODIX_GM168_CMD_FDT_SETUP` (`0x32`), treated as acknowledging `0x32` with FDT consumed (`got_immediate = TRUE`, `got_touch_in_fdt_ack = TRUE`); ignored as an ACK for all other commands; triggers capture in `poll_cb()` |

Any other status byte fails the SSM immediately (`FP_DEVICE_ERROR_PROTO`).

### `ack_cb()` `0x32/0x02` One-Shot FDT Touch Handling

Because GM168 FDT is one-shot, a finger touching during `FDT_SETUP` (`0x32`) can deliver `0x32/0x02` alone or coalesced with `0x32/0x00`. Every SSM's `SsmData` header carries `enum Gm168SsmKind` (`GM168_SSM_INIT`, `GM168_SSM_CAPTURE`, `GM168_SSM_REARM`, `GM168_SSM_RECOVER`, `GM168_SSM_DEINIT`), allowing `ack_cb()` to record the consumed FDT state cleanly when `got_touch_in_fdt_ack` is true:

- **`INIT_BG_REARM_32_ACK` (`GM168_SSM_INIT`)**:
  - If `self->bg_waiting_lift` is `TRUE` (retrying after dark BG rejection), sets `self->bg_wait_lift_consumed = TRUE` and resets `self->bg_wait_lift_quiet_polls = 0`.
  - If `self->bg_waiting_lift` is `FALSE` (post-BG final FDT arm), sets `self->init_touch_pending = TRUE` and calls `gm168_invalidate_fast_path()`, so `init_completed()` leaves `fast_path_valid = FALSE` and `start_polling()` consumes the pending touch immediately after `GM168_CAPTURE_SETTLE_MS` without stalling on an already-consumed FDT.
- **`REARM_32_ACK` (`GM168_SSM_REARM`)**: sets `rd->consumed_touch = TRUE`, and sets `rd->fdt_disarmed_at_cap = TRUE` when `rd->fdt_rearm_only` is active.
- **`RECOVER_32_ACK` (`GM168_SSM_RECOVER`)**: sets `rd->consumed_touch = TRUE` (and `rd->fdt_disarmed_at_cap = TRUE` when `rd->fdt_rearm_only` is active), causing `RECOVER_WAIT_LIFT` to wait for finger release and re-arm.

### Coalesced Bulk Transfers & `0xE4` Single-Continuation Rule

- A single `16 KiB` `EP_IN` bulk transfer can contain multiple concatenated packets (`while (offset + 4 <= transfer->actual_length)`).
- `ack_cb()` walks every packet in the transfer:
  - Evaluates `0xA0` packets for `got_immediate` (ignoring stale ACKs whose `echo` does not match `expected_ack_cmd` in both ACK layouts, and treating `0x32`/`0x02` touch events as `0x32` ACKs with FDT consumed only when `expected_ack_cmd == GOODIX_GM168_CMD_FDT_SETUP`).
  - Feeds any `0xB0`/`0xB2` packets in the same bulk transfer into `process_rx_buffer_for_tls()` so coalesced TLS handshake bytes are never dropped.
  - Advances only after inspecting the full transfer; if no matching ACK was seen, `ack_resubmit_or_fail()` re-submits up to `GM168_USB_RX_RETRY_LIMIT` (`60`).
- **Strict `0xE4` reply handling (`psk_hash_rx_cb`, `psk_read_rx_cb`)**:
  - First searches the entire coalesced transfer via `find_a0_ack()` for `echo == 0xE4`.
  - If absent, ONLY if `!deactivating && ack_retry == 0 && find_b0_ack(..., 0xE4)` detects an immediate `0x01`/`0x03` ACK, submits **one** continuation bulk read (`ack_retry = 1`).
  - Never re-sends `0xE4` and never loops past that single continuation read (`ack_resubmit_or_fail` is deliberately bypassed).

## Cancellation, Generation Guards, and Deadlines

### Generation & Cancellation Guards

- **Monotonic generation counter (`self->generation`)**:
  - Incremented at the start of `dev_activate()` and inside `gm168_dev_deactivate_now()`. A cancellation-deferred `dev_deactivate()` during active `REARM` (when `!self->suspend_invalidated`) deliberately preserves the current generation until `rearm_completed()`.
  - Every `FpiSsm` stores `kind` (`enum Gm168SsmKind`) and `generation` in `SsmData`; `RearmData` and `RecoverData` embed that header as their first `base` field, so `gm168_ssm_is_current()` accesses a real common subobject rather than aliasing unrelated struct types. `poll_cb()` and `capture_after_settle_cb()` receive `self->generation` via `user_data`.
  - `gm168_action_active()` guards active capture/polling callbacks and accepts `FPI_DEVICE_ACTION_ENROLL`, `FPI_DEVICE_ACTION_VERIFY`, `FPI_DEVICE_ACTION_IDENTIFY`, and `FPI_DEVICE_ACTION_CAPTURE` when not cancelled.
  - `gm168_ssm_is_current()` and `gm168_ssm_callback_guard()` check `data->generation == self->generation` at the top of every `*_run_state` and USB callback; stale callbacks free any transfer error and fail with `G_IO_ERROR_CANCELLED`.
  - `gm168_activate_complete()` checks `self->activation_pending && generation == self->activation_generation` so deactivation mid-init cannot double-complete activation.
- **Shared `io_cancellable` and deferred `DEINIT` fast-drain**:
  - Created fresh in `dev_activate()`, wired to `fpi_device_get_cancellable()` via `action_cancelled_cb()`, and cancelled + unrefed in `gm168_dev_deactivate_now()`, aborting any pending `EP_IN`/`EP_OUT` transfer.
  - The sole exception is `gm168_should_drain_rearm(self->rearm_active, self->device_dead) && !self->suspend_invalidated`: `action_cancelled_cb()` preserves `io_cancellable`, and `dev_deactivate()` sets `self->deinit_pending = TRUE` without incrementing generation.
  - Once `REARM` reaches `REARM_WAIT_LIFT` (meaning `0x34` discharge, `0xAE`, and `0x32` FDT arming have already completed), `gm168_should_skip_wait_lift(self->deinit_pending, rd && rd->retry, rd && rd->fdt_rearm_only)` skips the lift-wait loop immediately, and `dev_deactivate()` calls `gm168_should_abort_wait_lift_now(self->rearm_active, self->device_dead, rd && rd->wait_lift_in_progress)` to cancel `self->io_cancellable` immediately instead of waiting `150..5550 ms` for finger lift. `wait_lift_cb()` treats `G_IO_ERROR_CANCELLED` (when `deinit_pending && rd->wait_lift_in_progress`) or any completed poll/lift while `deinit_pending` as an immediate advance to `rearm_completed()`, which evaluates `gm168_rearm_preserves_fast_path()` and executes `gm168_dev_deactivate_now()`.
- **USB Error Classification (`driver/gm168_usb_errors.h`)**:
  - `gm168_classify_usb_error()` categorizes `GError` into `OTHER`, `CANCELLED`, `TIMEOUT`, `NO_DEVICE`, and `IO`.
  - `gm168_handle_fatal_usb_error()` consumes `NO_DEVICE` across all SSM USB callbacks, sets `self->device_dead = TRUE`, and emits `FP_DEVICE_ERROR_REMOVED`. Action/transfer guards read `device_dead` to suppress new polling, commands, rearm, and recovery; a later activation cannot reuse the stale TLS fast path after removal.

### SIGFM Deferred Deactivation Barrier

The `FpImageDevice` core adds a lifecycle barrier around the existing GM168 USB state machines:

- A non-cancelling `fpi_image_device_deactivate()` call made while `finger_present` or `minutiae_scan_active` (including SIGFM extraction) is true sets `action_pending_deactivation` and returns without entering the driver's `DEINIT` SSM.
- The finger-off path and the extraction-completion callback retry the pending request. `DEINIT` starts only when both conditions are false, and the public action completes after normal deactivation completion.
- Final enrollment can therefore report its last stage without deactivating underneath an active frame callback; identify/verify can report a match during `REARM`/`wait_lift` while deferring `DEINIT` until finger-off and extraction completion.
- After `*_finish()`, a late extraction callback checks for a fatal `action_error`, `DEACTIVATING`, or `INACTIVE` before producing enroll progress or identify results. It completes the pending action instead, while `fp_image_device_enroll_maybe_await_finger_on()` additionally requires an active device in `IDLE`; a fatal `REARM`/`RECOVER` therefore cannot trigger an invalid `INACTIVE → AWAIT_FINGER_ON` transition or leave enrollment hanging.
- Cancellation uses `cancelling = TRUE` and clears the core pending flag. Outside active `REARM`, the driver immediately follows the normal generation/cancellation path. If `gm168_should_drain_rearm(self->rearm_active, self->device_dead) && !self->suspend_invalidated`, `action_cancelled_cb()` preserves `io_cancellable`, and `dev_deactivate()` sets `deinit_pending` without incrementing generation or setting `self->deactivating` (immediately aborting an already-active `REARM_WAIT_LIFT` via `gm168_should_abort_wait_lift_now()` or skipping it via `gm168_should_skip_wait_lift()`); `rearm_completed()` then runs `gm168_dev_deactivate_now()` on every success, error, or watchdog exit. This drains FDT restoration for the next fast path while remaining bounded by `GM168_REARM_DEADLINE_MS` and avoiding multi-second lift stalls on cancel. USB removal, capture, suspend-invalidated states, and `RECOVER` always cancel immediately.

Because the GM168 driver submits usable frames before `REARM`/`wait_lift`, the core barrier ensures a match or final enrollment result completed during `REARM` does not deactivate underneath that active SSM—teardown waits until `rearm_completed()` / `recover_completed()` emits `finger_status(FALSE)` and SIFT extraction is idle. It complements—but does not replace—`wait_lift_cb()`, `gm168_ssm_is_current()`, or `io_cancellable`. On `FPI_DEVICE_ACTION_IDENTIFY`, an empty (`NULL` or zero-length) gallery also short-circuits in `fp_image_device_start_capture_action()` with an immediate no-match report and completion without activating the sensor or invoking any SSM.

### Timing and Deadline Contract (`driver/gm168_timeouts.h`)

| Constant | Value | Role |
|---|---:|---|
| `GM168_USB_RX_TIMEOUT_MS` | `2000 ms` | Standard `EP_IN` ACK and `INIT_BG_RX` read timeout |
| `GM168_USB_RX_SHORT_TIMEOUT_MS` | `1000 ms` | `INIT_TLS_RX`, `CAP_RX` ceiling, polling, and `REARM` `0x34`/`0xAE` ACKs |
| `GM168_USB_RX_LONG_TIMEOUT_MS` | `3000 ms` | `INIT_FDT_ACK` (`0x32`) |
| `GM168_USB_TX_TIMEOUT_MS` | `2000 ms` | `EP_OUT` bulk transfer timeout |
| `GM168_WAKEUP_DELAY_MS` | `50 ms` | Post-`0x11` wakeup delay (no MCU ACK) |
| `GM168_TLS_PUMP_DELAY_MS` | `10 ms` | Pacing between `INIT_TLS_RX` and `INIT_TLS_TX_PULL` |
| `GM168_REARM_DELAY_MS` | `150 ms` | Capacitive front-end discharge delay between `0x34` and `0xAE` on submit |
| `GM168_REARM_RETRY_DELAY_MS` | `200 ms` | Delay during quality-gate capture retry (`driver/goodix_gm168.c`) |
| `GM168_CAPTURE_SETTLE_MS` | `150 ms` | Pre-capture finger settle delay (`$GM168_CAPTURE_SETTLE_MS`, `100..2000`; retuned back `220` → `150` provisionally for fast taps) |
| `GM168_WAIT_LIFT_POLL_DEFAULT_MS` | `150 ms` | Default `wait_lift_cb` poll (`$GM168_WAIT_LIFT_POLL_MS`, `50..1000`; `gm168_timeouts.h` static assert uses `300 ms` worst-case bound) |
| `GM168_USB_RX_RETRY_LIMIT` | `60` | Per-state consecutive `ack_cb` / `bg_rx_cb` re-listen cap |
| `GM168_TLS_RETRY_LIMIT` | `60` | Max `INIT_TLS_RX` iterations |
| `GM168_WAIT_LIFT_MAX_REARMS` | `8` | Max `wait_lift_cb` → `REARM_32` loops before forced exit |
| `GM168_INIT_DEADLINE_MS` | `10000 ms` | Wall-clock deadline for `INIT` SSM |
| `GM168_CAPTURE_DEADLINE_MS` | `2000 ms` | Wall-clock deadline for `CAP` SSM (`> GM168_CAPTURE_BUDGET_MS` `600 ms`) |
| `GM168_REARM_DEADLINE_MS` | `6000 ms` | Wall-clock deadline for `REARM` SSM |
| `GM168_RECOVER_DEADLINE_MS` | `5000 ms` | Wall-clock deadline for `RECOVER` SSM |
| `GM168_DEINIT_DEADLINE_MS` | `3000 ms` | Wall-clock deadline for `DEINIT` SSM |
| `GM168_SUSPEND_JUMP_MS` | `1000 ms` | Minimum `CLOCK_BOOTTIME - CLOCK_MONOTONIC` jump treated as suspend/resume (`driver/gm168_lifecycle.h`) |
| `GM168_INIT_BG_RETRY_MIN_BUDGET_MS` | `1200 ms` | Minimum remaining `INIT` budget required to retry BG or re-arm `INIT_BG_REARM_32` (`driver/gm168_lifecycle.h`) |
| `GM168_INIT_BG_QUIET_POLLS` | `3` | Consecutive quiet `INIT_BG_WAIT_LIFT` polls required before BG retry (`driver/goodix_gm168.c`) |

Compile-time `_Static_assert` checks in both `driver/gm168_timeouts.h` and `tests/test_timeouts.c` prevent silent drift across these invariants (`tests/test_timeouts.c` also pins `GM168_SUSPEND_JUMP_MS`, `GM168_INIT_BG_RETRY_MIN_BUDGET_MS`, `GM168_INIT_DEADLINE_MS > GM168_INIT_BG_RETRY_MIN_BUDGET_MS`, `GM168_BG_MIN_MEAN_DEFAULT`, `GM168_RAW_RANK_BLOCK_PX`, `GM168_RAW_RANK_MAX_BLOCKS`, and `GM168_RAW_RANK_MIN_DEFAULT`). The same standalone test executes the `gm168_lifecycle.h` synthetic predicate matrix covering deferred `REARM` draining, `CLOCK_BOOTTIME` suspend-gap detection, fast-path eligibility, `REARM_WAIT_LIFT` skip/abort, fast-path preservation, and `INIT_BG` budget gates.

## Fast Path Across Enroll Stages and Suspend/Resume Invalidation

`fprintd` cycles `dev_deactivate()` → `dev_activate()` between every enrollment stage (`20` stages for GM168) and across open/close bursts while the daemon stays resident:

- **Sensor behavior**: the MCU keeps its TLS session alive across `deactivate`/`activate`; sending a second `0xD0` (`TLS_START`) without a USB device reset leaves the MCU silent on `INIT_TLS_RX` until the watchdog trips.
- **Fast path condition** (`dev_activate()` in `driver/goodix_gm168.c` via `driver/gm168_lifecycle.h`):
  ```c
  gm168_can_use_fast_path (self->tls.ssl != NULL && self->tls_done,
                           self->background != NULL,
                           self->fast_path_valid,
                           was_device_dead,
                           suspend_detected)
  ```
  When true, `dev_activate()` skips USB reset, PSK loading/recovery, TLS handshake, `SET_PARAM`, and the 5-frame dark background capture, completing activation immediately (`gm168_activate_complete(self, self->generation, NULL)`).
- **`fast_path_valid` lifecycle**:
  - Set in `init_completed()` to `!self->init_touch_pending && !self->suspend_invalidated && self->hw_sleep_offset_valid` (fail-closed if reading `CLOCK_BOOTTIME - CLOCK_MONOTONIC` failed or suspend was flagged), in `rearm_completed()` via `gm168_rearm_preserves_fast_path()` on both the `deinit_pending` and normal paths (requiring no SSM error, no saved capture error `rd->err`, no dead device, `!consumed_touch`, `!fdt_disarmed_at_cap`, and `!suspend_invalidated`), and in `recover_completed()` to `!self->suspend_invalidated` only on clean armed recovery.
  - Cleared via `gm168_invalidate_fast_path()` on `poll_cb()` touch consumption or USB error, `start_capture_ssm()`, `INIT_BG_REARM_32_ACK` touch when `!bg_waiting_lift`, `REARM` failure / prior `rd->err` / quality-gate retry / disarmed-FDT escalation, `RECOVER` failure / capture-error / disarmed-FDT failure, `NO_DEVICE` removal, and system suspend/resume.
- **Suspend/resume invalidation & `CLOCK_BOOTTIME` jump check**:
  - `init_completed()` captures a sleep-offset baseline `self->hw_sleep_offset_ms` (`CLOCK_BOOTTIME - CLOCK_MONOTONIC`, reading `CLOCK_BOOTTIME` first in `gm168_read_sleep_offset_ms()` so preemption cannot manufacture a positive jump).
  - On `dev_activate()`, if `self->hw_sleep_offset_valid`, `gm168_suspend_gap_detected(TRUE, self->hw_sleep_offset_ms, cur_sleep_offset_ms, GM168_SUSPEND_JUMP_MS)` checks for a jump `>= 1000 ms` (or `clock_gettime()` failure). Either sets `suspend_detected = TRUE` and forces the slow path (USB reset + fresh `INIT`).
  - `FpDeviceClass` also implements `gm168_suspend()` and `gm168_resume()`: both set `self->suspend_invalidated = TRUE`, invalidate the fast path (cancelling `io_cancellable` during suspend if `deinit_pending`), and complete with `FP_DEVICE_ERROR_NOT_SUPPORTED`.
  - **Offline proof boundary**: `systemctl suspend` / resume cycles and `CLOCK_BOOTTIME` suspend-gap invalidation on physical `27c6:589a` hardware have **not** yet been validated and are verified offline via `tests/test_timeouts.c` only. (Resting-finger `INIT_BG_WAIT_LIFT` recovery was observed on one device during `0.2.1` live validation: `bg_mean = 1927.90 < 2500` cleared in `3` quiet polls (~`450 ms`) and matched on first touch.)
- **Persistence across deactivate/close**: `dev_deactivate()` intentionally does **not** call `goodix_gm168_tls_cancel()`, and `dev_close()` keeps both the TLS session and USB interface claim alive until process exit or `fpi_device_goodix_gm168_finalize()`.
- **Slow path reset**: on cold start, suspend/resume invalidation, or error teardown, `dev_activate()` resets `fast_path_valid`/`suspend_invalidated`/`hw_sleep_offset_valid` and executes a USB `release_interface` → `reset` → `claim_interface` sequence so any stale TLS or MCU FDT state is cleared before `INIT` runs.
