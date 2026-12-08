module tb_vf_dma_fetch;

    timeunit 1ns;
    timeprecision 1ps;

    logic clk = 0;
    logic rst_n = 0;

    logic [63:0] ring_base = 64'h1000;
    logic [2:0] ring_tail = 0;
    logic [2:0] fetch_index;

    logic req_valid;
    logic req_ready = 0;
    logic [63:0] req_addr;

    logic rsp_valid = 0;
    logic [255:0] rsp_data = 0;

    logic desc_valid;
    logic desc_ready = 0;
    logic [255:0] desc_data;

    vf_dma_fetch dut (.*);

    always #5 clk = ~clk;

    initial begin
        repeat (2) @(negedge clk);
        rst_n = 1;

        // One descriptor becomes available.
        ring_tail = 3'd1;

        wait (req_valid);
        #1;

        assert (req_addr == 64'h1000)
            else $fatal(1, "Wrong DMA address");

        // Backpressure: QEMU is not ready yet.
        repeat (3) @(negedge clk);

        assert (req_valid)
            else $fatal(1, "Request not held");

        // Accept the request.
        req_ready = 1;
        @(negedge clk);
        req_ready = 0;

        // QEMU responds with a 256-bit descriptor.
        rsp_data = 256'h12345678;
        rsp_valid = 1;

        @(negedge clk);
        rsp_valid = 0;

        assert (desc_valid)
            else $fatal(1, "Descriptor not valid");

        assert (desc_data == 256'h12345678)
            else $fatal(1, "Descriptor corrupted");

        // Consumer is not ready.
        repeat (2) @(negedge clk);

        assert (desc_valid && fetch_index == 0)
            else $fatal(1, "Descriptor was lost");

        // Consumer accepts the descriptor.
        desc_ready = 1;
        @(negedge clk);
        desc_ready = 0;

        assert (fetch_index == 1)
            else $fatal(1, "Fetch index not advanced");

        // Next descriptor.
        ring_tail = 3'd2;

        wait (req_valid);
        #1;

        assert (req_addr == 64'h1020)
            else $fatal(1, "Wrong second DMA address");

        $display("PASS: DMA descriptor fetch");
        $finish;
    end

endmodule
