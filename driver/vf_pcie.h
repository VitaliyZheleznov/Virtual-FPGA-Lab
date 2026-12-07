/* SPDX-License-Identifier: GPL-2.0 */
/* Internal declarations shared between the vf_pcie driver translation units. */
#ifndef VF_PCIE_H
#define VF_PCIE_H

#include <linux/build_bug.h>
#include <linux/completion.h>
#include <linux/dma-mapping.h>
#include <linux/interrupt.h>
#include <linux/kref.h>
#include <linux/miscdevice.h>
#include <linux/mutex.h>
#include <linux/pci.h>
#include <linux/stddef.h>
#include <linux/types.h>

#include "vf_pcie_hw.h"
#include "vf_pcie_uapi.h"

struct vf_dma_desc {
  __le64 host_addr;
  __le32 device_offset;
  __le32 length;
  __le32 flags;
  __le32 status;
  __le32 request_id;
  __le32 reserved;
};

static_assert(sizeof(struct vf_dma_desc) == VF_DESC_SIZE);
static_assert(offsetof(struct vf_dma_desc, host_addr) == VF_DESC_OFF_HOST_ADDR);
static_assert(offsetof(struct vf_dma_desc, device_offset) ==
              VF_DESC_OFF_DEVICE_OFFSET);
static_assert(offsetof(struct vf_dma_desc, length) == VF_DESC_OFF_LENGTH);
static_assert(offsetof(struct vf_dma_desc, flags) == VF_DESC_OFF_FLAGS);
static_assert(offsetof(struct vf_dma_desc, status) == VF_DESC_OFF_STATUS);
static_assert(offsetof(struct vf_dma_desc, request_id) ==
              VF_DESC_OFF_REQUEST_ID);

struct vf_dma_buffer {
  void *cpu_addr;
  dma_addr_t dma_addr;
  size_t length;
  bool mapped;
  enum dma_data_direction direction;
};

enum vf_dma_state {
  VF_DMA_IDLE,
  VF_DMA_RUNNING,
  VF_DMA_FAILED,
};

/*
 * Lifetime: one reference is held by the PCI binding (dropped in vf_remove)
 * and one by every open file (dropped in vf_release). Hardware resources are
 * torn down in vf_remove; only the memory of this struct outlives it.
 */
struct vf_device {
  struct kref ref;
  struct pci_dev *pdev;
  void __iomem *bar0;

  struct vf_dma_desc *ring;
  dma_addr_t ring_dma;
  u32 head;
  u32 tail;
  u32 request_id;
  struct vf_dma_buffer ring_buffers[VF_RING_SIZE];

  int irq;
  struct completion dma_done;

  struct miscdevice miscdev;
  struct mutex submit_lock;
  enum vf_dma_state dma_state;

  bool removing;
};

/* vf_pcie_main.c */
void vf_device_get(struct vf_device *vf);
void vf_device_put(struct vf_device *vf);

/* vf_pcie_dma.c */
irqreturn_t vf_irq_handler(int irq, void *dev_id);
int vf_ring_alloc(struct vf_device *vf);
void vf_ring_free(struct vf_device *vf);
int vf_ring_init(struct vf_device *vf);
void vf_ring_cleanup(struct vf_device *vf);
int vf_submit_one(struct vf_device *vf, struct vf_ioctl_submit *req);
int vf_dma_stop(struct vf_device *vf);
int vf_dma_reset(struct vf_device *vf);

/* vf_pcie_chrdev.c */
int vf_chrdev_register(struct vf_device *vf);
void vf_chrdev_unregister(struct vf_device *vf);

#endif /* VF_PCIE_H */
