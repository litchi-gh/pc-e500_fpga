// クロックの制約。27MHz の入力から作るのは sys_clk だけ。
//   sys_clk    24MHz    CPU・SD・SDRAM・OLED
// USB キーボードは RP2040 が受け持つので、USB 用のクロックは無い。
//
// SDRAM の CLK ピンへ出す 180 度ずらしたクロックは、論理を駆動しないので
// ここでは宣言しない（ネットが残らず、宣言すると見つからないと言われる）。
//
// 行の継続（\）は読めないので、1 行で書く。
create_clock -name clk        -period 37.037 -waveform {0 18.5} [get_ports {clk}]
create_clock -name sys_clk    -period 41.667 -waveform {0 20.8} [get_nets {sys_clk}]

// 27MHz の入力と PLL 出力は別系統として扱う。
set_clock_groups -asynchronous -group [get_clocks {clk}] -group [get_clocks {sys_clk}]
