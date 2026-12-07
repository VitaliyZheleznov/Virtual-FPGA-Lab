#!/usr/bin/env bash
# Rebuild the driver inside the VM from the shared repo and reload it.
#   scripts/vm-reload.sh            build driver + tools, reload module
#   scripts/vm-reload.sh --no-tools skip tools/
set -euo pipefail
source "$(dirname "$0")/common.sh"

tools=1
[[ "${1:-}" == "--no-tools" ]] && tools=0

"$ROOT/scripts/vm-ssh.sh" sh -es <<GUEST
cd "$GUEST_LAB"
make -C driver
[ $tools -eq 1 ] && make -C tools
if lsmod | grep -q '^vf_pcie '; then rmmod vf_pcie; fi
dmesg -C
insmod driver/vf_pcie.ko
dmesg
GUEST
