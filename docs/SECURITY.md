# Security Notes

See also the root [`SECURITY.md`](../SECURITY.md) policy.

## Private state directory and permissions

The driver reads runtime secrets and per-device state from `GOODIX_GM168_DIR` if
set, or `/etc/goodix-gm168` by default:

```text
/etc/goodix-gm168/            (root:root, mode 0700)
├── psk.bin                   (optional 32-byte backup, root:root, mode 0600)
├── fdt_thresholds.bin        (optional 6-byte FDT state, mode 0600; written only if $GOODIX_GM168_DIR is set)
├── calib_windows.dat         (optional 140464-byte calibration block, mode 0600)
└── cal_scale.bin             (optional 10240-byte scale plane, mode 0600)
```

Before writing `fdt_thresholds.bin`, `gm168_save_fdt_thresholds()` requires
`$GOODIX_GM168_DIR` to be explicitly set and non-empty, and
`gm168_ensure_private_dir()` checks via `g_lstat()` that the directory is not a
symlink, is owned by the effective UID, and has no group or world permission
bits (`0077 == 0`). Under the default `/etc/goodix-gm168` path (`$GOODIX_GM168_DIR`
unset), `gm168_load_fdt_thresholds()` still reads any pre-existing
`fdt_thresholds.bin` and `gm168_calibrate_fdt()` keeps runtime calibrated
thresholds in memory, while performing no write, temp-file creation, or
`access(W_OK)` syscalls on `/etc/goodix-gm168`. Neither PSK recovery nor FDT
calibration needs a `ReadWritePaths` exception or SELinux write permission for
`fprintd` on `/etc/goodix-gm168`.

## PSK lifecycle and Windows re-provisioning

- The 32-byte PSK is device-specific and is never compiled into driver code.
- If `psk.bin` is absent, bounded read-only recovery uses the existing key in
  memory after a fresh SHA-256 match. It does not persist the key, write a DPAPI
  blob, provision a replacement, or retry after failure.
- An existing unreadable, malformed, or mismatching `psk.bin` fails activation
  rather than being silently bypassed or overwritten.
- Re-enrolling or re-provisioning the fingerprint reader under Windows may
  overwrite the PSK in sensor flash. Keep a secure backup and deliberately move
  a known-stale `psk.bin` aside before requesting recovery of the current key.

## Sensitive diagnostics and artifacts

Never commit or upload to issues/PRs:

- `psk.bin`, PSK SHA-256 hashes, `sealed.bin`, or Windows DPAPI blobs;
- `calib_windows.dat`, `cal_scale.bin`, or `fdt_thresholds.bin`;
- `.pgm` / `.png` / `.raw` fingerprint images (including `GM168_DUMP_FRAMES`
  output) or serialized `FpPrint` templates;
- `GM168_LOG_DIR` logs, USB packet captures (`.pcapng`), or Windows binaries.

## Authentication policy

This driver is an experimental community preview with single-device live smoke
evidence only (`0.2.1` on one `27c6:589a`: `2` enrolled templates, `21/21`
genuine matches, `3` wrong-finger touches across both templates returning
`verify-no-match` with `0` false accepts) and no independent security audit.
Reciprocal matching removes ambiguous pairs, but single-device checks do not
establish population-scale FAR/FRR (`FAR=0` is **not** claimed). Suspend/resume
(`systemctl suspend` and `CLOCK_BOOTTIME` suspend-gap invalidation) remains
verified offline only in `tests/test_timeouts.c`, and multi-device, alternative
firmware, and USB hotplug fault-injection coverage remain unvalidated.

The keypoint/coverage gate changes unsuitable captures into centered-finger
retries; it is not an anti-spoofing mechanism. Quality retries are separate from
bounded no-match retries, and a geometrically successful low-coverage match is
still accepted. The experimental translation-consensus flag is offline-only and
disabled in production. Always keep password authentication enabled for login,
`sudo`, and `polkit`.

Report vulnerabilities privately via GitHub security advisories on
`mrcook1e-ai/goodix-gm168sec` rather than public issues.
