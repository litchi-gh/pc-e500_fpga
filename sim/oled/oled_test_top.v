// OLED ドライバとモデルを繋いだ確認用の最上位。
//
// 画素の供給はテストベンチが決める（px_in）。HDMI との取り合いも真似るため、
// 与える許可（px_grant）はテストベンチ側で間引ける。
module oled_test_top #(
    parameter CLK_HZ  = 25_200_000,
    parameter SPI_DIV = 4
) (
    input  wire       clk,
    input  wire       rst_n,

    input  wire       px_grant,
    input  wire       px_in,
    output wire [7:0] px_x,
    output wire [4:0] px_y,

    output wire       ready,
    output wire       display_on,
    output wire [7:0] n_cmd,
    output wire [31:0] n_data,
    output wire       err_early,
    output wire       err_range
);
    wire sclk, sdin, dc, cs_n, res_n;

    // 検証では待ち時間を短くする（実機は 0.5 秒 + 1 秒）
    ssd1322_drv #(.CLK_HZ(CLK_HZ), .RESET_MS(1), .WAIT_MS(1)) u_drv (
        .clk(clk), .rst_n(rst_n),
        .px_x(px_x), .px_y(px_y), .px_grant(px_grant), .px_in(px_in), .symbols(24'd0),
        .oled_sclk(sclk), .oled_sdin(sdin), .oled_dc(dc),
        .oled_cs_n(cs_n), .oled_res_n(res_n), .ready(ready),
        .dbg_st(), .dbg_slow());

    ssd1322_model u_oled (
        .sclk(sclk), .sdin(sdin), .dc(dc), .cs_n(cs_n), .res_n(res_n),
        .display_on(display_on), .n_cmd(n_cmd), .n_data(n_data),
        .err_early(err_early), .err_range(err_range));
endmodule
