`include "tjs3_tn20_pkg.v"

/*
 * Map a Tag=00 1-tribble byte (111..TTT) to canonical slot index 0..26.
 * Matches g_slot_bytes[27] in src/tjs3_isa.c exactly.
 */
module tjs3_byte_to_slot (
    input  wire [7:0] b,
    output reg  [4:0] slot,
    output reg        valid
);
    always @(*) begin
        slot  = 5'd0;
        valid = 1'b1;
        case (b)
            8'h15: slot = 5'd0;   /* 111 */
            8'h14: slot = 5'd1;   /* 110 */
            8'h16: slot = 5'd2;   /* 11T */
            8'h11: slot = 5'd3;   /* 101 */
            8'h10: slot = 5'd4;   /* 100 */
            8'h12: slot = 5'd5;   /* 10T */
            8'h19: slot = 5'd6;   /* 1T1 */
            8'h18: slot = 5'd7;   /* 1T0 */
            8'h1A: slot = 5'd8;   /* 1TT */
            8'h05: slot = 5'd9;   /* 011 */
            8'h04: slot = 5'd10;  /* 010 */
            8'h06: slot = 5'd11;  /* 01T */
            8'h01: slot = 5'd12;  /* 001 */
            8'h00: slot = 5'd13;  /* 000 */
            8'h02: slot = 5'd14;  /* 00T */
            8'h09: slot = 5'd15;  /* 0T1 */
            8'h08: slot = 5'd16;  /* 0T0 */
            8'h0A: slot = 5'd17;  /* 0TT */
            8'h25: slot = 5'd18;  /* T11 */
            8'h24: slot = 5'd19;  /* T10 */
            8'h26: slot = 5'd20;  /* T1T */
            8'h21: slot = 5'd21;  /* T01 */
            8'h20: slot = 5'd22;  /* T00 */
            8'h22: slot = 5'd23;  /* T0T */
            8'h29: slot = 5'd24;  /* TT1 */
            8'h28: slot = 5'd25;  /* TT0 */
            8'h2A: slot = 5'd26;  /* TTT */
            default: begin
                slot  = 5'd0;
                valid = 1'b0;
            end
        endcase
    end
endmodule

/*
 * Validate raw 24-bit alias word {b2, b1, b0} (matches tjs3_alias_word_valid in tjs3_isa.c).
 * Forbids Tag=00 on b0 (prevents infinite alias recursion) and any NaN crumb.
 */
module tjs3_alias_word_check (
    input  wire [23:0] w,
    output wire        valid,
    output wire        is_3t
);
    wire [7:0] b0 = w[7:0];
    wire [7:0] b1 = w[15:8];
    wire [7:0] b2 = w[23:16];

    wire nan0 = ((b0[5:4] == 2'b11) || (b0[3:2] == 2'b11) || (b0[1:0] == 2'b11));
    wire nan1 = ((b1[5:4] == 2'b11) || (b1[3:2] == 2'b11) || (b1[1:0] == 2'b11));
    wire nan2 = ((b2[5:4] == 2'b11) || (b2[3:2] == 2'b11) || (b2[1:0] == 2'b11));

    wire ok_2t = (b0[7:6] == `TJS3_TAG_CONT) && !nan0 &&
                 (b1[7:6] == `TJS3_TAG_END)  && !nan1 &&
                 (b2 == 8'h00);
    wire ok_3t = (b0[7:6] == `TJS3_TAG_CONT) && !nan0 &&
                 (b1[7:6] == `TJS3_TAG_CONT) && !nan1 &&
                 (b2[7:6] == `TJS3_TAG_END)  && !nan2;

    assign valid = ok_2t || ok_3t;
    assign is_3t = ok_3t;
endmodule

/*
 * Combinational 12-trit BCT -> signed 20-bit binary integer [-265720, +265720]
 * Used ONLY at memory/PC/branch-offset/UART boundary (NOT in the ternary ALU!).
 */
module tjs3_bct12_to_s20 (
    input  wire [23:0] w,
    output reg  signed [19:0] val,
    output reg         is_err
);
    reg signed [19:0] acc;
    reg signed [19:0] p3;
    reg [1:0] t;
    integer k;
    always @(*) begin
        is_err = 1'b0;
        acc    = 20'sd0;
        p3     = 20'sd1;
        for (k = 0; k < 12; k = k + 1) begin
            t = w[2*k +: 2];
            if (t == `TJS3_TRIT_NAN) begin
                is_err = 1'b1;
            end else if (t == `TJS3_TRIT_POS) begin
                acc = acc + p3;
            end else if (t == `TJS3_TRIT_NEG) begin
                acc = acc - p3;
            end
            p3 = p3 + (p3 << 1); /* p3 * 3 */
        end
        val = acc;
    end
endmodule

/*
 * Small unsigned 5-bit binary (0..31) -> 12-trit BCT word LUT (0 LUT4-heavy division!)
 * Used by TRIT.LEN (0..12), CTZ3 (0..12), DEPTH (0..31).
 */
module tjs3_u5_to_bct12 (
    input  wire [4:0]  u,
    output reg  [23:0] w
);
    always @(*) begin
        case (u)
            5'd0:  w = 24'h000000; /* 0 */
            5'd1:  w = 24'h000001; /* 1 */
            5'd2:  w = 24'h000006; /* 1T */
            5'd3:  w = 24'h000004; /* 10 */
            5'd4:  w = 24'h000005; /* 11 */
            5'd5:  w = 24'h00001A; /* 1TT */
            5'd6:  w = 24'h000018; /* 1T0 */
            5'd7:  w = 24'h000019; /* 1T1 */
            5'd8:  w = 24'h000012; /* 10T */
            5'd9:  w = 24'h000010; /* 100 */
            5'd10: w = 24'h000011; /* 101 */
            5'd11: w = 24'h000016; /* 11T */
            5'd12: w = 24'h000014; /* 110 */
            5'd13: w = 24'h000015; /* 111 */
            5'd14: w = 24'h00006A; /* 1TTT */
            5'd15: w = 24'h000068; /* 1TT0 */
            5'd16: w = 24'h000069; /* 1TT1 */
            5'd17: w = 24'h000062; /* 1T0T */
            5'd18: w = 24'h000060; /* 1T00 */
            5'd19: w = 24'h000061; /* 1T01 */
            5'd20: w = 24'h000066; /* 1T1T */
            5'd21: w = 24'h000064; /* 1T10 */
            5'd22: w = 24'h000065; /* 1T11 */
            5'd23: w = 24'h00004A; /* 10TT */
            5'd24: w = 24'h000048; /* 10T0 */
            5'd25: w = 24'h000049; /* 10T1 */
            5'd26: w = 24'h000042; /* 100T */
            5'd27: w = 24'h000040; /* 1000 */
            5'd28: w = 24'h000041; /* 1001 */
            5'd29: w = 24'h000046; /* 101T */
            5'd30: w = 24'h000044; /* 1010 */
            5'd31: w = 24'h000045; /* 1011 */
        endcase
    end
endmodule

/*
 * Sequential signed 20-bit binary -> 12-trit BCT encoder (12 cycles, no binary divider).
 * Used ONLY for GET.TH / CTX.GET.EPC / CTX.GET.CAUSE / SYS_GETC return values.
 */
module tjs3_s20_to_bct12 (
    input  wire               clk,
    input  wire               rst_n,
    input  wire               start,
    input  wire signed [19:0] din,
    output reg  [23:0]        dout,
    output reg                done
);
    reg               busy;
    reg [3:0]         idx;
    reg signed [19:0] cur;
    reg [23:0]        acc;

    /* Combinational signed div/mod by 3 using constant multiplication or small restore */
    reg signed [19:0] q_next;
    reg [1:0]         trit_cur;
    reg signed [19:0] abs_c;
    reg signed [19:0] abs_q;
    reg [1:0]         abs_r;

    always @(*) begin
        if (cur < 20'sd0) abs_c = -cur;
        else              abs_c = cur;
        /* Exact divider-free /3 for 0 <= abs_c <= 265720: (abs_c * 349526) >> 20 */
        abs_q = ((({20'd0, abs_c} * 40'd349526) >> 20));
        abs_r = abs_c - (abs_q + (abs_q << 1));
        if (cur < 20'sd0) begin
            if (abs_r == 2'd0) begin
                trit_cur = `TJS3_TRIT_ZERO;
                q_next   = -abs_q;
            end else if (abs_r == 2'd1) begin
                trit_cur = `TJS3_TRIT_NEG;
                q_next   = -abs_q;
            end else begin
                trit_cur = `TJS3_TRIT_POS;
                q_next   = -(abs_q + 20'sd1);
            end
        end else begin
            if (abs_r == 2'd0) begin
                trit_cur = `TJS3_TRIT_ZERO;
                q_next   = abs_q;
            end else if (abs_r == 2'd1) begin
                trit_cur = `TJS3_TRIT_POS;
                q_next   = abs_q;
            end else begin
                trit_cur = `TJS3_TRIT_NEG;
                q_next   = abs_q + 20'sd1;
            end
        end
    end

    always @(posedge clk or negedge rst_n) begin
        if (!rst_n) begin
            busy <= 1'b0;
            idx  <= 4'd0;
            cur  <= 20'sd0;
            acc  <= 24'd0;
            dout <= 24'd0;
            done <= 1'b0;
        end else begin
            done <= 1'b0;
            if (!busy && start) begin
                busy <= 1'b1;
                idx  <= 4'd0;
                cur  <= din;
                acc  <= 24'd0;
            end else if (busy) begin
                acc[{idx, 1'b0} +: 2] <= trit_cur;
                cur <= q_next;
                if (idx == 4'd11) begin
                    busy <= 1'b0;
                    dout <= (acc & ~(24'h3 << 22)) | ({22'd0, trit_cur} << 22);
                    done <= 1'b1;
                end else begin
                    idx <= idx + 4'd1;
                end
            end
        end
    end
endmodule
