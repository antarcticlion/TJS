// =============================================================================
// tb_tjs_ag32.v — Self-Checking Verilog-2001 Testbench for AG32 TJS Accelerator
// Run on Linux/WSL2:
//   iverilog -g2001 -Wall -o sim_ag32 rtl/*.v tb/tb_tjs_ag32.v && vvp sim_ag32
// =============================================================================
`timescale 1ns/1ps

module tb_tjs_ag32;
    reg         clk;
    reg         rst_n;
    reg  [1:0]  htrans;
    reg         hready;
    reg         hwrite;
    reg  [31:0] haddr;
    reg  [2:0]  hsize;
    reg  [2:0]  hburst;
    reg  [31:0] hwdata;
    wire        hreadyout;
    wire        hresp;
    wire [31:0] hrdata;

    integer pass_cnt;
    integer fail_cnt;
    reg [31:0] rdat;

    tjs_ag32_ahb_top dut (
        .sys_clock         (clk),
        .resetn            (rst_n),
        .mem_ahb_htrans    (htrans),
        .mem_ahb_hready    (hready),
        .mem_ahb_hwrite    (hwrite),
        .mem_ahb_haddr     (haddr),
        .mem_ahb_hsize     (hsize),
        .mem_ahb_hburst    (hburst),
        .mem_ahb_hwdata    (hwdata),
        .mem_ahb_hreadyout (hreadyout),
        .mem_ahb_hresp     (hresp),
        .mem_ahb_hrdata    (hrdata)
    );

    initial clk = 1'b0;
    always #2 clk = ~clk; // 250 MHz (matches AG32 248 MHz AHB)

    task ahb_write;
        input [31:0] addr;
        input [31:0] data;
        begin
            @(negedge clk);
            htrans = 2'b10; // NONSEQ
            hwrite = 1'b1;
            haddr  = addr;
            hsize  = 3'b010;
            @(posedge clk);
            @(negedge clk);
            htrans = 2'b00; // IDLE
            hwrite = 1'b0;
            hwdata = data;
            @(posedge clk);
        end
    endtask

    task ahb_read;
        input  [31:0] addr;
        output [31:0] data;
        begin
            @(negedge clk);
            htrans = 2'b10; // NONSEQ
            hwrite = 1'b0;
            haddr  = addr;
            hsize  = 3'b010;
            @(posedge clk);
            @(negedge clk);
            htrans = 2'b00;
            #1;
            data = hrdata;
            @(posedge clk);
        end
    endtask

    task check_eq;
        input [31:0] got;
        input [31:0] exp;
        input [255:0] label;
        begin
            if (got === exp) begin
                pass_cnt = pass_cnt + 1;
            end else begin
                fail_cnt = fail_cnt + 1;
                $display("[FAIL] %0s : got=0x%08X exp=0x%08X", label, got, exp);
            end
        end
    endtask

    initial begin
        pass_cnt = 0; fail_cnt = 0;
        rst_n  = 1'b0;
        htrans = 2'b00; hready = 1'b1; hwrite = 1'b0;
        haddr  = 32'd0; hsize  = 3'b010; hburst = 3'b000; hwdata = 32'd0;

        repeat (4) @(posedge clk);
        rst_n = 1'b1;
        repeat (2) @(posedge clk);

        // [1] Version ID check
        ahb_read(32'h6000_003C, rdat);
        check_eq(rdat, 32'h544A_0100, "IP_VERSION");

        // [2] Multi-byte subtraction: 10000 - 9999 == +1
        // 10000 in BCT: [0x44 (+3), 0x45 (+4), 0x5A (+13 -> wait: 10000 = 13*729 + 19*27 + 10)]
        // Exact BCT for 10000:
        //   10000 = 27*370 + 10  -> byte0 = +10 (0t+0+ = 0x11 -> CONT 0x51)
        //   370   = 27*14  - 8   -> byte1 = -8  (0t-0+ = 0x21 -> CONT 0x61)
        //   14    = 27*1   - 13  -> byte2 = -13 (0t--- = 0x2A -> CONT 0x6A)
        //   1     = +1           -> byte3 = +1  (0t00+ = 0x01 -> END  0x01)
        // Exact BCT for 9999:
        //   9999  = 27*370 + 9   -> byte0 = +9  (0t+00 = 0x10 -> CONT 0x50)
        //   same upper bytes: 0x61, 0x6A, 0x01
        ahb_write(32'h6000_0000, 32'h0000_0003); // clear + sub_mode=1
        ahb_write(32'h6000_000C, 32'h0000_5051); // byte0: 10 - 9 = +1 (0x01)
        ahb_read (32'h6000_0010, rdat); check_eq(rdat & 8'h3F, 32'h01, "10000-9999 byte0");
        ahb_write(32'h6000_000C, 32'h0000_6161); // byte1: (-8)-(-8)=0
        ahb_read (32'h6000_0010, rdat); check_eq(rdat & 8'h3F, 32'h00, "10000-9999 byte1");
        ahb_write(32'h6000_000C, 32'h0000_6A6A); // byte2: 0
        ahb_read (32'h6000_0010, rdat); check_eq(rdat & 8'h3F, 32'h00, "10000-9999 byte2");
        ahb_write(32'h6000_000C, 32'h0001_0101); // byte3 (MSB): 0
        ahb_read (32'h6000_0010, rdat); check_eq(rdat & 8'h3F, 32'h00, "10000-9999 byte3");
        ahb_read (32'h6000_0000, rdat);
        check_eq((rdat >> 2) & 32'h3, 32'h1, "sign_add == +1");
        check_eq((rdat >> 4) & 32'h3, 32'h1, "sign_cmp(10000,9999) == +1");

        // [3] THY-001 Bochvar strict NaN propagation in TLA
        ahb_write(32'h6000_0000, 32'h0000_0001); // clear
        // byte_a = 0b00_00_11_10 (trit1=NaN, trit0=-1), byte_b = 0b00_00_10_01 (trit1=-1, trit0=+1)
        ahb_write(32'h6000_000C, 32'h0001_090E);
        ahb_read (32'h6000_0014, rdat);
        check_eq(rdat, 32'hFFFF_FFFF, "THY-001 Bochvar NaN -> ALL TLA=0xFF");

        // [4] THY-002 DETP / DETN effective trit length (0t+0-0 -> 0t++-+)
        // 0t+0-0: byte0 = 0t0-0 = 6'b00_10_00 = 0x08 (CONT 0x48), byte1 = 0t00+ = 0x01 (END)
        ahb_write(32'h6000_0000, 32'h0000_0001); // clear
        ahb_write(32'h6000_000C, 32'h0000_0048); // non-MSB byte0: all 3 trits masked -> 0t+-+ = 0x19
        ahb_read (32'h6000_0018, rdat);
        check_eq((rdat >> 8) & 32'h3F, 32'h19, "THY-002 DETP byte0 == 0t+-+");
        ahb_write(32'h6000_000C, 32'h0001_0001); // MSB byte1 = 0t00+: only trit0 active -> 0t00+ = 0x01
        ahb_read (32'h6000_0018, rdat);
        check_eq((rdat >> 8) & 32'h3F, 32'h01, "THY-002 DETP byte1 == 0t00+");

        // [5] Codec round-trip: encode -13 and decode +10 (0x11)
        ahb_write(32'h6000_001C, (32'h13 << 8) | 32'h11); // bin_in=-13 (5'b10011), tribble_in=+10
        ahb_read (32'h6000_001C, rdat);
        check_eq(rdat & 32'h1F, 32'd10, "CODEC decode +10");
        check_eq((rdat >> 8) & 32'h3F, 32'h2A, "CODEC encode -13 == 0t---");

        // [6] 12-trit Barrel Shifter (THY-004): 5 (0t+-- = 0x1A) SHR.T 1 == 2 (0t+- = 0x06)
        ahb_write(32'h6000_0020, 32'h0000_001A); // 5 = 9 - 3 - 1 = 0t+-- (01_10_10 = 0x1A)
        ahb_write(32'h6000_0024, 32'h0000_0011); // dir_right=1, k=1, mode=0
        ahb_read (32'h6000_0028, rdat);
        check_eq(rdat & 32'hFFFFFF, 32'h0000_0006, "THY-004 SHR.T(5, 1) == 2 (0t+-)");

        $display("=== tb_tjs_ag32 RESULT: %0d PASSED, %0d FAILED ===", pass_cnt, fail_cnt);
        if (fail_cnt != 0) $finish;
        $finish;
    end
endmodule
