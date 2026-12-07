#!/usr/bin/env bash
# Start the lab VM. Serial console + QEMU monitor on stdio (Ctrl-A c toggles).
#
# Usage: scripts/run-vm.sh [options] [-- extra qemu args]
#   --iso          boot the live ISO ($ISO) instead of the disk image
#   --no-disk      no disk and no ISO (empty machine)
#   --no-vf        do not add the vf-pcie device
#   --no-share     do not export the repo to the guest over virtio-9p
#   --system-qemu  use qemu-system-x86_64 from PATH instead of our build
#   --gdb          wait for gdb on :1234 (-s -S)
#
# The repo is exported as 9p mount_tag "lab" (mount it at /mnt/lab in the
# guest) and guest sshd is forwarded to 127.0.0.1:$SSH_PORT. See README.
#
# Environment: DISK, ISO, MEM (MiB), SMP, QEMU, SSH_PORT
#
# Examples:
#   scripts/run-vm.sh
#   scripts/run-vm.sh --iso --no-vf --system-qemu
#   scripts/run-vm.sh -- -device e1000e,netdev=n0 -netdev user,id=n0
set -euo pipefail
source "$(dirname "$0")/common.sh"

DISK="${DISK:-$VM_DIR/images/alpine.qcow2}"
ISO="${ISO:-$VM_DIR/iso/alpine.iso}"
MEM="${MEM:-1024}"
SMP="${SMP:-2}"
QEMU="${QEMU:-$QEMU_DIR/build/qemu-system-x86_64}"

boot=disk vf=1 gdb=0 share=1
while [[ $# -gt 0 ]]; do
	case "$1" in
	--iso) boot=iso ;;
	--no-disk) boot=none ;;
	--no-vf) vf=0 ;;
	--no-share) share=0 ;;
	--system-qemu) QEMU=qemu-system-x86_64 ;;
	--gdb) gdb=1 ;;
	--) shift; break ;;
	-h | --help) sed -n '2,/^set /p' "$0" | sed '$d; s/^# \{0,1\}//'; exit 0 ;;
	*) echo "unknown option: $1" >&2; exit 2 ;;
	esac
	shift
done

args=(
	-machine q35
	-accel kvm
	-cpu host
	-smp "$SMP"
	-m "$MEM"
	-nic "user,hostfwd=tcp:127.0.0.1:$SSH_PORT-:22"
	-display none
	-serial mon:stdio
)

case "$boot" in
disk) args+=(-drive "file=$DISK,format=qcow2") ;;
iso) args+=(-cdrom "$ISO" -boot d) ;;
none) ;;
esac

((vf)) && args+=(-device vf-pcie)
((share)) && args+=(-virtfs "local,path=$ROOT,mount_tag=lab,security_model=none,id=lab")
((gdb)) && args+=(-s -S)

exec "$QEMU" "${args[@]}" "$@"
