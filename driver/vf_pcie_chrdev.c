// SPDX-License-Identifier: GPL-2.0
/* /dev/vf_pcie0 misc character device: open/release/VF_IOCTL_SUBMIT_BATCH. */
#include <linux/compat.h>
#include <linux/fs.h>
#include <linux/module.h>
#include <linux/slab.h>
#include <linux/string.h>
#include <linux/uaccess.h>

#include "vf_pcie.h"

static int vf_open(struct inode *inode, struct file *file)
{
    struct miscdevice *misc = file->private_data;
    struct vf_device *vf = container_of(misc, struct vf_device, miscdev);

    if (!kref_get_unless_zero(&vf->ref))
        return -ENODEV;
    if (READ_ONCE(vf->removing)) {
        vf_device_put(vf);
        return -ENODEV;
    }
    file->private_data = vf;
    return 0;
}

static int vf_release(struct inode *inode, struct file *file)
{
    struct vf_device *vf = file->private_data;
    vf_device_put(vf);
    return 0;
}

static long vf_ioctl(struct file *file, unsigned int cmd, unsigned long arg)
{
    struct vf_device *vf = file->private_data;
    struct vf_ioctl_batch *batch;
    int ret;

    if (cmd != VF_IOCTL_SUBMIT_BATCH)
        return -ENOTTY;
    batch = memdup_user((void __user *)arg, sizeof(*batch));
    if (IS_ERR(batch))
        return PTR_ERR(batch);

    mutex_lock(&vf->submit_lock);
    if (READ_ONCE(vf->removing))
        ret = -ENODEV;
    else
        ret = vf_submit_batch(vf, batch);
    if (!ret && copy_to_user((void __user *)arg, batch, sizeof(*batch)))
        ret = -EFAULT;
    mutex_unlock(&vf->submit_lock);
    kfree(batch);
    return ret;
}

static const struct file_operations vf_fops = {
    .owner = THIS_MODULE,
    .open = vf_open,
    .release = vf_release,
    .unlocked_ioctl = vf_ioctl,
#ifdef CONFIG_COMPAT
    .compat_ioctl = compat_ptr_ioctl,
#endif
    .llseek = noop_llseek,
};

int vf_chrdev_register(struct vf_device *vf)
{
    vf->miscdev.minor = MISC_DYNAMIC_MINOR;
    vf->miscdev.name = "vf_pcie0";
    vf->miscdev.fops = &vf_fops;
    vf->miscdev.parent = &vf->pdev->dev;
    return misc_register(&vf->miscdev);
}

void vf_chrdev_unregister(struct vf_device *vf)
{
    misc_deregister(&vf->miscdev);
}
