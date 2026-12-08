module tb_vf_dma_fetch_error;

    timeunit 1ns;
    timeprecision 1ps;

    logic clk = 0;
    logic rst_n = 0;

    logic [63:0] ring_base = 64'h1000;
    logic [2:0] ring_tail = 3'd1;
    logic [2:0] fetch_index;

    logic req_valid;
    logic req_ready = 0;
    logic [63:0] req_addr;

    logic rsp_valid = 0;
    logic rsp_error = 0;
    logic [255:0] rsp_data = 0;

    logic desc_valid;
    logic desc_ready = 0;
    logic [255:0] desc_data;

    logic dma_error;

    vf_dma_fetch dut (.*);

    always #5 clk = ~clk;

    initial begin
        repeat (2) @(negedge clk);
        rst_n = 1;

        wait (req_valid);
        @(negedge clk);

        assert(req_addr == 64'h1000)
            else $fatal(1, "Wrong descriptor address");

        // QEMU accepts the request.
        req_ready = 1;

        @(negedge clk);
        req_ready = 0;

        // DMA read fails.
        rsp_valid = 1;
        rsp_error = 1;

        @(negedge clk);
        rsp_valid = 0;
        rsp_error = 0;

        assert(dma_error)
            else $fatal(1, "DMA error not latched");

        assert(fetch_index == 0)
            else $fatal(1, "Index advanced on error");

        assert(!req_valid && !desc_valid)
            else $fatal(1, "Unexpected request or descriptor");

        // ERROR must persist without reset.
        repeat (5) @(negedge clk);

        assert(dma_error && fetch_index == 0)
            else $fatal(1, "Error state not sticky");

        // Explicit recovery.
        rst_n = 0;
        @(negedge clk);
        rst_n = 1;

        assert(!dma_error)
            else $fatal(1, "Reset failed");

        // Descriptor is still pending, so retry is possible.
        wait (req_valid);

        assert(req_addr == 64'h1000)
            else $fatal(1, "Wrong retry address");

        $display("PASS: DMA fetch error recovery");
        $finish;
    end

    initial begin
        #1000;
        $fatal(1, "Test timeout");
    end

endmodule
