// RP2040 とのつなぎ（UART 1 本ずつ、1Mbps 8N1）。docs/SERIAL.md
//
// RP2040 は PC との USB シリアル（ポケコンの COM:）と、USB キーボード（ホスト）を受け持つ。
// その両方をこの 2 本で運ぶ。1 つの知らせは 2 バイト:
//   1 バイト目 = {1, 種類[5:0], データ bit7}、2 バイト目 = {0, データ bit6-0}
// 1 バイト目だけ最上位が 1 なので、途中から聞き始めても次の知らせで合う。
//
// RP2040 → FPGA
//   01h  COM: へ届いたバイト（PC → ポケコン）
//   02h  ポケコンの入力線  bit0 = CS、bit1 = CD（RP2040 が決める。既定は両方 1）
//   03h  COM: から出すのを止める  bit0 = 1 で止める（RP2040 の溜めが一杯）
//   08h〜0Fh  USB キーボードの報告（ブート形式 8 バイト）の 0〜7 バイト目。7 バイト目で確定
// FPGA → RP2040
//   01h  COM: から出たバイト（ポケコン → PC）
//   02h  UCR（速さ・パリティ・長さ。bit6-4 = 0 なら閉じている）
//   03h  ポケコンの出力線  bit0 = RS、bit1 = RR、bit2 = ER
//   04h  受け取れるか  bit0 = 1 なら送ってよい
// 02h〜04h は変わったときと、50ms ごとに送る（RP2040 があとから起きても分かるように）。
module rp_link #(
    parameter CLK_HZ = 24_000_000,
    parameter BAUD   = 1_000_000
) (
    input  wire       clk,
    input  wire       rst_n,
    input  wire       rx,
    output wire       tx,

    // COM:（sio.v）
    output reg  [7:0] com_in_byte,
    output reg        com_in_valid,
    input  wire       com_in_ready,
    input  wire [7:0] com_out_byte,
    input  wire       com_out_valid,
    output wire       com_out_hold,
    output reg        line_cs,
    output reg        line_cd,
    input  wire [7:0] ucr,
    input  wire [2:0] out_lines,      // {ER, RR, RS}

    // USB キーボード（hid_to_matrix へ）
    output reg        kb_report,
    output reg  [7:0] kb_mod,
    output reg  [7:0] kb_k1, kb_k2, kb_k3, kb_k4
);
    // ---- 受け取り -----------------------------------------------------------
    wire [7:0] rb;
    wire       rb_valid;
    uart_rx #(.CLK_HZ(CLK_HZ), .BAUD(BAUD)) u_rx (
        .clk(clk), .rst_n(rst_n), .rx(rx), .dout(rb), .dout_valid(rb_valid));

    reg        have_head;
    reg [6:0]  head;                  // {種類, データ bit7}
    reg        hold_out;
    reg [7:0]  kb_b0, kb_b2, kb_b3, kb_b4, kb_b5;
    wire [5:0] typ = head[6:1];
    wire [7:0] d   = {head[0], rb[6:0]};

    always @(posedge clk) begin
        com_in_valid <= 1'b0;
        kb_report    <= 1'b0;
        if (!rst_n) begin
            have_head <= 1'b0; hold_out <= 1'b0;
            line_cs <= 1'b1; line_cd <= 1'b1;
            kb_mod <= 8'd0; kb_k1 <= 8'd0; kb_k2 <= 8'd0; kb_k3 <= 8'd0; kb_k4 <= 8'd0;
        end else if (rb_valid) begin
            if (rb[7]) begin
                have_head <= 1'b1;
                head      <= rb[6:0];
            end else if (have_head) begin
                have_head <= 1'b0;
                case (typ)
                    6'h01: begin com_in_byte <= d; com_in_valid <= 1'b1; end
                    6'h02: begin line_cs <= d[0]; line_cd <= d[1]; end
                    6'h03: hold_out <= d[0];
                    6'h08: kb_b0 <= d;
                    6'h0a: kb_b2 <= d;
                    6'h0b: kb_b3 <= d;
                    6'h0c: kb_b4 <= d;
                    6'h0d: kb_b5 <= d;
                    6'h0f: begin
                        // 最後のバイトで報告を確定する（6・7 バイト目のキーは使わない）
                        kb_mod <= kb_b0; kb_k1 <= kb_b2; kb_k2 <= kb_b3; kb_k3 <= kb_b4; kb_k4 <= kb_b5;
                        kb_report <= 1'b1;
                    end
                    default: ;
                endcase
            end
        end
    end

    // ---- 送り出し -----------------------------------------------------------
    wire tx_busy;
    reg  [7:0] tb;
    reg        tb_valid;
    uart_tx #(.CLK_HZ(CLK_HZ), .BAUD(BAUD)) u_tx (
        .clk(clk), .rst_n(rst_n), .din(tb), .din_valid(tb_valid), .busy(tx_busy), .tx(tx));

    // 送りたいもの。COM: のバイトを先に
    reg        data_pend, ucr_pend, line_pend, rdy_pend;
    reg [7:0]  data_q, ucr_q;
    reg [2:0]  line_q;
    reg        rdy_q;
    assign com_out_hold = hold_out | data_pend;

    localparam integer T_RESEND = CLK_HZ / 20;          // 50ms
    reg [23:0] resend;

    reg        second;            // 2 バイト目を送る番
    reg [7:0]  second_b;
    always @(posedge clk) begin
        tb_valid <= 1'b0;
        if (!rst_n) begin
            data_pend <= 1'b0; ucr_pend <= 1'b1; line_pend <= 1'b1; rdy_pend <= 1'b1;
            ucr_q <= 8'd0; line_q <= 3'd0; rdy_q <= 1'b0;
            resend <= 24'd0; second <= 1'b0;
        end else begin
            if (com_out_valid) begin data_pend <= 1'b1; data_q <= com_out_byte; end
            if (ucr != ucr_q)             begin ucr_q  <= ucr;          ucr_pend  <= 1'b1; end
            if (out_lines != line_q)      begin line_q <= out_lines;    line_pend <= 1'b1; end
            if (com_in_ready != rdy_q)    begin rdy_q  <= com_in_ready; rdy_pend  <= 1'b1; end
            if (resend == T_RESEND[23:0] - 24'd1) begin
                resend <= 24'd0;
                ucr_pend <= 1'b1; line_pend <= 1'b1; rdy_pend <= 1'b1;
            end else resend <= resend + 24'd1;

            if (!tx_busy && !tb_valid) begin
                if (second) begin
                    tb <= second_b; tb_valid <= 1'b1; second <= 1'b0;
                end else if (data_pend) begin
                    tb <= {1'b1, 6'h01, data_q[7]}; second_b <= {1'b0, data_q[6:0]};
                    tb_valid <= 1'b1; second <= 1'b1; data_pend <= 1'b0;
                end else if (ucr_pend) begin
                    tb <= {1'b1, 6'h02, ucr_q[7]}; second_b <= {1'b0, ucr_q[6:0]};
                    tb_valid <= 1'b1; second <= 1'b1; ucr_pend <= 1'b0;
                end else if (line_pend) begin
                    tb <= {1'b1, 6'h03, 1'b0}; second_b <= {4'd0, line_q};
                    tb_valid <= 1'b1; second <= 1'b1; line_pend <= 1'b0;
                end else if (rdy_pend) begin
                    tb <= {1'b1, 6'h04, 1'b0}; second_b <= {7'd0, rdy_q};
                    tb_valid <= 1'b1; second <= 1'b1; rdy_pend <= 1'b0;
                end
            end
        end
    end
endmodule
