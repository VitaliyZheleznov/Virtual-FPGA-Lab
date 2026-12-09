#include "vf_rtl_bridge.h"
#include "Vvf_rtl_top.h"
#include "verilated.h"

#include <cerrno>
#include <cstdint>
#include <memory>
#include <new>

struct VfRtl {
    std::unique_ptr<VerilatedContext> context;
    std::unique_ptr<Vvf_rtl_top> dut;
};

static void tick(VfRtl *rtl)
{
    auto &dut = *rtl->dut;
    dut.clk = 0;
    dut.eval();
    rtl->context->timeInc(1);
    dut.clk = 1;
    dut.eval();
    rtl->context->timeInc(1);
    dut.clk = 0;
    dut.eval();
    rtl->context->timeInc(1);
}

static void pack32(uint32_t *words, const uint8_t *bytes, unsigned count)
{
    for (unsigned i = 0; i < count; ++i) {
        words[i] = uint32_t(bytes[i * 4]) |
                   (uint32_t(bytes[i * 4 + 1]) << 8) |
                   (uint32_t(bytes[i * 4 + 2]) << 16) |
                   (uint32_t(bytes[i * 4 + 3]) << 24);
    }
}

static void unpack32(uint8_t *bytes, const uint32_t *words, unsigned count)
{
    for (unsigned i = 0; i < count; ++i)
        for (unsigned b = 0; b < 4; ++b)
            bytes[i * 4 + b] = uint8_t(words[i] >> (8 * b));
}

extern "C" VfRtl *vf_rtl_create(void)
{
    auto *rtl = new (std::nothrow) VfRtl;
    if (!rtl) return nullptr;
    try {
        rtl->context = std::make_unique<VerilatedContext>();
        rtl->dut = std::make_unique<Vvf_rtl_top>(rtl->context.get(), "vf_rtl_top");
    } catch (...) {
        delete rtl;
        return nullptr;
    }
    auto &d = *rtl->dut;
    d.clk = 0; d.rst_n = 1;
    d.reg_req = 0; d.reg_wr = 0; d.reg_addr = 0; d.reg_wdata = 0;
    d.sq_req_ready = 0; d.sq_rsp_valid = 0; d.sq_rsp_error = 0;
    d.op_ready = 0; d.op_rsp_valid = 0; d.op_rsp_error = 0;
    d.cq_req_ready = 0; d.cq_rsp_valid = 0; d.cq_rsp_error = 0;
    for (int i = 0; i < 8; ++i) d.sq_rsp_data[i] = 0;
    vf_rtl_reset(rtl);
    return rtl;
}

extern "C" void vf_rtl_destroy(VfRtl *rtl)
{
    if (rtl) {
        rtl->dut->final();
        delete rtl;
    }
}

extern "C" void vf_rtl_reset(VfRtl *rtl)
{
    if (!rtl) return;
    auto &d = *rtl->dut;
    d.reg_req = 0; d.reg_wr = 0;
    d.sq_req_ready = 0; d.sq_rsp_valid = 0; d.sq_rsp_error = 0;
    d.op_ready = 0; d.op_rsp_valid = 0; d.op_rsp_error = 0;
    d.cq_req_ready = 0; d.cq_rsp_valid = 0; d.cq_rsp_error = 0;
    d.rst_n = 0;
    tick(rtl);
    d.rst_n = 1;
    d.eval();
}

extern "C" uint32_t vf_rtl_read(VfRtl *rtl, uint32_t offset)
{
    if (!rtl) return 0;
    auto &d = *rtl->dut;
    d.reg_addr = offset & 0xfff;
    d.reg_wr = 0;
    d.reg_req = 1;
    d.eval();
    uint32_t result = d.reg_rdata;
    d.reg_req = 0;
    d.eval();
    return result;
}

extern "C" void vf_rtl_write(VfRtl *rtl, uint32_t offset, uint32_t value)
{
    if (!rtl) return;
    auto &d = *rtl->dut;
    d.reg_addr = offset & 0xfff;
    d.reg_wdata = value;
    d.reg_wr = 1; d.reg_req = 1;
    tick(rtl);
    d.reg_wr = 0; d.reg_req = 0;
    d.eval();
}

extern "C" bool vf_rtl_busy(VfRtl *rtl)
{
    if (!rtl) return false;
    rtl->dut->eval();
    return rtl->dut->busy;
}

extern "C" bool vf_rtl_has_fatal(VfRtl *rtl)
{
    if (!rtl) return true;
    rtl->dut->eval();
    return rtl->dut->fatal;
}

extern "C" int vf_rtl_poll(VfRtl *rtl, const VfDmaBackend *backend,
                            void *opaque, unsigned budget)
{
    if (!rtl || !backend || !backend->transfer || !backend->notify || !budget)
        return -EINVAL;
    auto &d = *rtl->dut;
    int published = 0;
    for (unsigned i = 0; i < budget; ++i) {
        d.eval();
        if (d.fatal) return -EIO;
        VfDmaRequest req{};
        if (d.sq_req_valid) {
            req.type = VF_DMA_SQ_READ;
            req.queue_id = d.engine_qid;
            req.host_addr = d.sq_req_addr;
            req.length = 32;
            d.sq_req_ready = 1;
            tick(rtl);
            d.sq_req_ready = 0;
            int rc = backend->transfer(opaque, &req);
            if (!rc) pack32(d.sq_rsp_data.data(), req.data, 8);
            d.sq_rsp_error = rc != 0;
            d.sq_rsp_valid = 1;
            tick(rtl);
            d.sq_rsp_valid = 0; d.sq_rsp_error = 0;
        } else if (d.op_valid) {
            req.type = d.op_direction ? VF_DMA_PAYLOAD_FROM_DEVICE
                                      : VF_DMA_PAYLOAD_TO_DEVICE;
            req.queue_id = d.engine_qid;
            req.host_addr = d.op_host_addr;
            req.device_offset = d.op_device_offset;
            req.length = d.op_length;
            d.op_ready = 1;
            tick(rtl);
            d.op_ready = 0;
            int rc = backend->transfer(opaque, &req);
            d.op_rsp_error = rc != 0;
            d.op_rsp_valid = 1;
            tick(rtl);
            d.op_rsp_valid = 0; d.op_rsp_error = 0;
        } else if (d.cq_req_valid) {
            req.type = VF_DMA_CQ_WRITE;
            req.queue_id = d.engine_qid;
            req.host_addr = d.cq_req_addr;
            req.length = 16;
            unpack32(req.data, d.cq_req_data.data(), 4);
            d.cq_req_ready = 1;
            tick(rtl);
            d.cq_req_ready = 0;
            int rc = backend->transfer(opaque, &req);
            const unsigned vector = req.queue_id;
            d.cq_rsp_error = rc != 0;
            d.cq_rsp_valid = 1;
            d.eval();

            const bool committed = d.irq_valid && !rc;
            tick(rtl);
            d.cq_rsp_valid = 0; d.cq_rsp_error = 0;
            if (committed) {
                ++published;
                backend->notify(opaque, vector);
            }
        } else {
            tick(rtl);
        }
    }
    return vf_rtl_has_fatal(rtl) ? -EIO : published;
}
