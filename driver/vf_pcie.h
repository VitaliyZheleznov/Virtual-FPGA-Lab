/* SPDX-License-Identifier: GPL-2.0 */
/* Internal declarations shared by the vf_pcie driver translation units. */
#ifndef VF_PCIE_H
#define VF_PCIE_H

#include <linux/dma-mapping.h>
#include <linux/interrupt.h>
#include <linux/io.h>
#include <linux/kref.h>
#include <linux/miscdevice.h>
#include <linux/mutex.h>
#include <linux/pci.h>
#include <linux/wait.h>

#include "vf_pcie_hw.h"
#include "vf_pcie_ioctl.h"

#define VF_WAIT_MS 3000
#define VF_POLL_MS 10

struct vf_sq_entry {
    __le64 host_addr;
    __le32 device_offset;
    __le32 length;
    __le32 direction;
    __le32 command_id;
    __le64 reserved;
} __packed;

struct vf_cq_entry {
    __le32 command_id;
    __le16 status;
    __le16 flags;
    __le32 bytes_done;
    __le32 reserved;
} __packed;

static_assert(sizeof(struct vf_sq_entry) == VF_SQE_SIZE);
static_assert(sizeof(struct vf_cq_entry) == VF_CQE_SIZE);

struct vf_slot {
    void *buffer;
    dma_addr_t dma_addr;
    u32 length;
    enum dma_data_direction direction;
    u32 command_id;
    u8 expected;
    bool mapped;
};

struct vf_queue {
    struct vf_sq_entry *sq;
    struct vf_cq_entry *cq;
    dma_addr_t sq_dma;
    dma_addr_t cq_dma;
    u32 sq_tail;
    u32 cq_head;
    u16 cq_phase;
    struct vf_slot slots[VF_QUEUE_DEPTH];
};

struct vf_device {
    struct kref ref;
    struct pci_dev *pdev;
    void __iomem *bar0;
    struct miscdevice miscdev;
    struct mutex submit_lock;
    wait_queue_head_t irq_wq;
    atomic_t irq_seq;
    struct vf_queue queues[VF_NUM_QUEUES];
    unsigned int irq_registered;
    u32 next_command_id;
    bool removing;
    bool failed;
};

static inline void __iomem *vf_reg(struct vf_device *vf, u32 off)
{
    return (u8 __iomem *)vf->bar0 + off;
}

static inline u32 vf_qread(struct vf_device *vf, u32 qid, u32 reg)
{
    return readl(vf_reg(vf, VF_QUEUE_REG(qid, reg)));
}

static inline void vf_qwrite(struct vf_device *vf, u32 qid, u32 reg, u32 value)
{
    writel(value, vf_reg(vf, VF_QUEUE_REG(qid, reg)));
}

/* vf_pcie_main.c */
void vf_device_put(struct vf_device *vf);

/* vf_pcie_dma.c */
irqreturn_t vf_irq_handler(int irq, void *opaque);
int vf_queue_alloc(struct vf_device *vf);
void vf_queue_free(struct vf_device *vf);
void vf_free_all_slots(struct vf_device *vf);
int vf_hw_enable(struct vf_device *vf);
int vf_hw_quiesce(struct vf_device *vf);
int vf_submit_batch(struct vf_device *vf, struct vf_ioctl_batch *batch);

/* vf_pcie_chrdev.c */
int vf_chrdev_register(struct vf_device *vf);
void vf_chrdev_unregister(struct vf_device *vf);

#endif /* VF_PCIE_H */
