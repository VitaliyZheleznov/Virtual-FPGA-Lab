// SPDX-License-Identifier: GPL-2.0
/* Descriptor ring, DMA submission, engine control and completion IRQ. */
#include <linux/io.h>
#include <linux/iopoll.h>
#include <linux/jiffies.h>
#include <linux/slab.h>

#include "vf_pcie.h"

#define VF_RING_BYTES (VF_RING_SIZE * sizeof(struct vf_dma_desc))

irqreturn_t vf_irq_handler(int irq, void *dev_id) {
  struct vf_device *vf = dev_id;
  u32 status;

  status = ioread32(vf->bar0 + VF_REG_IRQ_STATUS);

  if (!(status & VF_IRQ_DMA_DONE))
    return IRQ_NONE;

  iowrite32(VF_IRQ_DMA_DONE, vf->bar0 + VF_REG_IRQ_STATUS);

  complete(&vf->dma_done);

  return IRQ_HANDLED;
}

int vf_ring_alloc(struct vf_device *vf) {
  vf->ring = dma_alloc_coherent(&vf->pdev->dev, VF_RING_BYTES, &vf->ring_dma,
                                GFP_KERNEL);
  return vf->ring ? 0 : -ENOMEM;
}

void vf_ring_free(struct vf_device *vf) {
  dma_free_coherent(&vf->pdev->dev, VF_RING_BYTES, vf->ring, vf->ring_dma);
  vf->ring = NULL;
}

static void vf_release_slot(struct vf_device *vf, u32 index) {
  struct vf_dma_buffer *buffer = &vf->ring_buffers[index];

  if (buffer->mapped) {
    dma_unmap_single(&vf->pdev->dev, buffer->dma_addr, buffer->length,
                     buffer->direction);
    buffer->mapped = false;
  }

  kfree(buffer->cpu_addr);
  memset(buffer, 0, sizeof(*buffer));
}

void vf_ring_cleanup(struct vf_device *vf) {
  for (u32 i = 0; i < VF_RING_SIZE; ++i)
    vf_release_slot(vf, i);
}

int vf_ring_init(struct vf_device *vf) {
  void __iomem *bar0 = vf->bar0;
  u32 head;

  iowrite32(lower_32_bits(vf->ring_dma), bar0 + VF_REG_RING_BASE_LO);
  iowrite32(upper_32_bits(vf->ring_dma), bar0 + VF_REG_RING_BASE_HI);
  iowrite32(VF_RING_SIZE, bar0 + VF_REG_RING_SIZE);

  head = ioread32(bar0 + VF_REG_RING_HEAD);
  if (head >= VF_RING_SIZE) {
    dev_err(&vf->pdev->dev, "Invalid RING_HEAD=%u\n", head);
    return -EIO;
  }

  vf->head = head;
  vf->tail = head;
  vf->request_id = 0;
  vf->dma_state = VF_DMA_IDLE;

  return 0;
}

/* Caller holds vf->submit_lock. */
int vf_submit_one(struct vf_device *vf, struct vf_ioctl_submit *req) {
  struct device *dev = &vf->pdev->dev;
  void __iomem *bar0 = vf->bar0;
  struct vf_dma_buffer *buffer;
  struct vf_dma_desc *desc;
  unsigned long remaining;
  u32 index, next_tail, status, done_id, head;

  if (vf->dma_state == VF_DMA_FAILED)
    return -EIO;

  if (vf->dma_state != VF_DMA_IDLE)
    return -EBUSY;

  index = vf->tail;
  next_tail = (index + 1) % VF_RING_SIZE;
  if (next_tail == vf->head)
    return -EBUSY;

  desc = &vf->ring[index];
  buffer = &vf->ring_buffers[index];

  buffer->cpu_addr = kmalloc(req->length, GFP_KERNEL);
  if (!buffer->cpu_addr)
    return -ENOMEM;
  memset(buffer->cpu_addr, (u8)req->pattern, req->length);

  buffer->length = req->length;
  buffer->direction = DMA_TO_DEVICE;
  buffer->dma_addr =
      dma_map_single(dev, buffer->cpu_addr, buffer->length, buffer->direction);
  if (dma_mapping_error(dev, buffer->dma_addr)) {
    kfree(buffer->cpu_addr);
    memset(buffer, 0, sizeof(*buffer));
    return -ENOMEM;
  }
  buffer->mapped = true;

  ++vf->request_id;

  desc->host_addr = cpu_to_le64(buffer->dma_addr);
  desc->device_offset = cpu_to_le32(req->device_offset);
  desc->length = cpu_to_le32(req->length);
  desc->flags = cpu_to_le32(VF_DESC_TO_DEVICE);
  desc->request_id = cpu_to_le32(vf->request_id);
  desc->reserved = 0;
  WRITE_ONCE(desc->status, cpu_to_le32(VF_DESC_PENDING));

  reinit_completion(&vf->dma_done);

  dma_wmb();

  vf->dma_state = VF_DMA_RUNNING;
  vf->tail = next_tail;
  iowrite32(vf->tail, bar0 + VF_REG_RING_TAIL);
  dev_dbg(dev, "submit id=%u slot=%u off=%u len=%u\n", vf->request_id, index,
          req->device_offset, req->length);

  remaining =
      wait_for_completion_timeout(&vf->dma_done, msecs_to_jiffies(1000));
  if (!remaining) {
    dev_err(dev, "DMA MSI timeout, request_id=%u\n", vf->request_id);
    vf->dma_state = VF_DMA_FAILED;
    return -ETIMEDOUT;
  }

  head = ioread32(bar0 + VF_REG_RING_HEAD);
  if (head != vf->tail) {
    dev_err(dev, "Incomplete DMA: head=%u tail=%u\n", head, vf->tail);
    vf->dma_state = VF_DMA_FAILED;
    return -EIO;
  }
  vf->head = head;

  dma_rmb();

  status = le32_to_cpu(READ_ONCE(desc->status));
  done_id = le32_to_cpu(READ_ONCE(desc->request_id));

  vf_release_slot(vf, index);

  if (status != VF_DESC_DONE || done_id != vf->request_id) {
    dev_err(dev, "Descriptor %u failed: status=%u id=%u expected=%u\n", index,
            status, done_id, vf->request_id);
    vf->dma_state = VF_DMA_FAILED;
    return -EIO;
  }

  req->request_id = vf->request_id;

  vf->dma_state = VF_DMA_IDLE;
  return 0;
}

int vf_dma_stop(struct vf_device *vf) {
  void __iomem *bar0 = vf->bar0;
  u32 state;

  iowrite32(VF_CTRL_STOP, bar0 + VF_REG_CONTROL);

  return readl_poll_timeout(bar0 + VF_REG_DMA_STATE, state,
                            state == VF_HW_STOPPED, 10, 100000);
}

int vf_dma_reset(struct vf_device *vf) {
  void __iomem *bar0 = vf->bar0;
  u32 state;

  iowrite32(VF_CTRL_RESET, bar0 + VF_REG_CONTROL);

  return readl_poll_timeout(bar0 + VF_REG_DMA_STATE, state, state == VF_HW_IDLE,
                            10, 100000);
}
