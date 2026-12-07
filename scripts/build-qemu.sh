#!/usr/bin/env bash
set -euo pipefail

source "$(dirname "$0")/common.sh"
ensure_nix_shell "$@"

"$ROOT/scripts/build-rtl.sh"
"$ROOT/scripts/setup-qemu.sh"

build="$QEMU_DIR/build"

if [[ ! -f "$build/build.ninja" ]]; then
    mkdir -p "$build"

    (
        cd "$build"
        ../configure \
            --target-list=x86_64-softmmu \
            --enable-debug \
            --disable-werror \
            --enable-kvm
    )
fi
# No explicit reconfigure needed: ninja re-runs meson when any meson.build changes.

ninja -C "$build"

echo "QEMU + RTL build completed"
