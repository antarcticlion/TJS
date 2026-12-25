/*
 * tjs3p_loader.v - loads .tj3 files from the boot ROM or the UART, writing through the Wishbone bus (Verilog-2001)
 * The protocol is that of tjs3_uart_loader.v: AA 55 AA 55, then the file; the answer is "OK\n" or "ER\n".
 * Smaller than that one: the header is checked word by word in one shift register, and the CRC-32 takes one bit for each clock.
 * After a reset the loader takes the file in the boot ROM (2^BOOT_AW bytes; no ROM if BOOT_HEX is "") and starts it without an answer on the UART.
 * If the ROM holds no valid file, the core stays in reset until a program has come through the UART.
 * A file with a bad header leaves the old program in place; a failure after that keeps the core in reset.
 */
module tjs3p_loader #(parameter CODE_BYTES = 262144, parameter DATA_AW = 16, parameter TMO_W = 25, parameter BOOT_AW = 14, parameter BOOT_HEX = "") (
    input  wire        clk,
    input  wire        rst_n,
    input  wire        rx_valid,
    input  wire [7:0]  rx_data,
    output reg         rx_ack,
    output reg         tx_valid,
    output reg  [7:0]  tx_data,
    input  wire        tx_ready,
    output reg         active,          /* the loader owns the UART and the bus */
    output wire        core_rst_n,
    output reg  [19:0] code_limit,
    output reg         ok,
    output reg         err,
    output reg         wb_stb_o,
    output reg  [23:2] wb_adr_o,
    output reg  [3:0]  wb_sel_o,
    output reg  [31:0] wb_dat_o,
    input  wire        wb_ack_i
);
    localparam IDLE = 3'd0, HDR = 3'd1, CODE = 3'd2, DATA = 3'd3, CLR = 3'd4, CHK = 3'd5, REPLY = 3'd6, BOOT = 3'd7;
    reg [2:0]  st;
    reg [1:0]  sync, rp;
    reg [TMO_W-1:0] tmo;
    reg [19:0] n;                       /* bytes or words done */
    reg [31:0] sh, crc, want;
    reg [19:0] csz;
    reg [DATA_AW:0] dsz;
    reg [3:0]  cb;                      /* CRC bits to do */
    reg [7:0]  cs;
    reg        run, bad;
    assign core_rst_n = rst_n & run & !active;
    /* the boot ROM takes the place of the UART after a reset: a new byte is there two clocks after the last one was taken */
    localparam ROM = BOOT_HEX != "";
    reg        rom, rom_v;
    wire [7:0] rom_d;
    wire [7:0] d = rom ? rom_d : rx_data;
    wire fresh = (rom ? rom_v : rx_valid & !rx_ack) & (cb == 4'd0) & !wb_stb_o;
    wire take  = fresh & (st == HDR | st == CODE | st == DATA);
    generate if (BOOT_HEX != "") begin : g_rom
        reg [BOOT_AW-1:0] ra;
        always @(posedge clk or negedge rst_n) if (!rst_n) ra <= {BOOT_AW{1'b0}}; else if (take & rom) ra <= ra + 1'b1;
        tjs3p_rom #(.A(BOOT_AW), .HEX(BOOT_HEX)) u_rom (.clk(clk), .ra(ra), .rd(rom_d));
    end else begin : g_none
        assign rom_d = 8'd0;
    end endgenerate
    wire [31:0] w = {d, sh[31:8]};
    wire w4 = take & (n[1:0] == 2'd3);
    wire [19:0] n1 = n + 20'd1;
    wire fb = crc[0] ^ cs[0];
    wire [31:0] exp0 = (n[5:2] == 4'd0) ? 32'h33564A54 : (n[5:2] == 4'd1) ? 32'h00400003 : (n[5:2] == 4'd3) ? 32'd0 : (n[5:2] == 4'd4) ? 32'd64 : {12'd0, csz + 20'd64};
    wire chk = (n[5:2] == 4'd0) | (n[5:2] == 4'd1) | (n[5:2] == 4'd3) | (n[5:2] == 4'd4) | (n[5:2] == 4'd6);
    always @(posedge clk or negedge rst_n) begin
        if (!rst_n) begin
            st <= ROM ? HDR : IDLE; rom <= ROM; rom_v <= 1'b0; sync <= 2'd0; rp <= 2'd0; tmo <= {TMO_W{1'b0}}; n <= 20'd0; sh <= 32'd0; crc <= 32'hFFFFFFFF; want <= 32'd0; csz <= 20'd0; dsz <= {(DATA_AW+1){1'b0}}; cb <= 4'd0; cs <= 8'd0;
            run <= 1'b0; bad <= 1'b0; rx_ack <= 1'b0; tx_valid <= 1'b0; tx_data <= 8'd0; active <= ROM; code_limit <= 20'd0; ok <= 1'b0; err <= 1'b0;
            wb_stb_o <= 1'b0; wb_adr_o <= 22'd0; wb_sel_o <= 4'd0; wb_dat_o <= 32'd0;
        end else begin
            rx_ack <= take & !rom; rom_v <= rom & !take; tx_valid <= 1'b0;
            if (wb_ack_i) wb_stb_o <= 1'b0;
            if (cb != 4'd0) begin cb <= cb - 4'd1; cs <= cs >> 1; crc <= {1'b0, crc[31:1]} ^ (fb ? 32'hEDB88320 : 32'd0); end
            if (take) begin sh <= w; tmo <= {TMO_W{1'b0}}; n <= n1; if (st != HDR) begin cb <= 4'd8; cs <= d; end end
            else if (st == HDR | st == CODE | st == DATA) begin
                tmo <= tmo + 1'b1;
                if (&tmo) begin bad <= 1'b1; rp <= 2'd0; st <= REPLY; end
            end
            case (st)
                IDLE: if (rx_valid & !rx_ack) begin                             /* other bytes are for the program */
                    if (rx_data == (sync[0] ? 8'h55 : 8'hAA)) begin
                        rx_ack <= 1'b1; sync <= sync + 2'd1;
                        if (sync == 2'd3) begin active <= 1'b1; st <= HDR; n <= 20'd0; bad <= 1'b0; crc <= 32'hFFFFFFFF; tmo <= {TMO_W{1'b0}}; end
                    end else if (rx_data == 8'hAA) begin rx_ack <= 1'b1; sync <= 2'd1; end
                    else sync <= 2'd0;
                end
                HDR: if (w4) begin
                    if (chk & w != exp0) bad <= 1'b1;
                    if (n[5:2] == 4'd5) begin csz <= w[19:0]; if (w == 32'd0 | w > CODE_BYTES) bad <= 1'b1; end
                    if (n[5:2] == 4'd7) begin dsz <= w[DATA_AW:0]; if (w > (32'd1 << DATA_AW)) bad <= 1'b1; end
                    if (n[5:2] == 4'd8) want <= w;
                    if (n[5:2] == 4'd15) begin n <= 20'd0; if (bad) begin rp <= 2'd0; st <= REPLY; end else begin run <= 1'b0; st <= CODE; end end
                end
                CODE: if (take) begin
                    wb_stb_o <= 1'b1; wb_adr_o <= {4'd0, n[19:2]}; wb_sel_o <= 4'd1 << n[1:0]; wb_dat_o <= {4{d}};
                    if (n1 == csz) begin n <= 20'd0; sync <= 2'd0; st <= (dsz == 0) ? CLR : DATA; end
                end
                DATA: if (take) begin                                           /* sync counts the bytes, n the words */
                    n <= n; sync <= sync + 2'd1;
                    if (sync == 2'd3) begin
                        wb_stb_o <= 1'b1; wb_adr_o <= {4'h4, 2'd0, n[15:0]}; wb_sel_o <= 4'hF; n <= n1;
                        wb_dat_o <= {2'b00, w[23:18], 2'b00, w[17:12], 2'b00, w[11:6], 2'b00, w[5:0]};
                        if (n1[DATA_AW:0] == dsz) st <= CLR;
                    end
                end
                CLR: if (!wb_stb_o) begin
                    if (n[DATA_AW]) st <= CHK;
                    else begin wb_stb_o <= 1'b1; wb_adr_o <= {4'h4, 2'd0, n[15:0]}; wb_sel_o <= 4'hF; wb_dat_o <= 32'd0; n <= n1; end
                end
                CHK: if (cb == 4'd0) begin
                    if (want == 32'd0 | ~crc == want) begin code_limit <= csz; run <= 1'b1; end else bad <= 1'b1;
                    rp <= 2'd0; st <= REPLY;
                end
                REPLY: if (rom) begin rom <= 1'b0; ok <= !bad; active <= 1'b0; sync <= 2'd0; st <= IDLE; end       /* no answer: nobody sent this file */
                else if (tx_ready & !tx_valid & !wb_stb_o) begin
                    ok <= !bad; err <= bad; tx_valid <= 1'b1; rp <= rp + 2'd1;
                    tx_data <= (rp == 2'd0) ? (bad ? "E" : "O") : (rp == 2'd1) ? (bad ? "R" : "K") : 8'h0A;
                    if (rp == 2'd2) begin sync <= 2'd0; st <= BOOT; end
                end
                BOOT: if (tx_ready & !tx_valid) begin active <= 1'b0; st <= IDLE; end      /* the answer has been sent */
            endcase
        end
    end
endmodule
