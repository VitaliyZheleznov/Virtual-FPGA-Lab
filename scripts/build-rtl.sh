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
mapfile -t sources < <(rtl_sources)

mkdir -p "$RTL_BUILD"
# Verilator does not delete files it no longer generates; start clean so
# stale classes from renamed/removed modules are not linked in.
rm -f "$RTL_BUILD"/V*

verilator --cc -Wall \
    --top-module "$RTL_TOP" \
    --Mdir "$RTL_BUILD" \
    "${sources[@]}"

VERILATOR_ROOT="$(verilator --getenv VERILATOR_ROOT)"

# The SONAME makes QEMU record "libvf_rtl.so" (found via the RUNPATH meson
# adds) instead of an absolute path, so the tree can be moved.
g++ -std=c++17 -O2 -fPIC -shared -pthread \
    -Wl,-soname,libvf_rtl.so \
    -I"$RTL_BUILD" \
    -Ihw \
    -I"$VERILATOR_ROOT/include" \
    -I"$VERILATOR_ROOT/include/vltstd" \
    hw/rtl_bridge/vf_rtl_bridge.cpp \
    "$RTL_BUILD"/V"$RTL_TOP"*.cpp \
    "$VERILATOR_ROOT/include/verilated.cpp" \
    "$VERILATOR_ROOT/include/verilated_threads.cpp" \
    -o "$RTL_BUILD/libvf_rtl.so"

echo "RTL library built: $RTL_BUILD/libvf_rtl.so (top: $RTL_TOP)"
