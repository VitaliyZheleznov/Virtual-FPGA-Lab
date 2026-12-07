// SPDX-License-Identifier: GPL-2.0
/* /dev/vf_pcie0 misc character device: open/release/ioctl. */
#include <linux/fs.h>
#include <linux/module.h>
#include <linux/uaccess.h>

#include "vf_pcie.h"

static bool vf_submit_args_valid(const struct vf_ioctl_submit *req) {
  return req->length != 0 && req->length <= VF_DEVICE_MEM_SIZE &&
         req->device_offset <= VF_DEVICE_MEM_SIZE - req->length;
}

static int vf_open(struct inode *inode, struct file *file) {
  struct vf_device *vf;

  vf = container_of(file->private_data, struct vf_device, miscdev);

  /*
   * misc_open() calls us under misc_mtx, and misc_deregister() takes the
   * same mutex, so vf cannot be released by vf_remove() concurrently.
   */
  vf_device_get(vf);
  file->private_data = vf;
  pr_info("vf Driver open %s\n", vf->miscdev.name);
  return 0;
}

static int vf_release(struct inode *inode, struct file *file) {
  struct vf_device *vf = file->private_data;

  pr_info("vf Driver release %s\n", vf->miscdev.name);
  vf_device_put(vf);
  return 0;
}

static long vf_ioctl(struct file *file, unsigned int cmd, unsigned long arg) {
  struct vf_device *vf = file->private_data;
  void __user *uarg = (void __user *)arg;

  switch (cmd) {
  case VF_IOCTL_SUBMIT: {
    struct vf_ioctl_submit req;
    int ret;

    if (copy_from_user(&req, uarg, sizeof(req)))
      return -EFAULT;

    if (!vf_submit_args_valid(&req))
      return -EINVAL;

    if (mutex_lock_interruptible(&vf->submit_lock))
      return -ERESTARTSYS;
    if (vf->removing) {
      mutex_unlock(&vf->submit_lock);
      return -ENODEV;
    }
    ret = vf_submit_one(vf, &req);
    mutex_unlock(&vf->submit_lock);

    if (ret)
      return ret;

    if (copy_to_user(uarg, &req, sizeof(req)))
      return -EFAULT;
    return 0;
  }

  default:
    return -ENOTTY;
  }
}

static const struct file_operations vf_fops = {
    .owner = THIS_MODULE,
    .open = vf_open,
    .release = vf_release,
    .unlocked_ioctl = vf_ioctl,
};

int vf_chrdev_register(struct vf_device *vf) {
  vf->miscdev.minor = MISC_DYNAMIC_MINOR;
  vf->miscdev.name = "vf_pcie0";
  vf->miscdev.fops = &vf_fops;
  return misc_register(&vf->miscdev);
}

void vf_chrdev_unregister(struct vf_device *vf) {
  misc_deregister(&vf->miscdev);
}
