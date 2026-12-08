#!/usr/bin/env bash
# RTL checks: Verilator lint, SystemVerilog testbench, and the C bridge test
# linked against the same libvf_rtl.so that QEMU loads.
set -euo pipefail

source "$(dirname "$0")/common.sh"
ensure_nix_shell "$@"

cd "$ROOT"

TB_DIR="$ROOT/build/rtl-tb"
DMA_DIR="$ROOT/build/rtl-dma-error"
DMA_EXEC_DIR="$ROOT/build/rtl-dma-execute"
DMA_INTEGRATION_DIR="$ROOT/build/rtl-dma-integration"
DMA_BRIDGE_DIR="$ROOT/build/rtl-dma-bridge"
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

rm -rf "$DMA_DIR"
verilator --binary --timing \
    --top-module tb_vf_dma_fetch_error \
    --Mdir "$DMA_DIR" \
    rtl/vf_dma_fetch.sv \
    rtl/tb_vf_dma_fetch_error.sv
"$DMA_DIR/Vtb_vf_dma_fetch_error"

rm -rf "$DMA_EXEC_DIR"
verilator --binary --timing --assert \
    --top-module tb_vf_dma_execute \
    --Mdir "$DMA_EXEC_DIR" \
    rtl/vf_dma_execute.sv \
    rtl/tb_vf_dma_execute.sv

"$DMA_EXEC_DIR/Vtb_vf_dma_execute"

rm -rf "$DMA_INTEGRATION_DIR"
verilator --binary --timing --assert \
    --top-module tb_vf_rtl_dma \
    --Mdir "$DMA_INTEGRATION_DIR" \
    rtl/vf_regs.sv \
    rtl/vf_dma_fetch.sv \
    rtl/vf_dma_execute.sv \
    rtl/vf_rtl_top.sv \
    rtl/tb_vf_rtl_dma.sv

"$DMA_INTEGRATION_DIR/Vtb_vf_rtl_dma"

echo "== bridge"

rm -rf "$DMA_BRIDGE_DIR"
verilator --cc --exe --build \
    -j 4 \
    --top-module vf_rtl_top \
    --Mdir "$DMA_BRIDGE_DIR" \
    -CFLAGS "-std=c++17 -I$(pwd)/hw/rtl_bridge" \
    -o vf_dma_bridge_test \
    rtl/vf_regs.sv \
    rtl/vf_dma_fetch.sv \
    rtl/vf_dma_execute.sv \
    rtl/vf_rtl_top.sv \
    hw/rtl_bridge/vf_rtl_bridge.cpp \
    hw/rtl_bridge/test_dma_bridge.cpp

"$DMA_BRIDGE_DIR/vf_dma_bridge_test"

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
