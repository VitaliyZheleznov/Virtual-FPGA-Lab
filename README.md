# Virtual-FPGA-Lab
Virtual Lab to study QEMU, PCIe, RTL, Linux-drivers, DMA and UEFI

## Layout

```
hw/
  vf_pcie_hw.h          hardware ABI: registers, bits, SQE/CQE layout
  qemu/vf-pcie.c        QEMU device model (symlinked into the QEMU tree)
  qemu/meson.build.patch
  rtl_bridge/           C API over the Verilated RTL model (libvf_rtl.so)
rtl/                    SystemVerilog: vf_*.sv design, tb_*.sv testbenches
driver/                 Linux PCI driver (vf_pcie.ko)
include/uapi/           ioctl ABI shared by driver and userspace
tools/                  userspace test programs
scripts/                QEMU setup/build and VM launch
docs/hardware-spec.md   device behaviour contract (constants: vf_pcie_hw.h)
third_party/qemu/       QEMU checkout (not tracked, created by setup-qemu.sh)
vm/{images,iso}/        guest disk images and ISOs (not tracked)
build/                  RTL/Verilator build outputs (not tracked)
flake.nix, .envrc       nix dev shell (direnv: `direnv allow`)
```

## QEMU

```sh
scripts/build-qemu.sh   # builds libvf_rtl.so, clones QEMU v10.2.4 if needed,
                        # links vf-pcie into it, builds
```

The script enters `nix develop` automatically. `hw/qemu/vf-pcie.c`,
`hw/vf_pcie_hw.h` and `hw/rtl_bridge/vf_rtl_bridge.h` are symlinked into
`third_party/qemu/hw/misc/`, so edit them in this repo.

## RTL

The device controller (registers, SQ/CQ queue manager, DMA scheduler) is
written in SystemVerilog, top module `vf_rtl_top`. Verilator turns it into
C++, which together with `hw/rtl_bridge/vf_rtl_bridge.cpp` is built into
`build/rtl-qemu/libvf_rtl.so`; QEMU's vf-pcie links against it.

File conventions (the scripts discover files by name, no lists to maintain):

| Path                         | Meaning                                         |
|------------------------------|-------------------------------------------------|
| `rtl/vf_*.sv`                | design sources, all passed to Verilator         |
| `rtl/tb_<name>.sv`           | testbench, top module must be `tb_<name>`       |
| `hw/rtl_bridge/test_*.cpp`   | C++ test linked against `libvf_rtl.so`          |

```sh
scripts/build-rtl.sh         # verilate rtl/ + build libvf_rtl.so
scripts/test-rtl.sh          # lint + all testbenches + all bridge tests
scripts/test-rtl.sh queue    # only tests whose name contains "queue"
```

What to rebuild after a change:

| Changed                                   | Run                                   |
|-------------------------------------------|---------------------------------------|
| `rtl/*.sv`, `hw/rtl_bridge/*.cpp`         | `scripts/build-rtl.sh`, restart VM    |
| `hw/qemu/vf-pcie.c`, `vf_rtl_bridge.h`    | `scripts/build-qemu.sh`, restart VM   |
| `hw/vf_pcie_hw.h`                         | `scripts/build-qemu.sh`, rebuild driver |

## VM

```sh
scripts/run-vm.sh            # vm/images/alpine.qcow2 + vf-pcie device
scripts/run-vm.sh --help
```

The repo is shared with the guest over virtio-9p (mount tag `lab`), and guest
sshd is forwarded to `127.0.0.1:2222` (`SSH_PORT`).

### One-time guest setup (Alpine)

On the host, put your public key where the guest can read it (`vm/` is not
tracked):

```sh
cp ~/.ssh/id_ed25519.pub vm/authorized_keys
```

In the VM console:

```sh
# 9p share
printf '9pnet_virtio\n9p\n' >> /etc/modules
modprobe 9pnet_virtio && modprobe 9p
mkdir -p /mnt/lab
echo 'lab /mnt/lab 9p trans=virtio,version=9p2000.L,msize=512000,nofail 0 0' >> /etc/fstab
mount /mnt/lab

# toolchain + headers for the running kernel flavor (lts, virt, ...)
apk add build-base linux-$(uname -r | sed 's/.*-//')-dev

# ssh as root with your key
apk add openssh
rc-update add sshd && rc-service sshd start
install -d -m 700 /root/.ssh
install -m 600 /mnt/lab/vm/authorized_keys /root/.ssh/authorized_keys
```

After upgrading the guest kernel, reinstall the matching `linux-*-dev`.

### Edit / build / load loop

Edit on the host, then:

```sh
scripts/vm-reload.sh         # in guest: make driver + tools, rmmod, insmod, dmesg
scripts/vm-ssh.sh            # shell in the guest
scripts/vm-ssh.sh /mnt/lab/tools/vf_user_app
```

## Driver and tools

```sh
make -C driver               # KDIR=/path/to/kernel/build to override
make -C tools
```

Normally these are built inside the guest from `/mnt/lab` (see above). The
driver includes `hw/` and `include/uapi/`, so it needs the whole repo tree.
