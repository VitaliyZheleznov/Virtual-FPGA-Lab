module vf_regs (
    input  logic        clk,
    input  logic        rst_n,
    input  logic        reg_req,
    input  logic        reg_wr,
    input  logic [11:0] reg_addr,
    input  logic [31:0] reg_wdata,
    output logic [31:0] reg_rdata,
    output logic        device_enabled,
    output logic        controller_clear,
    input  logic        scheduler_busy,
    input  logic        scheduler_fatal,
    input  logic        queue_cfg_fault,
    input  logic [3:0]  queue_cfg_fault_code
);
    timeunit 1ns;
    timeprecision 1ps;
    localparam logic [31:0] VERSION = 32'h00040000;
    localparam logic [31:0] CAPABILITIES = 32'h00030602;
    logic enabled_reg, fatal_sticky;
    logic [31:0] scratch_reg, error_status, error_info;
    logic reset_requested;
    logic reset_allowed;

    assign device_enabled = enabled_reg && !fatal_sticky;
    assign reset_requested =
        reg_req &&
        reg_wr &&
        reg_addr == 12'h008 &&
        reg_wdata[1];

    assign reset_allowed =
        !enabled_reg &&
        !scheduler_busy;

    assign controller_clear =
        reset_requested && reset_allowed;

    always_comb begin
        reg_rdata = '0;
        case (reg_addr)
            12'h000: reg_rdata = VERSION;
            12'h004: reg_rdata = CAPABILITIES;
            12'h008: reg_rdata = {31'd0, enabled_reg};
            12'h00c: reg_rdata = {30'd0, fatal_sticky, device_enabled};
            12'h010: reg_rdata = error_status;
            12'h014: reg_rdata = error_info;
            12'h018: reg_rdata = scratch_reg;
            default: ;
        endcase
    end

    always_ff @(posedge clk or negedge rst_n) begin
        if (!rst_n) begin
            enabled_reg <= 1'b0;
            fatal_sticky <= 1'b0;
            scratch_reg <= 0;
            error_status <= 0;
            error_info <= 0;
        end else begin
            if (queue_cfg_fault) begin
                error_status[0] <= 1'b1;
                error_info <= {28'd0, queue_cfg_fault_code};
            end
            if (scheduler_fatal) begin
                fatal_sticky <= 1'b1;
                error_status[1] <= 1'b1;
            end
            if (reg_req && reg_wr) begin
                case (reg_addr)
                    12'h008: begin
                        if (reset_requested && reset_allowed) begin
                            fatal_sticky <= 1'b0;
                            error_status <= 32'd0;
                            error_info <= 32'd0;
                        end else if (!reg_wdata[1] && !scheduler_busy) begin
                            enabled_reg <= reg_wdata[0];
                        end else begin
                            error_status[0] <= 1'b1;
                            error_info <= 32'h00000002;
                        end
                    end
                    12'h018: scratch_reg <= reg_wdata;
                    default: ;
                endcase
            end
        end
    end
endmodule
