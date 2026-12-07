#ifndef VF_RTL_BRIDGE_H
#define VF_RTL_BRIDGE_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct VfRtl VfRtl;

VfRtl *vf_rtl_create(void);
void vf_rtl_destroy(VfRtl *rtl);

void vf_rtl_reset(VfRtl *rtl);

uint32_t vf_rtl_read(VfRtl *rtl, uint32_t addr);
void vf_rtl_write(VfRtl *rtl, uint32_t addr, uint32_t value);

#ifdef __cplusplus
}
#endif

#endif
