module vf_queue_manager (
    input  logic         clk,
    input  logic         rst_n,
    input  logic         clear,
    input  logic         cfg_wr,
    input  logic         cfg_qid,
    input  logic [6:0]   cfg_addr,
    input  logic [31:0]  cfg_wdata,
    output logic [31:0]  cfg_rdata,
    output logic         cfg_fault,
    output logic [3:0]   cfg_fault_code,
    input  logic [1:0]   queue_busy,
    input  logic         engine_qid,
    output logic         queue_enabled,
    output logic [63:0]  sq_base,
    output logic [63:0]  cq_base,
    output logic [5:0]   sq_head,
    output logic [5:0]   cq_tail,
    output logic         cq_phase,
    output logic         sq_available,
    output logic         cq_has_space,
    input  logic         sq_consume,
    input  logic         cq_commit
);
    timeunit 1ns;
    timeprecision 1ps;

    localparam logic [6:0] SQ_BASE_LO = 7'h00;
    localparam logic [6:0] SQ_BASE_HI = 7'h04;
    localparam logic [6:0] SQ_SIZE    = 7'h08;
    localparam logic [6:0] SQ_HEAD    = 7'h0c;
    localparam logic [6:0] SQ_TAIL    = 7'h10;
    localparam logic [6:0] CQ_BASE_LO = 7'h20;
    localparam logic [6:0] CQ_BASE_HI = 7'h24;
    localparam logic [6:0] CQ_SIZE    = 7'h28;
    localparam logic [6:0] CQ_HEAD    = 7'h2c;
    localparam logic [6:0] CQ_TAIL    = 7'h30;
    localparam logic [6:0] CONTROL    = 7'h40;
    localparam logic [6:0] STATUS     = 7'h44;

    localparam logic [3:0] ERR_NONE     = 4'd0;
    localparam logic [3:0] ERR_DOORBELL = 4'd1;
    localparam logic [3:0] ERR_BUSY     = 4'd2;
    localparam logic [3:0] ERR_CONFIG   = 4'd3;
    localparam logic [3:0] ERR_DISABLED = 4'd4;

    logic [5:0] sq_tail;
    logic [5:0] cq_head;

    logic [63:0] sq_base_reg [0:1];
    logic [63:0] cq_base_reg [0:1];
    logic [5:0] sq_head_reg [0:1];
    logic [5:0] sq_tail_reg [0:1];
    logic [5:0] cq_head_reg [0:1];
    logic [5:0] cq_tail_reg [0:1];
    logic       cq_phase_reg [0:1];
    logic       enabled_reg [0:1];

    logic [5:0] cfg_sq_used;
    logic [5:0] cfg_cq_used;
    logic [5:0] cfg_sq_advance;
    logic [5:0] cfg_cq_advance;

    assign cfg_sq_used = sq_tail_reg[cfg_qid] - sq_head_reg[cfg_qid];
    assign cfg_cq_used = cq_tail_reg[cfg_qid] - cq_head_reg[cfg_qid];
    assign cfg_sq_advance = cfg_wdata[5:0] - sq_tail_reg[cfg_qid];
    assign cfg_cq_advance = cfg_wdata[5:0] - cq_head_reg[cfg_qid];

    assign queue_enabled = enabled_reg[engine_qid];
    assign sq_base = sq_base_reg[engine_qid];
    assign cq_base = cq_base_reg[engine_qid];
    assign sq_head = sq_head_reg[engine_qid];
    assign sq_tail = sq_tail_reg[engine_qid];
    assign cq_head = cq_head_reg[engine_qid];
    assign cq_tail = cq_tail_reg[engine_qid];
    assign cq_phase = cq_phase_reg[engine_qid];
    assign sq_available = queue_enabled && (sq_head != sq_tail);
    assign cq_has_space = queue_enabled &&
        ((cq_tail + 6'd1) != cq_head);

    always_comb begin
        cfg_rdata = 32'd0;
        case (cfg_addr)
            SQ_BASE_LO: cfg_rdata = sq_base_reg[cfg_qid][31:0];
            SQ_BASE_HI: cfg_rdata = sq_base_reg[cfg_qid][63:32];
            SQ_SIZE:    cfg_rdata = 32'd64;
            SQ_HEAD:    cfg_rdata = {26'd0, sq_head_reg[cfg_qid]};
            SQ_TAIL:    cfg_rdata = {26'd0, sq_tail_reg[cfg_qid]};
            CQ_BASE_LO: cfg_rdata = cq_base_reg[cfg_qid][31:0];
            CQ_BASE_HI: cfg_rdata = cq_base_reg[cfg_qid][63:32];
            CQ_SIZE:    cfg_rdata = 32'd64;
            CQ_HEAD:    cfg_rdata = {26'd0, cq_head_reg[cfg_qid]};
            CQ_TAIL:    cfg_rdata = {26'd0, cq_tail_reg[cfg_qid]};
            CONTROL:    cfg_rdata = {31'd0, enabled_reg[cfg_qid]};
            STATUS:     cfg_rdata = {
                28'd0,
                cq_phase_reg[cfg_qid],
                (cfg_cq_used == 6'd63),
                (cfg_sq_used != 6'd0),
                enabled_reg[cfg_qid]
            };
            default: ;
        endcase
    end

    always_ff @(posedge clk or negedge rst_n) begin
        if (!rst_n) begin
            for (int i = 0; i < 2; ++i) begin
                sq_base_reg[i] <= '0;
                cq_base_reg[i] <= '0;
                sq_head_reg[i] <= '0;
                sq_tail_reg[i] <= '0;
                cq_head_reg[i] <= '0;
                cq_tail_reg[i] <= '0;
                cq_phase_reg[i] <= 1'b1;
                enabled_reg[i] <= 1'b0;
            end
            cfg_fault <= 1'b0;
            cfg_fault_code <= ERR_NONE;
        end else if (clear) begin
            for (int i = 0; i < 2; ++i) begin
                sq_base_reg[i] <= '0;
                cq_base_reg[i] <= '0;
                sq_head_reg[i] <= '0;
                sq_tail_reg[i] <= '0;
                cq_head_reg[i] <= '0;
                cq_tail_reg[i] <= '0;
                cq_phase_reg[i] <= 1'b1;
                enabled_reg[i] <= 1'b0;
            end
            cfg_fault <= 1'b0;
            cfg_fault_code <= ERR_NONE;
        end else begin
            cfg_fault <= 1'b0;
            if (cfg_wr) begin
                case (cfg_addr)
                    SQ_BASE_LO:
                        if (!enabled_reg[cfg_qid])
                            sq_base_reg[cfg_qid][31:0] <= cfg_wdata;
                        else begin
                            cfg_fault <= 1'b1;
                            cfg_fault_code <= ERR_BUSY;
                        end
                    SQ_BASE_HI:
                        if (!enabled_reg[cfg_qid])
                            sq_base_reg[cfg_qid][63:32] <= cfg_wdata;
                        else begin
                            cfg_fault <= 1'b1;
                            cfg_fault_code <= ERR_BUSY;
                        end
                    CQ_BASE_LO:
                        if (!enabled_reg[cfg_qid])
                            cq_base_reg[cfg_qid][31:0] <= cfg_wdata;
                        else begin
                            cfg_fault <= 1'b1;
                            cfg_fault_code <= ERR_BUSY;
                        end
                    CQ_BASE_HI:
                        if (!enabled_reg[cfg_qid])
                            cq_base_reg[cfg_qid][63:32] <= cfg_wdata;
                        else begin
                            cfg_fault <= 1'b1;
                            cfg_fault_code <= ERR_BUSY;
                        end
                    SQ_TAIL:
                        if (!enabled_reg[cfg_qid]) begin
                            cfg_fault <= 1'b1;
                            cfg_fault_code <= ERR_DISABLED;
                        end else if (cfg_wdata[31:6] != 0 ||
                            {1'b0, cfg_sq_advance} >
                            (7'd63 - {1'b0, cfg_sq_used})) begin
                            cfg_fault <= 1'b1;
                            cfg_fault_code <= ERR_DOORBELL;
                        end else
                            sq_tail_reg[cfg_qid] <= cfg_wdata[5:0];
                    CQ_HEAD:
                        if (!enabled_reg[cfg_qid]) begin
                            cfg_fault <= 1'b1;
                            cfg_fault_code <= ERR_DISABLED;
                        end else if (cfg_wdata[31:6] != 0 ||
                            cfg_cq_advance > cfg_cq_used) begin
                            cfg_fault <= 1'b1;
                            cfg_fault_code <= ERR_DOORBELL;
                        end else
                            cq_head_reg[cfg_qid] <= cfg_wdata[5:0];
                    CONTROL:
                        if (cfg_wdata[31:1] != 0) begin
                            cfg_fault <= 1'b1;
                            cfg_fault_code <= ERR_CONFIG;
                        end else if (cfg_wdata[0] &&
                            !enabled_reg[cfg_qid]) begin
                            if (sq_base_reg[cfg_qid] != 0 &&
                                cq_base_reg[cfg_qid] != 0 &&
                                sq_base_reg[cfg_qid][4:0] == 0 &&
                                cq_base_reg[cfg_qid][3:0] == 0 &&
                                !queue_busy[cfg_qid]) begin
                                enabled_reg[cfg_qid] <= 1'b1;
                                sq_head_reg[cfg_qid] <= '0;
                                sq_tail_reg[cfg_qid] <= '0;
                                cq_head_reg[cfg_qid] <= '0;
                                cq_tail_reg[cfg_qid] <= '0;
                                cq_phase_reg[cfg_qid] <= 1'b1;
                            end else begin
                                cfg_fault <= 1'b1;
                                cfg_fault_code <= ERR_CONFIG;
                            end
                        end else if (!cfg_wdata[0] &&
                            enabled_reg[cfg_qid]) begin
                            if (!queue_busy[cfg_qid] &&
                                sq_head_reg[cfg_qid] == sq_tail_reg[cfg_qid])
                                enabled_reg[cfg_qid] <= 1'b0;
                            else begin
                                cfg_fault <= 1'b1;
                                cfg_fault_code <= ERR_BUSY;
                            end
                        end
                    default: ;
                endcase
            end

            // Software must not modify a queue's pointers concurrently
            // with an engine update in the same cycle; engine commit wins.
            if (sq_consume && sq_available)
                sq_head_reg[engine_qid] <= sq_head_reg[engine_qid] + 6'd1;
            if (cq_commit && cq_has_space) begin
                cq_tail_reg[engine_qid] <= cq_tail_reg[engine_qid] + 6'd1;
                if (cq_tail_reg[engine_qid] == 6'd63)
                    cq_phase_reg[engine_qid] <= ~cq_phase_reg[engine_qid];
            end
        end
    end
endmodule
