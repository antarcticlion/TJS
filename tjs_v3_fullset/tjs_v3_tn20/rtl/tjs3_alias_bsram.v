`include "tjs3_tn20_pkg.v"

/*
 * 8-Bank x 27-Slot Hot-Alias Table (Single-Port BSRAM + 8x27-bit valid mask)
 *   - Backing store: 1 x tjs3_sp_bsram (256 x 24-bit = 6 Kb -> 1 Gowin 18Kb BSRAM)
 *   - Valid mask: 8 x 27 = 216 FFs -> 1-cycle ALIAS.UNMAP
 *   - Strict single-port access (read and write never occur in the same cycle)
 */
module tjs3_alias_bsram (
    input  wire        clk,
    input  wire        rst_n,
    input  wire [2:0]  bank_sel,
    input  wire        en,
    input  wire        we,
    input  wire [4:0]  slot,
    input  wire [23:0] wdata,
    input  wire        wr_valid_bit,
    input  wire        do_unmap_all,
    output wire [23:0] rdata,
    output reg         rvalid
);
    reg [26:0] valid_mask [0:7];

    wire       slot_ok  = (slot < 5'd27);
    wire       ram_en   = en && slot_ok;
    wire       ram_we   = we && slot_ok && !do_unmap_all;
    wire [7:0] ram_addr = {bank_sel, slot};

    tjs3_sp_bsram #(
        .WIDTH  (24),
        .DEPTH  (256),
        .ADDR_W (8)
    ) u_alias_ram (
        .clk   (clk),
        .en    (ram_en),
        .we    (ram_we),
        .addr  (ram_addr),
        .wdata (wdata),
        .rdata (rdata)
    );

    integer b;
    always @(posedge clk or negedge rst_n) begin
        if (!rst_n) begin
            for (b = 0; b < 8; b = b + 1) begin
                valid_mask[b] <= 27'd0;
            end
            rvalid <= 1'b0;
        end else begin
            if (do_unmap_all) begin
                valid_mask[bank_sel] <= 27'd0;
            end else if (ram_en && we) begin
                valid_mask[bank_sel][slot] <= wr_valid_bit;
            end

            if (en) begin
                if (slot_ok) rvalid <= valid_mask[bank_sel][slot];
                else         rvalid <= 1'b0;
            end
        end
    end
endmodule
