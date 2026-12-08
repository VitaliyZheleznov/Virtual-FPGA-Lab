#!/usr/bin/env bash
# Verilate rtl/ and build build/rtl-qemu/libvf_rtl.so (RTL model + C bridge)
# that QEMU's vf-pcie device links against.
#
# After RTL or bridge .cpp changes: run this and restart the VM.
# A QEMU rebuild is only needed when vf_rtl_bridge.h or vf-pcie.c change.
set -euo pipefail

source "$(dirname "$0")/common.sh"
ensure_nix_shell "$@"

cd "$ROOT"

BUILD_DIR="$ROOT/build/rtl-qemu"
mkdir -p "$BUILD_DIR"

VERILATOR_ROOT="$(verilator --getenv VERILATOR_ROOT)"

# Verilator does not delete files it no longer generates; start clean so
# stale classes from renamed/removed modules are not linked in.
rm -f "$BUILD_DIR"/Vvf_regs*

verilator --cc \
    --top-module vf_rtl_top \
    --Mdir "$BUILD_DIR" \
    rtl/vf_regs.sv \
    rtl/vf_dma_fetch.sv \
    rtl/vf_dma_execute.sv \
    rtl/vf_rtl_top.sv

# The SONAME makes QEMU record "libvf_rtl.so" (found via the RUNPATH meson
# adds) instead of an absolute path, so the tree can be moved.
g++ -std=c++17 -O2 -fPIC -shared -pthread \
    -Wl,-soname,libvf_rtl.so \
    -I"$BUILD_DIR" \
    -I"$VERILATOR_ROOT/include" \
    -I"$VERILATOR_ROOT/include/vltstd" \
    hw/rtl_bridge/vf_rtl_bridge.cpp \
    "$BUILD_DIR"/Vvf_rtl_top*.cpp \
    "$VERILATOR_ROOT/include/verilated.cpp" \
    "$VERILATOR_ROOT/include/verilated_threads.cpp" \
    -o "$BUILD_DIR/libvf_rtl.so"

echo "RTL library built: $BUILD_DIR/libvf_rtl.so"
