/* SPDX-License-Identifier: GPL-2.0 */
/*
 * vf-pcie hardware interface: the contract between the device model
 * (hw/qemu/vf-pcie.c, later RTL) and the Linux driver (driver/).
 *
 * Only plain constants live here so the header can be included from both
 * the kernel and QEMU. Each side declares its own descriptor struct with
 * native types and checks it against the VF_DESC_OFF_* layout below.
 * All multi-byte values are little-endian.
 */
#ifndef VF_PCIE_HW_H
#define VF_PCIE_HW_H

/* PCI identity */
#define VF_VENDOR_ID 0x1234
#define VF_DEVICE_ID 0x2026

#define VF_HW_VERSION 0x00010000

/* BAR0 */
#define VF_BAR_SIZE 4096

#define VF_REG_VERSION 0x00 /* RO */
#define VF_REG_SCRATCH 0x04 /* RW */

#define VF_REG_RING_BASE_LO 0x100 /* RW */
#define VF_REG_RING_BASE_HI 0x104 /* RW */
#define VF_REG_RING_SIZE 0x108    /* RW, entries */
#define VF_REG_RING_TAIL 0x10c    /* RW, doorbell: driver -> device */
#define VF_REG_RING_HEAD 0x110    /* RO, device -> driver */
#define VF_REG_IRQ_STATUS 0x114   /* RW1C */
#define VF_REG_CONTROL 0x118      /* WO */
#define VF_REG_DMA_STATE 0x11C    /* RO, VF_HW_* */

/* VF_REG_IRQ_STATUS bits */
#define VF_IRQ_DMA_DONE (1U << 0)

/* VF_REG_CONTROL bits */
#define VF_CTRL_STOP (1U << 0)
#define VF_CTRL_RESET (1U << 1) /* only valid in VF_HW_STOPPED */

/* VF_REG_DMA_STATE values */
#define VF_HW_IDLE 0
#define VF_HW_RUNNING 1
#define VF_HW_STOPPED 2

/* Device-local memory addressed by descriptor device_offset */
#define VF_DEVICE_MEM_SIZE 4096

/* Descriptor ring: the only ring size the device accepts */
#define VF_RING_SIZE 8

/* Descriptor layout (VF_DESC_SIZE bytes) */
#define VF_DESC_SIZE 32
#define VF_DESC_OFF_HOST_ADDR 0      /* le64 */
#define VF_DESC_OFF_DEVICE_OFFSET 8  /* le32 */
#define VF_DESC_OFF_LENGTH 12        /* le32 */
#define VF_DESC_OFF_FLAGS 16         /* le32, VF_DESC_TO/FROM_DEVICE */
#define VF_DESC_OFF_STATUS 20        /* le32, VF_DESC_PENDING/DONE/ERROR */
#define VF_DESC_OFF_REQUEST_ID 24    /* le32 */
#define VF_DESC_OFF_RESERVED 28      /* le32 */

/* Descriptor flags */
#define VF_DESC_TO_DEVICE 0
#define VF_DESC_FROM_DEVICE 1

/* Descriptor status */
#define VF_DESC_PENDING 0
#define VF_DESC_DONE 1
#define VF_DESC_ERROR 2

#endif /* VF_PCIE_HW_H */
