# Testing and Validation Guide

This guide covers building the `goodix_gm168` overlay in an isolated directory, running the offline synthetic test suites and memory checks, understanding the boundary between offline and live hardware proof, and performing safe user-driven validation on physical hardware.

## Offline Proof vs. Live Proof

| Verification Level | What It Proves | What It Does **Not** Prove | Hardware / Privileges Needed |
|---|---|---|---|
| **Offline Synthetic Suites** (`meson test`, `test_timeouts.c`, Valgrind) | Timeout `_Static_assert` contracts (including `150 ms` capture-settle default, `GM168_SUSPEND_JUMP_MS = 1000`, `GM168_INIT_BG_RETRY_MIN_BUDGET_MS = 1200`, `GM168_BG_MIN_MEAN_DEFAULT = 2500`, `GM168_RAW_RANK_BLOCK_PX = 8`, `GM168_RAW_RANK_MAX_BLOCKS = 256`, and `GM168_RAW_RANK_MIN_DEFAULT = 400`), the `test_lifecycle_policy()` matrix (REARM drain, `CLOCK_BOOTTIME` suspend-gap detection, fast-path eligibility, `REARM_WAIT_LIFT` skip/abort, REARM fast-path preservation, and `INIT_BG` budget gates), and the dual-frame pick / effective-rank / block-local raw-rank / pre-stretch signal-floor capture policy on synthetic buffers; OpenSSL 3 dependency enforcement; SIGFM reciprocal/RANSAC/serialization math (incl. NaN/Inf rejection before the small-set gate, inclusive scale bounds, final-tile coverage), tiled coverage, empty-gallery `IDENTIFY` short-circuit, match-before-finger-off ordering, and deferred-deactivation guards; exact packed-frame layout; `FPI_PRINT_SIGFM` `FP3` integration; DPAPI v1/TLV parsing, white-box crypto, zero-sentinel gates, `0xE4` reply validators, and secret buffer cleansing on synthetic vectors | Physical USB packet timing or overlapped `REARM`/SIGFM behavior on a specific laptop host; false-FDT zero-quality touch frequency; actual MCU responses for untested firmware revisions; cold-reboot or `systemctl suspend`/resume fast-path invalidation on live hardware; USB hotplug fault injection; multi-device resting-finger `INIT_BG` recovery or `0x32/0x02` coalesced ACK timing on physical hardware; real-finger FAR/FRR across diverse populations; cross-device correctness of the provisional `150 ms` settle / block-local `gm168_raw_rank()` / `GM168_RAW_RANK_MIN = 400` / BG `2500` / `BG_RETRIES = 7` / `DUP_THRESHOLD = 25` / threshold `7` / ratio `0.30` tunings | None (unprivileged, zero USB access) |
| **Live Hardware Validation** (human user with `27c6:589a`) | End-to-end USB `A0`/`B0`/`B2` transport, `0xE4` recovery/hash verification, TLS 1.2 handshake on host OpenSSL 3, dark BG capture, `20`-stage enrollment, `verify` reliability, cold reboot, suspend/resume, and local impostor rejection | Cross-device portability across arbitrary hardware lots, unconfirmed firmware variants, or population-scale FAR/FRR | Physical `27c6:589a` sensor (`GFUSB_GM168SEC_APP_10036`) + interactive user |

## 1. Isolated Overlay Apply and Build

Never install unreviewed test builds into `/usr/lib*` or alter global `ldconfig` paths. Build against a clean checkout of pinned `libfprint v1.94.100`:

```bash
git clone --branch v1.94.100 --depth 1 \
  https://gitlab.freedesktop.org/libfprint/libfprint.git ./libfprint-src

./tools/apply-overlay.sh ./libfprint-src

# On Arch Linux (where default openssl is 4.x), prepend openssl-3 pkgconfig first:
# export PKG_CONFIG_PATH="/usr/lib/openssl-3/pkgconfig${PKG_CONFIG_PATH:+:$PKG_CONFIG_PATH}"
pkg-config --modversion openssl   # must report >= 3.0 and < 4.0
pkg-config --modversion opencv4 || pkg-config --modversion opencv5   # >= 4.5.0 or >= 5.0.0

meson setup ./build-gm168 ./libfprint-src \
  --prefix="$PWD/prefix" \
  -Ddrivers=goodix_gm168 \
  -Dgtk-examples=false \
  -Ddoc=false \
  -Dinstalled-tests=false

meson compile -C ./build-gm168
```

Verify that the compiled `libfprint` shared library links against OpenSSL 3 (`libssl.so.3` / `libcrypto.so.3`) rather than OpenSSL 4:

```bash
ldd ./build-gm168/libfprint/libfprint-2.so.2* | grep -E 'ssl|crypto|opencv'
```

## 2. Offline Synthetic KAT, Unit, and Negative Test Suites

### Run Full Meson Test Suite

```bash
meson test -C ./build-gm168 --print-errorlogs
```

When `doctest` (`>= 2.0.0, < 3.0.0`) and `cairo` are present, this executes the full synthetic suite (tests for disabled drivers report `SKIP`, while enabled targets must pass):

| Test Target | Source | Coverage Summary |
|---|---|---|
| `goodix-gm168-psk-recovery` | `tests/test-goodix-gm168-psk-recovery.c` (links `gm168_psk_recovery.c` without USB) | Derived 16-byte root secret SHA-256 fingerprint; public `gm168_public_zero_psk_whitebox` sentinel round-trip; `14` pinned synthetic KAT decrypts + `0..100` B length sweep; rejection of bad blob lengths, tampered HMACs, corrupt PKCS#7 padding, non-canonical IVs; clean `ERR_peek_error() == 0`; DPAPI v1 dynamic field-order parsing, bit-length algorithm fields, early cumulative-bounds rejection (`3992` B max), and progressive `NEED_MORE` prefixes; exact `104`-byte `0xbb010003` TLV checks; `0xbb020001` hash mismatch zeroization of `psk_out`; zero-PSK hash/record sentinels; `0xE4` hash & area reply validators |
| `sigfm-tests` | `libfprint/sigfm/tests.cpp` (`doctest`) | Null/empty/blank image handling; in-memory `NaN`/`Inf` rejection in keypoints and descriptors **before** the `rows < 2` small-set gate (one-row non-finite sets fail closed, empty sets stay zero-score); `SGFM` v1 serialization round-trip & copy isolation; rejection of truncated, trailing, bad magic/version, oversized count (`> 16384`), and non-finite floats; explicit serialization-limit, inclusive RANSAC `scale` boundary (`[0.80, 1.25]`), and final-coverage-tile (last full tile counted, trailing partial area ignored) cases; synthetic affine-transformed genuine vs impostor pattern scoring; reciprocal many-to-one rejection; tiled coverage boundary; opt-in translation-consensus A/B path; RANSAC `inlier_ratio` (`>= 0.30`) boundaries |
| `fpi-sigfm` | `tests/test-fpi-sigfm.c` (links `libfprint_static_dep` without `test_utils` so mixed public `fp_*` / private `fpi_*` calls do not pull two copies of enum/action code under `G_MESSAGES_DEBUG=all`) | Async `GTask` extraction + normalization (`PARTIAL` preserved); zero-keypoint and partial-coverage centered-finger policy; deferred-deactivation guards; concurrent extraction guard; `FP3` round-trip & corrupt variant rejection; strict SIGFM/NBIS compatibility; enroll anti-dup `max_score`; verify auto-retry counter & reset semantics; `/sigfm/image_device/identify_empty_gallery` (`NULL`/empty gallery completes immediately as no-match without activate/state changes/retries); `/sigfm/image_device/identify_match_before_finger_off` (match reports during `AWAIT_FINGER_OFF` / `REARM` before finger-off, then finger-off triggers deactivation and clean completion); `/sigfm/image_device/enroll_fatal_during_scan` (fatal `session_error` during asynchronous extraction completes once with the original error, without late enroll progress, invalid state transitions, warnings, or hangs) |
| `goodix-gm168-frame-layout` | `tests/test-goodix-gm168-frame-layout.c` (integration patch) + `driver/gm168_frame_layout.h` | All `5120` stream-index mappings, full synthetic 12-bit packed-frame decode, non-zero padding/trailer exclusion, short/null input rejection |
| `fpi-device`, `fpi-ssm`, `fpi-assembling` | Upstream `libfprint` core tests | `FpDevice` / `FpiSsm` / image assembling core invariants |

### Run Targeted Subsets Quickly

```bash
meson test -C ./build-gm168 \
  goodix-gm168-psk-recovery fpi-sigfm sigfm-tests goodix-gm168-frame-layout \
  --print-errorlogs
```

These suites provide **offline synthetic proof** (`fpi-sigfm` links `libfprint_static_dep` without `test_utils` so mixed public/private calls run cleanly under `G_MESSAGES_DEBUG=all` without duplicate enum registrations).

An owner-run `0.2.1` live validation on one `27c6:589a` (`GFUSB_GM168SEC_APP_10036`) after full template reset and clean isolated RPM reinstall now complements the synthetic suites:

- `2` finger templates enrolled (`20/20` stages each; `5` anti-duplicate rejections at scores `27..51` while accepting overlapped touches up to `24 < 25`).
- `21/21` completed genuine verifications matched (`17` on first touch with max SIGFM score `7..26`, `4` after one bounded retry; `4` separate UI `VerifyStop` cancellations with `0` frames reported `verify-no-match` cleanly).
- Pre-stretch noise floor (`GM168_RAW_RANK_MIN = 400`) filtered `3` weak/noise captures (`raw_rank = 42.6`, `56.1`, `139.8`) out of `152` frames before `gm168_local_stretch()`, while all `149` accepted touches scored `1211.6..45468.4` (`median 24962.9`).
- Single-device wrong-finger sanity check: `3` consecutive wrong-finger touches across both enrolled templates (`120` SIGFM gallery comparisons) reached a maximum score of `4/7` (mostly `0..3`) and returned `verify-no-match` (`0` false accepts).
- `INIT_BG_WAIT_LIFT` recovery triggered when a finger rested at verify open (`bg_mean = 1927.90 < 2500`), cleared in `3` quiet polls (~`450 ms`), captured background, and matched on first touch (`9/7`).
- Zero SELinux `AVC denied { write }` events on `/etc/goodix-gm168` (`keeping runtime FDT thresholds in memory`).

Still unvalidated / offline synthetic contract only: multi-device compatibility across independent `27c6:589a` sensors, alternative firmware variants, USB hotplug fault injection, `systemctl suspend`/resume cycles (including `CLOCK_BOOTTIME` suspend-gap invalidation, still verified offline only in `tests/test_timeouts.c`), and population-scale FAR/FRR (`FAR=0` is **not** claimed from one owner device and a short session). An earlier owner-run clean live test (predating these retunes) also observed the empty-gallery shortcut, zero-quality drop followed by a later match, and three bounded cancellation-drain cycles without `stale device operation` or failed `REARM`/`DEINIT`.

### Translation-Consensus A/B Boundary

`sigfm_match_score_with_flags()` supports `SIGFM_MATCH_FLAG_FORWARD_ONLY` (one-way matching ablation) and `SIGFM_MATCH_FLAG_TRANSLATION_CONSENSUS` (post-RANSAC residual-translation cluster). The production wrapper enables neither experimental override: reciprocal matching is always on and translation consensus is off. Synthetic tests prove deterministic execution, not a genuine/impostor improvement.

Before enabling translation consensus in GM168 production code, run both variants over the **same** locally retained genuine and impostor frames, use identical preprocessing/enrollment galleries and fixed `cv::setRNGSeed()` values, and report score distributions plus threshold decisions separately. Do not publish the frames or templates. A synthetic unit-test pass alone is not authorization to change the production matcher.

### Standalone Timeout, Lifecycle, and Capture-Policy Contract Check

From the repository root, compile and execute `tests/test_timeouts.c` to validate `_Static_assert` invariants in `driver/gm168_timeouts.h` (including `GM168_CAPTURE_SETTLE_MS = 150` and its `100..2000` clamp range), `driver/gm168_lifecycle.h` (`GM168_SUSPEND_JUMP_MS = 1000`, `GM168_INIT_BG_RETRY_MIN_BUDGET_MS = 1200`, and `GM168_INIT_DEADLINE_MS > GM168_INIT_BG_RETRY_MIN_BUDGET_MS`), and `driver/gm168_capture_policy.h` (`GM168_BG_MIN_MEAN_DEFAULT = 2500`, `GM168_RAW_RANK_BLOCK_PX = 8`, `GM168_RAW_RANK_MAX_BLOCKS = 256`, and `GM168_RAW_RANK_MIN_DEFAULT = 400`), plus the runtime matrices:

- `test_lifecycle_policy()` exercises all `8` pure C11 predicates in `driver/gm168_lifecycle.h` over synthetic inputs: `gm168_should_drain_rearm` (preserving USB/generation only for live `REARM`), `gm168_suspend_gap_detected` (missing baseline, non-positive thresholds, zero/negative jitter, below/at/above threshold, negative offsets, and `INT64_MIN`/`INT64_MAX` overflow-safe bounds), `gm168_can_use_fast_path` (all-clear vs missing TLS/BG, invalidated fast path, dead device, or suspend), `gm168_should_skip_wait_lift` (`deinit_pending`, `retry`, `fdt_rearm_only`), `gm168_should_abort_wait_lift_now` (active `REARM` in `REARM_WAIT_LIFT`), `gm168_rearm_preserves_fast_path` (clean exit vs error, `consumed_touch`, `fdt_disarmed_at_cap`, `suspend_invalidated`), `gm168_init_bg_has_budget`, and `gm168_init_bg_can_rearm` (count caps and `1200 ms` floor / zero / negative budgets).
- `test_dual_policy()` and `test_raw_rank()` run on deterministic synthetic `80x64` buffers (plus non-8-multiple, oversized, and tiny geometry cases; no real frames): zero/NaN/tie/margin cases of `gm168_dual_pick`, `gm168_effective_rank` suppression of post-gate-rejected frames, `gm168_raw_rank` block-local `8x8` lower-half variance (pure step edges, shading gradients, partial-edge vs full-sensor `gm168_dual_pick()`, ~144 weak noise vs light/dry ridges, 30% saturation boundary), and `gm168_raw_signal_ok` threshold/NaN/disable checks.

These checks are strictly offline synthetic proof of the C11 contract headers; they do **not** exercise physical `27c6:589a` USB transfers or live `systemctl suspend` cycles.

```bash
cc -std=c11 -Wall -Wextra -Werror -Idriver tests/test_timeouts.c -o /tmp/test_timeouts
/tmp/test_timeouts
rm -f /tmp/test_timeouts
```

## 3. Memory, Leak, and Zeroization Verification

Because PSK recovery and SIGFM manipulate heap buffers and secret keys, run memory checks after modifying C/C++ buffers, parsers, or OpenSSL calls:

### Valgrind Leak & Undefined-Read Checks

```bash
meson test -C ./build-gm168 \
  --setup=valgrind \
  goodix-gm168-psk-recovery fpi-sigfm sigfm-tests goodix-gm168-frame-layout \
  --print-errorlogs
```

Or run a single binary directly with strict leak reporting:

```bash
valgrind --leak-check=full --show-leak-kinds=all --error-exitcode=1 \
  ./build-gm168/tests/test-goodix-gm168-psk-recovery
```

### AddressSanitizer + UndefinedBehaviorSanitizer (Optional Isolated Build)

```bash
meson setup ./build-asan ./libfprint-src \
  -Ddrivers=goodix_gm168 \
  -Dgtk-examples=false -Ddoc=false -Dinstalled-tests=false \
  -Db_sanitize=address,undefined
meson test -C ./build-asan \
  goodix-gm168-psk-recovery fpi-sigfm sigfm-tests goodix-gm168-frame-layout \
  --print-errorlogs
```

### Code-Level Zeroization & Side-Channel Audit Checklist

- All temporary key, plaintext, DPAPI area, and USB transfer buffers in recovery paths are wiped with `OPENSSL_cleanse()` before freeing or returning.
- Hash, HMAC, IV, and white-box sentinel comparisons use constant-time `CRYPTO_memcmp()`.
- On any failure path in `gm168_psk_recover_from_area()`, `psk_out` is explicitly cleansed and `*record_offset_out` is reset to `0`.
- `GError` messages report only lengths, tags, and error codes—never raw PSKs, DPAPI bytes, white-box bytes, or OpenSSL error strings.

## 4. Experimental Package Build Checks (`RPM`, `DEB`, `Arch`)

Every packaging helper runs the four targeted driver/recovery/SIGFM suites, the
full Meson suite, and `tests/test_timeouts.c` (`-std=c11 -Wall -Wextra -Werror`)
during the isolated package build, and verifies non-conflict coexistence with
system `libfprint`:

- **Fedora 45 RPM (`packaging/fedora/build-rpm.sh`)**: checks `%{optflags}`,
  private `/opt/libfprint-gm168/lib64`, `libssl.so.3` `Requires`, absence of
  `Conflicts`/`Provides` against `libfprint`, and `60-goodix-gm168-rpm.conf`.
- **Ubuntu 24.04 / Debian 12 / Debian 13 `.deb` (`packaging/debian/build-deb.sh`)**:
  checks OpenSSL 3 / OpenCV 4, `readelf -d` (`libssl.so.3` and no
  `libssl.so.4`), `dpkg-shlibdeps` `Depends`, private `/opt/libfprint-gm168/lib`,
  absence of `Conflicts`/`Replaces`/`Provides` against `libfprint`, and
  `60-goodix-gm168-deb.conf` (`LD_LIBRARY_PATH` only, no `OPENSSL_CONF` or
  `ReadWritePaths`).
- **Arch Linux (`packaging/arch/build-arch.sh`, non-root)**: prepends
  `/usr/lib/openssl-3/pkgconfig` to `PKG_CONFIG_PATH` (since Arch ships
  OpenSSL 4 as default `openssl` and uses `openssl-3` plus the `opencv5`
  `>= 5.0.0` fallback in `libfprint/sigfm/meson.build`), runs `makepkg`
  `check()`, verifies private `/opt/libfprint-gm168/lib`, absence of
  `provides`/`conflicts`/`replaces` against `libfprint`, `.PKGINFO` deps
  (`openssl-3`, `opencv`, `fprintd`), and `60-goodix-gm168-arch.conf`.

Build locally without installing the results:

```bash
# Fedora 45
./packaging/fedora/build-rpm.sh ./dist

# Ubuntu 24.04 / Debian 12 / Debian 13
./packaging/debian/build-deb.sh ./dist

# Arch Linux (as non-root user)
./packaging/arch/build-arch.sh ./dist
```

`.github/workflows/release-rpm.yml` (`Release Packages`) runs all five clean
container builds (`fedora:45`, `ubuntu:24.04`, `debian:12`, `debian:13`,
`archlinux:latest`), validates package metadata/drop-ins and unified
`SHA256SUMS`, and publishes prerelease assets on `v*` tags. These are offline
build/test results only; the CI runners do not access a physical sensor, and no
physical Ubuntu, Debian, or Arch hardware installation has been run yet.

## 5. Safe User-Executed Hardware Validation

Only the device owner should execute live hardware tests on a physical `27c6:589a` reader. Never run raw USB diagnostic scripts concurrently while `fprintd` holds the device.

### Pre-Flight Checklist

1. Connect AC power and close any virtual machines or USB-passthrough sessions.
2. Confirm the sensor is running `GFUSB_GM168SEC_APP_10036` (never flash experimental firmware).
3. Ensure the udev `uaccess` rule (`packaging/udev/70-goodix-gm168.rules`) is installed if running standalone `libfprint` tools as a non-root user, or use an isolated `$GOODIX_GM168_DIR` (`0700`) for non-root testing.
4. On **Fedora 45**, ensure the `fprintd` systemd drop-in sets `Environment=OPENSSL_CONF=/etc/pki/tls/openssl3.cnf` (scoped strictly to `fprintd.service`; do not weaken system-wide `crypto-policies`). Debian, Ubuntu, and Arch drop-ins set `LD_LIBRARY_PATH` only and do not require `OPENSSL_CONF`.
5. **Do not** enable `GM168_DUMP_FRAMES` or `GM168_LOG_DIR` unless actively debugging locally; never upload raw outputs.

### Recommended Manual Validation Sequence

1. **Clean migration from NBIS**: if old NBIS prints exist, delete them first (`fprintd-delete <user>`).
2. **Activation & enrollment (`20` stages)**: run `fprintd-enroll -f right-index-finger <user>`. Touch calmly for ~0.5 s, lift completely between stages, and shift finger placement across tip, center, left/right edges, and base to cover the `4 × 3.2 mm` sensor and satisfy the anti-duplicate check (`GM168_SIGFM_DUP_THRESHOLD = 25`). A feature-poor or low-coverage press should request centered placement rather than add a stage.
3. **Verification series**: run `fprintd-verify -f right-index-finger <user>` across multiple centered and slightly shifted touches to observe first-touch match, centered-finger quality retries, and bounded no-match auto-retry (`GM168_SIGFM_VERIFY_RETRIES = 2`). Record quality retries separately from genuine no-match results.
4. **Impostor (FAR) check**: test `5+` unenrolled fingers (your other fingers and/or consenting testers) and confirm `verify-no-match`.
5. **Lifecycle resilience**: verify after a cold reboot (which clears MCU volatile state and exercises fresh pre-TLS `0xE4` probe/recovery) and across `3+` `systemctl suspend` / resume cycles before relying on fingerprint unlock. Always keep password authentication enabled in PAM.
6. **Cancellation and removal**: cancel an active capture and confirm a quiet deactivate without `RECOVER` escalation. Also run two immediate verify operations after an early match: cancellation during active `REARM` must log `draining REARM before DEINIT` and `REARM terminal — running deferred DEINIT`, never `stale device operation`, and the second activation must still deliver FDT. With password authentication still available, disconnect the reader during a capture and confirm `FP_DEVICE_ERROR_REMOVED`, no subsequent REARM/RECOVER commands, and a clean return after reconnecting. Treat this as a live fault-injection test, not as part of normal enrollment.

### Dev Logs for State-Machine Validation

For a temporary local dev run, set `GM168_TRACE=1`, `G_MESSAGES_DEBUG=all`, and `GM168_LOG_DIR` to a private `0700` directory writable by `fprintd` (for example, `/var/log/goodix-gm168` with a matching `ReadWritePaths=` sandbox exception). On enforcing SELinux, `ReadWritePaths=` alone is insufficient; see [Optional diagnostic logging on SELinux systems](../INSTALL.md#optional-diagnostic-logging-on-selinux-systems) for the required local file-context rule. **Do not place log directories under `/var/lib/fprint`**: file storage scans entries there as user print galleries. Inspect journal output with `journalctl -u fprintd` and structured session logs only locally. Do not enable `GM168_DUMP_FRAMES` for transport/state-machine testing, and do not publish journal or session logs without reviewing them for device-specific transport metadata. Remove the dev environment override after validation.
