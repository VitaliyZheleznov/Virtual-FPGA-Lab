// Queue initialization through the RTL model, register by register, using
// the same sequences as driver/vf_pcie_dma.c (vf_hw_enable / vf_hw_quiesce).
// Every MMIO access is traced so the behaviour of the RTL can be followed.
//
// Scenarios:
//   1. probe on a freshly reset device              -> must come up READY
//   2. probe again while the device is still enabled
//      (rebind without a successful quiesce)        -> documents RTL reply
//   3. driver quiesce, then probe again             -> must come up READY
//   4. misaligned / zero ring addresses             -> ERR_CONFIG, not enabled
#include "vf_pcie_hw.h"
#include "vf_rtl_bridge.h"

#include <cinttypes>
#include <cstdint>
#include <cstdio>

namespace {

VfRtl *g_rtl;
unsigned g_failures;

// queue_manager error codes reported in ERROR_INFO (rtl/vf_queue_manager.sv)
// and the controller code for a rejected CONTROL write (rtl/vf_regs.sv).
const char *error_info_name(uint32_t v)
{
    switch (v) {
    case 0: return "NONE";
    case 1: return "DOORBELL";
    case 2: return "BUSY (queue) / CONTROL rejected (global)";
    case 3: return "CONFIG";
    case 4: return "DISABLED";
    default: return "?";
    }
}

const char *reg_name(uint32_t off)
{
    switch (off) {
    case VF_REG_VERSION: return "VERSION";
    case VF_REG_CAPABILITIES: return "CAPABILITIES";
    case VF_REG_CONTROL: return "CONTROL";
    case VF_REG_STATUS: return "STATUS";
    case VF_REG_ERROR_STATUS: return "ERROR_STATUS";
    case VF_REG_ERROR_INFO: return "ERROR_INFO";
    case VF_REG_SCRATCH: return "SCRATCH";
    }
    if (off >= VF_QUEUE_REG_BASE &&
        off < VF_QUEUE_REG_BASE + VF_NUM_QUEUES * VF_QUEUE_REG_STRIDE) {
        static char buf[32];
        const unsigned q = (off - VF_QUEUE_REG_BASE) / VF_QUEUE_REG_STRIDE;
        const char *r = "?";
        switch ((off - VF_QUEUE_REG_BASE) % VF_QUEUE_REG_STRIDE) {
        case VF_Q_SQ_BASE_LO: r = "SQ_BASE_LO"; break;
        case VF_Q_SQ_BASE_HI: r = "SQ_BASE_HI"; break;
        case VF_Q_SQ_SIZE: r = "SQ_SIZE"; break;
        case VF_Q_SQ_HEAD: r = "SQ_HEAD"; break;
        case VF_Q_SQ_TAIL: r = "SQ_TAIL"; break;
        case VF_Q_CQ_BASE_LO: r = "CQ_BASE_LO"; break;
        case VF_Q_CQ_BASE_HI: r = "CQ_BASE_HI"; break;
        case VF_Q_CQ_SIZE: r = "CQ_SIZE"; break;
        case VF_Q_CQ_HEAD: r = "CQ_HEAD"; break;
        case VF_Q_CQ_TAIL: r = "CQ_TAIL"; break;
        case VF_Q_CONTROL: r = "CONTROL"; break;
        case VF_Q_STATUS: r = "STATUS"; break;
        }
        std::snprintf(buf, sizeof(buf), "Q%u.%s", q, r);
        return buf;
    }
    return "?";
}

uint32_t rd(uint32_t off)
{
    const uint32_t v = vf_rtl_read(g_rtl, off);
    std::printf("    R %-14s [0x%03x] -> 0x%08x\n", reg_name(off), off, v);
    return v;
}

void wr(uint32_t off, uint32_t v)
{
    std::printf("    W %-14s [0x%03x] <- 0x%08x\n", reg_name(off), off, v);
    vf_rtl_write(g_rtl, off, v);
}

void check(bool ok, const char *what)
{
    std::printf("  %s %s\n", ok ? "ok  " : "FAIL", what);
    if (!ok)
        ++g_failures;
}

void dump_state(const char *title)
{
    std::printf("  -- state: %s\n", title);
    const uint32_t status = vf_rtl_read(g_rtl, VF_REG_STATUS);
    const uint32_t err = vf_rtl_read(g_rtl, VF_REG_ERROR_STATUS);
    const uint32_t info = vf_rtl_read(g_rtl, VF_REG_ERROR_INFO);
    std::printf("     CONTROL=0x%x STATUS=0x%x (ready=%u fatal=%u) "
                "ERROR_STATUS=0x%x ERROR_INFO=%u (%s)\n",
                vf_rtl_read(g_rtl, VF_REG_CONTROL), status,
                !!(status & VF_STATUS_READY), !!(status & VF_STATUS_FATAL),
                err, info, error_info_name(info));
    for (unsigned q = 0; q < VF_NUM_QUEUES; ++q) {
        const uint32_t qs = vf_rtl_read(g_rtl, VF_QUEUE_REG(q, VF_Q_STATUS));
        const uint64_t sq =
            (uint64_t)vf_rtl_read(g_rtl, VF_QUEUE_REG(q, VF_Q_SQ_BASE_HI)) << 32 |
            vf_rtl_read(g_rtl, VF_QUEUE_REG(q, VF_Q_SQ_BASE_LO));
        const uint64_t cq =
            (uint64_t)vf_rtl_read(g_rtl, VF_QUEUE_REG(q, VF_Q_CQ_BASE_HI)) << 32 |
            vf_rtl_read(g_rtl, VF_QUEUE_REG(q, VF_Q_CQ_BASE_LO));
        std::printf("     Q%u: STATUS=0x%x (en=%u sq_pending=%u cq_full=%u phase=%u) "
                    "SQ=0x%016" PRIx64 " CQ=0x%016" PRIx64
                    " sq h/t=%u/%u cq h/t=%u/%u\n",
                    q, qs, !!(qs & VF_Q_STATUS_ENABLED),
                    !!(qs & VF_Q_STATUS_SQ_PENDING), !!(qs & VF_Q_STATUS_CQ_FULL),
                    !!(qs & VF_Q_STATUS_CQ_PHASE), sq, cq,
                    vf_rtl_read(g_rtl, VF_QUEUE_REG(q, VF_Q_SQ_HEAD)),
                    vf_rtl_read(g_rtl, VF_QUEUE_REG(q, VF_Q_SQ_TAIL)),
                    vf_rtl_read(g_rtl, VF_QUEUE_REG(q, VF_Q_CQ_HEAD)),
                    vf_rtl_read(g_rtl, VF_QUEUE_REG(q, VF_Q_CQ_TAIL)));
    }
}

// Ring addresses as dma_alloc_coherent() would return them: page aligned.
uint64_t sq_dma(unsigned q) { return 0x0000000123400000ULL + q * 0x10000; }
uint64_t cq_dma(unsigned q) { return 0x0000000123480000ULL + q * 0x10000; }

// Mirror of vf_hw_enable() in driver/vf_pcie_dma.c. Returns 0 or the errno
// the driver would return, and stops at the same place the driver does.
int driver_hw_enable()
{
    std::printf("  [vf_hw_enable]\n");
    if (rd(VF_REG_VERSION) != VF_HW_VERSION) {
        std::printf("  driver: VERSION mismatch -> -ENODEV\n");
        return -19;
    }
    wr(VF_REG_CONTROL, VF_CTRL_RESET);
    if (rd(VF_REG_ERROR_STATUS)) {
        std::printf("  driver: ERROR_STATUS != 0 after RESET -> -EIO\n");
        return -5;
    }
    for (unsigned q = 0; q < VF_NUM_QUEUES; ++q) {
        wr(VF_QUEUE_REG(q, VF_Q_SQ_BASE_LO), (uint32_t)sq_dma(q));
        wr(VF_QUEUE_REG(q, VF_Q_SQ_BASE_HI), (uint32_t)(sq_dma(q) >> 32));
        wr(VF_QUEUE_REG(q, VF_Q_CQ_BASE_LO), (uint32_t)cq_dma(q));
        wr(VF_QUEUE_REG(q, VF_Q_CQ_BASE_HI), (uint32_t)(cq_dma(q) >> 32));
        wr(VF_QUEUE_REG(q, VF_Q_CONTROL), VF_Q_CTRL_ENABLE);
        const uint32_t status = rd(VF_QUEUE_REG(q, VF_Q_STATUS));
        if (!(status & VF_Q_STATUS_ENABLED)) {
            std::printf("  driver: queue %u enable failed -> -EIO\n", q);
            return -5;
        }
    }
    wr(VF_REG_CONTROL, VF_CTRL_ENABLE);
    if (!(rd(VF_REG_STATUS) & VF_STATUS_READY)) {
        std::printf("  driver: STATUS.READY not set -> -EIO\n");
        return -5;
    }
    return 0;
}

// Mirror of vf_hw_quiesce(): the RTL is synchronous here, so each poll of
// readl_poll_timeout() collapses into a single read.
int driver_hw_quiesce()
{
    std::printf("  [vf_hw_quiesce]\n");
    wr(VF_REG_CONTROL, 0);
    if (rd(VF_REG_CONTROL) & VF_CTRL_ENABLE) {
        std::printf("  driver: CONTROL.ENABLE did not clear -> -ETIMEDOUT\n");
        return -110;
    }
    wr(VF_REG_CONTROL, VF_CTRL_RESET);
    if (rd(VF_QUEUE_REG(0, VF_Q_STATUS)) & VF_Q_STATUS_ENABLED) {
        std::printf("  driver: Q0 still enabled -> -ETIMEDOUT\n");
        return -110;
    }
    return 0;
}

void expect_ready(const char *when)
{
    std::printf("  -- checks: %s\n", when);
    check(vf_rtl_read(g_rtl, VF_REG_STATUS) & VF_STATUS_READY, "STATUS.READY");
    check(vf_rtl_read(g_rtl, VF_REG_ERROR_STATUS) == 0, "ERROR_STATUS == 0");
    for (unsigned q = 0; q < VF_NUM_QUEUES; ++q) {
        char what[96];
        const uint32_t qs = vf_rtl_read(g_rtl, VF_QUEUE_REG(q, VF_Q_STATUS));
        std::snprintf(what, sizeof(what), "Q%u enabled, phase=1, rings empty", q);
        check((qs & VF_Q_STATUS_ENABLED) && (qs & VF_Q_STATUS_CQ_PHASE) &&
                  !(qs & VF_Q_STATUS_SQ_PENDING) &&
                  vf_rtl_read(g_rtl, VF_QUEUE_REG(q, VF_Q_SQ_HEAD)) == 0 &&
                  vf_rtl_read(g_rtl, VF_QUEUE_REG(q, VF_Q_CQ_TAIL)) == 0,
              what);
        std::snprintf(what, sizeof(what), "Q%u SQ/CQ base read back", q);
        const uint64_t sq =
            (uint64_t)vf_rtl_read(g_rtl, VF_QUEUE_REG(q, VF_Q_SQ_BASE_HI)) << 32 |
            vf_rtl_read(g_rtl, VF_QUEUE_REG(q, VF_Q_SQ_BASE_LO));
        const uint64_t cq =
            (uint64_t)vf_rtl_read(g_rtl, VF_QUEUE_REG(q, VF_Q_CQ_BASE_HI)) << 32 |
            vf_rtl_read(g_rtl, VF_QUEUE_REG(q, VF_Q_CQ_BASE_LO));
        check(sq == sq_dma(q) && cq == cq_dma(q), what);
        std::snprintf(what, sizeof(what), "Q%u SQ_SIZE/CQ_SIZE == %u", q,
                      VF_QUEUE_DEPTH);
        check(vf_rtl_read(g_rtl, VF_QUEUE_REG(q, VF_Q_SQ_SIZE)) == VF_QUEUE_DEPTH &&
                  vf_rtl_read(g_rtl, VF_QUEUE_REG(q, VF_Q_CQ_SIZE)) == VF_QUEUE_DEPTH,
              what);
    }
}

void scenario_fresh_probe()
{
    std::printf("\n== 1. probe on a freshly reset device\n");
    dump_state("after power-on reset");
    check(rd(VF_REG_CAPABILITIES) == VF_CAPABILITIES_VALUE,
          "CAPABILITIES matches vf_pcie_hw.h");
    const int ret = driver_hw_enable();
    check(ret == 0, "vf_hw_enable() == 0");
    dump_state("after vf_hw_enable");
    expect_ready("device after probe");
}

void scenario_probe_while_enabled()
{
    std::printf("\n== 2. probe again while the device is still enabled\n");
    std::printf("  (rebind after a remove whose quiesce did not run or failed)\n");
    const int ret = driver_hw_enable();
    dump_state("after second vf_hw_enable");
    std::printf("  -- checks: RTL contract for RESET while enabled\n");
    check(ret == -5, "driver sequence fails with -EIO (RESET rejected)");
    check(vf_rtl_read(g_rtl, VF_REG_ERROR_STATUS) & 1,
          "ERROR_STATUS[0] set by rejected RESET");
    check(vf_rtl_read(g_rtl, VF_REG_ERROR_INFO) == 2,
          "ERROR_INFO == 2 (CONTROL write rejected)");
    check(vf_rtl_read(g_rtl, VF_REG_STATUS) & VF_STATUS_READY,
          "device stays enabled (RESET had no effect)");
}

void scenario_quiesce_then_probe()
{
    std::printf("\n== 3. driver quiesce, then probe again\n");
    const int q = driver_hw_quiesce();
    check(q == 0, "vf_hw_quiesce() == 0");
    dump_state("after vf_hw_quiesce");
    std::printf("  -- checks: device after quiesce\n");
    check(!(vf_rtl_read(g_rtl, VF_REG_STATUS) & VF_STATUS_READY), "not READY");
    check(vf_rtl_read(g_rtl, VF_REG_ERROR_STATUS) == 0,
          "ERROR_STATUS cleared by RESET");
    for (unsigned i = 0; i < VF_NUM_QUEUES; ++i) {
        char what[48];
        std::snprintf(what, sizeof(what), "Q%u disabled", i);
        check(!(vf_rtl_read(g_rtl, VF_QUEUE_REG(i, VF_Q_STATUS)) &
                VF_Q_STATUS_ENABLED),
              what);
    }
    const int ret = driver_hw_enable();
    check(ret == 0, "vf_hw_enable() == 0 after quiesce");
    expect_ready("device after re-probe");
}

void try_enable_q0(uint64_t sq, uint64_t cq, const char *label)
{
    std::printf("  [%s: SQ=0x%" PRIx64 " CQ=0x%" PRIx64 "]\n", label, sq, cq);
    wr(VF_QUEUE_REG(0, VF_Q_SQ_BASE_LO), (uint32_t)sq);
    wr(VF_QUEUE_REG(0, VF_Q_SQ_BASE_HI), (uint32_t)(sq >> 32));
    wr(VF_QUEUE_REG(0, VF_Q_CQ_BASE_LO), (uint32_t)cq);
    wr(VF_QUEUE_REG(0, VF_Q_CQ_BASE_HI), (uint32_t)(cq >> 32));
    wr(VF_QUEUE_REG(0, VF_Q_CONTROL), VF_Q_CTRL_ENABLE);
    const uint32_t qs = rd(VF_QUEUE_REG(0, VF_Q_STATUS));
    const uint32_t info = rd(VF_REG_ERROR_INFO);
    char what[96];
    std::snprintf(what, sizeof(what), "%s: Q0 not enabled, ERROR_INFO=CONFIG(3)",
                  label);
    check(!(qs & VF_Q_STATUS_ENABLED) && info == 3, what);
}

void scenario_bad_addresses()
{
    std::printf("\n== 4. queue enable with invalid ring addresses\n");
    vf_rtl_reset(g_rtl);
    try_enable_q0(0, cq_dma(0), "SQ base zero");
    try_enable_q0(sq_dma(0) + 0x10, cq_dma(0), "SQ base not 32-byte aligned");
    try_enable_q0(sq_dma(0), cq_dma(0) + 0x8, "CQ base not 16-byte aligned");
    std::printf("  [valid addresses after the failures]\n");
    wr(VF_QUEUE_REG(0, VF_Q_SQ_BASE_LO), (uint32_t)sq_dma(0));
    wr(VF_QUEUE_REG(0, VF_Q_CQ_BASE_LO), (uint32_t)cq_dma(0));
    wr(VF_QUEUE_REG(0, VF_Q_CONTROL), VF_Q_CTRL_ENABLE);
    check(rd(VF_QUEUE_REG(0, VF_Q_STATUS)) & VF_Q_STATUS_ENABLED,
          "Q0 enables once addresses are valid");
}

} // namespace

int main()
{
    g_rtl = vf_rtl_create();
    if (!g_rtl) {
        std::puts("FAIL: vf_rtl_create");
        return 1;
    }

    scenario_fresh_probe();
    scenario_probe_while_enabled();
    scenario_quiesce_then_probe();
    scenario_bad_addresses();

    vf_rtl_destroy(g_rtl);

    if (g_failures) {
        std::printf("\nFAIL: queue init, %u check(s) failed\n", g_failures);
        return 1;
    }
    std::puts("\nPASS: queue init");
    return 0;
}
