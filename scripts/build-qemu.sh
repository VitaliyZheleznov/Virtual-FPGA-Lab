#!/usr/bin/env bash
# Configure (first run only) and build QEMU with the vf-pcie device.
set -euo pipefail
source "$(dirname "$0")/common.sh"
ensure_nix_shell "$@"

"$ROOT/scripts/setup-qemu.sh"

build="$QEMU_DIR/build"
if [[ ! -f "$build/build.ninja" ]]; then
	mkdir -p "$build"
	(cd "$build" && ../configure \
		--target-list=x86_64-softmmu \
		--enable-debug \
		--disable-werror \
		--enable-kvm)
fi
ninja -C "$build"
