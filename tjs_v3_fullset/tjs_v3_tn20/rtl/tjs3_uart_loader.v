/*
 * tjs3_uart_loader.v — Hardware UART .tj3 Binary Bootloader for Tang Nano 20K
 *
 * Upload arbitrary .tj3 binaries over 115200 bps UART without FPGA resynthesis!
 *
 * Wire Protocol:
 *   1. Host sends 4-byte non-ASCII sync prefix: 0xAA, 0x55, 0xAA, 0x55
 *      (Normal ASCII terminal traffic 0x00..0x7F can never trigger it.)
 *   2. Host sends raw .tj3 binary bytes verbatim:
 *      - 64-byte TJV3 header (validates magic="TJV3", v3.0, header_size=64,
 *        entry_off=0, code_off=64, code_size<=CODE_BYTES, data_words<=DATA_WORDS)
 *      - `code_size` bytes -> streamed directly into Code BSRAM
 *      - `4 * data_words` bytes (LE 32-bit -> 24-bit words) -> streamed into Data BSRAM
 *   3. Loader computes IEEE 802.3 CRC-32 over payload bytes [64 .. end] in hardware
 *      (1-cycle combinational 8-bit XOR tree, ~60 LUT4, 0 dividers).
 *   4. Loader clears remaining Data BSRAM [data_words .. DATA_WORDS-1] to 24'h000000
 *      so every run starts with deterministic zeroed BSS/stack RAM.
 *   5. Reply & Reboot:
 *      - Valid: sends "OK\n" over UART TX, latches `code_limit_o <= hdr_code_size`,
 *        pulses `core_rst_n_o = 0` cleanly, and releases core to boot from PC=0!
 *      - Error / Timeout: sends "ER\n" over UART TX and releases loader without
 *        corrupting `code_limit_o` (unless partial write occurred, keeps safe state).
 */
module tjs3_uart_loader #(
    parameter CODE_BYTES    = 16384,
    parameter DATA_WORDS    = 4096,
    parameter DEFAULT_CSIZE = 16384,
    parameter TIMEOUT_CLKS  = 27000000 /* 1.0 s @ 27 MHz */
) (
    input  wire        clk,
    input  wire        rst_n,
    /* UART PHY channel (from tjs3_wb_uart) */
    input  wire        rx_valid,
    input  wire [7:0]  rx_data,
    output reg         rx_ack,
    output reg         tx_valid,
    output reg  [7:0]  tx_data,
    input  wire        tx_ready,
    /* Core & BSRAM control */
    output reg         ldr_active,
    output wire        core_rst_n_o,
    output reg  [19:0] code_limit_o,
    /* Code BSRAM write port */
    output reg         code_we,
    output reg  [13:0] code_waddr,
    output reg  [7:0]  code_wdata,
    /* Data BSRAM write port */
    output reg         data_we,
    output reg  [11:0] data_waddr,
    output reg  [23:0] data_wdata,
    /* Status indicator */
    output reg         last_load_ok,
    output reg         last_load_err
);
    /* IEEE 802.3 CRC-32 1-byte update (pure combinational XOR tree, Verilog-2001) */
    function [31:0] crc32_byte;
        input [31:0] crc_in;
        input [7:0]  din;
        reg   [31:0] c;
        integer      b;
        begin
            c = crc_in ^ {24'd0, din};
            for (b = 0; b < 8; b = b + 1) begin
                if (c[0]) c = (c >> 1) ^ 32'hEDB88320;
                else      c = (c >> 1);
            end
            crc32_byte = c;
        end
    endfunction

    localparam ST_IDLE       = 4'd0;
    localparam ST_HDR        = 4'd1;
    localparam ST_HDR_CHECK  = 4'd2;
    localparam ST_CODE       = 4'd3;
    localparam ST_DATA       = 4'd4;
    localparam ST_CLEAR_BSS  = 4'd5;
    localparam ST_CRC_CHECK  = 4'd6;
    localparam ST_REPLY      = 4'd7;
    localparam ST_REBOOT     = 4'd8;

    reg [3:0]  state;
    reg [1:0]  sync_cnt;      /* 0..3 matching 0xAA, 0x55, 0xAA, 0x55 */
    reg        rx_prev_ack;   /* Prevent double-consuming same rx_valid pulse */
    reg [25:0] timeout_cnt;

    /* Parsed .tj3 header fields */
    reg [5:0]  hdr_idx;       /* 0..63 */
    reg        hdr_bad;
    reg [31:0] hdr_entry;
    reg [31:0] hdr_code_off;
    reg [31:0] hdr_code_size;
    reg [31:0] hdr_data_off;
    reg [31:0] hdr_data_words;
    reg [31:0] hdr_crc32;

    /* Streaming counters & CRC */
    reg [15:0] code_cnt;
    reg [13:0] word_cnt;
    reg [1:0]  wbyte_idx;     /* 0..3 within each 32-bit LE word */
    reg [23:0] wbuf;
    reg [12:0] clr_idx;
    reg [31:0] crc_reg;

    /* Reply & reboot pulse */
    reg        reply_is_ok;
    reg [1:0]  reply_idx;     /* 0='O'/'E', 1='K'/'R', 2='\n' */
    reg [2:0]  reboot_cnt;

    /* Hold core in reset whenever loader is active OR during reboot pulse */
    assign core_rst_n_o = rst_n && !ldr_active && (state != ST_REBOOT);

    wire rx_fresh = rx_valid && !rx_ack && !rx_prev_ack; /* rx_valid is still 1 in the clock where rx_ack is 1 */

    always @(posedge clk or negedge rst_n) begin
        if (!rst_n) begin
            state          <= ST_IDLE;
            sync_cnt       <= 2'd0;
            rx_ack         <= 1'b0;
            rx_prev_ack    <= 1'b0;
            tx_valid       <= 1'b0;
            tx_data        <= 8'd0;
            ldr_active     <= 1'b0;
            code_limit_o   <= DEFAULT_CSIZE[19:0];
            code_we        <= 1'b0;
            code_waddr     <= 14'd0;
            code_wdata     <= 8'd0;
            data_we        <= 1'b0;
            data_waddr     <= 12'd0;
            data_wdata     <= 24'd0;
            last_load_ok   <= 1'b0;
            last_load_err  <= 1'b0;
            timeout_cnt    <= 26'd0;
            hdr_idx        <= 6'd0;
            hdr_bad        <= 1'b0;
            hdr_entry      <= 32'd0;
            hdr_code_off   <= 32'd0;
            hdr_code_size  <= 32'd0;
            hdr_data_off   <= 32'd0;
            hdr_data_words <= 32'd0;
            hdr_crc32      <= 32'd0;
            code_cnt       <= 16'd0;
            word_cnt       <= 14'd0;
            wbyte_idx      <= 2'd0;
            wbuf           <= 24'd0;
            clr_idx        <= 13'd0;
            crc_reg        <= 32'hFFFFFFFF;
            reply_is_ok    <= 1'b0;
            reply_idx      <= 2'd0;
            reboot_cnt     <= 3'd0;
        end else begin
            rx_ack      <= 1'b0;
            rx_prev_ack <= rx_ack;
            tx_valid    <= 1'b0;
            code_we     <= 1'b0;
            data_we     <= 1'b0;

            case (state)
                /* ---- 1. Snoop for 4-byte non-ASCII sync: AA 55 AA 55 ---- */
                ST_IDLE: begin
                    ldr_active <= 1'b0;
                    if (rx_fresh) begin
                        if (sync_cnt == 2'd0) begin
                            if (rx_data == 8'hAA) begin
                                rx_ack   <= 1'b1;
                                sync_cnt <= 2'd1;
                            end
                        end else if (sync_cnt == 2'd1) begin
                            if (rx_data == 8'h55) begin
                                rx_ack   <= 1'b1;
                                sync_cnt <= 2'd2;
                            end else if (rx_data == 8'hAA) begin
                                rx_ack   <= 1'b1;
                                sync_cnt <= 2'd1;
                            end else begin
                                sync_cnt <= 2'd0;
                            end
                        end else if (sync_cnt == 2'd2) begin
                            if (rx_data == 8'hAA) begin
                                rx_ack   <= 1'b1;
                                sync_cnt <= 2'd3;
                            end else begin
                                sync_cnt <= 2'd0;
                            end
                        end else begin
                            if (rx_data == 8'h55) begin
                                /* Sync locked! Take ownership of UART + BSRAM + hold core reset */
                                rx_ack         <= 1'b1;
                                sync_cnt       <= 2'd0;
                                ldr_active     <= 1'b1;
                                hdr_idx        <= 6'd0;
                                hdr_bad        <= 1'b0;
                                hdr_entry      <= 32'd0;
                                hdr_code_off   <= 32'd0;
                                hdr_code_size  <= 32'd0;
                                hdr_data_off   <= 32'd0;
                                hdr_data_words <= 32'd0;
                                hdr_crc32      <= 32'd0;
                                crc_reg        <= 32'hFFFFFFFF;
                                timeout_cnt    <= 26'd0;
                                state          <= ST_HDR;
                            end else if (rx_data == 8'hAA) begin
                                rx_ack   <= 1'b1;
                                sync_cnt <= 2'd1;
                            end else begin
                                sync_cnt <= 2'd0;
                            end
                        end
                    end
                end

                /* ---- 2. Receive 64-byte TJV3 Header ---- */
                ST_HDR: begin
                    if (rx_fresh) begin
                        rx_ack      <= 1'b1;
                        timeout_cnt <= 26'd0;
                        case (hdr_idx)
                            6'd0: if (rx_data != 8'h54) hdr_bad <= 1'b1; /* 'T' */
                            6'd1: if (rx_data != 8'h4A) hdr_bad <= 1'b1; /* 'J' */
                            6'd2: if (rx_data != 8'h56) hdr_bad <= 1'b1; /* 'V' */
                            6'd3: if (rx_data != 8'h33) hdr_bad <= 1'b1; /* '3' */
                            6'd4: if (rx_data != 8'd3)  hdr_bad <= 1'b1; /* isa_major = 3 */
                            6'd5: if (rx_data != 8'd0)  hdr_bad <= 1'b1; /* isa_minor = 0 */
                            6'd6: if (rx_data != 8'd64) hdr_bad <= 1'b1; /* header_size lo = 64 */
                            6'd7: if (rx_data != 8'd0)  hdr_bad <= 1'b1; /* header_size hi = 0 */
                            /* entry_off [12..15] */
                            6'd12: hdr_entry[7:0]   <= rx_data;
                            6'd13: hdr_entry[15:8]  <= rx_data;
                            6'd14: hdr_entry[23:16] <= rx_data;
                            6'd15: hdr_entry[31:24] <= rx_data;
                            /* code_off [16..19] */
                            6'd16: hdr_code_off[7:0]   <= rx_data;
                            6'd17: hdr_code_off[15:8]  <= rx_data;
                            6'd18: hdr_code_off[23:16] <= rx_data;
                            6'd19: hdr_code_off[31:24] <= rx_data;
                            /* code_size [20..23] */
                            6'd20: hdr_code_size[7:0]   <= rx_data;
                            6'd21: hdr_code_size[15:8]  <= rx_data;
                            6'd22: hdr_code_size[23:16] <= rx_data;
                            6'd23: hdr_code_size[31:24] <= rx_data;
                            /* data_off [24..27] */
                            6'd24: hdr_data_off[7:0]   <= rx_data;
                            6'd25: hdr_data_off[15:8]  <= rx_data;
                            6'd26: hdr_data_off[23:16] <= rx_data;
                            6'd27: hdr_data_off[31:24] <= rx_data;
                            /* data_words [28..31] */
                            6'd28: hdr_data_words[7:0]   <= rx_data;
                            6'd29: hdr_data_words[15:8]  <= rx_data;
                            6'd30: hdr_data_words[23:16] <= rx_data;
                            6'd31: hdr_data_words[31:24] <= rx_data;
                            /* payload_crc32 [32..35] */
                            6'd32: hdr_crc32[7:0]   <= rx_data;
                            6'd33: hdr_crc32[15:8]  <= rx_data;
                            6'd34: hdr_crc32[23:16] <= rx_data;
                            6'd35: hdr_crc32[31:24] <= rx_data;
                            default: ; /* flags & prog_name */
                        endcase

                        if (hdr_idx == 6'd63) begin
                            state <= ST_HDR_CHECK;
                        end else begin
                            hdr_idx <= hdr_idx + 6'd1;
                        end
                    end else if (timeout_cnt >= TIMEOUT_CLKS) begin
                        reply_is_ok   <= 1'b0;
                        reply_idx     <= 2'd0;
                        last_load_ok  <= 1'b0;
                        last_load_err <= 1'b1;
                        state         <= ST_REPLY;
                    end else begin
                        timeout_cnt <= timeout_cnt + 26'd1;
                    end
                end

                ST_HDR_CHECK: begin
                    if (hdr_bad ||
                        hdr_entry != 32'd0 ||
                        hdr_code_off != 32'd64 ||
                        hdr_code_size == 32'd0 ||
                        hdr_code_size > CODE_BYTES ||
                        hdr_data_off != (32'd64 + hdr_code_size) ||
                        hdr_data_words > DATA_WORDS) begin
                        reply_is_ok   <= 1'b0;
                        reply_idx     <= 2'd0;
                        last_load_ok  <= 1'b0;
                        last_load_err <= 1'b1;
                        state         <= ST_REPLY;
                    end else begin
                        code_cnt    <= 16'd0;
                        word_cnt    <= 14'd0;
                        wbyte_idx   <= 2'd0;
                        wbuf        <= 24'd0;
                        timeout_cnt <= 26'd0;
                        state       <= ST_CODE;
                    end
                end

                /* ---- 3. Stream Code Bytes into Code BSRAM + CRC-32 ---- */
                ST_CODE: begin
                    if (rx_fresh) begin
                        rx_ack      <= 1'b1;
                        timeout_cnt <= 26'd0;
                        code_we     <= 1'b1;
                        code_waddr  <= code_cnt[13:0];
                        code_wdata  <= rx_data;
                        crc_reg     <= crc32_byte(crc_reg, rx_data);
                        if ({16'd0, code_cnt} + 32'd1 >= hdr_code_size) begin
                            if (hdr_data_words == 32'd0) begin
                                clr_idx <= 13'd0;
                                state   <= ST_CLEAR_BSS;
                            end else begin
                                state <= ST_DATA;
                            end
                        end else begin
                            code_cnt <= code_cnt + 16'd1;
                        end
                    end else if (timeout_cnt >= TIMEOUT_CLKS) begin
                        reply_is_ok   <= 1'b0;
                        reply_idx     <= 2'd0;
                        last_load_ok  <= 1'b0;
                        last_load_err <= 1'b1;
                        state         <= ST_REPLY;
                    end else begin
                        timeout_cnt <= timeout_cnt + 26'd1;
                    end
                end

                /* ---- 4. Stream Data Words (4B LE -> 24-bit) into Data BSRAM + CRC-32 ---- */
                ST_DATA: begin
                    if (rx_fresh) begin
                        rx_ack      <= 1'b1;
                        timeout_cnt <= 26'd0;
                        crc_reg     <= crc32_byte(crc_reg, rx_data);
                        if (wbyte_idx == 2'd0) begin
                            wbuf[7:0] <= rx_data;
                            wbyte_idx <= 2'd1;
                        end else if (wbyte_idx == 2'd1) begin
                            wbuf[15:8] <= rx_data;
                            wbyte_idx  <= 2'd2;
                        end else if (wbyte_idx == 2'd2) begin
                            wbuf[23:16] <= rx_data;
                            wbyte_idx   <= 2'd3;
                        end else begin
                            /* Byte 3 (ignored MSB, already fed to CRC-32) -> commit 24-bit word */
                            data_we    <= 1'b1;
                            data_waddr <= word_cnt[11:0];
                            data_wdata <= wbuf;
                            wbyte_idx  <= 2'd0;
                            if ({18'd0, word_cnt} + 32'd1 >= hdr_data_words) begin
                                clr_idx <= hdr_data_words[12:0];
                                state   <= ST_CLEAR_BSS;
                            end else begin
                                word_cnt <= word_cnt + 14'd1;
                            end
                        end
                    end else if (timeout_cnt >= TIMEOUT_CLKS) begin
                        reply_is_ok   <= 1'b0;
                        reply_idx     <= 2'd0;
                        last_load_ok  <= 1'b0;
                        last_load_err <= 1'b1;
                        state         <= ST_REPLY;
                    end else begin
                        timeout_cnt <= timeout_cnt + 26'd1;
                    end
                end

                /* ---- 5. Zero Remaining Data BSRAM [data_words .. DATA_WORDS-1] ---- */
                ST_CLEAR_BSS: begin
                    if ({19'd0, clr_idx} >= DATA_WORDS) begin
                        state <= ST_CRC_CHECK;
                    end else begin
                        data_we    <= 1'b1;
                        data_waddr <= clr_idx[11:0];
                        data_wdata <= 24'd0;
                        clr_idx    <= clr_idx + 13'd1;
                    end
                end

                /* ---- 6. Verify IEEE 802.3 CRC-32 ---- */
                ST_CRC_CHECK: begin
                    if (hdr_crc32 == 32'd0 || (crc_reg ^ 32'hFFFFFFFF) == hdr_crc32) begin
                        code_limit_o  <= hdr_code_size[19:0];
                        reply_is_ok   <= 1'b1;
                        last_load_ok  <= 1'b1;
                        last_load_err <= 1'b0;
                    end else begin
                        reply_is_ok   <= 1'b0;
                        last_load_ok  <= 1'b0;
                        last_load_err <= 1'b1;
                    end
                    reply_idx <= 2'd0;
                    state     <= ST_REPLY;
                end

                /* ---- 7. Send "OK\n" or "ER\n" over UART TX ---- */
                ST_REPLY: begin
                    if (tx_ready && !tx_valid) begin
                        tx_valid <= 1'b1;
                        if (reply_idx == 2'd0) begin
                            tx_data   <= reply_is_ok ? "O" : "E";
                            reply_idx <= 2'd1;
                        end else if (reply_idx == 2'd1) begin
                            tx_data   <= reply_is_ok ? "K" : "R";
                            reply_idx <= 2'd2;
                        end else begin
                            tx_data    <= 8'h0A;
                            reboot_cnt <= 3'd0;
                            state      <= ST_REBOOT;
                        end
                    end
                end

                /* ---- 8. Wait for TX idle & pulse core_rst_n_o cleanly ---- */
                ST_REBOOT: begin
                    if (tx_ready) begin
                        if (reboot_cnt == 3'd4) begin
                            ldr_active <= 1'b0;
                            state      <= ST_IDLE;
                        end else begin
                            reboot_cnt <= reboot_cnt + 3'd1;
                        end
                    end
                end

                default: state <= ST_IDLE;
            endcase
        end
    end
endmodule
