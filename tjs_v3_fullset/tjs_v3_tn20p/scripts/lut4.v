/* lut4.v - for techmap: LUT1, LUT2 and LUT3 as LUT4 with open inputs that do not matter. nextpnr 0.11 has delays for LUT4 only; without them it neither shortens nor reports these paths. */
module LUT1 (output F, input I0);
    parameter [1:0] INIT = 0;
    LUT4 #(.INIT({8{INIT}})) _TECHMAP_REPLACE_ (.F(F), .I0(I0));
endmodule
module LUT2 (output F, input I0, I1);
    parameter [3:0] INIT = 0;
    LUT4 #(.INIT({4{INIT}})) _TECHMAP_REPLACE_ (.F(F), .I0(I0), .I1(I1));
endmodule
module LUT3 (output F, input I0, I1, I2);
    parameter [7:0] INIT = 0;
    LUT4 #(.INIT({2{INIT}})) _TECHMAP_REPLACE_ (.F(F), .I0(I0), .I1(I1), .I2(I2));
endmodule
