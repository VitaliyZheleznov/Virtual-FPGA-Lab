#ifndef VF_RTL_BRIDGE_H
#define VF_RTL_BRIDGE_H
#include <stdbool.h>
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif

typedef struct VfRtl VfRtl;

typedef enum VfDmaType {
    VF_DMA_SQ_READ = 1,
    VF_DMA_PAYLOAD_TO_DEVICE = 2,
    VF_DMA_PAYLOAD_FROM_DEVICE = 3,
    VF_DMA_CQ_WRITE = 4
} VfDmaType;

typedef struct VfDmaRequest {
    VfDmaType type;
    unsigned queue_id;
    uint64_t host_addr;
    uint32_t device_offset;
    uint32_t length;
    uint8_t data[32];
} VfDmaRequest;

typedef struct VfDmaBackend {
    int (*transfer)(void *opaque, VfDmaRequest *req);
    void (*notify)(void *opaque, unsigned vector);
} VfDmaBackend;

VfRtl *vf_rtl_create(void);
void vf_rtl_destroy(VfRtl *rtl);
void vf_rtl_reset(VfRtl *rtl);
uint32_t vf_rtl_read(VfRtl *rtl, uint32_t offset);
void vf_rtl_write(VfRtl *rtl, uint32_t offset, uint32_t value);
int vf_rtl_poll(VfRtl *rtl, const VfDmaBackend *backend, void *opaque,
                unsigned cycle_budget);
bool vf_rtl_busy(VfRtl *rtl);
bool vf_rtl_has_fatal(VfRtl *rtl);
#ifdef __cplusplus
}
#endif
#endif
