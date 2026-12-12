# Development Guide

## Repository structure

- `driver/` — canonical `goodix_gm168` driver C files copied into
  `libfprint/libfprint/drivers/goodix_gm168/`
- `patches/libfprint-v1.94.100-integration.patch` — diff against upstream
  `libfprint v1.94.100` (`80a4b5ec612892c5c056c48dddaa561452cf37ec`) adding
  SIGFM (`libfprint/sigfm/`), `FPI_PRINT_SIGFM` core support, empty-gallery
  `IDENTIFY` short-circuit, `libfprint_static_dep` test wiring, `test-fpi-sigfm`,
  `test-goodix-gm168-frame-layout`, OpenSSL 3 (`>= 3.0, < 4.0`) dependency logic, and `fprint-list-udev-hwdb`
  allowlist cleanup (`27c6:589a`)
- `tools/apply-overlay.sh` — copies `driver/*` and the synthetic recovery test,
  then applies the patch to a clean pinned `libfprint v1.94.100` checkout
- `tests/test_timeouts.c` — standalone compile-time timeout, lifecycle, and
  capture-policy `_Static_assert` checks (`GM168_CAPTURE_SETTLE_MS`,
  `GM168_BG_MIN_MEAN_DEFAULT`, `GM168_RAW_RANK_MIN_DEFAULT`) plus runtime
  synthetic tests for `driver/gm168_lifecycle.h` and `driver/gm168_capture_policy.h`
- `tests/test-goodix-gm168-psk-recovery.c` — synthetic DPAPI/TLV/OpenSSL and E4
  reply tests; Meson links the pure recovery module without accessing USB
- `packaging/` — `uaccess` udev rule (`packaging/udev/70-goodix-gm168.rules`),
  isolated Fedora 45 RPM packaging (`packaging/fedora/`), Ubuntu/Debian `.deb`
  packaging (`packaging/debian/`), and Arch Linux `PKGBUILD`/`.pkg.tar.zst`
  packaging (`packaging/arch/`), each with a scoped `fprintd` systemd drop-in
- `.github/workflows/release-rpm.yml` (`Release Packages`) — Fedora 45 RPM/SRPM,
  Ubuntu 24.04 / Debian 12 / Debian 13 `.deb`, and Arch Linux `.pkg.tar.zst`
  container builds, offline metadata checks, unified `SHA256SUMS`, and
  tag-driven GitHub prerelease publication (offline CI only)

## Applying and testing changes

1. Obtain a clean `libfprint v1.94.100` checkout (`80a4b5ec612892c5c056c48dddaa561452cf37ec`).
2. Run `./tools/apply-overlay.sh /path/to/libfprint`.
3. Configure, compile, and run tests in an isolated build directory:

```bash
meson setup build /path/to/libfprint \
  --prefix="$PWD/prefix" \
  -Ddrivers=goodix_gm168 \
  -Dgtk-examples=false \
  -Ddoc=false \
  -Dinstalled-tests=false
meson compile -C build
meson test -C build --print-errorlogs
```

4. Check the timeout constants contract:

```bash
cc -std=c11 -Wall -Wextra -Werror -Idriver tests/test_timeouts.c -o /tmp/test_timeouts
/tmp/test_timeouts
rm -f /tmp/test_timeouts
```

To verify `libfprint` links only OpenSSL 3 (`libssl.so.3` / `libcrypto.so.3`) on
Fedora 45, inspect `ldd build/libfprint/libfprint-2.so.2*`.

## Building distribution packages

All package helpers clone and verify pinned upstream commit
`80a4b5ec612892c5c056c48dddaa561452cf37ec`, run inside isolated temporary
directories without modifying the host system, execute the targeted and full
Meson suites plus `tests/test_timeouts.c`, strip unversioned `.so`, headers,
pkgconfig, GIR, and share leftovers from `/opt/libfprint-gm168`, and emit
`SHA256SUMS` without installing the packages.

### Fedora 45 RPM / SRPM

Install the Fedora build dependencies plus `rpm-build` and `bzip2`, then run:

```bash
./packaging/fedora/build-rpm.sh ./dist
```

The runtime library is intentionally private to `/opt/libfprint-gm168/lib64`.
Keep `__provides_exclude_from` so its SONAME does not satisfy system
`libfprint` dependencies, while retaining automatic `Requires` generation for
OpenSSL 3, OpenCV, GLib, and other runtime libraries. The systemd drop-in
(`60-goodix-gm168-rpm.conf`) lives in `%{_unitdir}/fprintd.service.d/`, sets
`LD_LIBRARY_PATH` and `OPENSSL_CONF=/etc/pki/tls/openssl3.cnf`, and omits
`ReadWritePaths`; user overrides remain under `/etc/systemd/`. Do not add global
`ldconfig` configuration or reintroduce `Conflicts: libfprint`.

### Ubuntu 24.04 / Debian 12 / Debian 13 `.deb`

```bash
./packaging/debian/build-deb.sh ./dist
```

Detects `<distro>` from `/etc/os-release` (or uses `$DISTRO_TAG`), verifies
`openssl >= 3.0, < 4.0` and `opencv4 >= 4.5.0`, builds into
`/opt/libfprint-gm168/lib`, asserts `libssl.so.3` (and not `libssl.so.4`) in
`readelf -d`, computes shared-library `Depends` via `dpkg-shlibdeps`, installs
`60-goodix-gm168-deb.conf` (`LD_LIBRARY_PATH=/opt/libfprint-gm168/lib` only,
no `OPENSSL_CONF`, no `ReadWritePaths`), preserves `/etc/goodix-gm168/psk.bin`
and `/var/lib/fprint/` across remove/purge, and outputs
`libfprint-goodix-gm168_<ver>-1~<distro>_amd64.deb` without
`Conflicts`/`Replaces`/`Provides` against `libfprint`.

### Arch Linux `.pkg.tar.zst`

As a **non-root** user (`makepkg` forbids root):

```bash
./packaging/arch/build-arch.sh ./dist
```

Packages the working-tree overlay into a local source tarball, prepends
`/usr/lib/openssl-3/pkgconfig` to `PKG_CONFIG_PATH` when present (matching
`PKGBUILD` `build()` so `openssl-3` resolves instead of Arch's default
OpenSSL 4; manual Arch builds should export the same `PKG_CONFIG_PATH`),
invokes `makepkg` against `packaging/arch/PKGBUILD` (`depends=('...' 'openssl-3' 'opencv')`)
and `packaging/arch/goodix-gm168.install` in a temporary directory, uses the
`opencv5` (`>= 5.0.0`) fallback in `libfprint/sigfm/meson.build` when `opencv4`
is absent, builds into `/opt/libfprint-gm168/lib`, installs
`60-goodix-gm168-arch.conf` (`LD_LIBRARY_PATH=/opt/libfprint-gm168/lib` only),
omits `provides`/`conflicts`/`replaces` against `libfprint`, preserves
`psk.bin` and templates on upgrade/removal, and writes `.pkg.tar.zst`,
`PKGBUILD`, `goodix-gm168.install`, and `SHA256SUMS` to `./dist`. Because Arch
Linux updates `opencv` sonames on a rolling basis, prebuilt `.pkg.tar.zst`
users may need to rebuild locally via `makepkg -si` when `opencv` advances.

### CI and Release Workflows

- `.github/workflows/ci.yml`: runs `test-ubuntu` (incl. `git diff --check`,
  `bash -n` on `packaging/*/*.sh`, `packaging/debian/{postinst,postrm}`, and
  `packaging/arch/goodix-gm168.install`, `sh -n` on `postinst`/`postrm`,
  C11 contract, Meson tests, and Valgrind) and `test-fedora`.
- `.github/workflows/release-rpm.yml` (`Release Packages`): builds Fedora 45
  RPM/SRPM, Ubuntu 24.04 / Debian 12 / Debian 13 `.deb`, and Arch Linux
  `.pkg.tar.zst` + `PKGBUILD` / `goodix-gm168.install` across clean containers,
  validates package metadata and drop-in contents, and on `v*` tags generates
  unified `SHA256SUMS` and publishes a prerelease. Neither workflow accesses
  physical hardware; `.deb` and Arch packages remain offline/container-verified
  until tested on live hardware.

### Mixed Public/Private API Test Linking (`libfprint_static_dep`)

Internal unit tests that exercise both public `fp_*` APIs (`fp_device_open_sync`,
`fp_device_identify*`, `fp_device_close_sync`) and private `fpi_*` helpers
(`fpi_image_device_*`, `fpi_print_*`) must not link against
`libfprint_private_dep`, which pulls in both `libfprint_private` statically and
the shared `libfprint-2.so`. Under `G_MESSAGES_DEBUG=all`, having two copies of
the private/public GLib enum and action implementations causes duplicate
registration failures.

In the integration patch, `libfprint/meson.build` defines `libfprint_static`
(reusing `libfprint.extract_all_objects(recursive: false)`) and exposes
`libfprint_static_dep` (linking `libfprint_static`, `libfprint_private`, and
`libfprint_drivers` without `libfprint-2.so`). `tests/meson.build` links
`fpi-sigfm` against `libfprint_static_dep` with `unit_tests_link_utils` empty
(omitting `test_utils`). Keep this pattern for any future test that mixes
`fp_*` and `fpi_*` calls.

## Updating the integration patch

Keep driver-only changes in `driver/` and avoid mixing them into
`patches/libfprint-v1.94.100-integration.patch`. When core/SIGFM/build files in a
patched `libfprint` tree change, regenerate the patch while excluding both
overlay-owned sources: `libfprint/drivers/goodix_gm168/**` and
`tests/test-goodix-gm168-psk-recovery.c`:

```bash
# New files are untracked in an applied overlay; intent-to-add lets git diff
# include them without committing or staging their contents.
git -C /path/to/libfprint add -N \
  libfprint/sigfm tests/test-fpi-sigfm.c tests/test-goodix-gm168-frame-layout.c

git -C /path/to/libfprint diff \
  80a4b5ec612892c5c056c48dddaa561452cf37ec \
  -- ':!libfprint/drivers/goodix_gm168/**' \
     ':!tests/test-goodix-gm168-psk-recovery.c' \
  > patches/libfprint-v1.94.100-integration.patch
git diff --check
```

## Diagnostic and tuning environment variables

All diagnostic hooks are off by default:

- `GOODIX_GM168_DIR` — override `/etc/goodix-gm168` for isolated non-root runs
- `GM168_LOG_DIR` — enable private per-session protocol text logs (`0700` dir,
  `0600` files)
- `GM168_TRACE=1` — emit `[TRACE]` state-transition timings via `g_warning`
- `GM168_DUMP_FRAMES=<dir>` — dump intermediate `.pgm` and `-meta.txt` stage
  diagnostics (treat output as sensitive biometric data; never publish)
- `GM168_DUP_THRESH` — override enrollment anti-duplicate SIGFM score threshold
  (`0..1000`, default `25`, provisional retune from `15`)
- `GM168_SIGFM_THRESHOLD` — override the SIGFM match threshold (`4..1000`,
  default `7`, provisional; exists for A/B testing and rollback)
- `GM168_VERIFY_RETRIES` — override verify/identify auto-retry count (`0..5`,
  default `2`)
- `GM168_SIGFM_MIN_KEYPOINTS` — override the centered-finger feature-count gate
  (`0..1000`, default `30`; `0` disables)
- `GM168_SIGFM_MIN_COVERAGE` — override active `8x8`-tile coverage (`0..1`,
  default `0.55`; `0` disables)
- `GM168_BG_MIN_MEAN`, `GM168_BG_RETRIES` — dark background validation mean floor
  (default `2500`, provisional retune from `2200` on one owner device) and
  retry cap (`0..10`, default `7`, raised from `3` and bounded by `1200 ms`
  remaining `INIT` budget)
- `GM168_RAW_RANK_MIN` — pre-stretch `8x8` block-local raw-rank noise floor in
  12-bit variance units when dynamic background is active (`0..16777216`,
  default `400`, provisional single-device estimate; `0` disables)
- `GM168_CAPTURE_SETTLE_MS`, `GM168_WAIT_LIFT_POLL_MS` — capture settle and
  lift-poll interval overrides (settle default `150 ms`, provisionally retuned
  back from `220 ms` for fast taps, clamp `100..2000`; lift-poll default `150 ms`, unchanged)

## Remaining blockers before general release / upstreaming

- Independent hardware validation on additional `27c6:589a` devices and other
  firmware versions besides `GFUSB_GM168SEC_APP_10036`.
- Independent hardware validation of read-only PSK recovery; automatic key
  persistence and new-key provisioning remain deliberately separate concerns.
- Follow-up validation across independent devices and controlled A/B samples:
  overlapped capture/`REARM` submission, zero-quality false-touch drop,
  empty-gallery `identify`, `150 ms` settle, block-local `gm168_raw_rank()`,
  `GM168_RAW_RANK_MIN = 400`, `BG_RETRIES = 7`, `DUP_THRESHOLD = 25`,
  `INIT_BG_WAIT_LIFT` resting-finger recovery, and RAM-only FDT calibration
  under `/etc/goodix-gm168` (`0` SELinux AVC write denials) now have
  owner-run `0.2.1` live evidence from one `27c6:589a` device (`2` templates
  `20/20`, `21/21` genuine matches, `3` wrong-finger checks `0` false accepts),
  not broad independent validation or controlled A/B proof.
- Population-scale FAR/FRR evaluation of SIGFM thresholds and enrollment stages
  (`FAR=0` is not claimed from one owner device).
- Same-frame genuine/impostor A/B validation of reciprocal matching and the
  quality gate on revised GM168 captures; translation consensus remains disabled
  until that comparison demonstrates a benefit without impostor regressions.
- `systemctl suspend`/resume cycles (and `CLOCK_BOOTTIME` suspend-gap
  invalidation, still verified offline only in `tests/test_timeouts.c`), USB
  hotplug fault injection, and cancellation stress testing on physical units.
- Upstream `libfprint` umockdev driver test fixtures and `autosuspend.hwdb` sync.
