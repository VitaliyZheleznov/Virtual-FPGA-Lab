#!/usr/bin/env bash
# Clone QEMU (if needed) and wire the vf-pcie device from hw/ into its tree.
set -euo pipefail
source "$(dirname "$0")/common.sh"

if [[ ! -d "$QEMU_DIR/.git" ]]; then
	git clone --branch "$QEMU_REF" "$QEMU_URL" "$QEMU_DIR"
fi

misc="$QEMU_DIR/hw/misc"
# Symlink (not copy) so edits in hw/ are picked up by the next ninja run.
ln -sfn "$(realpath --relative-to="$misc" "$ROOT/hw/qemu/vf-pcie.c")" "$misc/vf-pcie.c"
ln -sfn "$(realpath --relative-to="$misc" "$ROOT/hw/vf_pcie_hw.h")" "$misc/vf_pcie_hw.h"
ln -sfn "$(realpath --relative-to="$misc" "$ROOT/hw/rtl_bridge/vf_rtl_bridge.h")" "$misc/vf_rtl_bridge.h"

exclude="$QEMU_DIR/.git/info/exclude"
for f in hw/misc/vf-pcie.c hw/misc/vf_pcie_hw.h hw/misc/vf_rtl_bridge.h; do
	grep -qxF "/$f" "$exclude" || echo "/$f" >>"$exclude"
done

patch="$ROOT/hw/qemu/meson.build.patch"
if git -C "$QEMU_DIR" apply --reverse --check "$patch" 2>/dev/null; then
	echo "meson.build patch already applied"
else
	git -C "$QEMU_DIR" apply "$patch"
	echo "meson.build patch applied"
fi
