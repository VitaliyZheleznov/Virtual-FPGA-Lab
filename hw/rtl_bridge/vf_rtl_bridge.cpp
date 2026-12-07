#include "vf_rtl_bridge.h"

#include "Vvf_regs.h"
#include "verilated.h"

#include <memory>
#include <new>

// Width of vf_regs.addr in rtl/vf_regs.sv. Verilator assumes unused upper
// bits of narrow inputs are zero, so addresses must be masked before driving.
constexpr uint32_t kRtlAddrMask = (1u << 12) - 1;

struct VfRtl {
    std::unique_ptr<VerilatedContext> context;
    std::unique_ptr<Vvf_regs> dut;
};

static void vf_rtl_tick(VfRtl *rtl)
{
    rtl->dut->clk = 0;
    rtl->dut->eval();
    rtl->context->timeInc(1);

    rtl->dut->clk = 1;
    rtl->dut->eval();
    rtl->context->timeInc(1);

    rtl->dut->clk = 0;
    rtl->dut->eval();
    rtl->context->timeInc(1);
}

extern "C" VfRtl *vf_rtl_create(void)
{
    auto *rtl = new (std::nothrow) VfRtl;
    if (!rtl)
        return nullptr;

    try {
        rtl->context = std::make_unique<VerilatedContext>();
        rtl->dut = std::make_unique<Vvf_regs>(
            rtl->context.get(), "vf_regs"
        );
    } catch (...) {
        delete rtl;
        return nullptr;
    }

    rtl->dut->clk = 0;
    rtl->dut->rst_n = 1;
    rtl->dut->req = 0;
    rtl->dut->wr = 0;
    rtl->dut->addr = 0;
    rtl->dut->wdata = 0;
    rtl->dut->eval();

    vf_rtl_reset(rtl);
    return rtl;
}

extern "C" void vf_rtl_destroy(VfRtl *rtl)
{
    if (!rtl)
        return;

    rtl->dut->final();
    delete rtl;
}

extern "C" void vf_rtl_reset(VfRtl *rtl)
{
    if (!rtl)
        return;

    rtl->dut->req = 0;
    rtl->dut->wr = 0;
    rtl->dut->rst_n = 0;

    vf_rtl_tick(rtl);

    rtl->dut->rst_n = 1;
    rtl->dut->eval();
}

extern "C" uint32_t vf_rtl_read(VfRtl *rtl, uint32_t addr)
{
    if (!rtl)
        return 0;

    rtl->dut->clk = 0;
    rtl->dut->req = 1;
    rtl->dut->wr = 0;
    rtl->dut->addr = addr & kRtlAddrMask;
    rtl->dut->eval();

    const uint32_t value = rtl->dut->rdata;

    rtl->dut->req = 0;
    rtl->dut->eval();

    return value;
}

extern "C" void vf_rtl_write(
    VfRtl *rtl, uint32_t addr, uint32_t value)
{
    if (!rtl)
        return;

    rtl->dut->req = 1;
    rtl->dut->wr = 1;
    rtl->dut->addr = addr & kRtlAddrMask;
    rtl->dut->wdata = value;

    vf_rtl_tick(rtl);

    rtl->dut->req = 0;
    rtl->dut->wr = 0;
    rtl->dut->eval();
}
