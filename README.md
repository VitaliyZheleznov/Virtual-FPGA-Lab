# Virtual-FPGA-Lab
Virtual Lab to study QEMU, PCIe, RTL, Linux-drivers, DMA and UEFI

## Layout

```
hw/
  vf_pcie_hw.h          hardware contract: registers, bits, descriptor layout
  qemu/vf-pcie.c        QEMU device model (symlinked into the QEMU tree)
  qemu/meson.build.patch
driver/                 Linux PCI driver (vf_pcie.ko)
include/uapi/           ioctl ABI shared by driver and userspace
tools/                  userspace test programs
scripts/                QEMU setup/build and VM launch
docs/                   register map and notes
third_party/qemu/       QEMU checkout (not tracked, created by setup-qemu.sh)
vm/{images,iso}/        guest disk images and ISOs (not tracked)
flake.nix, .envrc       nix dev shell (direnv: `direnv allow`)
```

## QEMU

```sh
scripts/build-qemu.sh   # clones QEMU v10.2.4 if needed, links vf-pcie, builds
```

The script enters `nix develop` automatically. `hw/qemu/vf-pcie.c` and
`hw/vf_pcie_hw.h` are symlinked into `third_party/qemu/hw/misc/`, so edit them
in this repo and rerun the script (or `ninja -C third_party/qemu/build`).

## VM

```sh
scripts/run-vm.sh            # vm/images/alpine.qcow2 + vf-pcie device
scripts/run-vm.sh --help
```

## Driver and tools

```sh
make -C driver               # KDIR=/path/to/kernel/build to override
make -C tools
```

The driver includes `hw/` and `include/uapi/`, so copy the whole repo (or at
least `driver/`, `hw/`, `include/`) when building inside the guest.
