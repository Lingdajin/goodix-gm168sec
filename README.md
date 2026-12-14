<h1>
  <img src="assets/brand/header.svg" alt="Goodix GM168SEC (27c6:589a) Linux fingerprint driver for libfprint and fprintd" width="100%">
</h1>

<p><strong>English</strong> · <a href="README.ru.md">Русский</a></p>

<p>Linux fingerprint driver for the <strong>Goodix GM168SEC</strong> capacitive sensor (USB <code>27c6:589a</code>, Shenzhen Goodix Technology).<br>Works with <code>libfprint</code> and <code>fprintd</code> using OpenSSL 3, SIGFM matching, and automatic read-only in-memory PSK recovery — with isolated <code>.rpm</code>, <code>.deb</code>, and Arch packages.</p>

<p><a href="https://github.com/mrcook1e-ai/goodix-gm168sec/actions/workflows/ci.yml"><img src="https://img.shields.io/github/actions/workflow/status/mrcook1e-ai/goodix-gm168sec/ci.yml?style=flat-square&amp;label=CI" alt="CI status"></a> <a href="https://github.com/mrcook1e-ai/goodix-gm168sec/releases"><img src="https://img.shields.io/badge/Packages-RPM_%7C_DEB_%7C_Arch-050505?style=flat-square&amp;labelColor=2A2A2A" alt="RPM, DEB, and Arch packages"></a> <a href="LICENSE"><img src="https://img.shields.io/badge/license-LGPL--2.1--or--later-050505?style=flat-square&amp;labelColor=2A2A2A" alt="License: LGPL-2.1-or-later"></a></p>

<p><a href="docs/README.md"><strong>Documentation</strong></a> · <a href="docs/BRANDING.md">Brand</a> · <a href="CONTRIBUTING.md">Contribute</a></p>

> This is an experimental project. The only confirmed device is USB `27c6:589a`
> running firmware `GFUSB_GM168SEC_APP_10036`. Keep password authentication
> enabled.

## Check your hardware (`lsusb`)

Verify that your laptop has the Goodix `27c6:589a` sensor before installing:

```bash
lsusb | grep -i 27c6:589a
```

Expected USB ID: vendor `27c6` (Shenzhen Goodix Technology), product `589a`
(GM168SEC). Other Goodix USB IDs (such as `27c6:581a`, `27c6:55b4`, or
`27c6:550a`) are not handled by this driver.

## Install (`x86_64` / `amd64`)

**[Download prebuilt packages from GitHub Releases](https://github.com/mrcook1e-ai/goodix-gm168sec/releases)**
for Fedora 45 (`.rpm`), Ubuntu 24.04 / Debian 12 / Debian 13 (`.deb`), and Arch
Linux (`.pkg.tar.zst` / `PKGBUILD`):

### Fedora 45 (`.rpm`)

```bash
sudo dnf install ./libfprint-goodix-gm168-0.2.2-*.fc45.x86_64.rpm
```

Installs the private library under `/opt/libfprint-gm168/lib64` and the drop-in
`/usr/lib/systemd/system/fprintd.service.d/60-goodix-gm168-rpm.conf`.

### Ubuntu 24.04 / Debian 12 / Debian 13 (`.deb`)

Download `libfprint-goodix-gm168_0.2.2-1~<distro>_amd64.deb` (`<distro>` is
`ubuntu24.04`, `debian12`, or `debian13`) and run:

```bash
sudo apt install ./libfprint-goodix-gm168_0.2.2-1~<distro>_amd64.deb
```

Installs the private library under `/opt/libfprint-gm168/lib` and the drop-in
`/usr/lib/systemd/system/fprintd.service.d/60-goodix-gm168-deb.conf`, without
conflicting with or replacing system `libfprint`.

### Arch Linux (`.pkg.tar.zst` or `PKGBUILD`)

Option A — install the prebuilt package:

```bash
sudo pacman -U ./libfprint-goodix-gm168-0.2.2-1-x86_64.pkg.tar.zst
```

Option B — build locally with `makepkg` (place `PKGBUILD` and
`goodix-gm168.install` from the release assets or `packaging/arch/` in a clean
directory):

```bash
makepkg -si
```

> **Arch rolling updates**: Arch Linux updates `opencv` sonames periodically.
> If a rolling upgrade breaks OpenCV linkage in a prebuilt `.pkg.tar.zst`,
> rebuild locally from `PKGBUILD` (`makepkg -si`).

Installs the private library under `/opt/libfprint-gm168/lib` and the drop-in
`/usr/lib/systemd/system/fprintd.service.d/60-goodix-gm168-arch.conf`, without
conflicting with or providing system `libfprint`.

### Enroll and verify

Reconnect the reader if it is external. Then enroll a finger through your
desktop settings or run:

```bash
fprintd-enroll -f right-thumb
fprintd-verify -f right-thumb
```

Each package installs the udev rule and configures `fprintd`. If `fprintd` is
already running, the installer restarts it.

### Important notes

- The system `libfprint` is **not replaced**. This driver is installed separately
  under `/opt/libfprint-gm168` (`/opt/libfprint-gm168/lib64` on Fedora;
  `/opt/libfprint-gm168/lib` on Ubuntu/Debian/Arch), and the override applies
  only to `fprintd.service`.
- **Platform validation boundary**: Fedora 45 has single-device live owner
  validation; Ubuntu 24.04, Debian 12/13, and Arch Linux packages are
  **container-built and offline-tested only** until verified by users on
  physical `27c6:589a` hardware.
- This build contains the **GM168 driver only**. While the package is installed,
  do not use the same `fprintd` instance with other fingerprint reader models.
- Old NBIS templates are incompatible with SIGFM. If a finger was enrolled with
  an older driver, delete its template and enroll again:

  ```bash
  fprintd-delete "$USER"
  fprintd-enroll -f right-thumb
  ```

## PSK and Windows

If `/etc/goodix-gm168/psk.bin` is absent, the driver attempts to read the existing
sensor key and uses it only in memory. A separate Windows setup or manual key
recovery is normally unnecessary.

Re-provisioning the reader under Windows can change its key. If you have your own
`psk.bin`, keep it private. Never upload it to issues or publish it together with
logs, calibration files, or fingerprint images.

Details: [PSK recovery](docs/PSK-RECOVERY.md) and [FAQ](docs/FAQ.md).

## Uninstall

- **Fedora**: `sudo dnf remove libfprint-goodix-gm168`
- **Ubuntu / Debian**: `sudo apt remove libfprint-goodix-gm168` (or `purge`)
- **Arch Linux**: `sudo pacman -R libfprint-goodix-gm168`

After removal, `fprintd` uses the system `libfprint` again. None of the packages
delete `/etc/goodix-gm168/psk.bin` or stored fingerprint templates.

## Current status

On Fedora 45 with one `27c6:589a` device (`GFUSB_GM168SEC_APP_10036`), after a
full template reset and clean isolated `0.2.1` RPM reinstall (`0.2.2` contains no
driver or SIGFM code changes), owner-run live testing observed:

- `2` enrolled finger templates (`20/20` stages each; `5` anti-duplicate
  rejections at scores `27..51` while accepting overlapping placements up to
  `24 < 25`);
- `21/21` completed genuine verifications matched (`17` on first touch,
  `4` after one retry; `4` separate client cancellations with `0` frames
  reported `verify-no-match` cleanly);
- pre-stretch noise filtering (`GM168_RAW_RANK_MIN = 400`) dropped `3` weak
  noise frames before contrast stretch while `149` accepted touches passed;
- `3` consecutive wrong-finger touches across both templates (`120` gallery
  comparisons) peaked at `4/7` and returned `verify-no-match` (`0` false
  accepts);
- resting-finger `INIT_BG_WAIT_LIFT` recovery cleared in `3` quiet polls
  (~`450 ms`) and matched on the first touch (`9/7`), with zero SELinux write
  denials on `/etc/goodix-gm168`.

This is still **single-device evidence from a short session**, not a
population FAR/FRR measurement (`FAR=0` is not claimed) or a guarantee for
other readers. Multi-device compatibility, alternative firmware variants,
USB hotplug fault injection, and `systemctl suspend`/resume cycles (including
`CLOCK_BOOTTIME` suspend-gap invalidation, verified offline via synthetic tests
only) remain unvalidated.

## Source builds and technical details

Prebuilt packages above cover Fedora 45, Ubuntu 24.04, Debian 12/13, and Arch
Linux. To inspect the implementation, build locally, or contribute:

- [INSTALL.md](INSTALL.md) — dependencies, source builds, and local package builds;
- [docs/README.md](docs/README.md) — the complete technical documentation hub;
- [Architecture](docs/ARCHITECTURE.md) and [state machines](docs/STATE-MACHINES.md);
- [USB/TLS protocol](docs/PROTOCOL.md);
- [Image pipeline](docs/IMAGE-PIPELINE.md);
- [SIGFM matching](docs/SIGFM.md);
- [Testing](docs/TESTING.md) and [development](docs/DEVELOPMENT.md).

Contribution rules: [CONTRIBUTING.md](CONTRIBUTING.md). Bug reports:
[Issues](https://github.com/mrcook1e-ai/goodix-gm168sec/issues). Do not attach
keys, templates, calibration files, fingerprint images, or USB captures.

## Credits

Thanks to everyone whose research, code, and testing made this project possible:

| Contributor / project | Contribution |
|---|---|
| **Oleg ([@mrcook1e-ai](https://github.com/mrcook1e-ai))** | Original GM168 research, USB protocol structures, TLS-PSK transport, async SSM state machines, and image pipeline. [`goodix-gm168`](https://github.com/mrcook1e-ai/goodix-gm168) |
| **Daniil Yakoshinov ([@yakoshiq](https://github.com/yakoshiq))** | Hardware validation, security/lifecycle hardening, clean overlay restructuring, and packaging. [`libfprint-goodix-gm168`](https://github.com/yakoshiq/libfprint-goodix-gm168) |
| **wseng ([@wseng](https://github.com/wseng))** | Early driver implementation and protocol contributions. |
| **Space-Dev0 ([@Space-Dev0](https://github.com/Space-Dev0))** | Goodix `27c6:581a` driver, reciprocal matching logic, tiled capture-coverage gate, and deferred deactivation. [`goodix-fingerprint-drivers`](https://github.com/Space-Dev0/goodix-fingerprint-drivers) |
| **Alexander Meiler ([@TheWeirdDev](https://github.com/TheWeirdDev))**, **Matthieu Charette ([@mpi3d](https://github.com/mpi3d))**, **Alireza S.N. ([@alirezasn80](https://github.com/alirezasn80))** | Foundational Goodix `55b4` TLS transport and protocol reverse engineering. [`libfprint (55b4-exp)`](https://github.com/TheWeirdDev/libfprint) |
| **Matthieu Charette ([@mpi3d](https://github.com/mpi3d))**, **Natasha England-Elbro ([@ashenglandelbro](https://gitlab.freedesktop.org/ashenglandelbro))**, **Timur Mangliev ([@tigrmango](https://github.com/tigrmango))** | Original SIGFM algorithm for small capacitive sensors. [libfprint MR !530](https://gitlab.freedesktop.org/libfprint/libfprint/-/merge_requests/530) |
| **libfprint upstream** | Core fingerprint daemon and library infrastructure. [`libfprint`](https://gitlab.freedesktop.org/libfprint/libfprint) |

Substantial portions of the research, code, tests, and documentation were produced
with AI coding assistance under human review and direction. No independent
security audit has been performed. See [NOTICE](NOTICE) for complete attribution.

## License

[LGPL-2.1-or-later](LICENSE), without warranty. See also [NOTICE](NOTICE) and
[SECURITY.md](SECURITY.md).
