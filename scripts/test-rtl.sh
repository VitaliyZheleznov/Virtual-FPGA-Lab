#!/usr/bin/env bash
# RTL checks: Verilator lint, SystemVerilog testbench, and the C bridge test
# linked against the same libvf_rtl.so that QEMU loads.
set -euo pipefail

source "$(dirname "$0")/common.sh"
ensure_nix_shell "$@"

cd "$ROOT"

TB_DIR="$ROOT/build/rtl-tb"
TEST_DIR="$ROOT/build/rtl-test"
LIB_DIR="$ROOT/build/rtl-qemu"

echo "== lint"
verilator --lint-only -Wall --top-module vf_regs rtl/vf_regs.sv

echo "== testbench"
rm -rf "$TB_DIR"
verilator --binary --timing --quiet \
    --top-module tb_vf_regs \
    --Mdir "$TB_DIR" \
    rtl/vf_regs.sv rtl/tb_vf_regs.sv
"$TB_DIR/Vtb_vf_regs"

echo "== bridge"
"$ROOT/scripts/build-rtl.sh" >/dev/null
mkdir -p "$TEST_DIR"
# -UNDEBUG keeps assert() active regardless of inherited CXXFLAGS.
g++ -std=c++17 -O2 -g -Wall -Wextra -UNDEBUG \
    -Ihw -Ihw/rtl_bridge \
    hw/rtl_bridge/test_bridge.cpp \
    -L"$LIB_DIR" -lvf_rtl -Wl,-rpath,"$LIB_DIR" \
    -o "$TEST_DIR/test_bridge"
"$TEST_DIR/test_bridge"

echo "== all RTL tests passed"
