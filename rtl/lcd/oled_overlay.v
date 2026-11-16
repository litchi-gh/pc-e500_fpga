// OLED に重ねて出す 256x64 の白黒画面（メンテナンスメニュー用）。
// 周辺用 RISC-V が 1 バイトずつ書き、OLED の駆動（ssd1322_drv）が 1 画素ずつ読む。
// 1 行 32 バイト、バイトのビット 7 が左の画素。BSRAM 1 個（2KB）。
// 読み出しは 1 拍遅れる（番地を出した次の拍に px が出る。LCD の読み出しと同じ）。
module oled_overlay (
    input  wire        clk,
    // 書き込み（周辺用 RISC-V）
    input  wire        we,
    input  wire [10:0] waddr,
    input  wire [7:0]  wdata,
    // 読み出し（OLED の駆動）
    input  wire [7:0]  x,          // 0〜255
    input  wire [5:0]  y,          // 0〜63
    output wire        px
);
    reg [7:0] mem [0:2047];
    reg [7:0] q;
    reg [2:0] bit_sel;
    always @(posedge clk) begin
        if (we) mem[waddr] <= wdata;
        q       <= mem[{y, x[7:3]}];
        bit_sel <= x[2:0];
    end
    assign px = q[3'd7 - bit_sel];
endmodule
