// =============================================================================
// tjs_tn20k_clk_rst.v — Tang Nano 20K (GW2AR-18) Clock & Reset Generator
// Input : 27 MHz onboard crystal (Pin 4) + active-high S1 reset button (Pin 88)
// Output:
//   sys_clk_o       : 54 MHz (27 MHz x 2, VCO = 54 * 16 = 864 MHz in 400..1200 MHz!)
//   sdram_clk_pin_o : 54 MHz with 180-deg phase shift (PSDA_SEL="1000") for SDRAM setup/hold
//   sys_rst_n_o     : Glitch-free synchronous reset release after PLL lock
// =============================================================================
`timescale 1ns/1ps

module tjs_tn20k_clk_rst (
    input  wire clk_27m_i,
    input  wire ext_rst_i,       // Active-high button S1 on Tang Nano 20K
    output wire sys_clk_o,       // 54 MHz core & Wishbone B4 clock
    output wire sdram_clk_pin_o, // 54 MHz 180-deg phase-shifted clock to O_sdram_clk
    output wire pll_lock_o,
    output reg  sys_rst_n_o
);
`ifdef SYNTHESIS
    wire clkout_w;
    wire clkoutp_w;
    wire lock_w;

    // GW2AR-18 rPLL: FCLKIN=27MHz, IDIV=1 (0), FBDIV=2 (1) -> CLKOUT=54MHz
    // ODIV_SEL=16 -> F_VCO = 54 * 16 = 864 MHz (dead center of 400..1200 MHz spec)
    // PSDA_SEL="1000" -> 180-degree phase shift on CLKOUTP for embedded SDRAM pin
    rPLL #(
        .FCLKIN           ("27"),
        .DYN_IDIV_SEL     ("false"),
        .IDIV_SEL         (0),
        .DYN_FBDIV_SEL    ("false"),
        .FBDIV_SEL        (1),
        .DYN_ODIV_SEL     ("false"),
        .ODIV_SEL         (16),
        .PSDA_SEL         ("1000"),
        .DYN_DA_EN        ("false"),
        .DUTYDA_SEL       ("1000"),
        .CLKOUT_FT_DIR    (1'b1),
        .CLKOUTP_FT_DIR   (1'b1),
        .CLKOUT_DLY_STEP  (0),
        .CLKOUTP_DLY_STEP (0),
        .CLKFB_SEL        ("internal"),
        .CLKOUT_BYPASS    ("false"),
        .CLKOUTP_BYPASS   ("false"),
        .CLKOUTD_BYPASS   ("false"),
        .DYN_SDIV_SEL     (2),
        .CLKOUTD_SRC      ("CLKOUT"),
        .CLKOUTD3_SRC     ("CLKOUT"),
        .DEVICE           ("GW2AR-18C")
    ) u_rpll (
        .CLKOUT   (clkout_w),
        .LOCK     (lock_w),
        .CLKOUTP  (clkoutp_w),
        .CLKOUTD  (),
        .CLKOUTD3 (),
        .RESET    (ext_rst_i),
        .RESET_P  (1'b0),
        .CLKIN    (clk_27m_i),
        .CLKFB    (1'b0),
        .FBDSEL   (6'b0),
        .IDSEL    (6'b0),
        .ODSEL    (6'b0),
        .PSDA     (4'b0),
        .DUTYDA   (4'b0),
        .FDLY     (4'b0)
    );

    assign sys_clk_o       = clkout_w;
    assign sdram_clk_pin_o = clkoutp_w;
    assign pll_lock_o      = lock_w;
`else
    // Simulation model: pass clock directly & invert for 180-deg SDRAM pin clock
    assign sys_clk_o       = clk_27m_i;
    assign sdram_clk_pin_o = ~clk_27m_i;
    assign pll_lock_o      = ~ext_rst_i;
`endif

    // Synchronous reset release filter (holds reset for 16 cycles after PLL lock)
    reg [4:0] rst_cnt_r;
    always @(posedge sys_clk_o or negedge pll_lock_o) begin
        if (!pll_lock_o) begin
            rst_cnt_r   <= 5'd0;
            sys_rst_n_o <= 1'b0;
        end else if (ext_rst_i) begin
            rst_cnt_r   <= 5'd0;
            sys_rst_n_o <= 1'b0;
        end else if (rst_cnt_r != 5'd16) begin
            rst_cnt_r   <= rst_cnt_r + 5'd1;
            sys_rst_n_o <= 1'b0;
        end else begin
            sys_rst_n_o <= 1'b1;
        end
    end
endmodule
