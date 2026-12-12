#!/usr/bin/env bash
# SPDX-License-Identifier: LGPL-2.1-or-later
# Build the experimental goodix-gm168 Debian/Ubuntu .deb from the current
# working-tree overlay and a pinned pristine libfprint v1.94.100 checkout.
#
# usage: build-deb.sh [output-dir]
#
# The script never touches the host system: cloning, building, testing, and
# dpkg-deb assembly run inside an isolated mktemp topdir cleaned on exit.
set -euo pipefail

readonly VERSION="0.2.2"
readonly PKG_REV="1"
readonly LIBFPRINT_VERSION="1.94.100"
readonly LIBFPRINT_TAG="v${LIBFPRINT_VERSION}"
readonly LIBFPRINT_HEAD="80a4b5ec612892c5c056c48dddaa561452cf37ec"
readonly UPSTREAM_URL="https://gitlab.freedesktop.org/libfprint/libfprint.git"
readonly PKG_NAME="libfprint-goodix-gm168"
readonly PREFIX="/opt/libfprint-gm168"

usage() {
    echo "usage: $0 [output-dir]" >&2
    echo "  output-dir  where to place the .deb and SHA256SUMS (default: ./dist)" >&2
}

error() {
    echo "build-deb: error: $*" >&2
    exit 1
}

detect_distro_tag() {
    if [ -n "${DISTRO_TAG:-}" ]; then
        printf '%s\n' "$DISTRO_TAG"
        return
    fi

    if [ -r /etc/os-release ]; then
        local id="" version_id="" codename=""
        id="$(. /etc/os-release && printf '%s' "${ID:-}")"
        version_id="$(. /etc/os-release && printf '%s' "${VERSION_ID:-}")"
        codename="$(. /etc/os-release && printf '%s' "${VERSION_CODENAME:-}")"
        if [ -n "$id" ] && [ -n "$version_id" ]; then
            printf '%s%s\n' "$id" "$version_id"
            return
        elif [ -n "$id" ] && [ -n "$codename" ]; then
            printf '%s-%s\n' "$id" "$codename"
            return
        fi
    fi

    echo "linux"
}

main() {
    if [ "$#" -gt 1 ]; then
        usage
        exit 64
    fi
    local output_dir="${1:-./dist}"

    local repo_root
    repo_root="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/../.." && pwd)"

    for tool in git meson ninja pkg-config gcc g++ patch cc \
                dpkg dpkg-deb dpkg-shlibdeps readelf strip sha256sum; do
        command -v "$tool" >/dev/null 2>&1 || error "missing required tool: $tool"
    done

    local arch
    arch="$(dpkg --print-architecture)"
    [ "$arch" = "amd64" ] || error "unsupported dpkg architecture '$arch' (expected amd64)"

    pkg-config --exists 'openssl >= 3.0' 'openssl < 4.0' \
        || error "OpenSSL 3 (>= 3.0, < 4.0) development headers are required"
    pkg-config --exists 'opencv4 >= 4.5.0' \
        || error "OpenCV 4 (>= 4.5.0) development headers are required"

    local distro_tag
    distro_tag="$(detect_distro_tag)"
    [[ "$distro_tag" =~ ^[a-z0-9.+~-]+$ ]] \
        || error "invalid DISTRO_TAG '$distro_tag'"

    local pkg_version="${VERSION}-${PKG_REV}~${distro_tag}"

    local p
    for p in "$repo_root/driver"/* "$repo_root/tests/test-goodix-gm168-psk-recovery.c"; do
        [ ! -L "$p" ] || error "symlink is not allowed in overlay: $p"
    done

    local topdir
    topdir="$(mktemp -d "${TMPDIR:-/tmp}/gm168-deb.XXXXXX")"
    trap "rm -rf -- $(printf '%q' "$topdir")" EXIT
    trap 'exit 1' HUP INT TERM

    local src_dir="$topdir/libfprint-src"
    local build_dir="$topdir/build"
    local pkgroot="$topdir/pkgroot"

    echo ">> Cloning pinned libfprint ${LIBFPRINT_TAG}"
    git clone --quiet -c advice.detachedHead=false \
        --branch "$LIBFPRINT_TAG" --depth 1 \
        "$UPSTREAM_URL" "$src_dir" || error "git clone of $UPSTREAM_URL failed"
    local head
    head="$(git -C "$src_dir" rev-parse --verify HEAD)"
    if [ "$head" != "$LIBFPRINT_HEAD" ]; then
        error "upstream HEAD ($head) does not match pinned ${LIBFPRINT_TAG} ($LIBFPRINT_HEAD)"
    fi

    echo ">> Applying GM168 overlay"
    "$repo_root/tools/apply-overlay.sh" "$src_dir"

    echo ">> Configuring Meson (${PREFIX}, libdir=lib)"
    meson setup "$build_dir" "$src_dir" \
        --prefix="$PREFIX" \
        --libdir=lib \
        --buildtype=debugoptimized \
        -Ddrivers=goodix_gm168 \
        -Dudev_rules=disabled \
        -Dudev_hwdb=disabled \
        -Dgtk-examples=false \
        -Ddoc=false \
        -Dinstalled-tests=false \
        -Dintrospection=false

    echo ">> Compiling"
    meson compile -C "$build_dir"

    echo ">> Running targeted, full, and standalone contract checks"
    meson test -C "$build_dir" \
        goodix-gm168-psk-recovery fpi-sigfm sigfm-tests goodix-gm168-frame-layout \
        --print-errorlogs
    meson test -C "$build_dir" --print-errorlogs
    cc -O2 -std=c11 -Wall -Wextra -Werror \
        -I"$src_dir/libfprint/drivers/goodix_gm168" \
        "$repo_root/tests/test_timeouts.c" \
        -o "$topdir/test_timeouts_check"
    "$topdir/test_timeouts_check"
    rm -f "$topdir/test_timeouts_check"

    echo ">> Staging isolated runtime under ${PREFIX}"
    DESTDIR="$pkgroot" meson install -C "$build_dir"

    rm -f "$pkgroot$PREFIX/lib/libfprint-2.so"
    rm -rf "$pkgroot$PREFIX/include" \
           "$pkgroot$PREFIX/lib/pkgconfig" \
           "$pkgroot$PREFIX/lib/girepository-1.0" \
           "$pkgroot$PREFIX/share"

    local so_real
    so_real="$(find "$pkgroot$PREFIX/lib" -maxdepth 1 -type f -name 'libfprint-2.so.2.*' -print -quit)"
    [ -n "$so_real" ] || error "missing versioned shared library under $pkgroot$PREFIX/lib"
    [ -L "$pkgroot$PREFIX/lib/libfprint-2.so.2" ] || error "missing libfprint-2.so.2 SONAME symlink"
    [ ! -e "$pkgroot$PREFIX/lib/libfprint-2.so" ] || error "unversioned libfprint-2.so must not remain"

    strip --strip-unneeded "$so_real"

    local dt_needed
    dt_needed="$(readelf -d "$so_real" | awk '/\(NEEDED\)/ { print $NF }')"
    grep -q 'libssl\.so\.3' <<< "$dt_needed" || error "missing libssl.so.3 DT_NEEDED in $so_real"
    if grep -q 'libssl\.so\.4' <<< "$dt_needed"; then
        error "unexpected libssl.so.4 linkage in $so_real"
    fi

    echo ">> Resolving shared-library dependencies via dpkg-shlibdeps"
    mkdir -p "$topdir/shlibs-work/debian"
    cat > "$topdir/shlibs-work/debian/control" <<EOF
Source: ${PKG_NAME}
Section: libs
Priority: optional
Maintainer: mrcook1e <noreply@github.com>

Package: ${PKG_NAME}
Architecture: amd64
Description: temporary shlibdeps stanza
EOF

    local shlibs_out shlib_deps
    shlibs_out="$(cd "$topdir/shlibs-work" && dpkg-shlibdeps -O "$so_real")"
    shlib_deps="$(awk '/^shlibs:Depends=/ { sub(/^shlibs:Depends=/, ""); print; exit }' <<< "$shlibs_out")"
    [ -n "$shlib_deps" ] || error "dpkg-shlibdeps returned empty Depends"

    install -d -m 0755 "$pkgroot/DEBIAN"
    install -d -m 0700 "$pkgroot/etc/goodix-gm168"
    install -D -m 0644 \
        "$repo_root/packaging/udev/70-goodix-gm168.rules" \
        "$pkgroot/usr/lib/udev/rules.d/70-goodix-gm168.rules"
    install -D -m 0644 \
        "$repo_root/packaging/debian/fprintd-goodix-gm168.conf" \
        "$pkgroot/usr/lib/systemd/system/fprintd.service.d/60-goodix-gm168-deb.conf"

    local doc_dir="$pkgroot/usr/share/doc/${PKG_NAME}"
    install -d -m 0755 "$doc_dir"
    install -m 0644 "$repo_root/LICENSE" "$doc_dir/copyright"
    for f in README.md README.ru.md INSTALL.md NOTICE SECURITY.md \
             CONTRIBUTING.md CONTRIBUTING.ru.md CHANGELOG.md; do
        install -m 0644 "$repo_root/$f" "$doc_dir/$f"
    done
    install -d -m 0755 "$doc_dir/docs"
    install -m 0644 "$repo_root"/docs/*.md "$doc_dir/docs/"
    if compgen -G "$repo_root/docs/ru/*.md" >/dev/null; then
        install -d -m 0755 "$doc_dir/docs/ru"
        install -m 0644 "$repo_root"/docs/ru/*.md "$doc_dir/docs/ru/"
    fi

    install -m 0755 "$repo_root/packaging/debian/postinst" "$pkgroot/DEBIAN/postinst"
    install -m 0755 "$repo_root/packaging/debian/postrm"   "$pkgroot/DEBIAN/postrm"

    local installed_size
    installed_size="$(du -sk "$pkgroot" | awk '{ print $1 }')"

    cat > "$pkgroot/DEBIAN/control" <<EOF
Package: ${PKG_NAME}
Version: ${pkg_version}
Architecture: amd64
Maintainer: mrcook1e <noreply@github.com>
Section: misc
Priority: optional
Installed-Size: ${installed_size}
Homepage: https://github.com/mrcook1e-ai/goodix-gm168sec
Depends: fprintd, ${shlib_deps}
Description: Experimental isolated libfprint build with Goodix GM168SEC SIGFM driver
 Experimental community developer preview of libfprint ${LIBFPRINT_VERSION}
 with the Goodix GM168SEC fingerprint driver (USB 27c6:589a) and SIGFM
 matching support (FPI_PRINT_SIGFM).
 .
 Installed under ${PREFIX} to coexist with the system libfprint package;
 a systemd drop-in routes fprintd via LD_LIBRARY_PATH.
EOF
    chmod 0644 "$pkgroot/DEBIAN/control"

    mkdir -p "$output_dir"
    local out_deb="${output_dir}/${PKG_NAME}_${pkg_version}_amd64.deb"
    echo ">> Building $(basename "$out_deb")"
    dpkg-deb --root-owner-group --build "$pkgroot" "$out_deb"

    (
        cd "$output_dir"
        sha256sum "$(basename "$out_deb")" > SHA256SUMS
    )

    echo ">> Build complete:"
    ls -l "$output_dir"
}

main "$@"
