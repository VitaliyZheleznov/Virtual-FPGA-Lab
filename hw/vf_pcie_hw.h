/* SPDX-License-Identifier: GPL-2.0 */
#ifndef VF_PCIE_HW_H
#define VF_PCIE_HW_H

/* Public device hardware ABI shared by QEMU and the Linux driver. */
#define VF_VENDOR_ID              0x1234
#define VF_DEVICE_ID              0x2026
#define VF_HW_VERSION             0x00040000U
#define VF_BAR_SIZE               0x4000U
#define VF_DEVICE_MEM_SIZE        4096U
#define VF_MAX_TRANSFER           4096U
#define VF_NUM_QUEUES             2U
#define VF_QUEUE_DEPTH            64U
#define VF_QUEUE_CAPACITY         (VF_QUEUE_DEPTH - 1U)
#define VF_SQE_SIZE               32U
#define VF_CQE_SIZE               16U
#define VF_NUM_IRQ_VECTORS        3U
#define VF_IRQ_FATAL_VECTOR       2U

/* Global BAR0 MMIO (32-bit accesses only). */
#define VF_REG_VERSION            0x000U /* RO */
#define VF_REG_CAPABILITIES       0x004U /* RO */
#define VF_REG_CONTROL            0x008U /* RW */
#define VF_REG_STATUS             0x00cU /* RO */
#define VF_REG_ERROR_STATUS       0x010U /* RO */
#define VF_REG_ERROR_INFO         0x014U /* RO */
#define VF_REG_SCRATCH            0x018U /* RW */

#define VF_CTRL_ENABLE            (1U << 0)
#define VF_CTRL_RESET             (1U << 1) /* self clearing; only after quiesce */
#define VF_STATUS_READY           (1U << 0)
#define VF_STATUS_FATAL           (1U << 1)
/* CAPABILITIES: bits 7:0 queue count, 15:8 log2(queue depth), 23:16 MSI-X vectors. */
#define VF_CAPABILITIES_VALUE     (VF_NUM_QUEUES | (6U << 8) | (VF_NUM_IRQ_VECTORS << 16))

/* Per-queue block: queue q resides at 0x100 + q * 0x80. */
#define VF_QUEUE_REG_BASE         0x100U
#define VF_QUEUE_REG_STRIDE       0x080U
#define VF_Q_SQ_BASE_LO           0x00U /* RW while disabled */
#define VF_Q_SQ_BASE_HI           0x04U
#define VF_Q_SQ_SIZE              0x08U /* RO 64 */
#define VF_Q_SQ_HEAD              0x0cU /* RO device-owned */
#define VF_Q_SQ_TAIL              0x10U /* WO driver doorbell */
#define VF_Q_CQ_BASE_LO           0x20U /* RW while disabled */
#define VF_Q_CQ_BASE_HI           0x24U
#define VF_Q_CQ_SIZE              0x28U /* RO 64 */
#define VF_Q_CQ_HEAD              0x2cU /* WO driver doorbell */
#define VF_Q_CQ_TAIL              0x30U /* RO device-owned */
#define VF_Q_CONTROL              0x40U /* RW */
#define VF_Q_STATUS               0x44U /* RO */
#define VF_Q_CTRL_ENABLE          (1U << 0)
#define VF_Q_STATUS_ENABLED       (1U << 0)
#define VF_Q_STATUS_SQ_PENDING    (1U << 1)
#define VF_Q_STATUS_CQ_FULL       (1U << 2)
#define VF_Q_STATUS_CQ_PHASE      (1U << 3)
#define VF_QUEUE_REG(q, offset)  (VF_QUEUE_REG_BASE + (q) * VF_QUEUE_REG_STRIDE + (offset))

/* SQE (32 bytes), all multibyte fields little endian.
 * offset  size  field
 * 0       8     host_addr
 * 8       4     device_offset
 * 12      4     length
 * 16      4     direction
 * 20      4     command_id
 * 24      8     reserved (must be zero)
 */
#define VF_SQE_HOST_ADDR          0U
#define VF_SQE_DEVICE_OFFSET      8U
#define VF_SQE_LENGTH             12U
#define VF_SQE_DIRECTION          16U
#define VF_SQE_COMMAND_ID         20U
#define VF_SQE_RESERVED           24U
#define VF_DIR_HOST_TO_DEVICE     0U
#define VF_DIR_DEVICE_TO_HOST     1U

/* CQE (16 bytes), all multibyte fields little endian.
 * 0: command_id u32; 4: status u16; 6: flags u16
 * 8: bytes_done u32; 12: reserved u32
 */
#define VF_CQE_COMMAND_ID         0U
#define VF_CQE_STATUS             4U
#define VF_CQE_FLAGS              6U
#define VF_CQE_BYTES_DONE         8U
#define VF_CQE_RESERVED           12U
#define VF_CQE_PHASE              (1U << 0)
#define VF_CPL_SUCCESS            0x0000U
#define VF_CPL_BAD_DESC           0x0001U
#define VF_CPL_BAD_LENGTH         0x0002U
#define VF_CPL_BAD_DIRECTION      0x0003U
#define VF_CPL_DMA_READ_ERROR     0x0004U
#define VF_CPL_DMA_WRITE_ERROR    0x0005U
#define VF_CPL_BOUNDS_ERROR       0x0006U
#define VF_CPL_ABORTED            0x0007U

#endif
