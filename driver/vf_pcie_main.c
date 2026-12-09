// SPDX-License-Identifier: GPL-2.0
/* Virtual FPGA Lab: PCI DMA SQ/CQ driver.
 * A single ioctl publishes up to 32 commands over two hardware queues.
 * IRQs only wake the waiter; CQEs are consumed in process context.
 *
 * This file: PCI binding (probe/remove), device lifetime, module glue.
 */
#include <linux/module.h>
#include <linux/slab.h>

#include "vf_pcie.h"

static void vf_device_release(struct kref *ref)
{
    struct vf_device *vf = container_of(ref, struct vf_device, ref);
    kfree(vf);
}

void vf_device_put(struct vf_device *vf)
{
    kref_put(&vf->ref, vf_device_release);
}

static int vf_probe(struct pci_dev *pdev, const struct pci_device_id *id)
{
    struct vf_device *vf;
    int ret, i;

    vf = kzalloc(sizeof(*vf), GFP_KERNEL);
    if (!vf)
        return -ENOMEM;
    kref_init(&vf->ref);
    vf->pdev = pdev;
    mutex_init(&vf->submit_lock);
    init_waitqueue_head(&vf->irq_wq);
    atomic_set(&vf->irq_seq, 0);
    pci_set_drvdata(pdev, vf);

    ret = pci_enable_device_mem(pdev);
    if (ret)
        goto err_put;
    ret = pci_request_region(pdev, 0, "vf-pcie-mmio");
    if (ret)
        goto err_disable;
    vf->bar0 = pci_iomap(pdev, 0, VF_BAR_SIZE);
    if (!vf->bar0) {
        ret = -ENOMEM;
        goto err_region;
    }

    ret = dma_set_mask_and_coherent(&pdev->dev, DMA_BIT_MASK(64));
    if (ret)
        ret = dma_set_mask_and_coherent(&pdev->dev, DMA_BIT_MASK(32));
    if (ret)
        goto err_iounmap;
    pci_set_master(pdev);

    ret = vf_queue_alloc(vf);
    if (ret)
        goto err_queues;

    dev_info(&vf->pdev->dev, "Test");
    ret = pci_alloc_irq_vectors(pdev, VF_NUM_IRQ_VECTORS,
                                VF_NUM_IRQ_VECTORS, PCI_IRQ_MSIX);
    if (ret < 0)
        goto err_queues;
    dev_info(&vf->pdev->dev, "Test");
    for (i = 0; i < VF_NUM_IRQ_VECTORS; ++i) {
        ret = request_irq(pci_irq_vector(pdev, i), vf_irq_handler, 0,
                          "vf-pcie", vf);
        if (ret)
            goto err_irqs;
        vf->irq_registered++;
    }

    dev_info(&vf->pdev->dev, "Test");
    ret = vf_hw_enable(vf);
    if (ret)
        goto err_irqs;

    dev_info(&vf->pdev->dev, "Test");
    ret = vf_chrdev_register(vf);
    if (ret)
        goto err_quiesce;

    dev_info(&pdev->dev, "Virtual FPGA, 2 SQ/CQ queues, 3 MSI-X vectors\n");
    return 0;

err_quiesce:
    vf_hw_quiesce(vf);
err_irqs:
    while (vf->irq_registered)
        free_irq(pci_irq_vector(pdev, --vf->irq_registered), vf);
    pci_free_irq_vectors(pdev);
err_queues:
    vf_free_all_slots(vf);
    vf_queue_free(vf);
    pci_clear_master(pdev);
err_iounmap:
    pci_iounmap(pdev, vf->bar0);
err_region:
    pci_release_region(pdev, 0);
err_disable:
    pci_disable_device(pdev);
err_put:
    pci_set_drvdata(pdev, NULL);
    vf_device_put(vf);
    return ret;
}

static void vf_remove(struct pci_dev *pdev)
{
    struct vf_device *vf = pci_get_drvdata(pdev);
    int ret;

    WRITE_ONCE(vf->removing, true);
    wake_up_all(&vf->irq_wq);
    vf_chrdev_unregister(vf);
    mutex_lock(&vf->submit_lock);
    ret = vf_hw_quiesce(vf);
    if (ret)
        dev_err(&pdev->dev,
                "device did not quiesce (%d); pending DMA mappings unsafe to release\n",
                ret);
    /* The QEMU backend is synchronous; after no more doorbells and
     * quiesce, there must be no accesses to the guest buffers. */
    while (vf->irq_registered)
        free_irq(pci_irq_vector(pdev, --vf->irq_registered), vf);
    pci_free_irq_vectors(pdev);
    vf_free_all_slots(vf);
    vf_queue_free(vf);
    pci_clear_master(pdev);
    pci_iounmap(pdev, vf->bar0);
    pci_release_region(pdev, 0);
    pci_disable_device(pdev);
    mutex_unlock(&vf->submit_lock);
    pci_set_drvdata(pdev, NULL);
    vf_device_put(vf);
}

static const struct pci_device_id vf_ids[] = {
    { PCI_DEVICE(VF_VENDOR_ID, VF_DEVICE_ID) },
    { }
};
MODULE_DEVICE_TABLE(pci, vf_ids);

static struct pci_driver vf_driver = {
    .name = "vf",
    .id_table = vf_ids,
    .probe = vf_probe,
    .remove = vf_remove,
};
module_pci_driver(vf_driver);

MODULE_LICENSE("GPL");
MODULE_DESCRIPTION("Virtual FPGA Lab SQ/CQ MSI-X driver");
