module vf_rtl_top (
    input  logic         clk,
    input  logic         rst_n,

    // MMIO register interface
    input  logic         reg_req,
    input  logic         reg_wr,
    input  logic [11:0]  reg_addr,
    input  logic [31:0]  reg_wdata,
    output logic [31:0]  reg_rdata,
    output logic         reg_ready,

    // DMA fetch configuration
    input  logic         dma_rst_n,
    input  logic [63:0]  ring_base,
    input  logic [2:0]   ring_tail,
    output logic [2:0]   fetch_index,

    // Memory request
    output logic         req_valid,
    input  logic         req_ready,
    output logic [63:0]  req_addr,

    // Memory response
    input  logic         rsp_valid,
    input  logic         rsp_error,
    input  logic [255:0] rsp_data,

    // Payload DMA request
    output logic         op_valid,
    input  logic         op_ready,
    output logic [63:0]  op_host_addr,
    output logic [31:0]  op_device_offset,
    output logic [31:0]  op_length,
    output logic [31:0]  op_direction,
    output logic [31:0]  op_request_id,

    // Payload DMA response
    input  logic         op_rsp_valid,
    input  logic         op_rsp_error,

    // Descriptor status write acknowledgment
    output logic         done_valid,
    input  logic         done_ready,

    // Controller error reporting
    output logic         dma_error,
    output logic [2:0]   dma_error_code
);

    timeunit 1ns;
    timeprecision 1ps;

    logic         desc_valid;
    logic         desc_ready;
    logic [255:0] desc_data;

    logic         fetch_error;
    logic         execute_error;
    logic [2:0]   execute_error_code;

    vf_regs regs (
        .clk(clk),
        .rst_n(rst_n),
        .req(reg_req),
        .wr(reg_wr),
        .addr(reg_addr),
        .wdata(reg_wdata),
        .rdata(reg_rdata),
        .ready(reg_ready)
    );

    vf_dma_fetch fetch (
        .clk(clk),
        .rst_n(dma_rst_n),

        .ring_base(ring_base),
        .ring_tail(ring_tail),
        .fetch_index(fetch_index),

        .req_valid(req_valid),
        .req_ready(req_ready),
        .req_addr(req_addr),

        .rsp_valid(rsp_valid),
        .rsp_error(rsp_error),
        .rsp_data(rsp_data),

        .desc_valid(desc_valid),
        .desc_ready(desc_ready),
        .desc_data(desc_data),

        .dma_error(fetch_error)
    );

    vf_dma_execute execute (
        .clk(clk),
        .rst_n(dma_rst_n),

        .desc_valid(desc_valid),
        .desc_data(desc_data),
        .desc_ready(desc_ready),

        .op_valid(op_valid),
        .op_ready(op_ready),
        .op_host_addr(op_host_addr),
        .op_device_offset(op_device_offset),
        .op_length(op_length),
        .op_direction(op_direction),
        .op_request_id(op_request_id),

        .op_rsp_valid(op_rsp_valid),
        .op_rsp_error(op_rsp_error),

        .done_valid(done_valid),
        .done_ready(done_ready),

        .dma_error(execute_error),
        .error_code(execute_error_code)
    );

    assign dma_error = fetch_error | execute_error;
    assign dma_error_code =
        fetch_error ? 3'd6 : execute_error_code;

endmodule
