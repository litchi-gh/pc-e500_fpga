// 画面の座標から表示 RAM の位置を求める。
//
// PC-E500 は 240x32 ドットを 2 個の LCD コントローラで分担している。
// 左右で接続の向きが違い、120 ドットより右側は列が反転し、
// さらに表示 RAM の行が 32 ずれる。
//
//   x <  64        : コントローラ 1、列 = x
//   64 <= x < 120  : コントローラ 0、列 = x - 64
//   120 <= x < 176 : コントローラ 0、列 = 175 - x   （反転）
//   176 <= x       : コントローラ 1、列 = 239 - x   （反転）
//
// 行は「表示開始ライン」ぶん回る。開始ラインはコントローラごとに持つ。
module lcd_pixel (
    input  wire [7:0] x,          // 0-239
    input  wire [4:0] y,          // 0-31
    input  wire [5:0] start0,     // コントローラ 0 の表示開始ライン
    input  wire [5:0] start1,
    output wire       ctrl,       // 0 / 1
    output wire [8:0] addr,       // 表示 RAM のアドレス
    output wire [2:0] bitsel      // バイト内のビット位置
);
    wire        right = (x >= 8'd120);
    assign      ctrl  = (x < 8'd64) || (x >= 8'd176);

    wire [7:0]  column = (x < 8'd64)  ? x :
                         (x < 8'd120) ? (x - 8'd64) :
                         (x < 8'd176) ? (8'd175 - x) : (8'd239 - x);

    wire [5:0]  start = ctrl ? start1 : start0;
    wire [6:0]  rowsum = {2'd0, y} + {1'b0, start} + (right ? 7'd32 : 7'd0);
    wire [5:0]  row = rowsum[5:0];

    assign addr   = {row[5:3], 6'd0} + {3'd0, column[5:0]};
    assign bitsel = row[2:0];
endmodule
