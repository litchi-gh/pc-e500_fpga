// ブザー（XOUT）。CPU の SCR（内部 RAM の FDh）の bit6-4 で鳴らし方が決まる。
//
//   BZ2-0  XOUT
//   0, 4   Low 固定
//   1, 5   High 固定
//   2      方形波。半周期 256 ステート（1,024,000 ステート/秒 換算で 2kHz）
//   3      方形波。半周期 128 ステート（同 4kHz）
//   6, 7   SSR bit1 に従う。参照実装でも立つ場所が無いので Low 扱い
//
// 参照実装（machine.h の toneLevel）と同じ定義。モードが変わったら位相を 0 に
// 戻し、前半を High にする。時間はステート数で数えるので、CPU のテンポ
// （state_tick）を変えれば音の高さも同じ比で動く。
//
// ROM の使い方（sim/beep で参照実装を走らせて確かめた）
//   打鍵音         モード 2 を約 11ms
//   BEEP n         モード 3 を約 230ms ずつ
//   BEEP n,音程,長さ  モード 0 と 1 をソフトウェアで交互に書いて波形を作る
//
// 圧電ブザーは 2 本のピンで逆相に駆動する（振幅 2 倍）。XOUT が
// IDLE_MS 動かなければ両方 Low に落とし、素子に直流をかけ続けない。
// CPU が OFF のときも鳴らさない（参照実装の音声出力と同じ）。
module beep #(
    parameter CLK_HZ  = 24_000_000,
    parameter IDLE_MS = 20
) (
    input  wire       clk,
    input  wire       rst_n,
    input  wire       state_tick,
    input  wire [7:0] scr,
    input  wire       cpu_off,

    output reg        xout,      // 参照実装の XOUT と同じ線
    output wire       beep_p,
    output wire       beep_n
);
    wire [2:0] mode = scr[6:4];

    reg [2:0] last_mode;
    reg [8:0] phase;
    always @(posedge clk) begin
        if (!rst_n) begin
            last_mode <= 3'd0;
            phase     <= 9'd0;
        end else if (mode != last_mode) begin
            last_mode <= mode;
            phase     <= 9'd0;
        end else if (state_tick) begin
            phase <= phase + 9'd1;
        end
    end

    always @(*) begin
        case (last_mode)
            3'd1, 3'd5: xout = 1'b1;
            3'd2:       xout = ~phase[8];
            3'd3:       xout = ~phase[7];
            default:    xout = 1'b0;
        endcase
    end

    // ---- 無音の判定 ---------------------------------------------------------
    localparam integer IDLE_CYC = CLK_HZ / 1000 * IDLE_MS;
    reg        xout_q;
    reg [23:0] still;
    wire       active = (still != IDLE_CYC[23:0]) && !cpu_off;
    always @(posedge clk) begin
        if (!rst_n) begin
            xout_q <= 1'b0;
            still  <= IDLE_CYC[23:0];
        end else begin
            xout_q <= xout;
            if (xout != xout_q)               still <= 24'd0;
            else if (still != IDLE_CYC[23:0]) still <= still + 24'd1;
        end
    end

    assign beep_p = active &  xout_q;
    assign beep_n = active & ~xout_q;
endmodule
