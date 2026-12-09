module vf_dma_scheduler (
    input  logic         clk,
    input  logic         rst_n,
    input  logic         clear,
    input  logic         enable,
    output logic         engine_qid,
    input  logic         queue_enabled,
    input  logic         sq_available,
    input  logic         cq_has_space,
    input  logic [63:0]  sq_base,
    input  logic [63:0]  cq_base,
    input  logic [5:0]   sq_head,
    input  logic [5:0]   cq_tail,
    input  logic         cq_phase,
    output logic [1:0]   queue_busy,
    output logic         sq_consume,
    output logic         cq_commit,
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
    input  logic         cq_rsp_error,
    output logic         irq_valid,
    output logic         irq_qid,
    output logic         fatal,
    output logic         busy
);
    timeunit 1ns;
    timeprecision 1ps;

    localparam logic [15:0] ST_SUCCESS = 16'h0000;
    localparam logic [15:0] ST_BAD_DESC = 16'h0001;
    localparam logic [15:0] ST_BAD_LENGTH = 16'h0002;
    localparam logic [15:0] ST_BAD_DIRECTION = 16'h0003;
    localparam logic [15:0] ST_DMA_READ = 16'h0004;
    localparam logic [15:0] ST_DMA_WRITE = 16'h0005;
    localparam logic [15:0] ST_BOUNDS = 16'h0006;

    typedef enum logic [3:0] {
        S_IDLE, S_SQ_REQ, S_SQ_WAIT, S_OP_REQ, S_OP_WAIT,
        S_CQ_REQ, S_CQ_WAIT, S_FATAL
    } state_t;
    state_t state;
    logic rr_qid;
    logic active_qid;
    logic [63:0] sq_addr_reg, cq_addr_reg;
    logic phase_reg;
    logic [63:0] host_addr_reg;
    logic [31:0] offset_reg, length_reg, command_id_reg;
    logic direction_reg;
    logic [15:0] completion_status;
    logic [31:0] bytes_done;
    logic [31:0] decoded_length, decoded_offset, decoded_dir;

    // Select a candidate while idle; lock queue identity for a command.
    assign engine_qid = (state == S_IDLE) ? rr_qid : active_qid;
    assign busy = (state != S_IDLE) && (state != S_FATAL);
    assign queue_busy = busy ? (active_qid ? 2'b10 : 2'b01) : 2'b00;

    assign decoded_offset = sq_rsp_data[95:64];
    assign decoded_length = sq_rsp_data[127:96];
    assign decoded_dir = sq_rsp_data[159:128];

    assign sq_req_valid = (state == S_SQ_REQ);
    assign sq_req_addr = sq_addr_reg;
    assign op_valid = (state == S_OP_REQ);
    assign op_host_addr = host_addr_reg;
    assign op_device_offset = offset_reg;
    assign op_length = length_reg;
    assign op_direction = direction_reg;
    assign cq_req_valid = (state == S_CQ_REQ);
    assign cq_req_addr = cq_addr_reg;
    // Format: {reserved[31:0], bytes_done[31:0], flags[15:0],
    //          status[15:0], command_id[31:0]}.
    assign cq_req_data = {32'd0, bytes_done, {15'd0, phase_reg},
                          completion_status, command_id_reg};
    assign sq_consume = (state == S_SQ_WAIT) && sq_rsp_valid && !sq_rsp_error;
    assign cq_commit = (state == S_CQ_WAIT) && cq_rsp_valid && !cq_rsp_error;
    assign irq_valid = cq_commit;
    assign irq_qid = active_qid;
    assign fatal = (state == S_FATAL);

    always_ff @(posedge clk or negedge rst_n) begin
        if (!rst_n) begin
            state <= S_IDLE;
            rr_qid <= 1'b0;
            active_qid <= 1'b0;
            sq_addr_reg <= '0;
            cq_addr_reg <= '0;
            phase_reg <= 1'b1;
            host_addr_reg <= '0;
            offset_reg <= '0;
            length_reg <= '0;
            command_id_reg <= '0;
            direction_reg <= '0;
            completion_status <= ST_SUCCESS;
            bytes_done <= '0;
        end else if (clear) begin
            state <= S_IDLE;
            rr_qid <= 1'b0;
            active_qid <= 1'b0;
            sq_addr_reg <= '0;
            cq_addr_reg <= '0;
            phase_reg <= 1'b1;
            host_addr_reg <= '0;
            offset_reg <= '0;
            length_reg <= '0;
            command_id_reg <= '0;
            direction_reg <= '0;
            completion_status <= ST_SUCCESS;
            bytes_done <= '0;
        end else begin
            case (state)
                S_IDLE: begin
                    if (enable && queue_enabled && sq_available && cq_has_space) begin
                        active_qid <= rr_qid;
                        sq_addr_reg <= sq_base + {53'd0, sq_head, 5'd0};
                        cq_addr_reg <= cq_base + {54'd0, cq_tail, 4'd0};
                        phase_reg <= cq_phase;
                        state <= S_SQ_REQ;
                    end else begin
                        rr_qid <= ~rr_qid;
                    end
                end
                S_SQ_REQ: if (sq_req_ready) state <= S_SQ_WAIT;
                S_SQ_WAIT: if (sq_rsp_valid) begin
                    if (sq_rsp_error) begin
                        state <= S_FATAL;
                    end else begin
                        host_addr_reg <= sq_rsp_data[63:0];
                        offset_reg <= decoded_offset;
                        length_reg <= decoded_length;
                        direction_reg <= decoded_dir[0];
                        command_id_reg <= sq_rsp_data[191:160];
                        bytes_done <= '0;
                        completion_status <= ST_SUCCESS;
                        if (sq_rsp_data[255:192] != 0) begin
                            completion_status <= ST_BAD_DESC;
                            state <= S_CQ_REQ;
                        end else if (decoded_length == 0 || decoded_length > 4096) begin
                            completion_status <= ST_BAD_LENGTH;
                            state <= S_CQ_REQ;
                        end else if (decoded_dir > 1) begin
                            completion_status <= ST_BAD_DIRECTION;
                            state <= S_CQ_REQ;
                        end else if (decoded_offset >= 4096 ||
                                     decoded_length > 4096 - decoded_offset) begin
                            completion_status <= ST_BOUNDS;
                            state <= S_CQ_REQ;
                        end else begin
                            state <= S_OP_REQ;
                        end
                    end
                end
                S_OP_REQ: if (op_ready) state <= S_OP_WAIT;
                S_OP_WAIT: if (op_rsp_valid) begin
                    if (op_rsp_error) begin
                        completion_status <= direction_reg ? ST_DMA_WRITE : ST_DMA_READ;
                        bytes_done <= 0;
                    end else begin
                        completion_status <= ST_SUCCESS;
                        bytes_done <= length_reg;
                    end
                    state <= S_CQ_REQ;
                end
                S_CQ_REQ: if (cq_req_ready) state <= S_CQ_WAIT;
                S_CQ_WAIT: if (cq_rsp_valid) begin
                    if (cq_rsp_error) state <= S_FATAL;
                    else begin
                        rr_qid <= ~active_qid;
                        state <= S_IDLE;
                    end
                end
                S_FATAL: state <= S_FATAL;
                default: state <= S_FATAL;
            endcase
        end
    end
endmodule
