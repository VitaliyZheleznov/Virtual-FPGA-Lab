#include "vf_pcie_hw.h"
#include "vf_rtl_bridge.h"

#include <cassert>
#include <cstdint>
#include <cstdio>

int main()
{
    VfRtl *rtl1 = vf_rtl_create();
    VfRtl *rtl2 = vf_rtl_create();

    assert(rtl1 != nullptr);
    assert(rtl2 != nullptr);

    // 1. VERSION
    assert(vf_rtl_read(rtl1, VF_REG_VERSION) == VF_HW_VERSION);

    // 2. Initial SCRATCH
    assert(vf_rtl_read(rtl1, VF_REG_SCRATCH) == 0);

    // 3. Write and read
    vf_rtl_write(rtl1, VF_REG_SCRATCH, 0x12345678);
    assert(vf_rtl_read(rtl1, VF_REG_SCRATCH) == 0x12345678);

    // 4. Independent device instances
    assert(vf_rtl_read(rtl2, VF_REG_SCRATCH) == 0);

    vf_rtl_write(rtl2, VF_REG_SCRATCH, 0xAABBCCDD);
    assert(vf_rtl_read(rtl2, VF_REG_SCRATCH) == 0xAABBCCDD);

    assert(vf_rtl_read(rtl1, VF_REG_SCRATCH) == 0x12345678);

    // 5. Reset first instance only
    vf_rtl_reset(rtl1);

    assert(vf_rtl_read(rtl1, VF_REG_SCRATCH) == 0);
    assert(vf_rtl_read(rtl2, VF_REG_SCRATCH) == 0xAABBCCDD);

    // 6. VERSION remains read-only
    vf_rtl_write(rtl1, VF_REG_VERSION, 0xFFFFFFFF);
    assert(vf_rtl_read(rtl1, VF_REG_VERSION) == VF_HW_VERSION);

    // 7. Subsequent write still works
    vf_rtl_write(rtl1, VF_REG_SCRATCH, 0xDEADBEEF);
    assert(vf_rtl_read(rtl1, VF_REG_SCRATCH) == 0xDEADBEEF);

    vf_rtl_destroy(rtl1);
    vf_rtl_destroy(rtl2);

    std::puts("PASS: RTL bridge");
    return 0;
}
