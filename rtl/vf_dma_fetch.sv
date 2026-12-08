module vf_dma_fetch (
    input  logic         clk,
    input  logic         rst_n,

    // Ring configuration
    input  logic [63:0]  ring_base,
    input  logic [2:0]   ring_tail,
    output logic [2:0]   fetch_index,
    output logic         dma_error,

    // DMA request to QEMU
    output logic         req_valid,
    input  logic         req_ready,
    output logic [63:0]  req_addr,

    // DMA response from QEMU
    input  logic         rsp_valid,
    input  logic         rsp_error,
    input  logic [255:0] rsp_data,

    // Descriptor to the next RTL stage
    output logic         desc_valid,
    input  logic         desc_ready,
    output logic [255:0] desc_data
);

    timeunit 1ns;
    timeprecision 1ps;

    typedef enum logic [2:0] {
        S_IDLE,
        S_REQUEST,
        S_WAIT,
        S_PRESENT,
        S_ERROR
    } state_t;

    state_t state;

    logic [2:0] index_reg;
    logic [255:0] descriptor_reg;

    assign fetch_index = index_reg;

    assign req_addr =
        ring_base + {56'b0, index_reg, 5'b0};

    assign dma_error = (state == S_ERROR);
    assign req_valid = (state == S_REQUEST);
    assign desc_valid = (state == S_PRESENT);
    assign desc_data = descriptor_reg;

    always_ff @(posedge clk or negedge rst_n) begin
        if (!rst_n) begin
            state <= S_IDLE;
            index_reg <= 3'd0;
            descriptor_reg <= '0;
        end else begin
            case (state)

                S_IDLE: begin
                    if (index_reg != ring_tail)
                        state <= S_REQUEST;
                end

                S_REQUEST: begin
                    if (req_ready)
                        state <= S_WAIT;
                end

                S_WAIT: begin
                    if (rsp_valid) begin
                        if (rsp_error) begin
                            state <= S_ERROR;
                        end else begin
                            descriptor_reg <= rsp_data;
                            state <= S_PRESENT;
                        end
                    end
                end

                S_PRESENT: begin
                    if (desc_ready) begin
                        index_reg <= index_reg + 3'd1;
                        state <= S_IDLE;
                    end
                end

                S_ERROR: begin
                    // Recovery is possible only through reset.
                    state <= S_ERROR;
                end

                default: state <= S_IDLE;
            endcase
        end
    end

endmodule
