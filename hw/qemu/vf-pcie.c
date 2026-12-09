/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Virtual FPGA PCI device: PCIe/MMIO/MSI-X and guest-memory transport only.
 * Queue state, command decoding, completion generation belong to RTL.
 */
#include "qemu/osdep.h"

#include "hw/pci/pci.h"
#include "hw/pci/pci_device.h"
#include "hw/pci/msix.h"
#include "hw/resettable.h"
#include "qapi/error.h"
#include "qemu/error-report.h"
#include "qemu/main-loop.h"
#include "qemu/module.h"
#include "qom/object.h"

#include "vf_pcie_hw.h"
#include "vf_rtl_bridge.h"

#define TYPE_VF_PCIE "vf-pcie"
#define VF_DMA_POLL_BUDGET 512U

OBJECT_DECLARE_SIMPLE_TYPE(VfPcieState, VF_PCIE)

struct VfPcieState {
    PCIDevice parent_obj;
    MemoryRegion mmio;
    VfRtl *rtl;
    QEMUBH *dma_bh;
    bool fatal_irq_sent;
    uint8_t device_mem[VF_DEVICE_MEM_SIZE];
};

static bool vf_queue_may_run(VfPcieState *s)
{
    unsigned q;

    if (vf_rtl_busy(s->rtl)) {
        return true;
    }
    if (!(vf_rtl_read(s->rtl, VF_REG_STATUS) & VF_STATUS_READY)) {
        return false;
    }
    for (q = 0; q < VF_NUM_QUEUES; ++q) {
        uint32_t status = vf_rtl_read(s->rtl, VF_QUEUE_REG(q, VF_Q_STATUS));
        if ((status & (VF_Q_STATUS_ENABLED | VF_Q_STATUS_SQ_PENDING)) ==
                (VF_Q_STATUS_ENABLED | VF_Q_STATUS_SQ_PENDING) &&
            !(status & VF_Q_STATUS_CQ_FULL)) {
            return true;
        }
    }
    return false;
}

static int vf_dma_transfer(void *opaque, VfDmaRequest *req)
{
    VfPcieState *s = opaque;
    PCIDevice *pdev = &s->parent_obj;
    MemTxResult result;

    if (req->queue_id >= VF_NUM_QUEUES) {
        return -EINVAL;
    }

    switch (req->type) {
    case VF_DMA_SQ_READ:
        if (req->length != VF_SQE_SIZE) {
            return -EINVAL;
        }
        result = pci_dma_read(pdev, req->host_addr, req->data, VF_SQE_SIZE);
        break;

    case VF_DMA_PAYLOAD_TO_DEVICE:
    case VF_DMA_PAYLOAD_FROM_DEVICE:
        /* Memory-safety check. */
        if (!req->length || req->length > VF_MAX_TRANSFER ||
            req->device_offset >= VF_DEVICE_MEM_SIZE ||
            req->length > VF_DEVICE_MEM_SIZE - req->device_offset) {
            return -EINVAL;
        }
        if (req->type == VF_DMA_PAYLOAD_TO_DEVICE) {
            result = pci_dma_read(pdev, req->host_addr,
                                  &s->device_mem[req->device_offset],
                                  req->length);
        } else {
            result = pci_dma_write(pdev, req->host_addr,
                                   &s->device_mem[req->device_offset],
                                   req->length);
        }
        break;

    case VF_DMA_CQ_WRITE:
        if (req->length != VF_CQE_SIZE) {
            return -EINVAL;
        }
        result = pci_dma_write(pdev, req->host_addr, req->data, VF_CQE_SIZE);
        break;

    default:
        return -EINVAL;
    }

    return result == MEMTX_OK ? 0 : -EIO;
}

static void vf_irq_notify(void *opaque, unsigned vector)
{
    VfPcieState *s = opaque;
    if (vector >= VF_NUM_IRQ_VECTORS) {
        error_report("vf-pcie: RTL requested invalid MSI-X vector %u", vector);
        return;
    }
    /* CQE has been written and committed before this callback.  If the
     * guest masks MSI-X, the CQE remains readable by polling. */
    if (msix_enabled(&s->parent_obj)) {
        msix_notify(&s->parent_obj, vector);
    }
}

static const VfDmaBackend vf_backend = {
    .transfer = vf_dma_transfer,
    .notify = vf_irq_notify,
};

static void vf_report_fatal(VfPcieState *s)
{
    if (!vf_rtl_has_fatal(s->rtl) || s->fatal_irq_sent) {
        return;
    }
    s->fatal_irq_sent = true;
    error_report("vf-pcie: RTL DMA scheduler entered FATAL");
    vf_irq_notify(s, VF_IRQ_FATAL_VECTOR);
}

static void vf_process_dma(void *opaque)
{
    VfPcieState *s = opaque;
    int result;

    if (vf_rtl_has_fatal(s->rtl)) {
        vf_report_fatal(s);
        return;
    }
    if (!vf_queue_may_run(s)) {
        return;
    }

    result = vf_rtl_poll(s->rtl, &vf_backend, s, VF_DMA_POLL_BUDGET);
    if (result < 0) {
        vf_report_fatal(s);
        if (!vf_rtl_has_fatal(s->rtl)) {
            error_report("vf-pcie: RTL bridge poll failed: %d", result);
        }
        return;
    }

    /* Bounded work in a BH: yield to the QEMU main loop, then continue if
     * outstanding work remains.  Do not busy-spin on a full CQ. */
    if (vf_queue_may_run(s)) {
        qemu_bh_schedule(s->dma_bh);
    }
}

static uint64_t vf_mmio_read(void *opaque, hwaddr addr, unsigned size)
{
    VfPcieState *s = opaque;
    /* RTL currently decodes 0x000..0x1ff; the rest of BAR0 is reserved. */
    if (addr >= 0x200) {
        return 0;
    }
    return vf_rtl_read(s->rtl, addr);
}

static bool vf_is_doorbell(hwaddr addr)
{
    unsigned q;
    for (q = 0; q < VF_NUM_QUEUES; ++q) {
        if (addr == VF_QUEUE_REG(q, VF_Q_SQ_TAIL) ||
            addr == VF_QUEUE_REG(q, VF_Q_CQ_HEAD) ||
            addr == VF_QUEUE_REG(q, VF_Q_CONTROL)) {
            return true;
        }
    }
    return false;
}

static void vf_mmio_write(void *opaque, hwaddr addr, uint64_t value,
                          unsigned size)
{
    VfPcieState *s = opaque;
    bool may_reset = false;

    if (addr >= 0x200) {
        return;
    }
    if (addr == VF_REG_CONTROL && (value & VF_CTRL_RESET)) {
        may_reset = !(vf_rtl_read(s->rtl, VF_REG_CONTROL) &
                      VF_CTRL_ENABLE) && !vf_rtl_busy(s->rtl);
    }
    vf_rtl_write(s->rtl, addr, (uint32_t)value);

    if (may_reset) {
        s->fatal_irq_sent = false;
        qemu_bh_cancel(s->dma_bh);
    }

    if (vf_rtl_has_fatal(s->rtl)) {
        vf_report_fatal(s);
    } else if (addr == VF_REG_CONTROL || vf_is_doorbell(addr)) {
        if (vf_queue_may_run(s)) {
            qemu_bh_schedule(s->dma_bh);
        }
    }
}

static const MemoryRegionOps vf_mmio_ops = {
    .read = vf_mmio_read,
    .write = vf_mmio_write,
    .endianness = DEVICE_LITTLE_ENDIAN,
    .valid = {
        .min_access_size = 4,
        .max_access_size = 4,
        .unaligned = false,
    },
    .impl = {
        .min_access_size = 4,
        .max_access_size = 4,
        .unaligned = false,
    },
};

static void vf_reset_hold(Object *obj, ResetType type)
{
    VfPcieState *s = VF_PCIE(obj);
    if (!s->rtl) {
        return;
    }
    if (s->dma_bh) {
        qemu_bh_cancel(s->dma_bh);
    }
    vf_rtl_reset(s->rtl);
    s->fatal_irq_sent = false;
    memset(s->device_mem, 0, sizeof(s->device_mem));
}

static void vf_realize(PCIDevice *pdev, Error **errp)
{
    VfPcieState *s = VF_PCIE(pdev);
    unsigned i;
    int ret;

    s->rtl = vf_rtl_create();
    if (!s->rtl) {
        error_setg(errp, "vf-pcie: could not instantiate Verilator model");
        return;
    }

    memory_region_init_io(&s->mmio, OBJECT(s), &vf_mmio_ops, s,
                          "vf-pcie-mmio", VF_BAR_SIZE);
    pci_register_bar(pdev, 0, PCI_BASE_ADDRESS_SPACE_MEMORY, &s->mmio);

    /* On realize failure the PCI core unregisters BAR0; s->mmio is owned by
     * the device object and is released with it. */
    ret = msix_init_exclusive_bar(pdev, VF_NUM_IRQ_VECTORS, 2, errp);
    if (ret) {
        vf_rtl_destroy(s->rtl);
        s->rtl = NULL;
        return;
    }

    for (i = 0; i < VF_NUM_IRQ_VECTORS; ++i) {
        msix_vector_use(pdev, i);
    }

    s->fatal_irq_sent = false;
    s->dma_bh = qemu_bh_new(vf_process_dma, s);
}

static void vf_exit(PCIDevice *pdev)
{
    VfPcieState *s = VF_PCIE(pdev);
    unsigned i;

    if (s->dma_bh) {
        qemu_bh_delete(s->dma_bh);
        s->dma_bh = NULL;
    }
    for (i = 0; i < VF_NUM_IRQ_VECTORS; ++i) {
        msix_vector_unuse(pdev, i);
    }
    msix_uninit_exclusive_bar(pdev);
    vf_rtl_destroy(s->rtl);
    s->rtl = NULL;
}

static void vf_class_init(ObjectClass *klass, const void *data)
{
    PCIDeviceClass *pc = PCI_DEVICE_CLASS(klass);
    ResettableClass *rc = RESETTABLE_CLASS(klass);

    pc->realize = vf_realize;
    pc->exit = vf_exit;
    pc->vendor_id = VF_VENDOR_ID;
    pc->device_id = VF_DEVICE_ID;
    pc->revision = 2;
    pc->class_id = PCI_CLASS_OTHERS;
    rc->phases.hold = vf_reset_hold;
}

static const TypeInfo vf_info = {
    .name = TYPE_VF_PCIE,
    .parent = TYPE_PCI_DEVICE,
    .instance_size = sizeof(VfPcieState),
    .class_init = vf_class_init,
    .interfaces = (const InterfaceInfo[]) {
        { INTERFACE_CONVENTIONAL_PCI_DEVICE },
        { }
    },
};

static void vf_register_types(void)
{
    type_register_static(&vf_info);
}

type_init(vf_register_types);
