#ifndef VF_PCIE_UAPI_H
#define VF_PCIE_UAPI_H

#include <linux/ioctl.h>
#include <linux/types.h>

#define VF_IOCTL_MAGIC 'V'

struct vf_ioctl_submit {
    __u32 device_offset;
    __u32 length;
    __u32 pattern;
    __u32 request_id;
};

#define VF_IOCTL_SUBMIT \
    _IOWR(VF_IOCTL_MAGIC, 1, struct vf_ioctl_submit)

#endif
