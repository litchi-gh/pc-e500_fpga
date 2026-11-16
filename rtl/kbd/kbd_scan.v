// 本物のキー（タクトスイッチの行列）を読む。FPGA のピンは 4 本。
//
// 配線（docs/KEYBOARD.md）
//   kb_ser  → 1 個目の 74HC595 の SER（2 個目は 1 個目の QH' から）
//   kb_clk  → 2 個の 595 の SRCLK と、74HC165 の CLK（CLK INH は GND）
//   kb_lat  → 2 個の 595 の RCLK と、165 の SH/LD（L で取り込み、H でずらす）
//   kb_qh  ← 165 の QH
//
//   KO0〜KO11: 1 個目の 595 の QA〜QH = KO0〜KO7、2 個目の QA〜QD = KO8〜KO11（QE〜QH は空き）。
//              各 KO にダイオード（アノード = 595、カソード = キー側）
//   KI0〜KI7 : 165 の A〜H。それぞれ 47kΩ で GND へ（165 にはプルダウンが無い）
//   ON キー  : 行列の KO11 x KI1 に置く
//
// 押されたキーは「選んだ列 = H」のときに KI が H になる。選んでいない列は L で、
// 列側のダイオードは595の出力同士の衝突を防ぐ。3キー以上のゴーストは防がない。
//
// CPU の KO（F0h / F1h）には従わず、ここが自分で 12 列を順に回して 96 キーの状態を持つ。
// その状態をシリアル・USB と同じように key_matrix へ OR する。
//
// 1 列の手順
//   1. 595 に 16 ビット送る（MSB から。最後に送ったビットが KO0）
//   2. LAT を L→H: H への立ち上がりで 595 がその列を出す
//   3. SETTLE_US 待つ（キーとダイオードを通った KI が落ち着くまで）
//   4. LAT を L→H: L の間に 165 が KI を取り込む。595 は同じ値を出し直すだけ
//   5. CLK を 8 回入れて 165 を読む（取り込み直後の QH が KI7、以後 KI6 … KI0）
// 12 列を SCAN_MS ごとに 1 周し、最後に全部の列を L にして読む（そのとき H の行は外から
// 引かれているので無視する）。2 周続けて同じ値になったキーだけ状態を変える（チャタリング除去）。
// 時間はすべてパラメータなので、試作で合わなければここを変える。
module kbd_scan #(
    parameter CLK_HZ    = 24_000_000,
    parameter SCAN_MS   = 4,     // 12 列を 1 周する間隔
    parameter SETTLE_US = 20     // 列を切り替えてから KI を取り込むまで
) (
    input  wire        clk,
    input  wire        rst_n,

    output reg         kb_ser,
    output reg         kb_clk,
    output reg         kb_lat,
    input  wire        kb_qh,      // 非同期

    output reg  [95:0] keys        // key_matrix と同じ並び（列 * 8 + 行）
);
    localparam integer SCAN_CYC   = (CLK_HZ / 1000) * SCAN_MS;
    localparam integer SETTLE_CYC = (CLK_HZ / 1000000) * SETTLE_US;

    // QH を 2 段で取り込む
    reg qh_s1, qh_s2;
    always @(posedge clk) begin
        qh_s1 <= kb_qh;
        qh_s2 <= qh_s1;
    end

    localparam S_WAIT = 3'd0, S_SHIFT = 3'd1, S_LAT1 = 3'd2, S_SETTLE = 3'd3,
               S_LAT2 = 3'd4, S_READ = 3'd5;
    reg [2:0]  st;
    reg [23:0] timer;          // 1 周の間隔
    reg [11:0] settle;
    reg [3:0]  col;            // 0..11、12 = 全部 L
    reg [15:0] pattern;        // 595 に送る 16 ビット
    reg [4:0]  nbit;
    reg [2:0]  ph;             // 1 ビット = 8 拍
    reg [6:0]  rd;             // 165 から読んだ最初の 7 行（8 行目は読んだ拍に rd_last へ）
    reg [87:0] now_scan;       // この周に読んだ列 0〜10（列 11 は読み終えたその拍に fin_scan へ）
    reg [95:0] prev_scan;      // 前の周に読んだ値
    reg [7:0]  stuck;          // 全部の列が L なのに H だった行（外から引かれている。無視する）

    // 8 行目を読む拍の 1 列ぶん（{KI7..KI0}）と、列 11 を読み終えた拍の 1 周ぶん
    wire [7:0]  rd_last  = {rd, qh_s2};
    wire [95:0] raw_scan = {rd_last, now_scan};
    wire [95:0] fin_scan = raw_scan & {12{~stuck}};
    wire [95:0] changed  = fin_scan ^ prev_scan;
    wire        last_bit = (st == S_READ) && (ph == 3'd5) && (nbit == 5'd7);

    always @(posedge clk) begin
        if (!rst_n) begin
            st <= S_WAIT; timer <= 24'd0; settle <= 12'd0; col <= 4'd0;
            nbit <= 5'd0; ph <= 3'd0; pattern <= 16'd0; rd <= 7'd0;
            kb_ser <= 1'b0; kb_clk <= 1'b0; kb_lat <= 1'b1;
            now_scan <= 88'd0; prev_scan <= 96'd0; keys <= 96'd0; stuck <= 8'd0;
        end else begin
            if (timer != 24'd0) timer <= timer - 24'd1;
            case (st)
                S_WAIT: if (timer == 24'd0) begin
                    timer   <= SCAN_CYC[23:0] - 24'd1;
                    col     <= 4'd0;
                    pattern <= 16'd1;                // KO0 だけ H
                    nbit    <= 5'd0;
                    ph      <= 3'd0;
                    st      <= S_SHIFT;
                end
                // 595 に 16 ビット。ph 0: SER を出す 2: CLK H 4: CLK L 7: 次のビットへ
                S_SHIFT: begin
                    ph <= ph + 3'd1;
                    case (ph)
                        3'd0: kb_ser <= pattern[15 - nbit[3:0]];
                        3'd2: kb_clk <= 1'b1;
                        3'd4: kb_clk <= 1'b0;
                        3'd7: begin
                            nbit <= nbit + 5'd1;
                            if (nbit == 5'd15) st <= S_LAT1;
                        end
                        default: ;
                    endcase
                end
                // LAT を 4 拍 L にしてから H（立ち上がりで 595 が列を出す）。H にして 4 拍おく
                S_LAT1, S_LAT2: begin
                    ph <= ph + 3'd1;
                    case (ph)
                        3'd0: kb_lat <= 1'b0;
                        3'd4: kb_lat <= 1'b1;
                        3'd7: begin
                            nbit <= 5'd0;
                            if (st == S_LAT1) begin
                                settle <= SETTLE_CYC[11:0];
                                st     <= S_SETTLE;
                            end else st <= S_READ;
                        end
                        default: ;
                    endcase
                end
                S_SETTLE: if (settle == 12'd0) begin
                    ph <= 3'd0;
                    st <= S_LAT2;
                end else settle <= settle - 12'd1;
                // 165 を 8 ビット読む。ph 5: QH を読む 6: CLK H（次のビットへずれる） 7: CLK L
                S_READ: if (last_bit) begin
                    // 8 ビット目。列ごとにしまって次の列へ
                    nbit <= 5'd0;
                    ph   <= 3'd0;
                    st   <= S_SHIFT;
                    if (col == 4'd12) begin
                        // 全部の列を L にして読んだ値。H の行は次の周から無視する。周の終わりまで待つ
                        stuck <= rd_last;
                        st    <= S_WAIT;
                    end else if (col == 4'd11) begin
                        // 1 周終わり。2 周続けて同じ値のキーだけ状態を変える
                        keys      <= (fin_scan & ~changed) | (keys & changed);
                        prev_scan <= fin_scan;
                        pattern   <= 16'd0;          // 次は全部 L
                        col       <= 4'd12;
                    end else begin
                        now_scan[col * 8 +: 8] <= rd_last;
                        pattern <= pattern << 1;
                        col     <= col + 4'd1;
                    end
                end else begin
                    ph <= ph + 3'd1;
                    case (ph)
                        3'd5: rd <= {rd[5:0], qh_s2};
                        3'd6: kb_clk <= 1'b1;
                        3'd7: begin
                            kb_clk <= 1'b0;
                            nbit   <= nbit + 5'd1;
                        end
                        default: ;
                    endcase
                end
                default: st <= S_WAIT;
            endcase
        end
    end
endmodule
