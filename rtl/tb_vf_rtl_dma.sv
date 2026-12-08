module tb_vf_rtl_dma;

    timeunit 1ns;
    timeprecision 1ps;

    logic clk = 0;
    logic rst_n = 0;
    logic dma_rst_n = 0;

    // MMIO
    logic reg_req = 0;
    logic reg_wr = 0;
    logic [11:0] reg_addr = 0;
    logic [31:0] reg_wdata = 0;
    logic [31:0] reg_rdata;
    logic reg_ready;

    // Descriptor ring
    logic [63:0] ring_base = 64'h1000;
    logic [2:0] ring_tail = 0;
    logic [2:0] fetch_index;

    // Descriptor memory interface
    logic req_valid;
    logic req_ready = 0;
    logic [63:0] req_addr;

    logic rsp_valid = 0;
    logic rsp_error = 0;
    logic [255:0] rsp_data = 0;

    // Payload interface
    logic op_valid;
    logic op_ready = 0;
    logic [63:0] op_host_addr;
    logic [31:0] op_device_offset;
    logic [31:0] op_length;
    logic [31:0] op_direction;
    logic [31:0] op_request_id;

    logic op_rsp_valid = 0;
    logic op_rsp_error = 0;

    // Commit
    logic done_valid;
    logic done_ready = 0;

    logic dma_error;
    logic [2:0] dma_error_code;

    vf_rtl_top dut (.*);

    always #5 clk = ~clk;

    function automatic logic [255:0] make_desc(
        input logic [63:0] addr,
        input logic [31:0] offset,
        input logic [31:0] len,
        input logic [31:0] direction,
        input logic [31:0] id
    );
        logic [255:0] d;
        d = '0;
        d[63:0]    = addr;
        d[95:64]   = offset;
        d[127:96]  = len;
        d[159:128] = direction;
        d[191:160] = 32'd0; // PENDING
        d[223:192] = id;
        return d;
    endfunction

    task automatic execute_one(
        input logic [2:0] expected_index,
        input logic [63:0] host_addr,
        input logic [31:0] direction,
        input logic [31:0] id
    );
        // RTL requests descriptor.
        wait (req_valid);
        #1;

        assert(req_addr ==
               ring_base + (64'(expected_index) * 32))
            else $fatal(1, "Wrong fetch address");

        // Accept descriptor read.
        @(negedge clk);
        req_ready = 1;

        @(posedge clk);
        #1;

        @(negedge clk);
        req_ready = 0;

        // Return descriptor from fake guest RAM.
        rsp_data = make_desc(host_addr, 32, 64, direction, id);
        rsp_valid = 1;

        @(posedge clk);
        #1;

        @(negedge clk);
        rsp_valid = 0;

        // Execute must decode and issue payload request.
        wait (op_valid);
        #1;

        assert(op_host_addr == host_addr &&
               op_device_offset == 32 &&
               op_length == 64 &&
               op_direction == direction &&
               op_request_id == id)
            else $fatal(1, "Wrong decoded DMA operation");

        // QEMU accepts the payload request.
        @(negedge clk);
        op_ready = 1;

        @(posedge clk);
        #1;

        @(negedge clk);
        op_ready = 0;

        // Simulate payload DMA completion.
        op_rsp_valid = 1;
        op_rsp_error = 0;

        @(posedge clk);
        #1;

        @(negedge clk);
        op_rsp_valid = 0;

        assert(done_valid)
            else $fatal(1, "Commit request missing");

        // Without status write ACK the index must not change.
        repeat (3) @(posedge clk);
        #1;

        assert(fetch_index == expected_index &&
               done_valid)
            else $fatal(1, "Premature descriptor commit");

        // Fake QEMU has successfully written DONE.
        @(negedge clk);
        done_ready = 1;

        @(posedge clk);
        #1;

        @(negedge clk);
        done_ready = 0;

        assert(fetch_index ==
               ((expected_index + 3'd1) & 3'd7))
            else $fatal(1, "Fetch index not advanced");

        assert(!dma_error)
            else $fatal(1, "Unexpected RTL DMA error");
    endtask

    initial begin
        // Reset both RTL components.
        repeat (2) @(negedge clk);
        rst_n = 1;
        dma_rst_n = 1;

        // Publish first descriptor.
        ring_tail = 3'd1;

        execute_one(3'd0, 64'h2000, 32'd0, 32'd1);
        $display("PASS: descriptor 1 Host -> Device");

        // Publish second descriptor.
        ring_tail = 3'd2;

        execute_one(3'd1, 64'h3000, 32'd1, 32'd2);
        $display("PASS: descriptor 2 Device -> Host");

        assert(fetch_index == ring_tail)
            else $fatal(1, "Ring indices mismatch");

        $display("PASS: RTL Fetch + Execute integration");
        $finish;
    end

    initial begin
        #10000;
        $fatal(1, "Simulation timeout");
    end

endmodule
