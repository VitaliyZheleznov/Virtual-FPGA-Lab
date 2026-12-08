#include "vf_rtl_bridge.h"

#include <cassert>
#include <cstdint>
#include <cstdio>

struct FakeMemory {
    uint64_t base = 0x1000;
    uint32_t expected_index = 0;
    bool fail_read = false;
};

static void store32(uint8_t *p, uint32_t v)
{
    for (int i = 0; i < 4; ++i)
        p[i] = uint8_t(v >> (8 * i));
}

static void store64(uint8_t *p, uint64_t v)
{
    store32(p, uint32_t(v));
    store32(p + 4, uint32_t(v >> 32));
}

static int fake_dma_read(
    void *opaque, uint64_t addr, uint8_t out[32])
{
    auto *mem = static_cast<FakeMemory *>(opaque);

    if (mem->fail_read)
        return -1;

    const uint64_t expected =
        mem->base + mem->expected_index * 32;

    if (addr != expected)
        return -1;

    for (int i = 0; i < 32; ++i)
        out[i] = 0;

    store64(out + 0, 0x2000 + mem->expected_index * 64);
    store32(out + 8, 32);   // device_offset
    store32(out + 12, 64);  // length
    store32(out + 16, mem->expected_index & 1); // flags
    store32(out + 20, 0);   // PENDING
    store32(out + 24, mem->expected_index + 1);

    return 0;
}

int main()
{
    VfRtl *rtl = vf_rtl_create();
    assert(rtl);

    // Existing MMIO API still works.
    assert(vf_rtl_read(rtl, 0x00) == 0x00010000);

    vf_rtl_write(rtl, 0x04, 0x12345678);
    assert(vf_rtl_read(rtl, 0x04) == 0x12345678);

    FakeMemory mem;
    VfRtlDmaOp op{};

    // Ten sequential descriptors, including ring wrap-around.
    for (uint32_t i = 0; i < 10; ++i) {
        const uint32_t index = i & 7;
        const uint32_t tail = (index + 1) & 7;

        mem.expected_index = index;

        int ret = vf_rtl_dma_next(
            rtl, mem.base, tail,
            fake_dma_read, &mem, &op);

        assert(ret == 1);
        assert(op.host_addr == 0x2000 + index * 64);
        assert(op.device_offset == 32);
        assert(op.length == 64);
        assert(op.direction == (index & 1));
        assert(op.request_id == index + 1);

        // Premature second request must be rejected.
        assert(vf_rtl_dma_next(
            rtl, mem.base, tail,
            fake_dma_read, &mem, &op) < 0);

        // The index has not advanced yet.
        assert(vf_rtl_dma_index(rtl) == index);

        assert(vf_rtl_dma_complete(rtl, false) == 0);

        // QEMU would write DESC_DONE here.
        assert(vf_rtl_dma_commit(rtl) == 0);

        assert(vf_rtl_dma_index(rtl) == tail);
    }

    std::puts("PASS: 10 DMA operations and wrap-around");

    // DMA RESET must not reset VERSION/SCRATCH.
    vf_rtl_dma_reset(rtl);

    assert(vf_rtl_dma_index(rtl) == 0);
    assert(vf_rtl_read(rtl, 0x04) == 0x12345678);

    // Descriptor memory read failure.
    mem.expected_index = 0;
    mem.fail_read = true;

    int ret = vf_rtl_dma_next(
        rtl, mem.base, 1,
        fake_dma_read, &mem, &op);

    assert(ret < 0);
    assert(vf_rtl_dma_has_error(rtl));

    vf_rtl_dma_reset(rtl);
    assert(!vf_rtl_dma_has_error(rtl));

    std::puts("PASS: descriptor read error and recovery");

    // Payload DMA failure.
    mem.fail_read = false;

    ret = vf_rtl_dma_next(
        rtl, mem.base, 1,
        fake_dma_read, &mem, &op);

    assert(ret == 1);
    assert(vf_rtl_dma_complete(rtl, true) < 0);
    assert(vf_rtl_dma_has_error(rtl));

    vf_rtl_dma_reset(rtl);

    std::puts("PASS: payload error and recovery");

    vf_rtl_destroy(rtl);

    std::puts("PASS: RTL DMA bridge integration");
    return 0;
}
