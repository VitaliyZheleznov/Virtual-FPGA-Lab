# Sourced by other scripts. Defines repo-relative paths.
ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
QEMU_DIR="${QEMU_DIR:-$ROOT/third_party/qemu}"
QEMU_REF="${QEMU_REF:-v10.2.4}"
QEMU_URL="${QEMU_URL:-https://gitlab.com/qemu-project/qemu.git}"
VM_DIR="${VM_DIR:-$ROOT/vm}"

# Re-exec the calling script inside the flake dev shell unless already in one.
ensure_nix_shell() {
	if [[ -z "${IN_NIX_SHELL:-}" ]] && command -v nix >/dev/null; then
		exec nix develop "$ROOT" --command "$0" "$@"
	fi
}

# Guest access (see scripts/run-vm.sh, scripts/vm-ssh.sh)
SSH_PORT="${SSH_PORT:-2222}"
GUEST_LAB="${GUEST_LAB:-/mnt/lab}"

# RTL layout convention:
#   rtl/vf_*.sv               design sources (all of them are passed to Verilator,
#                             elaboration starts from $RTL_TOP)
#   rtl/tb_<name>.sv          SystemVerilog testbench, top module tb_<name>
#   hw/rtl_bridge/test_*.cpp  C++ tests linked against libvf_rtl.so
RTL_TOP="${RTL_TOP:-vf_rtl_top}"
RTL_BUILD="$ROOT/build/rtl-qemu"
rtl_sources() { (cd "$ROOT" && ls rtl/vf_*.sv); }
