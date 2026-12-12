#!/usr/bin/env bash
# SPDX-License-Identifier: LGPL-2.1-or-later
# Build the experimental goodix-gm168 Arch Linux package (.pkg.tar.zst) from
# the current working-tree overlay and the pinned libfprint v1.94.100 checkout.
#
# usage: build-arch.sh [output-dir]
#
# The script never modifies the host system: all clones, staging, and makepkg
# phases run inside an isolated mktemp topdir removed on exit. Must run as a
# non-root user because makepkg refuses root.
set -euo pipefail

readonly PKGNAME="libfprint-goodix-gm168"
readonly VERSION="0.2.2"
readonly LIBFPRINT_TAG="v1.94.100"
readonly LIBFPRINT_HEAD="80a4b5ec612892c5c056c48dddaa561452cf37ec"
readonly UPSTREAM_URL="https://gitlab.freedesktop.org/libfprint/libfprint.git"

# Explicit safe overlay paths archived into the local overlay tarball.
readonly -a OVERLAY_PATHS=(
    driver tests patches packaging docs
    .github/workflows/release-rpm.yml
    README.md README.ru.md INSTALL.md NOTICE SECURITY.md
    CONTRIBUTING.md CONTRIBUTING.ru.md AGENTS.md LICENSE
    CHANGELOG.md
)

usage() {
    echo "usage: $0 [output-dir]" >&2
    echo "  output-dir  where to place the .pkg.tar.zst, PKGBUILD, goodix-gm168.install, and SHA256SUMS (default: ./dist)" >&2
}

error() {
    echo "build-arch: error: $*" >&2
    exit 1
}

main() {
    if [ "$#" -gt 1 ]; then
        usage
        exit 64
    fi
    if [ "$(id -u)" -eq 0 ]; then
        error "makepkg refuses to run as root; run $0 as a non-root user"
    fi

    local output_dir="${1:-./dist}"
    if [[ "$output_dir" != /* ]]; then
        output_dir="$(pwd -P)/$output_dir"
    fi

    local repo_root
    repo_root="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/../.." && pwd)"
    local pkgbuild_src="$repo_root/packaging/arch/PKGBUILD"
    local install_src="$repo_root/packaging/arch/goodix-gm168.install"
    [ -f "$pkgbuild_src" ] || error "PKGBUILD not found: $pkgbuild_src"
    [ -f "$install_src" ] || error "install script not found: $install_src"
    grep -Fxq "pkgver=${VERSION}" "$pkgbuild_src" || error "PKGBUILD pkgver does not match VERSION=${VERSION}"

    for tool in git tar makepkg sha256sum awk find; do
        command -v "$tool" >/dev/null 2>&1 || error "missing required tool: $tool"
    done

    local topdir
    topdir="$(mktemp -d "${TMPDIR:-/tmp}/gm168-arch.XXXXXX")"
    trap "rm -rf -- $(printf '%q' "$topdir")" EXIT
    trap 'exit 1' HUP INT TERM

    mkdir -p "$topdir"/{pkgbuild,build,pkgdest,srcdest,srcpkgdest,logdest}

    # --- Pristine pinned upstream checkout ---
    echo ">> Cloning pinned libfprint ${LIBFPRINT_TAG}"
    local clone_dir="$topdir/libfprint-src"
    git clone --quiet -c advice.detachedHead=false \
        --branch "$LIBFPRINT_TAG" --depth 1 \
        "$UPSTREAM_URL" "$clone_dir" || error "git clone of $UPSTREAM_URL failed"
    local head
    head="$(git -C "$clone_dir" rev-parse --verify HEAD)"
    if [ "$head" != "$LIBFPRINT_HEAD" ]; then
        error "upstream HEAD ($head) does not match pinned ${LIBFPRINT_TAG} ($LIBFPRINT_HEAD)"
    fi

    # --- Overlay tarball from explicit safe working-tree paths ---
    echo ">> Staging overlay ${VERSION}"
    local stage="$topdir/overlay/goodix-gm168-${VERSION}"
    mkdir -p "$stage"
    local overlay_list
    overlay_list="$(git -c "safe.directory=$repo_root" -C "$repo_root" ls-files -co --exclude-standard -- "${OVERLAY_PATHS[@]}")" \
        || error "failed to enumerate overlay sources"
    local p
    while IFS= read -r p; do
        [ -n "$p" ] || continue
        [ ! -L "$repo_root/$p" ] || error "symlink is not allowed in overlay: $p"
        [ -f "$repo_root/$p" ] || continue
        mkdir -p "$stage/$(dirname "$p")"
        cp -a "$repo_root/$p" "$stage/$p" || error "failed to copy overlay path: $p"
    done <<< "$overlay_list"
    tar -C "$topdir/overlay" -czf \
        "$topdir/pkgbuild/goodix-gm168-${VERSION}.tar.gz" \
        "goodix-gm168-${VERSION}" || error "overlay archive failed"

    # --- Temporary PKGBUILD pointing at local overlay + local upstream clone ---
    cp -a "$install_src" "$topdir/pkgbuild/goodix-gm168.install"
    awk -v ver="$VERSION" -v repo="$clone_dir" -v head="$LIBFPRINT_HEAD" '
        /^source=\(/ {
            in_source = 1
            printf "source=(\n"
            printf "    \"goodix-gm168-%s.tar.gz\"\n", ver
            printf "    \"libfprint::git+file://%s#commit=%s\"\n", repo, head
            printf ")\n"
            replaced = 1
            next
        }
        in_source {
            if (/^\)/) in_source = 0
            next
        }
        { print }
        END {
            if (!replaced) exit 1
        }
    ' "$pkgbuild_src" > "$topdir/pkgbuild/PKGBUILD" || error "failed to rewrite temporary PKGBUILD sources"

    # --- makepkg ---
    echo ">> makepkg"
    local -a makepkg_args=()
    if [ ! -t 0 ]; then
        makepkg_args+=(--noconfirm)
    fi
    (
        cd "$topdir/pkgbuild"
        if [ -d /usr/lib/openssl-3/pkgconfig ]; then
            export PKG_CONFIG_PATH="/usr/lib/openssl-3/pkgconfig${PKG_CONFIG_PATH:+:$PKG_CONFIG_PATH}"
        fi
        PKGEXT='.pkg.tar.zst' \
        BUILDDIR="$topdir/build" \
        PKGDEST="$topdir/pkgdest" \
        SRCDEST="$topdir/srcdest" \
        SRCPKGDEST="$topdir/srcpkgdest" \
        LOGDEST="$topdir/logdest" \
        makepkg "${makepkg_args[@]}"
    )

    # --- Collect outputs ---
    mkdir -p "$output_dir"
    local -a pkgs=()
    mapfile -t pkgs < <(find "$topdir/pkgdest" -maxdepth 1 -type f -name "${PKGNAME}-${VERSION}-*.pkg.tar.zst" | sort)
    if [ "${#pkgs[@]}" -ne 1 ]; then
        error "expected exactly one .pkg.tar.zst package, found ${#pkgs[@]}"
    fi
    local pkg_file="${pkgs[0]}"
    cp -f "$pkg_file" "$pkgbuild_src" "$install_src" "$output_dir/"

    (
        cd "$output_dir"
        sha256sum "$(basename "$pkg_file")" PKGBUILD goodix-gm168.install > SHA256SUMS
    )

    echo ">> Build complete:"
    ls -l "$output_dir"
}

main "$@"
