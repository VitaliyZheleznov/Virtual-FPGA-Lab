#!/usr/bin/env bash
# RTL checks:
#   1. Verilator -Wall lint of the design from $RTL_TOP
#   2. every rtl/tb_*.sv testbench (top module = file name)
#   3. every hw/rtl_bridge/test_*.cpp, linked against the same libvf_rtl.so
#      that QEMU loads
#
# Usage: scripts/test-rtl.sh [name-filter]   e.g. scripts/test-rtl.sh queue
set -euo pipefail

source "$(dirname "$0")/common.sh"
ensure_nix_shell "$@"

cd "$ROOT"
filter="${1:-}"
mapfile -t sources < <(rtl_sources)

echo "== lint ($RTL_TOP)"
verilator --lint-only -Wall --top-module "$RTL_TOP" "${sources[@]}"

shopt -s nullglob
ran=0

for tb in rtl/tb_*.sv; do
    top="$(basename "$tb" .sv)"
    [[ -n "$filter" && "$top" != *"$filter"* ]] && continue
    echo "== $top"
    dir="$ROOT/build/rtl-tb/$top"
    rm -rf "$dir"
    mkdir -p "$dir"
    verilator --binary --timing --assert --quiet \
        --top-module "$top" \
        --Mdir "$dir" \
        "${sources[@]}" "$tb"
    "$dir/V$top"
    ran=$((ran + 1))
done

"$ROOT/scripts/build-rtl.sh" >/dev/null
test_dir="$ROOT/build/rtl-test"
mkdir -p "$test_dir"

for src in hw/rtl_bridge/test_*.cpp; do
    name="$(basename "$src" .cpp)"
    [[ -n "$filter" && "$name" != *"$filter"* ]] && continue
    echo "== $name"
    # -UNDEBUG keeps assert() active regardless of inherited CXXFLAGS.
    g++ -std=c++17 -O2 -g -Wall -Wextra -UNDEBUG \
        -Ihw -Ihw/rtl_bridge \
        "$src" \
        -L"$RTL_BUILD" -lvf_rtl -Wl,-rpath,"$RTL_BUILD" \
        -o "$test_dir/$name"
    "$test_dir/$name"
    ran=$((ran + 1))
done

if ((ran == 0)); then
    echo "== no tests matched${filter:+ '$filter'}" >&2
    exit 1
fi
echo "== $ran test(s) passed"
