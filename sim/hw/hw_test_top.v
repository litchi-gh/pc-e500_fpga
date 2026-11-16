// 実機の中身（pce500_core）を、SD カードと SDRAM の振る舞いモデルに繋いだ
// 確認用の最上位。実機の最上位 pce500_hw から違うのは、PLL と IO バッファを
// 外してモデルを付けたところだけ。論理はまったく同じものを動かす。
// SD カードは FAT32 のイメージ（64MB）を入れる（card.h / mkcard.sh）。
//
// テンポは毎サイクル進む設定にして、検証時間を詰める（TICK_INC = TICK_MOD）。
module hw_test_top #(
    // テンポ。既定は毎サイクル（検証を速く回す）。
    // キー入力の試験では実機と同じ比（768 / 27000）にする。
    parameter TICK_INC = 1,
    parameter TICK_MOD = 1,
    parameter FW_HEX   = "../../fw/fw_ram",
    parameter TIMER_MAIN_HZ = 2
) (
    input  wire       clk,
    input  wire       rst_n,
    input  wire       uart_rx,
    output wire       fw_uart_tx,
    // RP2040 とのつなぎ（rp_link.v）。テストベンチが RP2040 の代わりをする
    input  wire       link_rx,
    output wire       link_tx,

    input  wire [7:0] px_x,
    input  wire [4:0] px_y,
    output wire       px_out,

    output wire       sd_init_done,
    output wire       mem_init_done,
    output wire       load_done,
    output wire       bad_header,
    output wire       sd_error,
    output wire       fault,
    output wire       cfg_ram64,
    output wire       cfg_rom_ext,
    output wire       err_no_init,
    output wire       err_no_active,
    output wire [23:0] lcd_symbols,
    output wire       beep_p,
    output wire       beep_n,
    output wire       beep_xout
);
    wire        sd_clk, sd_mosi, sd_miso, sd_cs_n;
    wire        cke, cs_n, ras_n, cas_n, we_n, dq_oe;
    wire [10:0] sa;
    wire [1:0]  ba;
    wire [3:0]  dqm;
    wire [31:0] dq_c2m, dq_m2c;

    pce500_core #(.TICK_INC(TICK_INC), .TICK_MOD(TICK_MOD), .FW_HEX(FW_HEX), .TIMER_MAIN_HZ(TIMER_MAIN_HZ)) u_core (
        .clk(clk), .rst_n(rst_n),
        .uart_rx(uart_rx), .fw_uart_tx(fw_uart_tx), .link_rx(link_rx), .link_tx(link_tx),
        .kbd_ser(), .kbd_clk(), .kbd_lat(), .kbd_qh(1'b0),
        .oled_contrast(), .ovl_en(), .ovl_x(8'd0), .ovl_y(6'd0), .ovl_px(),
        .sdram_cke(cke), .sdram_cs_n(cs_n), .sdram_ras_n(ras_n),
        .sdram_cas_n(cas_n), .sdram_we_n(we_n), .sdram_addr(sa),
        .sdram_ba(ba), .sdram_dqm(dqm),
        .sdram_dq_in(dq_m2c), .sdram_dq_out(dq_c2m), .sdram_dq_oe(dq_oe),
        .sd_clk(sd_clk), .sd_mosi(sd_mosi), .sd_miso(sd_miso), .sd_cs_n(sd_cs_n),
        .pclk(clk), .px_x(px_x), .px_y(px_y), .px_out(px_out),
        .sd_init_done(sd_init_done), .mem_init_done(mem_init_done),
        .load_done(load_done), .bad_header(bad_header), .sd_error(sd_error),
        .fault(fault), .cfg_ram64(cfg_ram64), .cfg_rom_ext(cfg_rom_ext), .serial_debug(), .lcd_symbols(lcd_symbols),
        .beep_p(beep_p), .beep_n(beep_n), .beep_xout(beep_xout));

    sd_model #(.CARD_BYTES(64 << 20)) u_card (
        .sd_clk(sd_clk), .sd_mosi(sd_mosi), .sd_miso(sd_miso), .sd_cs_n(sd_cs_n),
        .saw_cmd0(), .saw_cmd8(), .saw_acmd41(), .saw_cmd58(), .last_read_blk(),
        .writes());

    sdram_model u_mem (
        .clk(clk), .cke(cke), .cs_n(cs_n), .ras_n(ras_n), .cas_n(cas_n), .we_n(we_n),
        .addr(sa), .ba(ba), .dqm(dqm), .dq_in(dq_c2m), .dq_oe(dq_oe), .dq_out(dq_m2c),
        .err_no_init(err_no_init), .err_no_active(err_no_active));
endmodule
