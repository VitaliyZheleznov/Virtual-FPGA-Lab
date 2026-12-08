module vf_regs (
    input  logic        clk,
    input  logic        rst_n,

    input  logic        req,
    input  logic        wr,
    input  logic [11:0] addr,
    input  logic [31:0] wdata,

    output logic [31:0] rdata,
    output logic        ready
);

    timeunit 1ns;
    timeprecision 1ps;

    localparam logic [11:0] REG_VERSION = 12'h000;
    localparam logic [11:0] REG_SCRATCH = 12'h004;

    logic [31:0] scratch;

    // Write transaction: one rising edge
    always_ff @(posedge clk or negedge rst_n) begin
        if (!rst_n) begin
            scratch <= 32'h0;
        end else if (req && wr) begin
            if (addr == REG_SCRATCH)
                scratch <= wdata;
        end
    end

    // Read transaction: combinational
    always_comb begin
        rdata = 32'h0;

        if (req && !wr) begin
            case (addr)
                REG_VERSION: rdata = 32'h00010000;
                REG_SCRATCH: rdata = scratch;
                default:     rdata = 32'h0;
            endcase
        end
    end

    // Every request completes immediately in this version.
    assign ready = req;

endmodule
