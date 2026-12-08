#include "vf_rtl_bridge.h"

#include "Vvf_rtl_top.h"
#include "verilated.h"

#include <cerrno>
#include <cstdint>
#include <memory>
#include <new>

namespace {

constexpr uint32_t kAddrMask = 0xFFF;
constexpr int kMaxCycles = 16;

enum class BridgeStage {
    Idle,
    Payload,
    Commit,
    Fault
};

void pack_le32(uint32_t &word, const uint8_t *src)
{
    word = uint32_t(src[0])
         | (uint32_t(src[1]) << 8)
         | (uint32_t(src[2]) << 16)
         | (uint32_t(src[3]) << 24);
}

} // namespace

struct VfRtl {
    std::unique_ptr<VerilatedContext> context;
    std::unique_ptr<Vvf_rtl_top> dut;
    BridgeStage stage = BridgeStage::Idle;
};

static void tick(VfRtl *rtl)
{
    auto *dut = rtl->dut.get();

    dut->clk = 0;
    dut->eval();
    rtl->context->timeInc(1);

    dut->clk = 1;
    dut->eval();
    rtl->context->timeInc(1);

    dut->clk = 0;
    dut->eval();
    rtl->context->timeInc(1);
}

extern "C" VfRtl *vf_rtl_create(void)
{
    auto *rtl = new (std::nothrow) VfRtl;
    if (!rtl)
        return nullptr;

    try {
        rtl->context = std::make_unique<VerilatedContext>();
        rtl->dut = std::make_unique<Vvf_rtl_top>(
            rtl->context.get(), "vf_rtl_top");
    } catch (...) {
        delete rtl;
        return nullptr;
    }

    auto *dut = rtl->dut.get();

    dut->clk = 0;
    dut->rst_n = 1;
    dut->dma_rst_n = 1;

    dut->reg_req = 0;
    dut->reg_wr = 0;
    dut->reg_addr = 0;
    dut->reg_wdata = 0;

    dut->ring_base = 0;
    dut->ring_tail = 0;

    dut->req_ready = 0;
    dut->rsp_valid = 0;
    dut->rsp_error = 0;

    dut->op_ready = 0;
    dut->op_rsp_valid = 0;
    dut->op_rsp_error = 0;
    dut->done_ready = 0;

    for (int i = 0; i < 8; ++i)
        dut->rsp_data[i] = 0;

    dut->eval();

    vf_rtl_reset(rtl);
    vf_rtl_dma_reset(rtl);

    return rtl;
}

extern "C" void vf_rtl_destroy(VfRtl *rtl)
{
    if (!rtl)
        return;

    rtl->dut->final();
    delete rtl;
}

/* Reset MMIO registers only. */
extern "C" void vf_rtl_reset(VfRtl *rtl)
{
    if (!rtl)
        return;

    auto *dut = rtl->dut.get();

    dut->reg_req = 0;
    dut->reg_wr = 0;
    dut->rst_n = 0;

    tick(rtl);

    dut->rst_n = 1;
    dut->eval();
}

extern "C" uint32_t vf_rtl_read(
    VfRtl *rtl, uint32_t addr)
{
    if (!rtl)
        return 0;

    auto *dut = rtl->dut.get();

    dut->reg_req = 1;
    dut->reg_wr = 0;
    dut->reg_addr = addr & kAddrMask;
    dut->eval();

    uint32_t value = dut->reg_rdata;

    dut->reg_req = 0;
    dut->eval();

    return value;
}

extern "C" void vf_rtl_write(
    VfRtl *rtl, uint32_t addr, uint32_t value)
{
    if (!rtl)
        return;

    auto *dut = rtl->dut.get();

    dut->reg_req = 1;
    dut->reg_wr = 1;
    dut->reg_addr = addr & kAddrMask;
    dut->reg_wdata = value;

    tick(rtl);

    dut->reg_req = 0;
    dut->reg_wr = 0;
    dut->eval();
}

/*
 * Must be called only after DMA has been quiesced.
 * Resetting an in-flight operation is unsafe.
 */
extern "C" void vf_rtl_dma_reset(VfRtl *rtl)
{
    if (!rtl)
        return;

    auto *dut = rtl->dut.get();

    dut->ring_base = 0;
    dut->ring_tail = 0;

    dut->req_ready = 0;
    dut->rsp_valid = 0;
    dut->rsp_error = 0;

    dut->op_ready = 0;
    dut->op_rsp_valid = 0;
    dut->op_rsp_error = 0;
    dut->done_ready = 0;

    dut->dma_rst_n = 0;
    tick(rtl);

    dut->dma_rst_n = 1;
    dut->eval();

    rtl->stage = BridgeStage::Idle;
}

extern "C" uint32_t vf_rtl_dma_index(VfRtl *rtl)
{
    if (!rtl)
        return 0;

    rtl->dut->eval();
    return rtl->dut->fetch_index;
}

extern "C" int vf_rtl_dma_has_error(VfRtl *rtl)
{
    if (!rtl)
        return 1;

    rtl->dut->eval();
    return rtl->dut->dma_error ? 1 : 0;
}

extern "C" int vf_rtl_dma_next(
    VfRtl *rtl,
    uint64_t ring_base,
    uint32_t ring_tail,
    vf_rtl_dma_read_fn read_fn,
    void *opaque,
    VfRtlDmaOp *op)
{
    if (!rtl || !read_fn || !op || ring_tail >= 8)
        return -EINVAL;

    if (rtl->stage != BridgeStage::Idle)
        return -EBUSY;

    auto *dut = rtl->dut.get();

    dut->eval();

    if (dut->dma_error) {
        rtl->stage = BridgeStage::Fault;
        return -EIO;
    }

    if (dut->fetch_index == ring_tail)
        return 0;

    dut->ring_base = ring_base;
    dut->ring_tail = ring_tail;
    dut->eval();

    // IDLE -> REQUEST
    for (int i = 0; i < kMaxCycles && !dut->req_valid; ++i)
        tick(rtl);

    if (!dut->req_valid) {
        rtl->stage = BridgeStage::Fault;
        return -ETIMEDOUT;
    }

    const uint64_t descriptor_addr = dut->req_addr;

    // RTL request accepted: REQUEST -> WAIT.
    dut->req_ready = 1;
    tick(rtl);
    dut->req_ready = 0;

    // QEMU callback reads guest memory.
    uint8_t raw[32] = {};
    const int read_result =
        read_fn(opaque, descriptor_addr, raw);

    if (read_result == 0) {
        for (int i = 0; i < 8; ++i)
            pack_le32(dut->rsp_data[i], raw + i * 4);
    }

    // Deliver response, including an error response.
    dut->rsp_error = read_result != 0;
    dut->rsp_valid = 1;

    tick(rtl);

    dut->rsp_valid = 0;
    dut->rsp_error = 0;
    dut->eval();

    if (read_result != 0 || dut->dma_error) {
        rtl->stage = BridgeStage::Fault;
        return -EIO;
    }

    // Fetch PRESENT -> Execute REQUEST.
    for (int i = 0; i < kMaxCycles; ++i) {
        if (dut->op_valid)
            break;

        if (dut->dma_error) {
            rtl->stage = BridgeStage::Fault;
            return -EINVAL;
        }

        tick(rtl);
    }

    if (!dut->op_valid) {
        rtl->stage = BridgeStage::Fault;
        return -ETIMEDOUT;
    }

    op->host_addr = dut->op_host_addr;
    op->device_offset = dut->op_device_offset;
    op->length = dut->op_length;
    op->direction = dut->op_direction;
    op->request_id = dut->op_request_id;

    // QEMU accepts payload request: REQUEST -> WAIT.
    dut->op_ready = 1;
    tick(rtl);
    dut->op_ready = 0;
    dut->eval();

    rtl->stage = BridgeStage::Payload;
    return 1;
}

extern "C" int vf_rtl_dma_complete(
    VfRtl *rtl, bool error)
{
    if (!rtl)
        return -EINVAL;

    if (rtl->stage != BridgeStage::Payload)
        return -EINVAL;

    auto *dut = rtl->dut.get();

    dut->op_rsp_valid = 1;
    dut->op_rsp_error = error;

    tick(rtl);

    dut->op_rsp_valid = 0;
    dut->op_rsp_error = 0;
    dut->eval();

    if (error || dut->dma_error) {
        rtl->stage = BridgeStage::Fault;
        return -EIO;
    }

    if (!dut->done_valid) {
        rtl->stage = BridgeStage::Fault;
        return -EIO;
    }

    rtl->stage = BridgeStage::Commit;
    return 0;
}

extern "C" int vf_rtl_dma_commit(VfRtl *rtl)
{
    if (!rtl)
        return -EINVAL;

    if (rtl->stage != BridgeStage::Commit)
        return -EINVAL;

    auto *dut = rtl->dut.get();

    dut->eval();

    if (!dut->done_valid)
        return -EIO;

    const uint32_t old_index = dut->fetch_index;

    // QEMU has already written DONE to guest memory.
    dut->done_ready = 1;
    tick(rtl);
    dut->done_ready = 0;
    dut->eval();

    if (dut->fetch_index != ((old_index + 1) & 7)) {
        rtl->stage = BridgeStage::Fault;
        return -EIO;
    }

    rtl->stage = BridgeStage::Idle;
    return 0;
}
