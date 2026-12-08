module tb_vf_dma_execute;

    timeunit 1ns;
    timeprecision 1ps;

    logic clk = 0;
    logic rst_n = 0;

    logic desc_valid = 0;
    logic [255:0] desc_data = 0;
    logic desc_ready;

    logic op_valid;
    logic op_ready = 0;
    logic [63:0] op_host_addr;
    logic [31:0] op_device_offset;
    logic [31:0] op_length;
    logic [31:0] op_direction;
    logic [31:0] op_request_id;

    logic op_rsp_valid = 0;
    logic op_rsp_error = 0;

    logic done_valid;
    logic done_ready = 0;

    logic dma_error;
    logic [2:0] error_code;

    vf_dma_execute dut (.*);

    always #5 clk = ~clk;

    task automatic reset_dut;
        @(negedge clk);
        rst_n = 0;
        desc_valid = 0;
        op_ready = 0;
        op_rsp_valid = 0;
        op_rsp_error = 0;
        done_ready = 0;
        @(negedge clk);
        rst_n = 1;
    endtask

    task automatic set_descriptor(
        input logic [63:0] addr,
        input logic [31:0] offset,
        input logic [31:0] len,
        input logic [31:0] flags,
        input logic [31:0] status
    );
        desc_data = '0;
        desc_data[63:0] = addr;
        desc_data[95:64] = offset;
        desc_data[127:96] = len;
        desc_data[159:128] = flags;
        desc_data[191:160] = status;
        desc_data[223:192] = 32'd42;
    endtask

    task automatic expect_invalid(
        input logic [31:0] offset,
        input logic [31:0] len,
        input logic [31:0] flags,
        input logic [31:0] status,
        input logic [2:0] expected_error
    );
        reset_dut();

        @(negedge clk);
        set_descriptor(64'h2000, offset, len, flags, status);
        desc_valid = 1;

        @(posedge clk);
        #1;

        assert(dma_error && error_code == expected_error)
            else $fatal(1,
                "Validation failed, expected=%0d got=%0d",
                expected_error, error_code);

        assert(!op_valid && !desc_ready && !done_valid)
            else $fatal(1, "Invalid descriptor accepted");

        repeat (3) @(posedge clk);
        #1;

        assert(dma_error && !op_valid)
            else $fatal(1, "Error state not sticky");
    endtask

    initial begin
        // Test 1: successful Host -> Device DMA
        reset_dut();

        @(negedge clk);
        set_descriptor(64'h2000, 32, 64, 0, 0);
        desc_valid = 1;

        @(posedge clk);
        #1;

        assert(op_valid)
            else $fatal(1, "DMA request missing");

        assert(op_host_addr == 64'h2000 &&
               op_device_offset == 32 &&
               op_length == 64 &&
               op_direction == 0 &&
               op_request_id == 42)
            else $fatal(1, "DMA request fields incorrect");

        // QEMU backpressure.
        repeat (3) @(posedge clk);
        #1;

        assert(op_valid)
            else $fatal(1, "DMA request not held");

        @(negedge clk);
        op_ready = 1;

        @(posedge clk);
        #1;

        assert(!op_valid && !done_valid)
            else $fatal(1, "Request handshake failed");

        @(negedge clk);
        op_ready = 0;
        op_rsp_valid = 1;
        op_rsp_error = 0;

        @(posedge clk);
        #1;

        assert(done_valid && !desc_ready)
            else $fatal(1, "COMMIT state missing");

        @(negedge clk);
        op_rsp_valid = 0;

        // QEMU has not yet written descriptor DONE.
        repeat (3) @(posedge clk);
        #1;

        assert(done_valid && !desc_ready)
            else $fatal(1, "Premature descriptor completion");

        @(negedge clk);
        done_ready = 1;
        #1;

        assert(desc_ready)
            else $fatal(1, "Commit handshake missing");

        @(posedge clk);
        #1;
        desc_valid = 0;
        done_ready = 0;

        assert(!done_valid && !dma_error)
            else $fatal(1, "Success path failed");

        $display("PASS: valid DMA execution");

        // Test 2: invalid length
        expect_invalid(0, 0, 0, 0, 1);
        expect_invalid(0, 4097, 0, 0, 1);
        $display("PASS: length validation");

        // Test 3: out-of-bounds device memory
        expect_invalid(4090, 16, 0, 0, 2);
        $display("PASS: bounds validation");

        // Test 4: invalid direction
        expect_invalid(0, 64, 2, 0, 3);
        $display("PASS: direction validation");

        // Test 5: descriptor not pending
        expect_invalid(0, 64, 0, 1, 4);
        $display("PASS: descriptor status validation");

        // Test 6: QEMU reports payload DMA error
        reset_dut();

        @(negedge clk);
        set_descriptor(64'h3000, 0, 64, 1, 0);
        desc_valid = 1;

        @(posedge clk);
        #1;
        assert(op_valid);

        @(negedge clk);
        op_ready = 1;

        @(posedge clk);
        #1;

        @(negedge clk);
        op_ready = 0;
        op_rsp_valid = 1;
        op_rsp_error = 1;

        @(posedge clk);
        #1;

        assert(dma_error && error_code == 5)
            else $fatal(1, "Transport error not detected");

        assert(!done_valid && !desc_ready)
            else $fatal(1, "Failed DMA was committed");

        $display("PASS: payload transport error");
        $display("PASS: RTL DMA Execute");
        $finish;
    end

    initial begin
        #10000;
        $fatal(1, "Test timeout");
    end

endmodule
