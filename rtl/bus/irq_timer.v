// 割込み要因レジスタ（ISR = 内部 RAM の FCh）と、そこへビットを立てるタイマ。
//
// 実機の 2 つのタイマは 32.768kHz の副クロックを分周して作られている。
//   メインタイマ 32768 / 16384 =  2Hz   → ISR bit1
//   サブタイマ   32768 /   512 = 64Hz   → ISR bit0
// CPU の速さとは無関係なので、ここでもシステムクロックから実時間で作る。
// 参照実装（既存エミュレータ）は CPU のステート数で数えているが、
// 1,024,000 ステート/秒 換算で 0.5s と 15.625ms、つまり同じ値になる。
//
// サブタイマは ROM のキー処理の歩調を決めていて、周期が体感に出る
// （キーのクリック音が 1 周期、オートリピートが 4 周期）。
//
// ISR は参照実装では素の 1 バイトで、CPU が書くと置き換わる。ここも同じにする。
// 要因が立つのと CPU の書き込みが同じサイクルに来たら、要因を落とさない。
module irq_timer #(
    parameter CLK_HZ  = 27_000_000,
    // メインタイマの周波数。実機は 2Hz。検証で自動電源断（約 10 分）を早めるときだけ上げる
    parameter MAIN_HZ = 2
) (
    input  wire       clk,
    input  wire       rst_n,

    // CPU の内部 RAM 書き込み（FCh なら ISR を置き換える）
    input  wire       io_we,
    input  wire [7:0] io_addr,
    input  wire [7:0] io_wdata,

    // 外からの要因。キーが触られたら bit2、ON/BRK なら bit3。
    // 参照実装の scanKeys が ISR に立てているものと同じ。
    input  wire       key_hit,
    input  wire       break_hit,
    // SIO（sio.v）。受信で bit5、送り終えたら bit4（1 サイクルのパルス）
    input  wire       sio_rx,
    input  wire       sio_tx,

    output reg  [7:0] isr
);
    localparam integer MAIN_DIV = CLK_HZ / MAIN_HZ;   //  2Hz
    localparam integer SUB_DIV  = CLK_HZ / 64;   // 64Hz

    reg [24:0] main_cnt;
    reg [19:0] sub_cnt;
    wire main_tick = (main_cnt == MAIN_DIV[24:0] - 25'd1);
    wire sub_tick  = (sub_cnt  == SUB_DIV[19:0]  - 20'd1);

    wire [7:0] events = {2'd0, sio_rx, sio_tx, break_hit, key_hit, main_tick, sub_tick};
    wire       wr_isr = io_we && (io_addr == 8'hfc);

    always @(posedge clk) begin
        if (!rst_n) begin
            main_cnt <= 25'd0;
            sub_cnt  <= 20'd0;
            isr      <= 8'd0;
        end else begin
            main_cnt <= main_tick ? 25'd0 : (main_cnt + 25'd1);
            sub_cnt  <= sub_tick  ? 20'd0 : (sub_cnt  + 20'd1);
            isr      <= (wr_isr ? io_wdata : isr) | events;
        end
    end
endmodule
