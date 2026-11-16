// UART 受信（8N1）。基板の BL616 が USB シリアルとして見えるので、
// PC のターミナルから打った文字がここに届く（ピン 70）。
//
// 中央で読む素直な作り: 立ち下がりを見たら半ビット待ち、以後 1 ビットごとに
// 読む。ストップビットが 0 なら捨てる（フレーミングエラー）。
module uart_rx #(
    parameter CLK_HZ = 27_000_000,
    parameter BAUD   = 115200
) (
    input  wire       clk,
    input  wire       rst_n,
    input  wire       rx,
    output reg  [7:0] dout,
    output reg        dout_valid    // 1 バイトごとに 1 サイクル立つ
);
    localparam integer DIV  = CLK_HZ / BAUD;
    localparam integer HALF = DIV / 2;

    localparam S_IDLE = 2'd0, S_START = 2'd1, S_DATA = 2'd2, S_STOP = 2'd3;

    reg [1:0]  st;
    reg [15:0] cnt;
    reg [2:0]  bit_idx;
    reg [7:0]  sh;
    // 外部入力を 2 段で同期化し、判定には同期後の値だけを使う。
    reg        rx_meta, rx_sync, rx_q;

    always @(posedge clk) begin
        if (!rst_n) begin
            st         <= S_IDLE;
            cnt        <= 16'd0;
            bit_idx    <= 3'd0;
            sh         <= 8'd0;
            dout       <= 8'd0;
            dout_valid <= 1'b0;
            rx_meta    <= 1'b1;
            rx_sync    <= 1'b1;
            rx_q       <= 1'b1;
        end else begin
            dout_valid <= 1'b0;
            rx_meta    <= rx;
            rx_sync    <= rx_meta;
            rx_q       <= rx_sync;

            case (st)
                S_IDLE: if (rx_q && !rx_sync) begin // 立ち下がり = スタートビット
                    cnt <= HALF[15:0] - 16'd1;
                    st  <= S_START;
                end
                S_START: if (cnt == 16'd0) begin
                    // 半ビット後にまだ 0 ならスタートビットと認める
                    if (!rx_sync) begin
                        cnt     <= DIV[15:0] - 16'd1;
                        bit_idx <= 3'd0;
                        st      <= S_DATA;
                    end else begin
                        st <= S_IDLE;               // ひげだった
                    end
                end else cnt <= cnt - 16'd1;
                S_DATA: if (cnt == 16'd0) begin
                    sh  <= {rx_sync, sh[7:1]};      // 下位ビットから来る
                    cnt <= DIV[15:0] - 16'd1;
                    if (bit_idx == 3'd7) st <= S_STOP;
                    else bit_idx <= bit_idx + 3'd1;
                end else cnt <= cnt - 16'd1;
                default: if (cnt == 16'd0) begin
                    if (rx_sync) begin              // ストップビットが 1 なら採用
                        dout       <= sh;
                        dout_valid <= 1'b1;
                    end
                    st <= S_IDLE;
                end else cnt <= cnt - 16'd1;
            endcase
        end
    end
endmodule
