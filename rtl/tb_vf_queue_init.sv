// Queue initialization at cycle level, as the driver performs it
// (driver/vf_pcie_dma.c: vf_hw_enable / vf_hw_quiesce).
//
// Bus timing matches the C bridge and therefore QEMU:
//   wr()  - one register write, exactly one clock edge
//   rd()  - combinational read, no clock edge
//   idle  - explicit idle clock cycles
// Consecutive wr() calls are back-to-back writes on adjacent cycles. A rd()
// between them does not add a cycle, just like readl() between writel()s.
//
// Register map mirrors hw/vf_pcie_hw.h (SV cannot include the C header).
module tb_vf_queue_init;

    timeunit 1ns;
    timeprecision 1ps;

    // ---- hw/vf_pcie_hw.h ------------------------------------------------
    localparam logic [31:0] HW_VERSION      = 32'h0004_0000;
    localparam logic [11:0] REG_VERSION     = 12'h000;
    localparam logic [11:0] REG_CONTROL     = 12'h008;
    localparam logic [11:0] REG_STATUS      = 12'h00c;
    localparam logic [11:0] REG_ERROR_STATUS = 12'h010;
    localparam logic [11:0] REG_ERROR_INFO  = 12'h014;
    localparam logic [31:0] CTRL_ENABLE     = 32'h1;
    localparam logic [31:0] CTRL_RESET      = 32'h2;
    localparam logic [31:0] STATUS_READY    = 32'h1;

    localparam logic [11:0] Q_SQ_BASE_LO    = 12'h00;
    localparam logic [11:0] Q_SQ_BASE_HI    = 12'h04;
    localparam logic [11:0] Q_SQ_SIZE       = 12'h08;
    localparam logic [11:0] Q_CQ_BASE_LO    = 12'h20;
    localparam logic [11:0] Q_CQ_BASE_HI    = 12'h24;
    localparam logic [11:0] Q_CQ_SIZE       = 12'h28;
    localparam logic [11:0] Q_CONTROL       = 12'h40;
    localparam logic [11:0] Q_STATUS        = 12'h44;
    localparam logic [31:0] Q_STATUS_ENABLED = 32'h1;
    localparam logic [31:0] Q_STATUS_PHASE  = 32'h8;

    localparam int ERR_CONFIG = 3;           // rtl/vf_queue_manager.sv
    localparam int MAX_SETTLE = 4;           // cycles allowed for side effects

    function automatic logic [11:0] qreg(input int q, input logic [11:0] off);
        return 12'h100 + 12'(q) * 12'h080 + off;
    endfunction

    // Ring addresses as dma_alloc_coherent() returns them: page aligned,
    // above 4 GiB so both halves of the base registers matter.
    function automatic logic [63:0] sq_dma(input int q);
        return 64'h0000_0001_2340_0000 + 64'(q) * 64'h1_0000;
    endfunction
    function automatic logic [63:0] cq_dma(input int q);
        return 64'h0000_0001_2348_0000 + 64'(q) * 64'h1_0000;
    endfunction

    // ---- DUT ------------------------------------------------------------
    logic         clk = 0;
    logic         rst_n = 0;
    logic         reg_req = 0;
    logic         reg_wr = 0;
    logic [11:0]  reg_addr = '0;
    logic [31:0]  reg_wdata = '0;
    logic [31:0]  reg_rdata;
    logic         reg_ready;
    logic         engine_qid, fatal, busy, irq_valid, irq_qid;
    logic         sq_req_valid;
    logic         sq_req_ready = 0;
    logic [63:0]  sq_req_addr;
    logic         sq_rsp_valid = 0;
    logic         sq_rsp_error = 0;
    logic [255:0] sq_rsp_data = '0;
    logic         op_valid;
    logic         op_ready = 0;
    logic [63:0]  op_host_addr;
    logic [31:0]  op_device_offset, op_length;
    logic         op_direction;
    logic         op_rsp_valid = 0;
    logic         op_rsp_error = 0;
    logic         cq_req_valid;
    logic         cq_req_ready = 0;
    logic [63:0]  cq_req_addr;
    logic [127:0] cq_req_data;
    logic         cq_rsp_valid = 0;
    logic         cq_rsp_error = 0;

    vf_rtl_top dut (.*);

    always #5 clk = ~clk;

    // ---- bus ------------------------------------------------------------
    // All tasks start and end on a negative edge.
    task automatic wr(input logic [11:0] addr, input logic [31:0] data);
        reg_req = 1;
        reg_wr = 1;
        reg_addr = addr;
        reg_wdata = data;
        @(negedge clk);            // exactly one posedge samples the write
        reg_req = 0;
        reg_wr = 0;
    endtask

    task automatic rd(input logic [11:0] addr, output logic [31:0] data);
        reg_req = 1;
        reg_wr = 0;
        reg_addr = addr;
        #1 data = reg_rdata;       // combinational, no clock edge
        reg_req = 0;
    endtask

    task automatic idle(input int cycles);
        repeat (cycles) @(negedge clk);
    endtask

    task automatic rd_base(input int q, input logic [11:0] lo,
                           output logic [63:0] value);
        logic [31:0] l, h;
        rd(qreg(q, lo), l);
        rd(qreg(q, lo + 12'h4), h);
        value = {h, l};
    endtask

    // ---- reporting ------------------------------------------------------
    int failures = 0;

    task automatic check(input bit ok, input string what);
        if (ok)
            $display("  ok   %s", what);
        else begin
            $display("  FAIL %s", what);
            failures++;
        end
    endtask

    task automatic hw_reset();
        @(negedge clk);
        rst_n = 0;
        idle(2);
        rst_n = 1;
        idle(1);
    endtask

    // Mirror of vf_hw_enable(). Returns 0 or the errno the driver returns.
    task automatic driver_hw_enable(output int ret);
        logic [31:0] v;
        ret = 0;
        rd(REG_VERSION, v);
        if (v != HW_VERSION) begin ret = -19; return; end
        wr(REG_CONTROL, CTRL_RESET);
        rd(REG_ERROR_STATUS, v);
        if (v != 0) begin ret = -5; return; end
        for (int q = 0; q < 2; ++q) begin
            wr(qreg(q, Q_SQ_BASE_LO), sq_dma(q)[31:0]);
            wr(qreg(q, Q_SQ_BASE_HI), sq_dma(q)[63:32]);
            wr(qreg(q, Q_CQ_BASE_LO), cq_dma(q)[31:0]);
            wr(qreg(q, Q_CQ_BASE_HI), cq_dma(q)[63:32]);
            wr(qreg(q, Q_CONTROL), 32'h1);
            rd(qreg(q, Q_STATUS), v);
            if ((v & Q_STATUS_ENABLED) == 0) begin ret = -5; return; end
        end
        wr(REG_CONTROL, CTRL_ENABLE);
        rd(REG_STATUS, v);
        if ((v & STATUS_READY) == 0) ret = -5;
    endtask

    task automatic expect_queues_configured(input string when);
        logic [63:0] sq, cq;
        logic [31:0] v;
        $display("  -- %s", when);
        rd(REG_STATUS, v);
        check(v[0], "STATUS.READY");
        rd(REG_ERROR_STATUS, v);
        check(v == 0, "ERROR_STATUS == 0");
        for (int q = 0; q < 2; ++q) begin
            rd_base(q, Q_SQ_BASE_LO, sq);
            rd_base(q, Q_CQ_BASE_LO, cq);
            check(sq == sq_dma(q),
                  $sformatf("Q%0d SQ base 0x%016h (expect 0x%016h)", q, sq, sq_dma(q)));
            check(cq == cq_dma(q),
                  $sformatf("Q%0d CQ base 0x%016h (expect 0x%016h)", q, cq, cq_dma(q)));
            rd(qreg(q, Q_STATUS), v);
            check((v & Q_STATUS_ENABLED) != 0 && (v & Q_STATUS_PHASE) != 0,
                  $sformatf("Q%0d enabled, phase=1 (STATUS=0x%0h)", q, v));
        end
    endtask

    // ---- tests ----------------------------------------------------------
    task automatic test_write_right_after_reset();
        logic [31:0] v;
        $display("\n== 1. queue register write on the cycle right after RESET");
        hw_reset();
        wr(REG_CONTROL, CTRL_RESET);
        wr(qreg(0, Q_SQ_BASE_LO), 32'h2340_0000);
        rd(qreg(0, Q_SQ_BASE_LO), v);
        check(v == 32'h2340_0000,
              $sformatf("Q0.SQ_BASE_LO kept: 0x%08h (write must not be lost to controller_clear)", v));
    endtask

    task automatic test_write_after_reset_with_gap();
        logic [31:0] v;
        $display("\n== 2. same write with one idle cycle after RESET (reference)");
        hw_reset();
        wr(REG_CONTROL, CTRL_RESET);
        idle(1);
        wr(qreg(0, Q_SQ_BASE_LO), 32'h2340_0000);
        rd(qreg(0, Q_SQ_BASE_LO), v);
        check(v == 32'h2340_0000, $sformatf("Q0.SQ_BASE_LO kept: 0x%08h", v));
    endtask

    task automatic test_driver_probe();
        int ret;
        $display("\n== 3. driver probe sequence (vf_hw_enable), back-to-back writes");
        hw_reset();
        driver_hw_enable(ret);
        check(ret == 0, $sformatf("vf_hw_enable() == 0 (got %0d)", ret));
        expect_queues_configured("after probe");
    endtask

    task automatic test_quiesce_settles();
        logic [31:0] v;
        int cycles;
        bit settled;
        $display("\n== 4. quiesce: queues disabled within %0d cycles of RESET", MAX_SETTLE);
        // Starts from the state left by test 3 (device enabled).
        wr(REG_CONTROL, 32'h0);
        rd(REG_CONTROL, v);
        check(!v[0], "CONTROL.ENABLE cleared");
        wr(REG_CONTROL, CTRL_RESET);
        settled = 0;
        for (cycles = 0; cycles <= MAX_SETTLE; ++cycles) begin
            logic [31:0] q0, q1;
            rd(qreg(0, Q_STATUS), q0);
            rd(qreg(1, Q_STATUS), q1);
            if ((q0 & Q_STATUS_ENABLED) == 0 && (q1 & Q_STATUS_ENABLED) == 0) begin
                settled = 1;
                break;
            end
            idle(1);
        end
        check(settled, $sformatf("Q0/Q1 disabled after %0d idle cycle(s)", cycles));
        if (settled && cycles > 0)
            $display("       note: not visible without a clock edge; a poll that does"
                     , " not advance the clock (C bridge reads) never sees it");
        rd(REG_ERROR_STATUS, v);
        check(v == 0, "ERROR_STATUS == 0 after RESET");
    endtask

    task automatic test_reprobe_after_quiesce();
        int ret;
        $display("\n== 5. probe again after quiesce, back-to-back writes");
        driver_hw_enable(ret);
        check(ret == 0, $sformatf("vf_hw_enable() == 0 (got %0d)", ret));
        expect_queues_configured("after re-probe");
    endtask

    task automatic test_config_fault_visible();
        logic [31:0] info, st;
        int cycles;
        bit seen;
        $display("\n== 6. invalid ring address: ERROR_INFO=CONFIG within %0d cycles",
                 MAX_SETTLE);
        hw_reset();
        // SQ base left at zero, CQ valid.
        wr(qreg(0, Q_CQ_BASE_LO), cq_dma(0)[31:0]);
        wr(qreg(0, Q_CQ_BASE_HI), cq_dma(0)[63:32]);
        wr(qreg(0, Q_CONTROL), 32'h1);
        rd(qreg(0, Q_STATUS), st);
        check((st & Q_STATUS_ENABLED) == 0, "Q0 not enabled with SQ base 0");
        seen = 0;
        for (cycles = 0; cycles <= MAX_SETTLE; ++cycles) begin
            rd(REG_ERROR_INFO, info);
            if (info == ERR_CONFIG) begin
                seen = 1;
                break;
            end
            idle(1);
        end
        check(seen, $sformatf("ERROR_INFO == CONFIG after %0d idle cycle(s)", cycles));
        if (seen && cycles > 0)
            $display("       note: a read right after the faulting write still sees ",
                     "ERROR_INFO=0; the code lags by %0d cycle(s)", cycles);
    endtask

    initial begin
        @(negedge clk);
        test_write_right_after_reset();
        test_write_after_reset_with_gap();
        test_driver_probe();
        test_quiesce_settles();
        test_reprobe_after_quiesce();
        test_config_fault_visible();

        if (failures != 0)
            $fatal(1, "FAIL: tb_vf_queue_init, %0d check(s) failed", failures);
        $display("\nPASS: tb_vf_queue_init");
        $finish;
    end

endmodule
