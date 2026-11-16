// 検証用の SD カード振る舞いモデル（SPI モード）。
//
// 本物の代わりにコントローラへ繋ぎ、初期化の手順とセクタ読み書きが
// 成り立つかを確かめる。CRC は見ない（SPI モードでは既定で無効）。
// SDHC と同じくブロック番地で扱う（CMD58 の CCS = 1）。
//
// 書き込み（CMD24）: R1 のあと、0xFE で始まる 512 バイトと CRC 2 バイトを受け、
// データ応答 0x05 と少しの busy（0x00）を返す。0xFE の前にコマンドが来たら書き込みを取りやめる。
module sd_model #(
    parameter CARD_BYTES = 524288      // 512KB。FAT32 のイメージを置くなら 64MB など
) (
    input  wire       sd_clk,
    input  wire       sd_mosi,
    output wire       sd_miso,
    input  wire       sd_cs_n,

    output reg        saw_cmd0,
    output reg        saw_cmd8,
    output reg        saw_acmd41,
    output reg        saw_cmd58,
    output reg [31:0] last_read_blk,
    output reg [31:0] writes           // 書き込んだセクタの数
);
    // カードの中身。テストベンチから直接埋める・読む。
    reg [7:0] card [0:CARD_BYTES-1];

    reg [7:0] mosi_sr;
    reg [2:0] bitcnt;
    reg [7:0] miso_sr;
    assign sd_miso = sd_cs_n ? 1'b1 : miso_sr[7];

    reg [7:0] cmdbuf [0:5];
    reg [2:0] cmdidx;
    reg       in_cmd;

    localparam R_NONE = 3'd0, R_R1 = 3'd1, R_R7 = 3'd2,
               R_R3 = 3'd3, R_READ = 3'd4, R_R1Z = 3'd5, R_WRESP = 3'd6;

    // 書き込みの受信
    localparam W_IDLE = 2'd0, W_TOKEN = 2'd1, W_DATA = 2'd2, W_CRC = 2'd3;
    reg [1:0]  wst;
    reg [9:0]  widx;
    reg [31:0] wblk;
    reg [2:0]  resp;
    reg [9:0]  ridx;
    reg [3:0]  acmd41_left;
    reg [31:0] blk;

    integer i;
    initial begin
        for (i = 0; i < CARD_BYTES; i = i + 1) card[i] = 8'd0;
        wst = W_IDLE; widx = 0; wblk = 0; writes = 0;
        mosi_sr = 0; bitcnt = 0; miso_sr = 8'hff; cmdidx = 0; in_cmd = 0;
        resp = R_NONE; ridx = 0; acmd41_left = 4'd3; blk = 0;
        saw_cmd0 = 0; saw_cmd8 = 0; saw_acmd41 = 0; saw_cmd58 = 0; last_read_blk = 0;
    end

    function [7:0] resp_byte(input [2:0] r, input [9:0] k);
        case (r)
            R_R1:  resp_byte = (k == 10'd0) ? 8'h01 : 8'hff;
            R_R1Z: resp_byte = (k == 10'd0) ? 8'h00 : 8'hff;
            R_R7:  case (k)
                       10'd0: resp_byte = 8'h01;
                       10'd1: resp_byte = 8'h00;
                       10'd2: resp_byte = 8'h00;
                       10'd3: resp_byte = 8'h01;
                       10'd4: resp_byte = 8'haa;
                       default: resp_byte = 8'hff;
                   endcase
            R_R3:  case (k)
                       10'd0: resp_byte = 8'h00;
                       10'd1: resp_byte = 8'hc0;   // bit30 = CCS。ブロック番地のカード
                       10'd2: resp_byte = 8'hff;
                       10'd3: resp_byte = 8'h80;
                       10'd4: resp_byte = 8'h00;
                       default: resp_byte = 8'hff;
                   endcase
            R_READ: begin
                if (k == 10'd0)       resp_byte = 8'h00;    // R1
                else if (k < 10'd4)   resp_byte = 8'hff;    // 少し待たせる
                else if (k == 10'd4)  resp_byte = 8'hfe;    // データの始まり
                else if (k < 10'd517) resp_byte = card[(blk * 512 + {22'd0, k} - 32'd5) % CARD_BYTES];
                else                  resp_byte = 8'hff;    // CRC 2 バイト
            end
            R_WRESP: case (k)
                       10'd0: resp_byte = 8'h05;          // データを受け付けた
                       10'd1, 10'd2: resp_byte = 8'h00;   // busy
                       default: resp_byte = 8'hff;
                   endcase
            default: resp_byte = 8'hff;
        endcase
    endfunction

    wire [7:0] got = {mosi_sr[6:0], sd_mosi};
    wire       byte_done = (bitcnt == 3'd7);

    // 立ち上がりで MOSI を取り込み、コマンドを組み立てる
    always @(posedge sd_clk) begin
        if (!sd_cs_n) begin
            mosi_sr <= {mosi_sr[6:0], sd_mosi};
            bitcnt  <= bitcnt + 3'd1;

            if (byte_done) begin
                if (wst == W_TOKEN && got == 8'hfe) begin
                    wst <= W_DATA; widx <= 10'd0;
                end else if (wst == W_TOKEN && got[7:6] != 2'b01) begin
                    // データの始まりを待つ（0xFF などは読み流す）
                end else if (wst == W_DATA) begin
                    card[(wblk * 512 + {22'd0, widx}) % CARD_BYTES] <= got;
                    widx <= widx + 10'd1;
                    if (widx == 10'd511) begin wst <= W_CRC; widx <= 10'd0; end
                end else if (wst == W_CRC) begin
                    widx <= widx + 10'd1;
                    if (widx == 10'd1) begin
                        wst    <= W_IDLE;
                        writes <= writes + 32'd1;
                        resp   <= R_WRESP;
                        ridx   <= 10'd0;
                    end
                end else if (in_cmd) begin
                    cmdbuf[cmdidx] <= got;
                    if (cmdidx == 3'd5) begin
                        in_cmd <= 1'b0;
                        ridx   <= 10'd0;
                        case (cmdbuf[0][5:0])
                            6'd0:  begin saw_cmd0 <= 1'b1; resp <= R_R1; end
                            6'd8:  begin saw_cmd8 <= 1'b1; resp <= R_R7; end
                            6'd55: resp <= R_R1;
                            6'd58: begin saw_cmd58 <= 1'b1; resp <= R_R3; end
                            6'd16: resp <= R_R1Z;
                            6'd24: begin
                                wblk <= {cmdbuf[1], cmdbuf[2], cmdbuf[3], cmdbuf[4]};
                                wst  <= W_TOKEN;
                                resp <= R_R1Z;
                            end
                            6'd17: begin
                                blk <= {cmdbuf[1], cmdbuf[2], cmdbuf[3], cmdbuf[4]};
                                last_read_blk <= {cmdbuf[1], cmdbuf[2], cmdbuf[3], cmdbuf[4]};
                                resp <= R_READ;
                            end
                            6'd41: begin
                                saw_acmd41 <= 1'b1;
                                if (acmd41_left != 4'd0) begin
                                    acmd41_left <= acmd41_left - 4'd1;
                                    resp <= R_R1;       // まだ用意できていない
                                end else begin
                                    resp <= R_R1Z;      // 準備完了
                                end
                            end
                            default: resp <= R_R1Z;
                        endcase
                    end else begin
                        cmdidx <= cmdidx + 3'd1;
                    end
                end else if (got[7:6] == 2'b01) begin
                    wst       <= W_IDLE;   // 書き込みの途中でコマンドが来たら取りやめる
                    cmdbuf[0] <= got;
                    cmdidx    <= 3'd1;
                    in_cmd    <= 1'b1;
                end
            end
        end
    end

    // 立ち下がりで次のビットを出す。バイトの切れ目で次の応答を用意する。
    always @(negedge sd_clk) begin
        if (!sd_cs_n) begin
            if (bitcnt == 3'd0) begin
                miso_sr <= resp_byte(resp, ridx);
                if (resp != R_NONE) begin
                    if ((resp == R_READ && ridx >= 10'd518) ||
                        (resp != R_READ && ridx >= 10'd4))
                        resp <= R_NONE;
                    ridx <= ridx + 10'd1;
                end
            end else begin
                miso_sr <= {miso_sr[6:0], 1'b1};
            end
        end else begin
            miso_sr <= 8'hff;
        end
    end
endmodule
