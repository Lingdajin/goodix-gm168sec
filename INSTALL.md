# Installing and Building `goodix-gm168sec`

This guide covers building the `goodix_gm168` overlay against the pinned
`libfprint` base (`v1.94.100`, commit
`80a4b5ec612892c5c056c48dddaa561452cf37ec`).

Do **not** copy built libraries over `/usr/lib*` behind your package manager,
and do **not** add global `/etc/ld.so.conf.d/` overrides. Start with an isolated
build prefix and run the unit tests first.

## Prerequisites

### Build and test requirements

- `git`
- `meson >= 0.62.0`, `ninja-build`, `pkgconf-pkg-config`
- `gcc` and `gcc-c++` (C11 driver + C++17 SIGFM module)
- `glib-2.0 >= 2.68`, `gio-unix-2.0`, `gobject-2.0`, `gmodule-2.0`
- `gusb >= 0.2.0`
- **OpenSSL 3 development headers (`openssl >= 3.0, < 4.0`)**:
  - **Fedora 45**: `openssl3-devel` (default `openssl-devel` on Fedora 45 ships
    OpenSSL 4, which is rejected by the `goodix_gm168` build check)
  - **Fedora 44 / older**: `openssl-devel`
  - **Arch Linux**: `openssl-3` (Arch ships OpenSSL 4 as default `openssl`;
    prepend `/usr/lib/openssl-3/pkgconfig` to `PKG_CONFIG_PATH` when running
    `meson` or `pkg-config` manually)
- **OpenCV (`opencv4 >= 4.5.0`, or `opencv5 >= 5.0.0` fallback in
  `libfprint/sigfm/meson.build` on Arch Linux)** with core, features2d, and
  calib3d
- **Optional unit-test headers**: `doctest` (`>= 2.0.0, < 3.0.0`) to build
  `sigfm-tests`, `cairo` for `fpi-assembling` test

### Fedora 45 package installation

```bash
sudo dnf install \
  git meson ninja-build pkgconf-pkg-config gcc gcc-c++ patch diffutils \
  glib2-devel libgusb-devel pixman-devel openssl3-devel \
  opencv-devel doctest-devel cairo-devel systemd-devel \
  gobject-introspection-devel
```

### Ubuntu 24.04 / Debian 12 / Debian 13 package installation

```bash
sudo apt update && sudo apt install -y \
  git tar bzip2 meson ninja-build pkg-config gcc g++ patch diffutils \
  dpkg-dev fakeroot libglib2.0-dev libgusb-dev libpixman-1-dev \
  libssl-dev libopencv-dev doctest-dev libcairo2-dev binutils
```

### Arch Linux package installation

```bash
sudo pacman -S --needed \
  base-devel git meson ninja pkgconf diffutils patch bzip2 \
  glib2 glib2-devel libgusb pixman openssl-3 opencv doctest cairo fprintd
```

Confirm pkg-config sees OpenSSL 3 and OpenCV (on Arch Linux, prepend
`/usr/lib/openssl-3/pkgconfig` so `openssl-3` resolves instead of OpenSSL 4,
and check `opencv5` if `opencv4` is absent):

```bash
# Arch Linux only (if OpenSSL 4 is installed as default openssl):
export PKG_CONFIG_PATH="/usr/lib/openssl-3/pkgconfig${PKG_CONFIG_PATH:+:$PKG_CONFIG_PATH}"

pkg-config --modversion openssl                     # must be >= 3.0 and < 4.0
pkg-config --modversion opencv4 || pkg-config --modversion opencv5
```

## 1. Clone pinned `libfprint` and apply the overlay

```bash
git clone --branch v1.94.100 --depth 1 \
  https://gitlab.freedesktop.org/libfprint/libfprint.git

./tools/apply-overlay.sh ./libfprint
```

`tools/apply-overlay.sh` verifies that `./libfprint` is a clean git checkout at
`80a4b5ec612892c5c056c48dddaa561452cf37ec`, copies `driver/*` into
`libfprint/libfprint/drivers/goodix_gm168/` and the synthetic recovery test into
`libfprint/tests/test-goodix-gm168-psk-recovery.c`, checks the integration patch with
`git apply --check`, and applies `patches/libfprint-v1.94.100-integration.patch`.

## 2. Configure, compile, and run tests

Configure an isolated build tree targeting `goodix_gm168`:

```bash
meson setup build ./libfprint \
  --prefix="$PWD/prefix" \
  -Ddrivers=goodix_gm168 \
  -Dgtk-examples=false \
  -Ddoc=false \
  -Dinstalled-tests=false

meson compile -C build
meson test -C build --print-errorlogs
```

When `doctest` and `cairo` are installed, `meson test` executes the SIGFM C++
unit tests (`sigfm-tests`), libfprint SIGFM core integration tests (`fpi-sigfm`),
the packed-frame decoder/layout test (`goodix-gm168-frame-layout`), `fpi-device`,
`fpi-ssm`, and `fpi-assembling` using synthetic fixtures (no USB hardware required).

You can also run the standalone timeout contract check directly from this repo:

```bash
cc -std=c11 -Wall -Wextra -Werror -Idriver tests/test_timeouts.c -o /tmp/test_timeouts
/tmp/test_timeouts
rm -f /tmp/test_timeouts
```

To install into the isolated staging prefix (not system `/usr`):

```bash
meson install -C build
```

## 3. Udev rule (optional, for non-root CLI / example testing)

To grant the active logged-in user `uaccess` permissions for `27c6:589a`:

```bash
sudo install -D -m 0644 packaging/udev/70-goodix-gm168.rules \
  /etc/udev/rules.d/70-goodix-gm168.rules
sudo udevadm control --reload
sudo udevadm trigger --subsystem-match=usb --attr-match=idVendor=27c6
```

## 4. Per-device PSK loading and recovery

If `psk.bin` is absent, activation attempts bounded read-only recovery of the
existing sensor key and uses it in memory for TLS. No Windows unseal step,
sensor provisioning, or host-file write is required. This is currently
validated only with `GFUSB_GM168SEC_APP_10036`.

### Optional persistent PSK for system `fprintd`

If you already have a backup of your own key, install it privately:

```bash
sudo install -d -m 0700 -o root -g root /etc/goodix-gm168
sudo install -m 0600 -o root -g root /path/to/your/psk.bin /etc/goodix-gm168/psk.bin
```

The driver verifies the file against the sensor hash before TLS. An unreadable,
malformed, or mismatching existing file fails closed; move a known-stale backup
aside deliberately rather than letting the driver overwrite it. Under the
default `/etc/goodix-gm168` path (`GOODIX_GM168_DIR` unset), `fprintd` writes
neither `psk.bin` nor `fdt_thresholds.bin` (runtime `0x34` FDT calibration
remains in memory, while any pre-existing `/etc/goodix-gm168/fdt_thresholds.bin`
is still read), so no systemd `ReadWritePaths` exception or SELinux write rule
is needed. Persistence of `fdt_thresholds.bin` (`0600`) applies only when
`$GOODIX_GM168_DIR` is explicitly set.

### For isolated non-root testing

Point `GOODIX_GM168_DIR` at a private directory owned by your user (`0700`). If
you have a persistent key backup, place `psk.bin` there with mode `0600`:

```bash
install -d -m 0700 "$PWD/device-state"
install -m 0600 /path/to/your/psk.bin "$PWD/device-state/psk.bin"
export GOODIX_GM168_DIR="$PWD/device-state"
```

### Important notes on PSK and calibration

- **If `psk.bin` is missing**, activation reads a fresh PSK hash, walks at most
  4096 bytes in at most 16 forward-only `0xE4` requests, parses the DPAPI v1
  length dynamically, and accepts only an exact 104-byte `0xbb010003` record.
  The recovered PSK must match the fresh hash and remains in memory only.
- **Recovery is not provisioning**: it never writes or rotates the sensor key,
  never saves `psk.bin`/`sealed.bin`, and never runs as a retry after a TLS
  failure. Keep a secure PSK backup to avoid repeating recovery after a process
  restart.
- **Re-provisioning under Windows** can rotate the PSK stored in the sensor,
  invalidating an older `psk.bin`.
- **Calibration files are optional**: the driver performs a 5-frame dynamic dark
  background capture at initialization and works without `calib_windows.dat` or
  `cal_scale.bin`. If you supply matching local calibration files, place them in
  the same private `0700` directory with mode `0600`, and never share or commit
  them.

## SIGFM quality-gate tuning (validation only)

GM168 defaults to `30` SIFT keypoints and `0.55` ridge-like tile coverage. Poor enrollment frames and low-detail verification frames produce a centered-finger retry; verification only applies the coverage test after no-match. For local A/B validation, `GM168_SIGFM_MIN_KEYPOINTS` accepts `0..1000` and `GM168_SIGFM_MIN_COVERAGE` accepts `0..1` (`0` disables the respective gate):

```bash
export GM168_SIGFM_MIN_KEYPOINTS=30
export GM168_SIGFM_MIN_COVERAGE=0.55
```

These values are provisional heuristics, not measured FAR/FRR guarantees. Keep the defaults for normal use unless comparing identical local captures, and do not publish frames/templates. Translation consensus remains compile-time A/B API functionality and is not enabled by these environment variables.

## Optional diagnostic logging on SELinux systems

`GM168_LOG_DIR` is optional. On enforcing Fedora, a systemd `ReadWritePaths=` entry controls the filesystem sandbox but does **not** grant SELinux write permission. If `/var/log/goodix-gm168` is recreated with the default `var_log_t` type, `fprintd_t` may log `EACCES` and continue without file logging. For a persistent local diagnostic setup, assign a context writable by `fprintd_t` explicitly:

```bash
sudo semanage fcontext -a -t fprintd_var_lib_t '/var/log/goodix-gm168(/.*)?'
sudo restorecon -Rv /var/log/goodix-gm168
```

Use `semanage fcontext -m` instead of `-a` if that local rule already exists. Keep diagnostic logs outside the public repository and never publish packet captures, fingerprint images, templates, or secrets. Omit `GM168_LOG_DIR` when file diagnostics are not needed.

## Distribution Packages (experimental)

Prebuilt isolated packages are published on the
[Releases page](https://github.com/mrcook1e-ai/goodix-gm168sec/releases). Every
package installs only the `goodix_gm168` private `libfprint` runtime under
`/opt/libfprint-gm168` (`/opt/libfprint-gm168/lib64` on Fedora;
`/opt/libfprint-gm168/lib` on Ubuntu/Debian/Arch), the udev rule, and a
`fprintd.service` drop-in. None replaces, conflicts with, or provides the
system `libfprint`, adds a global `ldconfig` path, or deletes
`/etc/goodix-gm168/psk.bin` and `/var/lib/fprint/` templates on upgrade or
removal.

Only `goodix_gm168` is enabled in these private builds; do not use the same
`fprintd` instance for other fingerprint reader models while a package is
installed. Fedora 45 has owner single-device live validation; **Ubuntu 24.04,
Debian 12/13, and Arch Linux packages are container-built and offline-tested
only** until users validate them on physical hardware.

### Fedora 45 (`x86_64` `.rpm`)

```bash
sudo dnf install ./libfprint-goodix-gm168-0.2.2-*.fc45.x86_64.rpm
```

Installs `/usr/lib/systemd/system/fprintd.service.d/60-goodix-gm168-rpm.conf`,
setting `LD_LIBRARY_PATH=/opt/libfprint-gm168/lib64` and
`OPENSSL_CONF=/etc/pki/tls/openssl3.cnf` strictly for `fprintd.service`.

#### Build the RPM locally

Install the Fedora build requirements above plus `rpm-build` and `bzip2`, then
run from the repository root:

```bash
sudo dnf install rpm-build bzip2 redhat-rpm-config systemd-rpm-macros systemd-udev
./packaging/fedora/build-rpm.sh ./dist
cd dist && sha256sum -c SHA256SUMS
```

### Ubuntu 24.04 / Debian 12 / Debian 13 (`amd64` `.deb`)

Download `libfprint-goodix-gm168_0.2.2-1~<distro>_amd64.deb` (`<distro>` is
`ubuntu24.04`, `debian12`, or `debian13`) and install:

```bash
sudo apt install ./libfprint-goodix-gm168_0.2.2-1~<distro>_amd64.deb
```

Installs `/usr/lib/systemd/system/fprintd.service.d/60-goodix-gm168-deb.conf`,
setting `Environment=LD_LIBRARY_PATH=/opt/libfprint-gm168/lib` only (no
`OPENSSL_CONF` and no `ReadWritePaths`).

#### Build the `.deb` locally

Install the Debian/Ubuntu build requirements above, then run from the
repository root:

```bash
./packaging/debian/build-deb.sh ./dist
cd dist && sha256sum -c SHA256SUMS
```

The script detects `<distro>` from `/etc/os-release` (override with
`DISTRO_TAG=...`), verifies OpenSSL 3 and OpenCV 4, applies the overlay in an
isolated temporary directory, runs the targeted, full, and standalone contract
suites, resolves shared-library dependencies via `dpkg-shlibdeps`, and writes
the `.deb` and `SHA256SUMS`.

### Arch Linux (`x86_64`)

Install the prebuilt package or build locally with `makepkg`:

```bash
# Option A: prebuilt package
sudo pacman -U ./libfprint-goodix-gm168-0.2.2-1-x86_64.pkg.tar.zst

# Option B: build from PKGBUILD + goodix-gm168.install in a clean directory
makepkg -si
```

> **Rolling `opencv` upgrades on Arch Linux**: Arch updates `opencv` sonames
> periodically. If a system upgrade breaks OpenCV shared-library linkage for a
> prebuilt `.pkg.tar.zst`, rebuild from `PKGBUILD` (`makepkg -si`) against the
> installed `opencv`.

Installs `/usr/lib/systemd/system/fprintd.service.d/60-goodix-gm168-arch.conf`,
setting `Environment=LD_LIBRARY_PATH=/opt/libfprint-gm168/lib` only (no
`OPENSSL_CONF` and no `ReadWritePaths`).

#### Build the Arch package locally

As a **non-root** user (`makepkg` refuses to run as root), install the Arch
build requirements above and run from the repository root:

```bash
./packaging/arch/build-arch.sh ./dist
cd dist && sha256sum -c SHA256SUMS
```

The helper clones pinned `libfprint v1.94.100`, verifies `HEAD`, prepends
`/usr/lib/openssl-3/pkgconfig` to `PKG_CONFIG_PATH` (matching `PKGBUILD`
`build()` so `openssl-3` resolves ahead of Arch's default OpenSSL 4, while
`libfprint/sigfm/meson.build` falls back to `opencv5 >= 5.0.0` when `opencv4`
is absent), runs `makepkg` in an isolated temporary workspace (executing
`check()` including targeted/full `meson test` and `tests/test_timeouts.c`),
and copies the `.pkg.tar.zst`, `PKGBUILD`, `goodix-gm168.install`, and
`SHA256SUMS` to `dist/`.

All package helpers and `.github/workflows/release-rpm.yml` verify the exact
pinned upstream commit `80a4b5ec612892c5c056c48dddaa561452cf37ec`, run offline
tests without touching the host system, and publish prerelease assets on `v*`
tags without performing live hardware tests.
