// 本体用の PLL。27MHz から 24MHz（CPU・SD・SDRAM）と、それを 180 度
// ずらしたものを作る。
//
//   27MHz / 9 * 8 = 24MHz   VCO = 24 * ODIV_SEL(32) = 768MHz（規定の範囲内）
//
// 速さの決め方:
//   上限 … 内部 RAM への書き込み経路（オペコードの解釈から 24 段）が一番
//          長く、合成の結果 40.6MHz までしか上がらない。40.5MHz だと余裕が
//          0.2% しかなく、周辺を足すたびに破綻する。
//   下限 … CPU のテンポは state_tick（768kHz）が決めるので、1 ステートに
//          SDRAM の待ち（最悪十数サイクル）が収まればよい。
//   24MHz … USB HID が要求する 12MHz をちょうど半分で作れる（CLKDIV /2）。
//          PLL は 2 個しかなく、映像用で 1 個埋まっているのでこれが決め手。
//          1 ステートに 31 サイクル使える。
//
// clkout_shift は clkout を 180 度ずらしたもの（PSDA_SEL = "1000" = 8/16）。
// SDRAM の CLK ピンにはこちらを出す。チップ側が半周期遅れてコマンドを
// 受けるので、こちらが出す値のセットアップに余裕ができる。
// 実機で読み出しが怪しいときは、まずここの PSDA_SEL を動かす。
module gowin_pll_sys (
    input  wire clkin,          // 27MHz
    output wire clkout,         // 24MHz
    output wire clkout_shift,   // 24MHz（180 度ずれ）
    output wire clkout_div2,    // 12MHz（USB HID 用。CLKOUTD = CLKOUT / SDIV）
    output wire lock
);
`ifdef VERILATOR
    assign clkout       = clkin;
    assign clkout_shift = clkin;
    assign clkout_div2  = clkin;
    assign lock         = 1'b1;
`else
    wire clkoutd3_o;
    wire gnd = 1'b0;

    rPLL rpll_inst (
        .CLKOUT(clkout), .LOCK(lock),
        .CLKOUTP(clkout_shift), .CLKOUTD(clkout_div2), .CLKOUTD3(clkoutd3_o),
        .RESET(gnd), .RESET_P(gnd), .CLKIN(clkin), .CLKFB(gnd),
        .FBDSEL({gnd,gnd,gnd,gnd,gnd,gnd}),
        .IDSEL({gnd,gnd,gnd,gnd,gnd,gnd}),
        .ODSEL({gnd,gnd,gnd,gnd,gnd,gnd}),
        .PSDA({gnd,gnd,gnd,gnd}), .DUTYDA({gnd,gnd,gnd,gnd}), .FDLY({gnd,gnd,gnd,gnd})
    );

    defparam rpll_inst.FCLKIN = "27";
    defparam rpll_inst.DYN_IDIV_SEL = "false";
    defparam rpll_inst.IDIV_SEL = 8;        // 入力 /9
    defparam rpll_inst.DYN_FBDIV_SEL = "false";
    defparam rpll_inst.FBDIV_SEL = 7;       // 帰還 *8 → 24MHz
    defparam rpll_inst.DYN_ODIV_SEL = "false";
    defparam rpll_inst.ODIV_SEL = 32;       // VCO = 768MHz
    defparam rpll_inst.PSDA_SEL = "1000";   // CLKOUTP を 180 度ずらす
    defparam rpll_inst.DYN_DA_EN = "false";
    defparam rpll_inst.DUTYDA_SEL = "1000";
    defparam rpll_inst.CLKOUT_FT_DIR = 1'b1;
    defparam rpll_inst.CLKOUTP_FT_DIR = 1'b1;
    defparam rpll_inst.CLKOUT_DLY_STEP = 0;
    defparam rpll_inst.CLKOUTP_DLY_STEP = 0;
    defparam rpll_inst.CLKFB_SEL = "internal";
    defparam rpll_inst.CLKOUT_BYPASS = "false";
    defparam rpll_inst.CLKOUTP_BYPASS = "false";
    defparam rpll_inst.CLKOUTD_BYPASS = "false";
    defparam rpll_inst.DYN_SDIV_SEL = 2;   // CLKOUTD = CLKOUT / 2 = 12MHz
    defparam rpll_inst.CLKOUTD_SRC = "CLKOUT";
    defparam rpll_inst.CLKOUTD3_SRC = "CLKOUT";
    defparam rpll_inst.DEVICE = "GW2AR-18C";
`endif
endmodule
