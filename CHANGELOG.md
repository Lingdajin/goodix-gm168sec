# Changelog

All notable changes to the `goodix-gm168` overlay are documented in this file.

## [Unreleased]

## [0.2.2-experimental] - 2026-12-12

### Added
- Debian/Ubuntu packaging under `packaging/debian/` (`build-deb.sh`,
  `fprintd-goodix-gm168.conf`, `postinst`, `postrm`) building isolated
  `libfprint-goodix-gm168_0.2.2-1~<distro>_amd64.deb` packages for Ubuntu 24.04
  (`ubuntu24.04`), Debian 12 (`debian12`), and Debian 13 (`debian13`) via
  `dpkg-shlibdeps`. Installs the private runtime under `/opt/libfprint-gm168/lib`,
  drop-in `/usr/lib/systemd/system/fprintd.service.d/60-goodix-gm168-deb.conf`
  (`LD_LIBRARY_PATH` only, no `OPENSSL_CONF`, no `ReadWritePaths`),
  `70-goodix-gm168.rules`, and `0700` `/etc/goodix-gm168` with no
  `Conflicts`/`Replaces`/`Provides` against system `libfprint`.
- Arch Linux packaging under `packaging/arch/` (`PKGBUILD`,
  `goodix-gm168.install`, `fprintd-goodix-gm168.conf`, `build-arch.sh`) building
  isolated `libfprint-goodix-gm168-0.2.2-1-x86_64.pkg.tar.zst` plus `PKGBUILD`
  and `goodix-gm168.install`. Installs the private runtime under
  `/opt/libfprint-gm168/lib`, drop-in
  `/usr/lib/systemd/system/fprintd.service.d/60-goodix-gm168-arch.conf`
  (`LD_LIBRARY_PATH` only, no `OPENSSL_CONF`, no `ReadWritePaths`),
  `70-goodix-gm168.rules`, and `0700` `/etc/goodix-gm168` with no
  `provides`/`conflicts`/`replaces` against `libfprint`, preserving
  `/etc/goodix-gm168/psk.bin` and `/var/lib/fprint` templates on upgrade/removal.

### Changed
- Bumped Fedora RPM packaging (`packaging/fedora/build-rpm.sh`,
  `packaging/fedora/libfprint-goodix-gm168.spec`) to `0.2.2-1`.
- Expanded `.github/workflows/release-rpm.yml` (`Release Packages`) to build
  Fedora 45 RPM/SRPM, Ubuntu 24.04 / Debian 12 / Debian 13 `.deb`, and Arch
  Linux `.pkg.tar.zst` + `PKGBUILD` / `goodix-gm168.install` assets in clean
  containers, run offline metadata/isolation checks, generate unified
  `SHA256SUMS`, and publish prereleases on `v*` tags.
- Added packaging script syntax checks (`bash -n` across `packaging/*/*.sh`,
  `packaging/debian/{postinst,postrm}`, `packaging/arch/goodix-gm168.install`,
  and `sh -n` on `postinst` / `postrm`) to `test-ubuntu` in
  `.github/workflows/ci.yml`.
- Updated `libfprint/sigfm/meson.build` (in
  `patches/libfprint-v1.94.100-integration.patch`) to fall back to `opencv5`
  (`>= 5.0.0`) when `opencv4` (`>= 4.5.0`) is absent (for Arch Linux OpenCV 5),
  updated Arch packaging (`openssl-3` + `/usr/lib/openssl-3/pkgconfig`
  `PKG_CONFIG_PATH` wiring in `packaging/arch/{PKGBUILD,build-arch.sh}`), and
  updated `.github/workflows/release-rpm.yml` (active drop-in line checking
  after stripping comments/blank lines, plus Arch `openssl-3` / `opencv5`
  support).
- Updated `README.md`, `README.ru.md`, `INSTALL.md`, `AGENTS.md`,
  `docs/DEVELOPMENT.md`, `docs/TESTING.md`, `docs/README.md`, and
  `docs/ru/README.md` with multi-distro isolated package install/build
  instructions, Arch `openssl-3` / `opencv5` guidance, and rolling Arch
  `opencv` rebuild notes.

### Validation
- `0.2.2-experimental` makes no C/C++ driver or matcher source changes
  relative to `0.2.1-experimental` (only `libfprint/sigfm/meson.build` adds an
  `opencv5` `>= 5.0.0` dependency fallback when `opencv4` is absent; the
  single-device `27c6:589a` `GFUSB_GM168SEC_APP_10036` live validation
  documented under `0.2.1-experimental` stands on Fedora 45 for driver and
  matcher behavior).
- Multi-distro `.deb` and Arch Linux packaging scripts and metadata checks are
  verified **offline / in clean containers only**; no physical Ubuntu, Debian, or
  Arch hardware installation has been executed yet.

## [0.2.1-experimental] - 2026-12-12

### Added
- Bilingual English/Russian entry and contributor documentation (`README.md`,
  `README.ru.md`, `CONTRIBUTING.md`, `CONTRIBUTING.ru.md`, `docs/ru/README.md`)
  with RU/EN language switches, full contributor credits, and OLED CLI
  branding (`assets/brand/*`, `docs/BRANDING.md`, `docs/ru/BRANDING.md`).
- Expanded C11 lifecycle policy module (`driver/gm168_lifecycle.h`) with pure
  predicates for deferred `REARM` draining, `CLOCK_BOOTTIME - CLOCK_MONOTONIC`
  suspend-gap detection (`GM168_SUSPEND_JUMP_MS = 1000`), fast-path eligibility,
  `REARM_WAIT_LIFT` skip/abort, fast-path preservation, and `INIT_BG` budget
  gates (`GM168_INIT_BG_RETRY_MIN_BUDGET_MS = 1200`), covered by
  `test_lifecycle_policy()` in `tests/test_timeouts.c`.
- Block-local pre-stretch raw ranking constants (`GM168_RAW_RANK_BLOCK_PX = 8`,
  `GM168_RAW_RANK_MAX_BLOCKS = 256`) and conservative pre-stretch signal floor
  (`gm168_raw_signal_ok()`, `GM168_RAW_RANK_MIN_DEFAULT = 400`, overridable via
  `$GM168_RAW_RANK_MIN` `0..16777216`) in `driver/gm168_capture_policy.h` and
  `driver/goodix_gm168.c`.
- Ignored local upstream checkout directory `libfprint-src/` under `# Build output`
  in `.gitignore`.

### Changed
- Updated `gm168_raw_rank()` (`driver/gm168_capture_policy.h`) from global
  central-crop variance to two-pass population variance over centered
  non-overlapping `8x8` blocks (`6x6 = 36` blocks on `80x64`), subtracting each
  block's own mean and returning the mean of the **lower half** of sorted block
  variances (`18/36` blocks on `80x64`). This suppresses contact-edge steps and
  `<= 50%` partial touches while preserving `> 30%` 12-bit rail saturation
  rejection and the `bg == NULL` fallback.
- Wired `gm168_raw_signal_ok()` in `capture_completed()` when
  `self->background != NULL`: frames below `GM168_RAW_RANK_MIN` force effective
  quality `q = 0.0f` and `rank = gm168_effective_rank(q, r) = 0.0f` so weak
  noise cannot be amplified by `gm168_local_stretch()` into fake quality and
  instead drops or retries cleanly without `FpImage` leaks (bypassed when
  `self->background == NULL`; `GM168_QUALITY_THRESH` remains on the
  post-stretch std-dev metric).
- Retuned `GM168_CAPTURE_SETTLE_MS` back `220 ms` → `150 ms`
  (`$GM168_CAPTURE_SETTLE_MS` clamp `100..2000`) for fast taps, raised
  `GM168_BG_RETRIES_DEFAULT` `3` → `7` (`$GM168_BG_RETRIES` `0..10`, bounded by
  `gm168_init_bg_has_budget()` / `1200 ms` remaining `INIT` budget), and raised
  `GM168_SIGFM_DUP_THRESHOLD` `15` → `25` (`$GM168_DUP_THRESH` `0..1000`).
- Removed the obsolete `ReadWritePaths=-/etc/goodix-gm168` line from
  `packaging/fedora/fprintd-goodix-gm168.conf` and bumped the Fedora 45 RPM
  version `0.2.0` → `0.2.1` (`Release: 1%{?dist}`) in
  `packaging/fedora/build-rpm.sh` and `packaging/fedora/libfprint-goodix-gm168.spec`.
- Synchronized `AGENTS.md`, `README.md`, `README.ru.md`, `INSTALL.md`, and
  `docs/*` with the finalized constants, RAM-only default FDT calibration,
  offline test coverage, and single-device live validation results.

### Fixed
- Lifecycle, fast-path, and FDT touch-handling hardening in `driver/goodix_gm168.c`
  and `driver/gm168_lifecycle.h`:
  - **Suspend/resume & stale fast-path invalidation**: track `fast_path_valid`,
    `suspend_invalidated`, and a `CLOCK_BOOTTIME - CLOCK_MONOTONIC` baseline
    (`gm168_read_sleep_offset_ms()`, `gm168_suspend_gap_detected()` with
    `GM168_SUSPEND_JUMP_MS = 1000`), wire `gm168_suspend`/`gm168_resume`
    (`FP_DEVICE_ERROR_NOT_SUPPORTED`), gate reuse via `gm168_can_use_fast_path()`,
    and invalidate on touch, capture start, `REARM`/`RECOVER` errors, removal,
    or suspend.
  - **`ack_cb()` `0x32/0x02` FDT touch handling**: tag SSMs with `Gm168SsmKind`
    in `SsmData` and treat `0x32/0x02` during `FDT_SETUP` (`0x32`) ACKs as
    acknowledging `0x32` with FDT consumed across `INIT_BG_REARM_32_ACK`
    (`bg_wait_lift_consumed` / `init_touch_pending`), `REARM_32_ACK`
    (`consumed_touch` / `fdt_disarmed_at_cap`, escalating disarmed exits to
    `RECOVER`), and `RECOVER_32_ACK` (`RECOVER_WAIT_LIFT` /
    `recover_wait_lift_cb()`).
  - **`INIT_BG` / `INIT_BG_WAIT_LIFT` budget gating**: require
    `GM168_INIT_BG_QUIET_POLLS` (`3`) quiet polls (or explicit non-touch FDT
    lift) and gate retries/re-arms via `gm168_init_bg_has_budget()` and
    `gm168_init_bg_can_rearm()` (`GM168_INIT_BG_RETRY_MIN_BUDGET_MS = 1200`) so
    resting fingers fail cleanly with `remove finger from sensor` before the
    `INIT` watchdog.
  - **Deferred `DEINIT` fast-drain**: skip `REARM_WAIT_LIFT` via
    `gm168_should_skip_wait_lift()` when `deinit_pending` is set, abort an
    already-active `wait_lift_cb()` immediately via
    `gm168_should_abort_wait_lift_now()`, and preserve fast-path reuse via
    `gm168_rearm_preserves_fast_path()` only when FDT remains armed.
  - **Action guard & poll diagnostics**: include `FPI_DEVICE_ACTION_VERIFY` in
    `gm168_action_active()` and add `fp_dbg` diagnostics in `poll_cb()` for
    FDT touch channels, non-touch `A0` packets, incomplete/trailing transfers,
    and USB errors.
- Gated `gm168_save_fdt_thresholds()` disk persistence on a non-empty
  `$GOODIX_GM168_DIR`: under the default `/etc/goodix-gm168` path (`fprintd`),
  it skips file writes, temp-file creation, and `access(W_OK)` syscalls to
  prevent `SELinux AVC denied { write }` events on cold init while
  `gm168_calibrate_fdt()` keeps calibrated thresholds in memory from `0x34`
  dark baselines and `gm168_load_fdt_thresholds()` still reads any pre-existing
  `fdt_thresholds.bin`.

### Validation
- **Offline synthetic suites**: `tests/test_timeouts.c` (`_Static_assert` pins
  and runtime matrices for `test_lifecycle_policy()`, `test_dual_policy()`, and
  `test_raw_rank()` covering pure step edges, shading gradients, partial-edge
  vs full-sensor `gm168_dual_pick()`, ~144 weak noise vs light/dry ridges,
  `gm168_raw_signal_ok()` boundaries/NaN/disable, 30% saturation, and crop
  geometry edge cases), isolated `meson compile` / targeted + full `meson test`
  (`goodix-gm168-psk-recovery`, `fpi-sigfm`, `sigfm-tests`,
  `goodix-gm168-frame-layout`), and Valgrind leak/undefined-read checks all pass.
- **Single-device live owner validation (`27c6:589a`, `GFUSB_GM168SEC_APP_10036`)**
  after full template reset and clean isolated `0.2.1` RPM reinstall:
  - `2` finger templates enrolled (`20/20` stages each; `5` anti-duplicate
    rejections at scores `27..51` while accepting overlapped touches up to
    `24 < 25`).
  - `21/21` completed genuine verifications matched (`17` on first touch with
    max SIGFM score `7..26`, `4` after one bounded retry; `4` separate UI
    `VerifyStop` cancellations with `0` frames reported `verify-no-match`
    cleanly).
  - Pre-stretch noise floor (`GM168_RAW_RANK_MIN = 400`) filtered `3`
    weak/noise captures (`raw_rank = 42.6, 56.1, 139.8`) out of `152` frames
    before `gm168_local_stretch()`, while all `149` accepted touches scored
    `1211.6..45468.4` (`median 24962.9`).
  - Single-device wrong-finger sanity check: `3` consecutive wrong-finger
    touches across both enrolled templates (`120` SIGFM gallery comparisons)
    reached a maximum score of `4/7` (mostly `0..3`) and returned
    `verify-no-match` (`0` false accepts).
  - `INIT_BG_WAIT_LIFT` recovery triggered when a finger rested at verify open
    (`bg_mean = 1927.90 < 2500`), cleared in `3` quiet polls (~`450 ms`),
    captured background, and matched on first touch (`9/7`).
  - Zero SELinux `AVC denied { write }` events on `/etc/goodix-gm168`
    (`keeping runtime FDT thresholds in memory`).
- **Still unvalidated / offline synthetic contract only**:
  - Multi-device compatibility across independent `27c6:589a` readers,
    alternative firmware variants beyond `GFUSB_GM168SEC_APP_10036`, USB
    hotplug fault injection, `systemctl suspend`/resume cycles (including
    `CLOCK_BOOTTIME` suspend-gap invalidation, still verified offline only in
    `tests/test_timeouts.c`), and population-scale FAR/FRR (`FAR=0` is **not**
    claimed from one owner device and a short session).

### Known limitations
- Validated on only one `27c6:589a` device (`GFUSB_GM168SEC_APP_10036`) over a
  short single-owner session; `GM168_CAPTURE_SETTLE_MS = 150`,
  `GM168_RAW_RANK_MIN_DEFAULT = 400`, `GM168_BG_RETRIES_DEFAULT = 7`,
  `GM168_SIGFM_DUP_THRESHOLD = 25`, `GM168_BG_MIN_MEAN_DEFAULT = 2500`,
  `GM168_SIGFM_THRESHOLD = 7`, and `kMinInlierRatio = 0.30` remain provisional
  tunings pending multi-device and genuine/impostor A/B evaluation.
- PSK recovery is validated only for the existing-key APP 10036 layout; it does
  not provision a new key and does not provide automatic persistent storage.
- Suspend/resume, USB hotplug, and alternative firmware variants remain
  unvalidated for general use.

## [0.2.0-experimental]

### Added
- Immediate no-match completion in `fp_image_device_start_capture_action()`
  when `IDENTIFY` is called with a `NULL` or empty gallery, skipping sensor
  activation, state transitions, and SIGFM verify retries.
- Offline core tests `/sigfm/image_device/identify_empty_gallery`,
  `/sigfm/image_device/identify_match_before_finger_off`, and
  `/sigfm/image_device/enroll_fatal_during_scan` in `tests/test-fpi-sigfm.c`.
- Reciprocal SIGFM descriptor matching with a synthetic many-to-one regression
  test, plus internal forward-only/translation-consensus A/B controls.
  Translation consensus remains disabled in production.
- Normalized-frame SIGFM quality gating (`30` keypoints and `0.55` active `8x8`
  tile coverage by default) with centered-finger retries and deferred
  deactivation while finger presence or asynchronous extraction is active.
- `goodix-gm168-frame-layout` synthetic coverage of the exact production 12-bit
  unpack/transpose function, including all `5120` mappings and malformed input.
- Pure C11 capture-selection policy in `driver/gm168_capture_policy.h`
  (`gm168_dual_pick`, `gm168_effective_rank`, `gm168_raw_rank`,
  `GM168_BG_MIN_MEAN_DEFAULT`), shared by the capture success path and the
  error fallback and exercised by the standalone contract test on synthetic
  buffers only.
- Read-only recovery of the existing PSK when `psk.bin` is absent: fresh E4
  hash validation, dynamic DPAPI v1 parsing, exact white-box TLV validation,
  OpenSSL 3 decryption, constant-time hash verification, and in-memory TLS use.
  No recovered key or DPAPI area is persisted automatically.
- Dedicated synthetic `goodix-gm168-psk-recovery` unit tests for Python parity,
  malformed/truncated/overflow inputs, HMAC/PKCS#7/canonical-IV failures, hash
  mismatch, zero-PSK sentinels, bounded replies, and cleanup.
- Fedora 45 `x86_64` RPM packaging with a private runtime under
  `/opt/libfprint-gm168`, an `fprintd`-only systemd drop-in, a reproducible
  `packaging/fedora/build-rpm.sh` helper, and binary/source RPM checksums. The
  package coexists with system `libfprint` and preserves existing device state.
- GitHub Actions tag-driven Fedora 45 RPM builds and prerelease publication,
  with offline test execution and no live-hardware claims from CI.

### Changed
- Overlapped usable-frame submission in `driver/goodix_gm168.c`:
  `capture_after_settle_cb()` no longer emits
  `fpi_image_device_report_finger_status(TRUE)`; usable frames (`quality > 0`)
  are submitted via `gm168_submit_capture()` before `start_rearm_ssm()` so SIGFM
  extraction and verify/identify matching can complete during `REARM`/`wait_lift`.
  `self->capture_submitted` remains `TRUE` until finger-off, and
  `dev_change_state(AWAIT_FINGER_OFF)` leaves reporting `finger_status(FALSE)`
  exclusively to `rearm_completed()` / `recover_completed()`.
  The `wait_lift` default (`150 ms`) is unchanged — responsiveness gains come
  solely from overlapping processing with `REARM`.
- Dual-capture selection using a pre-stretch global-crop raw ranking score
  computed by `gm168_raw_rank()`. Best-of-N keep remained post-quality ordered,
  `gm168_dual_pick()` preferred the settled second usable frame unless the
  first clearly won (`rank2 * 5 < rank1 * 4`), and `gm168_effective_rank()`
  zeroed rejected frames.
- Provisional tuning defaults in `0.2.0-experimental`: `GM168_CAPTURE_SETTLE_MS`
  `150 ms` → `220 ms`, `GM168_BG_MIN_MEAN_DEFAULT` `2200` → `2500`,
  `GM168_SIGFM_THRESHOLD` `8` → `7` (`$GM168_SIGFM_THRESHOLD` `4..1000`), and
  `kMinInlierRatio` `0.40` → `0.30`; `GM168_SIGFM_DUP_THRESHOLD = 15` and
  `GM168_SIGFM_VERIFY_RETRIES = 2`.
- In `sigfm_match_score_with_flags()`, in-memory NaN/Inf validation of
  keypoints and descriptors runs before the `rows < 2` small-set early return.
- Cancellation-safe `REARM` draining (`gm168_should_drain_rearm()` in
  `driver/gm168_lifecycle.h`), zero-quality false-touch drop, simplified
  `REARM`/`RECOVER` state without `FpImage` retention, `libfprint_static_dep`
  wiring for `fpi-sigfm`, `driver/` layout replacing `src/` + `gm168_cal.h`,
  `patches/libfprint-v1.94.100-integration.patch` targeting `libfprint v1.94.100`,
  SIGFM (`FPI_PRINT_SIGFM`) replacing NBIS (`bz3`), `0x03` (`MORE`) ACK
  handling, and OpenSSL 3 (`>= 3.0, < 4.0`) enforcement.

### Fixed
- Background receive short-read/TLS draining, non-timeout USB error handling,
  prompt TLS handshake error propagation, dual-capture error fallback without
  image retention in `RecoverData`, early-match `REARM` draining before
  `DEINIT`, late SIGFM extraction cancellation/error guards, atomic FDT
  threshold loading/calibration, 16-bit Wallis clamping, and SSM common base
  subobject access.

### Validation
- Offline targeted/full Meson suites, Valgrind checks, and `tests/test_timeouts.c`
  passed for `0.2.0-experimental`.
- Earlier owner-run single-device live tests on `27c6:589a` (`GFUSB_GM168SEC_APP_10036`)
  completed `20/20` `right-thumb` enrollment (with `15` anti-dup rejections and
  one recovered `REARM` timeout) and `5/5` verification matches, as well as an
  earlier clean run observing the empty-gallery shortcut, zero-quality drop,
  and three bounded cancellation-drain cycles; a separate displaced/angled-finger
  sequence produced low-score no-matches.

### Known limitations
- Tested only on limited `27c6:589a` hardware (`GFUSB_GM168SEC_APP_10036`);
  displaced/angled matching, controlled A/B comparison, multi-device
  portability, suspend/resume, USB hotplug, and alternative firmware variants
  remained open.
