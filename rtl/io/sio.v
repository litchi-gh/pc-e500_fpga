// SC62015 の内蔵 UART（SIO）。PC-E500 の 15 ピンのシリアルポート（COM:）。
//
// 線の上のビットは作らず、バイト単位で外（rp_link → RP2040 → PC の USB シリアル）とやり取りする。
// ROM から見た速さだけは本物に合わせる: 1 バイトに UCR の速さで 1 フレーム分の時間をかける。
//
// レジスタ（内部 RAM。docs/SERIAL.md）
//   F7h UCR  bit6-4 速さ（000 = 止める、001〜110 = 300〜9600、111 = 19200）
//            bit3-2 パリティ（00 偶数、01 奇数、1x なし）、bit1 長さ（0 = 8、1 = 7）、bit0 ストップ（0 = 1、1 = 2）
//   F8h USR  bit5 RXR（受信あり）、bit4 TXE（送り終えた）、bit3 TXR（書いてよい）、bit2-0 OE / FE / PE（常に 0）
//   F9h RXD  受信データ
//   FAh TXD  送信データ（書くと送り始める）
//   ISR      bit5 受信、bit4 送信完了（ROM が使うのは受信だけ）
//
// 受信データを ROM が読んだことは、CPU からは見えない（内部 RAM の読み出しは知らせが無い）。
// ROM は受信を必ず割込みで受け、処理のあとに ISR の bit5 を落とす（F20A9 の AND (FC),A）ので、
// 「bit5 が 1 のときに 0 が書かれた」ことを読み終えた合図にする。次のバイトはそのあと渡す。
// 読み終える前に次が来ても上書きしない（実機ならオーバーラン）。RP2040 に止めてもらう。
module sio #(
    parameter CLK_HZ = 24_000_000
) (
    input  wire       clk,
    input  wire       rst_n,

    input  wire [7:0] ucr,
    input  wire       io_we,          // CPU の内部 RAM 書き込み（FAh = 送信、FCh = ISR）
    input  wire [7:0] io_addr,
    input  wire [7:0] io_wdata,
    input  wire [7:0] isr,            // いまの ISR（bit5 が立っているかを見る）

    output wire [7:0] usr,
    output reg  [7:0] rxd,
    output reg        rx_irq,         // ISR bit5 を立てる（1 サイクル）
    output reg        tx_irq,         // ISR bit4 を立てる（1 サイクル）

    // 外（PC）から来たバイト。in_ready が 0 の間は送ってこないよう、外に知らせる
    input  wire [7:0] in_byte,
    input  wire       in_valid,
    output wire       in_ready,       // 受信の溜めにまだ余裕がある
    // 外へ出すバイト。out_hold の間は待つ
    output reg  [7:0] out_byte,
    output reg        out_valid,
    input  wire       out_hold
);
    wire       open   = ucr[6:4] != 3'd0;
    wire       seven  = ucr[1];

    // 1 ビットの長さ（システムクロックの数）
    function [16:0] bit_clks(input [2:0] code);
        case (code)
            3'd1:    bit_clks = CLK_HZ / 300;
            3'd2:    bit_clks = CLK_HZ / 600;
            3'd3:    bit_clks = CLK_HZ / 1200;
            3'd4:    bit_clks = CLK_HZ / 2400;
            3'd5:    bit_clks = CLK_HZ / 4800;
            3'd6:    bit_clks = CLK_HZ / 9600;
            default: bit_clks = CLK_HZ / 19200;
        endcase
    endfunction
    // 1 フレームのビット数: スタート 1 + データ 7/8 + パリティ 0/1 + ストップ 1/2
    wire [3:0] frame_bits = 4'd1 + (seven ? 4'd7 : 4'd8) + (ucr[3] ? 4'd0 : 4'd1) + (ucr[0] ? 4'd2 : 4'd1);

    // ---- 受信の溜め（16 バイト）-------------------------------------------
    reg  [7:0] fifo [0:15];
    reg  [3:0] wp, rp;
    reg  [4:0] count;
    wire       empty = count == 5'd0;
    assign     in_ready = count < 5'd8;          // 半分で止めてもらう（届くまでの分の余裕）
    wire       pop;

    always @(posedge clk) begin
        if (!rst_n || !open) begin
            wp <= 4'd0; rp <= 4'd0; count <= 5'd0;   // 閉じている間に来たものは捨てる（実機も受けない）
        end else begin
            if (in_valid && count != 5'd16) begin
                fifo[wp] <= in_byte;
                wp <= wp + 4'd1;
            end
            if (pop) rp <= rp + 4'd1;
            count <= count + ((in_valid && count != 5'd16) ? 5'd1 : 5'd0) - (pop ? 5'd1 : 5'd0);
        end
    end

    // ---- 受信 ---------------------------------------------------------------
    // 1 フレームの時間をかけて RXD に入れ、ROM が読み終えるのを待つ
    reg        rxr;
    reg [20:0] rx_t;                    // 次のバイトを渡せるまでの残り
    reg [3:0]  rx_bits;
    wire       ack_rx = io_we && io_addr == 8'hfc && isr[5] && !io_wdata[5];
    assign     pop = !empty && !rxr && rx_t == 21'd0 && rx_bits == 4'd0;

    always @(posedge clk) begin
        rx_irq <= 1'b0;
        if (!rst_n || !open) begin
            rxr <= 1'b0; rx_t <= 21'd0; rx_bits <= 4'd0; rxd <= 8'd0;
        end else begin
            if (ack_rx) rxr <= 1'b0;
            if (rx_t != 21'd0) begin
                rx_t <= rx_t - 21'd1;
            end else if (rx_bits != 4'd0) begin
                // 1 ビット分の時間が過ぎた
                rx_bits <= rx_bits - 4'd1;
                if (rx_bits != 4'd1) rx_t <= {4'd0, bit_clks(ucr[6:4])};
                else begin
                    rxr    <= 1'b1;
                    rx_irq <= 1'b1;
                end
            end else if (pop) begin
                rxd     <= seven ? {1'b0, fifo[rp][6:0]} : fifo[rp];
                rx_bits <= frame_bits;
                rx_t    <= {4'd0, bit_clks(ucr[6:4])};
            end
        end
    end

    // ---- 送信 ---------------------------------------------------------------
    // TXD に書かれたら外へ渡し、1 フレームの時間が過ぎたら「送り終えた」にする
    reg        tx_busy, tx_sent;
    reg [7:0]  tx_data;
    reg [20:0] tx_t;
    reg [3:0]  tx_bits;
    always @(posedge clk) begin
        out_valid <= 1'b0;
        tx_irq    <= 1'b0;
        if (!rst_n || !open) begin
            tx_busy <= 1'b0; tx_sent <= 1'b0; tx_t <= 21'd0; tx_bits <= 4'd0;
        end else if (!tx_busy) begin
            if (io_we && io_addr == 8'hfa) begin
                tx_busy <= 1'b1;
                tx_sent <= 1'b0;
                tx_data <= seven ? {1'b0, io_wdata[6:0]} : io_wdata;
                tx_bits <= frame_bits;
                tx_t    <= {4'd0, bit_clks(ucr[6:4])};
            end
        end else if (!tx_sent) begin
            // 外が受け取れるまで待つ（その間は TXR が 0 のまま。ROM も待つ）
            if (!out_hold) begin
                out_byte  <= tx_data;
                out_valid <= 1'b1;
                tx_sent   <= 1'b1;
            end
        end else if (tx_t != 21'd0) begin
            tx_t <= tx_t - 21'd1;
        end else if (tx_bits != 4'd1) begin
            tx_bits <= tx_bits - 4'd1;
            tx_t    <= {4'd0, bit_clks(ucr[6:4])};
        end else begin
            tx_busy <= 1'b0;
            tx_irq  <= 1'b1;
        end
    end

    assign usr = {2'b00, rxr, ~tx_busy, ~tx_busy, 3'b000};
endmodule
