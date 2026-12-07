#!/usr/bin/env bash
# ssh into the running lab VM as root. Extra args are passed as the command.
#   scripts/vm-ssh.sh
#   scripts/vm-ssh.sh dmesg -w
set -euo pipefail
source "$(dirname "$0")/common.sh"

# The VM is local and its host key changes when the image is recreated.
exec ssh -p "$SSH_PORT" \
	-o StrictHostKeyChecking=no \
	-o UserKnownHostsFile=/dev/null \
	-o LogLevel=ERROR \
	root@127.0.0.1 "$@"
