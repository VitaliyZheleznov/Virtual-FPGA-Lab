module vf_dma_execute (
    input  logic         clk,
    input  logic         rst_n,

    // From vf_dma_fetch
    input  logic         desc_valid,
    input  logic [255:0] desc_data,
    output logic         desc_ready,

    // Payload request to QEMU
    output logic         op_valid,
    input  logic         op_ready,
    output logic [63:0]  op_host_addr,
    output logic [31:0]  op_device_offset,
    output logic [31:0]  op_length,
    output logic [31:0]  op_direction,
    output logic [31:0]  op_request_id,

    // Payload response from QEMU
    input  logic         op_rsp_valid,
    input  logic         op_rsp_error,

    // Descriptor status commit in QEMU
    output logic         done_valid,
    input  logic         done_ready,

    // Sticky error
    output logic         dma_error,
    output logic [2:0]   error_code
);

    timeunit 1ns;
    timeprecision 1ps;

    localparam logic [31:0] DEVICE_MEM_SIZE = 4096;
    localparam logic [31:0] DESC_PENDING = 0;

    localparam logic [2:0] ERR_NONE      = 0;
    localparam logic [2:0] ERR_LENGTH    = 1;
    localparam logic [2:0] ERR_BOUNDS    = 2;
    localparam logic [2:0] ERR_DIRECTION = 3;
    localparam logic [2:0] ERR_STATUS    = 4;
    localparam logic [2:0] ERR_TRANSPORT = 5;

    typedef enum logic [2:0] {
        S_IDLE,
        S_REQUEST,
        S_WAIT,
        S_COMMIT,
        S_ERROR
    } state_t;

    state_t state;

    logic [31:0] desc_offset;
    logic [31:0] desc_length;
    logic [31:0] desc_flags;
    logic [31:0] desc_status;

    assign desc_offset = desc_data[95:64];
    assign desc_length = desc_data[127:96];
    assign desc_flags  = desc_data[159:128];
    assign desc_status = desc_data[191:160];

    assign op_valid = (state == S_REQUEST);
    assign done_valid = (state == S_COMMIT);
    assign dma_error = (state == S_ERROR);

    // Commit only after QEMU confirms status write.
    assign desc_ready = done_valid && done_ready;

    always_ff @(posedge clk or negedge rst_n) begin
        if (!rst_n) begin
            state <= S_IDLE;

            op_host_addr <= '0;
            op_device_offset <= '0;
            op_length <= '0;
            op_direction <= '0;
            op_request_id <= '0;
            error_code <= ERR_NONE;
        end else begin
            case (state)
                S_IDLE: begin
                    if (desc_valid) begin
                        if (desc_length == 0 ||
                            desc_length > DEVICE_MEM_SIZE) begin
                            error_code <= ERR_LENGTH;
                            state <= S_ERROR;
                        end else if (
                            desc_offset >= DEVICE_MEM_SIZE ||
                            desc_length >
                                DEVICE_MEM_SIZE - desc_offset
                        ) begin
                            error_code <= ERR_BOUNDS;
                            state <= S_ERROR;
                        end else if (desc_flags != 0 &&
                                     desc_flags != 1) begin
                            error_code <= ERR_DIRECTION;
                            state <= S_ERROR;
                        end else if (desc_status != DESC_PENDING) begin
                            error_code <= ERR_STATUS;
                            state <= S_ERROR;
                        end else begin
                            op_host_addr <= desc_data[63:0];
                            op_device_offset <= desc_offset;
                            op_length <= desc_length;
                            op_direction <= desc_flags;
                            op_request_id <= desc_data[223:192];
                            state <= S_REQUEST;
                        end
                    end
                end

                S_REQUEST: begin
                    if (op_ready)
                        state <= S_WAIT;
                end

                S_WAIT: begin
                    if (op_rsp_valid) begin
                        if (op_rsp_error) begin
                            error_code <= ERR_TRANSPORT;
                            state <= S_ERROR;
                        end else begin
                            state <= S_COMMIT;
                        end
                    end
                end

                S_COMMIT: begin
                    if (done_ready)
                        state <= S_IDLE;
                end

                S_ERROR: begin
                    // Recovery requires reset.
                    state <= S_ERROR;
                end

                default: state <= S_ERROR;
            endcase
        end
    end

endmodule
