#include "qemu/osdep.h"

#include "hw/pci/msi.h"
#include "hw/pci/pci.h"
#include "hw/pci/pci_device.h"
#include "hw/resettable.h"
#include "qapi/error.h"
#include "qemu/error-report.h"
#include "qemu/main-loop.h"
#include "qemu/module.h"
#include "qom/object.h"

#include "vf_pcie_hw.h"
#include "vf_rtl_bridge.h"

#define TYPE_VF_PCIE "vf-pcie"

OBJECT_DECLARE_SIMPLE_TYPE(VfPcieState, VF_PCIE)

struct VfPcieState {
  PCIDevice parent_obj;

  MemoryRegion mmio;

  VfRtl *rtl;
  bool dma_fault;

  uint64_t ring_base;
  uint32_t ring_size;
  uint32_t ring_head;
  uint32_t ring_tail;

  uint8_t device_mem[VF_DEVICE_MEM_SIZE];

  uint32_t irq_status;

  QEMUBH *dma_bh;

  bool stop_requested;
  uint32_t dma_state;
};

typedef struct VfDmaDesc {
  uint64_t host_addr;
  uint32_t device_offset;
  uint32_t length;
  uint32_t flags;
  uint32_t status;
  uint32_t request_id;
  uint32_t reserved;
} VfDmaDesc;

QEMU_BUILD_BUG_ON(sizeof(VfDmaDesc) != VF_DESC_SIZE);
QEMU_BUILD_BUG_ON(offsetof(VfDmaDesc, host_addr) != VF_DESC_OFF_HOST_ADDR);
QEMU_BUILD_BUG_ON(offsetof(VfDmaDesc, device_offset) !=
                  VF_DESC_OFF_DEVICE_OFFSET);
QEMU_BUILD_BUG_ON(offsetof(VfDmaDesc, length) != VF_DESC_OFF_LENGTH);
QEMU_BUILD_BUG_ON(offsetof(VfDmaDesc, flags) != VF_DESC_OFF_FLAGS);
QEMU_BUILD_BUG_ON(offsetof(VfDmaDesc, status) != VF_DESC_OFF_STATUS);
QEMU_BUILD_BUG_ON(offsetof(VfDmaDesc, request_id) != VF_DESC_OFF_REQUEST_ID);

static int vf_guest_dma_read(void *opaque, uint64_t guest_addr,
                             uint8_t out[32]) {
  VfPcieState *s = opaque;

  MemTxResult result =
      pci_dma_read(&s->parent_obj, guest_addr, out, VF_DESC_SIZE);

  return result == MEMTX_OK ? 0 : -1;
}

static void vf_process_ring(void *opaque) {
  VfPcieState *s = opaque;
  bool completed_any = false;

  if (s->dma_state != VF_HW_IDLE) {
    return;
  }

  if (s->stop_requested) {
    s->dma_state = VF_HW_STOPPED;
    return;
  }

  if (s->dma_fault) {
    return;
  }

  if (s->ring_size != VF_RING_SIZE || s->ring_tail >= s->ring_size ||
      s->ring_head >= s->ring_size || !s->ring_base) {
    error_report("vf-pcie: invalid ring configuration");
    s->dma_fault = true;
    return;
  }

  s->dma_state = VF_HW_RUNNING;

  while (s->ring_head != s->ring_tail) {
    VfRtlDmaOp op = {0};
    MemTxResult result;
    int ret;

    if (s->stop_requested || s->dma_fault) {
      break;
    }

    if (vf_rtl_dma_index(s->rtl) != s->ring_head) {
      error_report("vf-pcie: RTL/QEMU ring index mismatch "
                   "rtl=%u qemu=%u",
                   vf_rtl_dma_index(s->rtl), s->ring_head);
      s->dma_fault = true;
      break;
    }

    ret = vf_rtl_dma_next(s->rtl, s->ring_base, s->ring_tail, vf_guest_dma_read,
                          s, &op);

    if (ret <= 0) {
      if (ret < 0) {
        error_report("vf-pcie: RTL DMA next failed: %d", ret);
        s->dma_fault = true;
      } else {
        error_report("vf-pcie: RTL reported empty ring "
                     "while QEMU has pending descriptors");
        s->dma_fault = true;
      }
      break;
    }

    if (op.length == 0 || op.device_offset >= VF_DEVICE_MEM_SIZE ||
        op.length > VF_DEVICE_MEM_SIZE - op.device_offset) {
      error_report("vf-pcie: unsafe RTL payload bounds");

      (void)vf_rtl_dma_complete(s->rtl, true);
      s->dma_fault = true;
      break;
    }

    uint8_t *device_ptr = &s->device_mem[op.device_offset];

    if (op.direction == VF_DESC_TO_DEVICE) {
      result =
          pci_dma_read(&s->parent_obj, op.host_addr, device_ptr, op.length);
    } else if (op.direction == VF_DESC_FROM_DEVICE) {
      result =
          pci_dma_write(&s->parent_obj, op.host_addr, device_ptr, op.length);
    } else {
      error_report("vf-pcie: invalid RTL DMA direction %u", op.direction);

      (void)vf_rtl_dma_complete(s->rtl, true);
      s->dma_fault = true;
      break;
    }

    ret = vf_rtl_dma_complete(s->rtl, result != MEMTX_OK);

    if (ret < 0) {
      error_report("vf-pcie: RTL payload completion failed: %d", ret);
      s->dma_fault = true;
      break;
    }

    if (op.length >= 4) {
      printf("vf-pcie: RTL DMA id=%u data=%02x %02x %02x %02x\n", op.request_id,
             device_ptr[0], device_ptr[1], device_ptr[2], device_ptr[3]);
    }

    uint32_t done = cpu_to_le32(VF_DESC_DONE);

    uint64_t status_addr = s->ring_base +
                           (uint64_t)s->ring_head * VF_DESC_SIZE +
                           VF_DESC_OFF_STATUS;

    result = pci_dma_write(&s->parent_obj, status_addr, &done, sizeof(done));

    if (result != MEMTX_OK) {
      error_report("vf-pcie: descriptor DONE write failed");
      s->dma_fault = true;
      break;
    }

    ret = vf_rtl_dma_commit(s->rtl);

    if (ret < 0) {
      error_report("vf-pcie: RTL DMA commit failed: %d", ret);
      s->dma_fault = true;
      break;
    }

    s->ring_head = (s->ring_head + 1) % s->ring_size;

    completed_any = true;
  }

  if (completed_any) {
    s->irq_status |= VF_IRQ_DMA_DONE;

    if (msi_enabled(&s->parent_obj)) {
      msi_notify(&s->parent_obj, 0);
    }
  }

  s->dma_state = s->stop_requested ? VF_HW_STOPPED : VF_HW_IDLE;
}

static void vf_reset_dma(VfPcieState *s) {
  qemu_bh_cancel(s->dma_bh);

  s->ring_base = 0;
  s->ring_size = 0;
  s->ring_head = 0;
  s->ring_tail = 0;

  s->irq_status = 0;
  s->stop_requested = false;
  s->dma_state = VF_HW_IDLE;

  vf_rtl_dma_reset(s->rtl);
  s->dma_fault = false;
}

static uint64_t vf_mmio_read(void *opaque, hwaddr addr, unsigned size) {
  VfPcieState *s = opaque;

  switch (addr) {
  case VF_REG_VERSION:
    return vf_rtl_read(s->rtl, VF_REG_VERSION);

  case VF_REG_SCRATCH:
    return vf_rtl_read(s->rtl, VF_REG_SCRATCH);

  case VF_REG_RING_HEAD:
    return s->ring_head;

  case VF_REG_IRQ_STATUS:
    return s->irq_status;

  case VF_REG_DMA_STATE:
    return s->dma_state;

  default:
    return 0;
  }
}

static void vf_mmio_write(void *opaque, hwaddr addr, uint64_t value,
                          unsigned size) {
  VfPcieState *s = opaque;

  switch (addr) {
  case VF_REG_SCRATCH:
    vf_rtl_write(s->rtl, VF_REG_SCRATCH, (uint32_t)value);
    break;

  case VF_REG_RING_BASE_LO:
    s->ring_base = (s->ring_base & 0xffffffff00000000ULL) | (uint32_t)value;
    break;

  case VF_REG_RING_BASE_HI:
    s->ring_base = (s->ring_base & 0x00000000ffffffffULL) |
                   ((uint64_t)(uint32_t)value << 32);
    break;

  case VF_REG_RING_SIZE:
    s->ring_size = (uint32_t)value;
    break;

  case VF_REG_RING_TAIL:
    s->ring_tail = (uint32_t)value;

    if (!s->stop_requested && !s->dma_fault && s->dma_state == VF_HW_IDLE) {
      qemu_bh_schedule(s->dma_bh);
    }
    break;

  case VF_REG_IRQ_STATUS:
    s->irq_status &= ~((uint32_t)value);
    break;

  case VF_REG_CONTROL:
    if (value & VF_CTRL_STOP) {
      s->stop_requested = true;

      if (s->dma_state == VF_HW_IDLE) {
        qemu_bh_cancel(s->dma_bh);
        s->dma_state = VF_HW_STOPPED;
      }
    } else if (value & VF_CTRL_RESET) {
      if (s->dma_state == VF_HW_STOPPED) {
        vf_reset_dma(s);
        vf_rtl_dma_reset(s->rtl);
      } else
        error_report("vf-pcie: RESET requires STOPPED");
    }
    break;

  default:
    break;
  }
}

static const MemoryRegionOps vf_mmio_ops = {
    .read = vf_mmio_read,
    .write = vf_mmio_write,
    .endianness = DEVICE_LITTLE_ENDIAN,

    .valid =
        {
            .min_access_size = 4,
            .max_access_size = 4,
            .unaligned = false,
        },
};

static void vf_realize(PCIDevice *pdev, Error **errp) {
  VfPcieState *s = VF_PCIE(pdev);

  s->rtl = vf_rtl_create();
  s->dma_fault = false;

  if (!s->rtl) {
    error_setg(errp, "vf-pcie: failed to create RTL model");
    return;
  }

  memory_region_init_io(&s->mmio, OBJECT(s), &vf_mmio_ops, s, "vf-pcie-mmio",
                        VF_BAR_SIZE);

  if (msi_init(pdev, 0, 1, true, false, errp)) {
    vf_rtl_destroy(s->rtl);
    s->rtl = NULL;
    return;
  }

  pci_register_bar(pdev, 0, PCI_BASE_ADDRESS_SPACE_MEMORY, &s->mmio);

  s->stop_requested = false;
  s->dma_state = VF_HW_IDLE;
  s->dma_bh = qemu_bh_new(vf_process_ring, s);
}

static void vf_exit(PCIDevice *pdev) {
  VfPcieState *s = VF_PCIE(pdev);
  qemu_bh_delete(s->dma_bh);
  msi_uninit(pdev);

  vf_rtl_destroy(s->rtl);
  s->rtl = NULL;
}

/* Device reset (system_reset, guest reboot, FLR): bring RTL and DMA to
 * their power-on state, like asserting rst_n on real hardware. */
static void vf_reset_hold(Object *obj, ResetType type) {
  VfPcieState *s = VF_PCIE(obj);

  vf_reset_dma(s);
  vf_rtl_reset(s->rtl);
}

static void vf_class_init(ObjectClass *klass, const void *data) {
  PCIDeviceClass *k = PCI_DEVICE_CLASS(klass);
  ResettableClass *rc = RESETTABLE_CLASS(klass);

  rc->phases.hold = vf_reset_hold;

  k->realize = vf_realize;
  k->exit = vf_exit;

  k->vendor_id = VF_VENDOR_ID;
  k->device_id = VF_DEVICE_ID;
  k->revision = 1;
  k->class_id = PCI_CLASS_OTHERS;
}

static const TypeInfo vf_info = {
    .name = TYPE_VF_PCIE,
    .parent = TYPE_PCI_DEVICE,
    .instance_size = sizeof(VfPcieState),
    .class_init = vf_class_init,
    .interfaces =
        (const InterfaceInfo[]){
            {INTERFACE_CONVENTIONAL_PCI_DEVICE},
            {},
        },
};

static void vf_register_types(void) { type_register_static(&vf_info); }

type_init(vf_register_types);
