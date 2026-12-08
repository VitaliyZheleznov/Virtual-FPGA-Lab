module tb_vf_regs;

    timeunit 1ns;
    timeprecision 1ps;

    logic clk = 0;
    logic rst_n = 0;

    logic req = 0;
    logic wr = 0;
    logic [11:0] addr = 0;
    logic [31:0] wdata = 0;

    logic [31:0] rdata;
    logic ready;

    vf_regs dut (.*);

    always #5 clk = ~clk;

    initial begin
        // Reset
        repeat (2) @(negedge clk);
        rst_n = 1;

        // Read VERSION
        req = 1;
        wr = 0;
        addr = 12'h000;
        #1;

        assert (ready && rdata == 32'h00010000)
            else $fatal(1, "VERSION test failed");

        // Write SCRATCH
        @(negedge clk);
        req = 1;
        wr = 1;
        addr = 12'h004;
        wdata = 32'h12345678;

        @(negedge clk);
        req = 1;
        wr = 0;
        addr = 12'h004;
        #1;

        assert (rdata == 32'h12345678)
            else $fatal(1, "SCRATCH test failed");

        $display("PASS: VERSION and SCRATCH");
        $finish;
    end

endmodule
