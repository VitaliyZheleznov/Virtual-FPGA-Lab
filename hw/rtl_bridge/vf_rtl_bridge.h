#ifndef VF_RTL_BRIDGE_H
#define VF_RTL_BRIDGE_H

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct VfRtl VfRtl;

/* Callback: read one 32-byte descriptor from guest RAM. */
typedef int (*vf_rtl_dma_read_fn)(
    void *opaque,
    uint64_t guest_addr,
    uint8_t out[32]
);

typedef struct VfRtlDmaOp {
    uint64_t host_addr;
    uint32_t device_offset;
    uint32_t length;
    uint32_t direction;
    uint32_t request_id;
} VfRtlDmaOp;

/* Device lifetime and MMIO registers. */
VfRtl *vf_rtl_create(void);
void vf_rtl_destroy(VfRtl *rtl);

void vf_rtl_reset(VfRtl *rtl);
uint32_t vf_rtl_read(VfRtl *rtl, uint32_t addr);
void vf_rtl_write(VfRtl *rtl, uint32_t addr, uint32_t value);

/* DMA controller lifetime. */
void vf_rtl_dma_reset(VfRtl *rtl);
uint32_t vf_rtl_dma_index(VfRtl *rtl);
int vf_rtl_dma_has_error(VfRtl *rtl);

/*
 * Return values:
 *   1  operation available
 *   0  ring empty
 *  <0  error
 */
int vf_rtl_dma_next(
    VfRtl *rtl,
    uint64_t ring_base,
    uint32_t ring_tail,
    vf_rtl_dma_read_fn read_fn,
    void *opaque,
    VfRtlDmaOp *op
);

/* Complete an accepted payload request. */
int vf_rtl_dma_complete(VfRtl *rtl, bool error);

/*
 * Commit successfully writes
 * DESC_DONE to guest memory.
 */
int vf_rtl_dma_commit(VfRtl *rtl);

#ifdef __cplusplus
}
#endif

#endif
