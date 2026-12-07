// SPDX-License-Identifier: GPL-2.0
/* PCI binding: probe/remove, device lifetime, module registration. */
#include <linux/io.h>
#include <linux/module.h>
#include <linux/slab.h>

#include "vf_pcie.h"

static void vf_device_free(struct kref *ref) {
  struct vf_device *vf = container_of(ref, struct vf_device, ref);

  mutex_destroy(&vf->submit_lock);
  kfree(vf);
}

void vf_device_get(struct vf_device *vf) { kref_get(&vf->ref); }

void vf_device_put(struct vf_device *vf) { kref_put(&vf->ref, vf_device_free); }

static const struct pci_device_id vf_ids[] = {
    {PCI_DEVICE(VF_VENDOR_ID, VF_DEVICE_ID)}, {}};
MODULE_DEVICE_TABLE(pci, vf_ids);

static int vf_probe(struct pci_dev *pdev, const struct pci_device_id *id) {
  struct vf_device *vf;
  void __iomem *bar0;
  u32 version, scratch;
  int ret;

  vf = kzalloc(sizeof(*vf), GFP_KERNEL);
  if (!vf) {
    return -ENOMEM;
  }

  kref_init(&vf->ref);
  mutex_init(&vf->submit_lock);
  init_completion(&vf->dma_done);
  vf->pdev = pdev;
  vf->removing = false;

  ret = pci_enable_device(pdev);
  if (ret)
    goto err_free;

  ret = pci_request_region(pdev, 0, "vf-pcie");
  if (ret)
    goto err_disable;

  bar0 = pci_iomap(pdev, 0, 0);
  if (!bar0) {
    ret = -ENOMEM;
    goto err_region;
  }

  vf->bar0 = bar0;

  version = ioread32(bar0 + VF_REG_VERSION);
  dev_info(&pdev->dev, "VERSION=0x%08x\n", version);

  iowrite32(0x12345678, bar0 + VF_REG_SCRATCH);
  scratch = ioread32(bar0 + VF_REG_SCRATCH);

  dev_info(&pdev->dev, "SCRATCH=0x%08x\n", scratch);

  if (version != VF_HW_VERSION || scratch != 0x12345678) {
    ret = -EIO;
    goto err_unmap;
  }

  pci_set_master(pdev);

  ret = vf_dma_stop(vf);
  if (ret)
    goto err_unmap;

  ret = vf_dma_reset(vf);
  if (ret)
    goto err_unmap;

  ret = dma_set_mask_and_coherent(&pdev->dev, DMA_BIT_MASK(64));
  if (ret < 0)
    goto err_clear_master;

  ret = vf_ring_alloc(vf);
  if (ret)
    goto err_clear_master;

  ret = pci_alloc_irq_vectors(pdev, 1, 1, PCI_IRQ_MSI);
  if (ret < 0)
    goto err_ring_free;

  vf->irq = pci_irq_vector(pdev, 0);

  ret = request_irq(vf->irq, vf_irq_handler, 0, "vf-pcie", vf);
  if (ret)
    goto err_irq_vectors;

  ret = vf_ring_init(vf);
  if (ret)
    goto err_free_irq;

  ret = vf_chrdev_register(vf);
  if (ret < 0)
    goto err_free_irq;

  pci_set_drvdata(pdev, vf);
  return 0;

err_free_irq:
  free_irq(vf->irq, vf);
err_irq_vectors:
  pci_free_irq_vectors(pdev);
err_ring_free:
  vf_ring_free(vf);
err_clear_master:
  pci_clear_master(pdev);
err_unmap:
  pci_iounmap(pdev, bar0);
err_region:
  pci_release_region(pdev, 0);
err_disable:
  pci_disable_device(pdev);
err_free:
  /* misc device was never registered, so ours is the only reference. */
  vf_device_put(vf);
  return ret;
}

static void vf_remove(struct pci_dev *pdev) {
  struct vf_device *vf = pci_get_drvdata(pdev);
  int ret;

  vf_chrdev_unregister(vf);

  mutex_lock(&vf->submit_lock);

  vf->removing = true;

  ret = vf_dma_stop(vf);
  if (ret) {
    dev_err(&pdev->dev, "DMA STOP failed: %d\n", ret);

    mutex_unlock(&vf->submit_lock);
    return;
  }

  free_irq(vf->irq, vf);
  pci_free_irq_vectors(pdev);

  vf_ring_cleanup(vf);
  vf_ring_free(vf);

  pci_clear_master(pdev);
  pci_iounmap(pdev, vf->bar0);
  pci_release_region(pdev, 0);
  pci_disable_device(pdev);

  mutex_unlock(&vf->submit_lock);

  /* Open files may still hold references; they will see removing == true. */
  vf_device_put(vf);
}

static struct pci_driver vf_driver = {
    .name = "vf",
    .id_table = vf_ids,
    .probe = vf_probe,
    .remove = vf_remove,
};

module_pci_driver(vf_driver);

MODULE_LICENSE("GPL");
MODULE_DESCRIPTION("Virtual FPGA Lab PCI driver");
