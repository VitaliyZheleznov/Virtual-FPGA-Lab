// SPDX-License-Identifier: GPL-2.0
/* SQ/CQ rings, per-command DMA buffers, controller enable/quiesce,
 * batch submission and completion draining, IRQ wakeup.
 */
#include <linux/iopoll.h>
#include <linux/jiffies.h>
#include <linux/slab.h>

#include "vf_pcie.h"

static void vf_free_slot(struct vf_device *vf, struct vf_slot *slot)
{
    if (slot->mapped) {
        dma_unmap_single(&vf->pdev->dev, slot->dma_addr, slot->length,
                         slot->direction);
        slot->mapped = false;
    }
    kfree(slot->buffer);
    memset(slot, 0, sizeof(*slot));
}

void vf_free_all_slots(struct vf_device *vf)
{
    u32 q, i;

    for (q = 0; q < VF_NUM_QUEUES; ++q)
        for (i = 0; i < VF_QUEUE_DEPTH; ++i)
            vf_free_slot(vf, &vf->queues[q].slots[i]);
}

void vf_queue_free(struct vf_device *vf)
{
    u32 q;

    for (q = 0; q < VF_NUM_QUEUES; ++q) {
        struct vf_queue *queue = &vf->queues[q];

        if (queue->cq) {
            dma_free_coherent(&vf->pdev->dev,
                              VF_QUEUE_DEPTH * sizeof(*queue->cq),
                              queue->cq, queue->cq_dma);
            queue->cq = NULL;
        }
        if (queue->sq) {
            dma_free_coherent(&vf->pdev->dev,
                              VF_QUEUE_DEPTH * sizeof(*queue->sq),
                              queue->sq, queue->sq_dma);
            queue->sq = NULL;
        }
    }
}

int vf_queue_alloc(struct vf_device *vf)
{
    u32 q;

    for (q = 0; q < VF_NUM_QUEUES; ++q) {
        struct vf_queue *queue = &vf->queues[q];

        queue->sq = dma_alloc_coherent(&vf->pdev->dev,
                         VF_QUEUE_DEPTH * sizeof(*queue->sq),
                         &queue->sq_dma, GFP_KERNEL);
        if (!queue->sq)
            return -ENOMEM;
        queue->cq = dma_alloc_coherent(&vf->pdev->dev,
                         VF_QUEUE_DEPTH * sizeof(*queue->cq),
                         &queue->cq_dma, GFP_KERNEL);
        if (!queue->cq)
            return -ENOMEM;
        queue->cq_phase = 1;
    }
    return 0;
}

irqreturn_t vf_irq_handler(int irq, void *opaque)
{
    struct vf_device *vf = opaque;

    atomic_inc(&vf->irq_seq);
    wake_up_all(&vf->irq_wq);
    return IRQ_HANDLED;
}

int vf_hw_enable(struct vf_device *vf)
{
    u32 q, status;

    if (readl(vf_reg(vf, VF_REG_VERSION)) != VF_HW_VERSION)
        return -ENODEV;

    /* A newly bound device is disabled. Reinitialize cleanly. */
    writel(VF_CTRL_RESET, vf_reg(vf, VF_REG_CONTROL));
    if (readl(vf_reg(vf, VF_REG_ERROR_STATUS)))
        return -EIO;

    for (q = 0; q < VF_NUM_QUEUES; ++q) {
        struct vf_queue *queue = &vf->queues[q];

        vf_qwrite(vf, q, VF_Q_SQ_BASE_LO, lower_32_bits(queue->sq_dma));
        vf_qwrite(vf, q, VF_Q_SQ_BASE_HI, upper_32_bits(queue->sq_dma));
        vf_qwrite(vf, q, VF_Q_CQ_BASE_LO, lower_32_bits(queue->cq_dma));
        vf_qwrite(vf, q, VF_Q_CQ_BASE_HI, upper_32_bits(queue->cq_dma));
        vf_qwrite(vf, q, VF_Q_CONTROL, VF_Q_CTRL_ENABLE);
        status = vf_qread(vf, q, VF_Q_STATUS);
        if (!(status & VF_Q_STATUS_ENABLED)) {
            dev_err(&vf->pdev->dev, "queue %u enable failed, status=%08x error=%08x\n",
                    q, status, readl(vf_reg(vf, VF_REG_ERROR_STATUS)));
            return -EIO;
        }
    }
    writel(VF_CTRL_ENABLE, vf_reg(vf, VF_REG_CONTROL));
    if (!(readl(vf_reg(vf, VF_REG_STATUS)) & VF_STATUS_READY))
        return -EIO;
    return 0;
}

/* Only call after all callbacks have returned and no new SQ work is queued.
 * A failed quiesce means DMA buffers must not be released yet.
 */
int vf_hw_quiesce(struct vf_device *vf)
{
    u32 status;
    int ret;

    writel(0, vf_reg(vf, VF_REG_CONTROL));
    ret = readl_poll_timeout(vf_reg(vf, VF_REG_CONTROL), status,
                             !(status & VF_CTRL_ENABLE), 10, 100000);
    if (ret)
        return ret;
    writel(VF_CTRL_RESET, vf_reg(vf, VF_REG_CONTROL));
    ret = readl_poll_timeout(vf_reg(vf, VF_QUEUE_REG(0, VF_Q_STATUS)),
                             status, !(status & VF_Q_STATUS_ENABLED),
                             10, 100000);
    return ret;
}

static int vf_create_slot(struct vf_device *vf, struct vf_slot *slot,
                          const struct vf_user_command *cmd, u32 id)
{
    enum dma_data_direction dir;
    u8 *buffer;

    if (cmd->direction != VF_DIRECTION_TO_DEVICE &&
        cmd->direction != VF_DIRECTION_FROM_DEVICE)
        return -EINVAL;
    if (!cmd->length || cmd->length > VF_MAX_TRANSFER ||
        cmd->device_offset >= VF_DEVICE_MEM_SIZE ||
        cmd->length > VF_DEVICE_MEM_SIZE - cmd->device_offset)
        return -EINVAL;

    buffer = kmalloc(cmd->length, GFP_KERNEL);
    if (!buffer)
        return -ENOMEM;
    dir = (cmd->direction == VF_DIRECTION_TO_DEVICE) ?
        DMA_TO_DEVICE : DMA_FROM_DEVICE;
    if (dir == DMA_TO_DEVICE)
        memset(buffer, (u8)cmd->pattern, cmd->length);
    else
        memset(buffer, 0, cmd->length);

    slot->dma_addr = dma_map_single(&vf->pdev->dev, buffer, cmd->length, dir);
    if (dma_mapping_error(&vf->pdev->dev, slot->dma_addr)) {
        kfree(buffer);
        memset(slot, 0, sizeof(*slot));
        return -ENOMEM;
    }
    slot->buffer = buffer;
    slot->length = cmd->length;
    slot->direction = dir;
    slot->command_id = id;
    slot->expected = (u8)cmd->pattern;
    slot->mapped = true;
    return 0;
}

/* Return count of completions drained (CQEs are coherently DMA-written). */
static int vf_drain_completions(struct vf_device *vf,
                                 struct vf_ioctl_batch *batch,
                                 unsigned int *completed)
{
    u32 qid, i;
    int consumed = 0;

    for (qid = 0; qid < VF_NUM_QUEUES; ++qid) {
        struct vf_queue *q = &vf->queues[qid];
        unsigned int n = 0;

        while (n < VF_QUEUE_CAPACITY) {
            struct vf_cq_entry *cqe = &q->cq[q->cq_head];
            u16 flags = le16_to_cpu(READ_ONCE(cqe->flags));
            u32 id, bytes;
            u16 status;
            struct vf_user_command *cmd = NULL;
            struct vf_slot *slot = NULL;

            if (!!(flags & VF_CQE_PHASE) != q->cq_phase)
                break;
            dma_rmb();
            id = le32_to_cpu(READ_ONCE(cqe->command_id));
            status = le16_to_cpu(READ_ONCE(cqe->status));
            bytes = le32_to_cpu(READ_ONCE(cqe->bytes_done));

            for (i = 0; i < batch->count; ++i) {
                if (batch->commands[i].command_id == id &&
                    batch->commands[i].queue_id == qid) {
                    cmd = &batch->commands[i];
                    break;
                }
            }
            if (!cmd)
                return -EIO;
            /* Slots are owned by the submission index, not by CQ_HEAD. */
            for (i = 0; i < VF_QUEUE_DEPTH; ++i) {
                if (q->slots[i].mapped && q->slots[i].command_id == id) {
                    slot = &q->slots[i];
                    break;
                }
            }
            if (!slot)
                return -EIO;

            cmd->completion_status = status;
            cmd->bytes_done = bytes;
            /* DMA_FROM_DEVICE becomes CPU-readable after unmapping. */
            dma_unmap_single(&vf->pdev->dev, slot->dma_addr,
                             slot->length, slot->direction);
            slot->mapped = false;
            if (slot->direction == DMA_FROM_DEVICE &&
                status == VF_CPL_SUCCESS && bytes == slot->length) {
                const u8 *buf = slot->buffer;
                u32 off;

                cmd->first_byte = buf[0];
                for (off = 0; off < slot->length; ++off) {
                    if (buf[off] != slot->expected) {
                        cmd->data_mismatch = 1;
                        break;
                    }
                }
            }
            vf_free_slot(vf, slot);

            ++*completed;
            ++consumed;
            ++n;
            q->cq_head = (q->cq_head + 1) % VF_QUEUE_DEPTH;
            if (q->cq_head == 0)
                q->cq_phase ^= 1;
        }
        if (n) {
            dma_wmb();
            vf_qwrite(vf, qid, VF_Q_CQ_HEAD, q->cq_head);
        }
    }
    return consumed;
}

int vf_submit_batch(struct vf_device *vf, struct vf_ioctl_batch *batch)
{
    u32 tails[VF_NUM_QUEUES];
    u32 start_tails[VF_NUM_QUEUES];
    u32 qid, i;
    unsigned int completed = 0;
    unsigned long deadline;
    int ret = 0;

    if (!batch->count || batch->count > VF_BATCH_MAX || batch->reserved)
        return -EINVAL;
    if (vf->failed)
        return -EIO;

    for (qid = 0; qid < VF_NUM_QUEUES; ++qid) {
        struct vf_queue *queue = &vf->queues[qid];
        tails[qid] = start_tails[qid] = queue->sq_tail;
    }

    for (i = 0; i < batch->count; ++i) {
        struct vf_user_command *cmd = &batch->commands[i];
        struct vf_queue *q;
        struct vf_sq_entry *sqe;
        struct vf_slot *slot;
        u32 qhead, index, next_tail;
        u32 command_id;

        if (cmd->queue_id >= VF_NUM_QUEUES) {
            ret = -EINVAL;
            goto rollback;
        }
        qid = cmd->queue_id;
        q = &vf->queues[qid];
        index = tails[qid];
        next_tail = (index + 1) % VF_QUEUE_DEPTH;
        qhead = vf_qread(vf, qid, VF_Q_SQ_HEAD);
        if (next_tail == qhead || q->slots[index].mapped) {
            ret = -EBUSY;
            goto rollback;
        }
        command_id = ++vf->next_command_id;
        if (!command_id)
            command_id = ++vf->next_command_id;
        slot = &q->slots[index];
        ret = vf_create_slot(vf, slot, cmd, command_id);
        if (ret)
            goto rollback;

        sqe = &q->sq[index];
        sqe->host_addr = cpu_to_le64(slot->dma_addr);
        sqe->device_offset = cpu_to_le32(cmd->device_offset);
        sqe->length = cpu_to_le32(cmd->length);
        sqe->direction = cpu_to_le32(cmd->direction);
        sqe->command_id = cpu_to_le32(command_id);
        sqe->reserved = 0;

        cmd->command_id = command_id;
        cmd->completion_status = U32_MAX;
        cmd->bytes_done = 0;
        cmd->first_byte = 0;
        cmd->data_mismatch = 0;
        tails[qid] = next_tail;
    }

    /* Publish coherent SQEs before updating the MMIO SQ_TAIL doorbells. */
    dma_wmb();
    for (qid = 0; qid < VF_NUM_QUEUES; ++qid) {
        if (tails[qid] != start_tails[qid]) {
            vf->queues[qid].sq_tail = tails[qid];
            vf_qwrite(vf, qid, VF_Q_SQ_TAIL, tails[qid]);
        }
    }

    deadline = jiffies + msecs_to_jiffies(VF_WAIT_MS);
    while (completed < batch->count) {
        int seq = atomic_read(&vf->irq_seq);

        if (READ_ONCE(vf->removing)) {
            ret = -ENODEV;
            goto faulted;
        }
        if (readl(vf_reg(vf, VF_REG_STATUS)) & VF_STATUS_FATAL) {
            ret = -EIO;
            goto faulted;
        }
        ret = vf_drain_completions(vf, batch, &completed);
        if (ret < 0)
            goto faulted;
        if (completed == batch->count)
            return 0;
        if (time_after_eq(jiffies, deadline)) {
            ret = -ETIMEDOUT;
            goto faulted;
        }
        wait_event_timeout(vf->irq_wq,
                           atomic_read(&vf->irq_seq) != seq ||
                           READ_ONCE(vf->removing),
                           msecs_to_jiffies(VF_POLL_MS));
    }
    return 0;

rollback:
    /* No doorbells have been written; DMA cannot own these slots yet. */
    for (qid = 0; qid < VF_NUM_QUEUES; ++qid) {
        u32 index = start_tails[qid];
        while (index != tails[qid]) {
            vf_free_slot(vf, &vf->queues[qid].slots[index]);
            index = (index + 1) % VF_QUEUE_DEPTH;
        }
    }
    return ret;

faulted:
    /* Never unmap in-flight buffers on a timeout. Hardware must be
     * quiesced/reset before freeing the still-active slots at removal. */
    vf->failed = true;
    return ret;
}
