/* SPDX-License-Identifier: GPL-2.0 WITH Linux-syscall-note */
#ifndef VF_PCIE_IOCTL_H
#define VF_PCIE_IOCTL_H

#include <linux/ioctl.h>
#include <linux/types.h>

#define VF_IOCTL_MAGIC 'V'
#define VF_BATCH_MAX 32U
#define VF_DIRECTION_TO_DEVICE 0U
#define VF_DIRECTION_FROM_DEVICE 1U

struct vf_user_command {
    __u32 queue_id;         /* 0 or 1 */
    __u32 direction;        /* VF_DIRECTION_* */
    __u32 device_offset;
    __u32 length;           /* 1..4096 */
    __u32 pattern;          /* repeated low byte; on read, expected value */
    __u32 command_id;       /* output */
    __u32 completion_status;/* output: device CQE status */
    __u32 bytes_done;       /* output */
    __u32 first_byte;       /* output: for FROM_DEVICE */
    __u32 data_mismatch;    /* output: for FROM_DEVICE */
};

struct vf_ioctl_batch {
    __u32 count;
    __u32 reserved;
    struct vf_user_command commands[VF_BATCH_MAX];
};

#define VF_IOCTL_SUBMIT_BATCH \
    _IOWR(VF_IOCTL_MAGIC, 1, struct vf_ioctl_batch)

#endif
