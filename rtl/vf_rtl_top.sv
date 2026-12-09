module vf_rtl_top (
    input  logic         clk,
    input  logic         rst_n,
    input  logic         reg_req,
    input  logic         reg_wr,
    input  logic [11:0]  reg_addr,
    input  logic [31:0]  reg_wdata,
    output logic [31:0]  reg_rdata,
    output logic         reg_ready,
    output logic         engine_qid,
    output logic         fatal,
    output logic         busy,
    output logic         irq_valid,
    output logic         irq_qid,
    output logic         sq_req_valid,
    input  logic         sq_req_ready,
    output logic [63:0]  sq_req_addr,
    input  logic         sq_rsp_valid,
    input  logic         sq_rsp_error,
    input  logic [255:0] sq_rsp_data,
    output logic         op_valid,
    input  logic         op_ready,
    output logic [63:0]  op_host_addr,
    output logic [31:0]  op_device_offset,
    output logic [31:0]  op_length,
    output logic         op_direction,
    input  logic         op_rsp_valid,
    input  logic         op_rsp_error,
    output logic         cq_req_valid,
    input  logic         cq_req_ready,
    output logic [63:0]  cq_req_addr,
    output logic [127:0] cq_req_data,
    input  logic         cq_rsp_valid,
    input  logic         cq_rsp_error
);
    timeunit 1ns;
    timeprecision 1ps;

    logic queue_selected;
    logic cfg_qid;
    logic [6:0] cfg_addr;
    logic [31:0] queue_rdata, global_rdata;
    logic cfg_fault;
    logic [3:0] cfg_fault_code;
    logic [1:0] queue_busy;
    logic device_enabled, controller_clear;
    logic queue_enabled, sq_available, cq_has_space;
    logic [63:0] sq_base, cq_base;
    logic [5:0] sq_head, cq_tail;
    logic cq_phase, sq_consume, cq_commit;

    assign queue_selected = (reg_addr >= 12'h100) && (reg_addr < 12'h200);
    assign cfg_qid = reg_addr[7];
    assign cfg_addr = reg_addr[6:0];
    assign reg_rdata = queue_selected ? queue_rdata : global_rdata;
    assign reg_ready = reg_req;

    vf_regs regs (
        .clk(clk),
        .rst_n(rst_n),
        .reg_req(reg_req && !queue_selected),
        .reg_wr(reg_wr),
        .reg_addr(reg_addr),
        .reg_wdata(reg_wdata),
        .reg_rdata(global_rdata),
        .device_enabled(device_enabled),
        .controller_clear(controller_clear),
        .scheduler_busy(busy),
        .scheduler_fatal(fatal),
        .queue_cfg_fault(cfg_fault),
        .queue_cfg_fault_code(cfg_fault_code)
    );

    vf_queue_manager queues (
        .clk(clk),
        .rst_n(rst_n),
        .clear(controller_clear),
        .cfg_wr(reg_req && reg_wr && queue_selected),
        .cfg_qid(cfg_qid),
        .cfg_addr(cfg_addr),
        .cfg_wdata(reg_wdata),
        .cfg_rdata(queue_rdata),
        .cfg_fault(cfg_fault),
        .cfg_fault_code(cfg_fault_code),
        .queue_busy(queue_busy),
        .engine_qid(engine_qid),
        .queue_enabled(queue_enabled),
        .sq_base(sq_base),
        .cq_base(cq_base),
        .sq_head(sq_head),
        .cq_tail(cq_tail),
        .cq_phase(cq_phase),
        .sq_available(sq_available),
        .cq_has_space(cq_has_space),
        .sq_consume(sq_consume),
        .cq_commit(cq_commit)
    );

    vf_dma_scheduler scheduler (
        .clk(clk),
        .rst_n(rst_n),
        .clear(controller_clear),
        .enable(device_enabled),
        .engine_qid(engine_qid),
        .queue_enabled(queue_enabled),
        .sq_available(sq_available),
        .cq_has_space(cq_has_space),
        .sq_base(sq_base),
        .cq_base(cq_base),
        .sq_head(sq_head),
        .cq_tail(cq_tail),
        .cq_phase(cq_phase),
        .queue_busy(queue_busy),
        .sq_consume(sq_consume),
        .cq_commit(cq_commit),
        .sq_req_valid(sq_req_valid),
        .sq_req_ready(sq_req_ready),
        .sq_req_addr(sq_req_addr),
        .sq_rsp_valid(sq_rsp_valid),
        .sq_rsp_error(sq_rsp_error),
        .sq_rsp_data(sq_rsp_data),
        .op_valid(op_valid),
        .op_ready(op_ready),
        .op_host_addr(op_host_addr),
        .op_device_offset(op_device_offset),
        .op_length(op_length),
        .op_direction(op_direction),
        .op_rsp_valid(op_rsp_valid),
        .op_rsp_error(op_rsp_error),
        .cq_req_valid(cq_req_valid),
        .cq_req_ready(cq_req_ready),
        .cq_req_addr(cq_req_addr),
        .cq_req_data(cq_req_data),
        .cq_rsp_valid(cq_rsp_valid),
        .cq_rsp_error(cq_rsp_error),
        .irq_valid(irq_valid),
        .irq_qid(irq_qid),
        .fatal(fatal),
.busy(busy)
    );
endmodule
