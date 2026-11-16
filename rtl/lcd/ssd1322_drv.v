// 表示 RAM の内容を SSD1322（3.12 インチ 256x64 OLED）へ送る。
//
// 本機の LCD は 240x32。OLED は 256x64 なので、
//   横: 通常は中央へ。本体の WITH_INDICATORS=1 は右寄せし左16ドットに状態表示
//   縦: 1 行を 2 行に引き伸ばして 64 行ぶん使う
// とすると、ほぼ画面いっぱいになる。
//
// SSD1322 は 1 画素 4 ビット（16 階調）で、1 バイトに 2 画素入る。
// 1 行 256 画素 = 128 バイト、64 行で 8192 バイト。
//
// 手順は、実機で動作している Raspberry Pi 版（spidev + RPi.GPIO）から
// そのまま移した。自分で組んだ版では何も表示されなかったので、動いて
// いるものに合わせてある。合わせたのは次の 4 点。
//
//   1. SPI はモード 3（クロックは H で待機し、立ち上がりで取り込む）
//   2. リセットは 0.5 秒下げてから 1 秒待つ（データシートの最小値より
//      ずっと長いが、動いている方に合わせる）
//   3. CS# は 1 バイトごとに上げ下げする（spidev が 1 回の転送ごとに
//      CS を上げ下げするので、相手はその前提で動いている）
//   4. 初期化の最後に RAM を消してから表示をオンにする
//
// 画素の取り出しは表示 RAM の読み出し口を他の読み手と分け合える作り。
// px_grant が 1 の拍に番地を出すと、次の拍に px_in が来る。
module ssd1322_drv #(
    parameter CLK_HZ   = 25_200_000,
    parameter BRIGHT   = 4'hF,       // 点いている画素の明るさ
    // リセットの長さ。Pi 版に合わせて長く取る。
    parameter RESET_MS = 500,
    parameter WAIT_MS  = 1000,
    // 3 線 SPI にするとき 1。1 バイトを 9 ビットで送り（先頭が D/C）、
    // D/C ピンは使わない。モジュールの BS0 が H だとこちらになる。
    parameter THREE_WIRE = 0,
    // CS を下げてから最初のクロックまで、および次のバイトまでの間隔。
    // Pi の spidev は転送ごとに CS を上げ下げするが、その間隔は
    // マイクロ秒単位ある。こちらは 1 拍（約 40ns）しか空けていなかった
    // ので、相手が境目を認識できていない可能性を考えて余裕を持たせる。
    parameter CS_GAP = 8,
    // 1 ビットの長さを伸ばす倍率。1 なら 4 拍（クロックの 1/4 の速さ）。
    // Pi は 5MHz で動かしていたので、速さを疑うときはここを上げる。
    parameter PRESCALE = 1,
    parameter WITH_INDICATORS = 0
) (
    input  wire       clk,
    input  wire       rst_n,

    // 表示 RAM の読み出し（許可制）
    output wire [7:0] px_x,
    output wire [4:0] px_y,
    input  wire       px_grant,
    input  wire       px_in,
    input  wire [23:0] symbols,     // 同期済みのLCD状態。フレーム開始で固定する。
    input  wire [7:0]  contrast,    // 明るさ（SSD1322 のコントラスト 0-255）。毎フレームの頭で送る

    // 重ね表示（メンテナンスメニュー）。ovl_en の間は画面全体を重ね表示から取る。
    // フレームの頭で切り替える。番地を出した次の拍に ovl_px が来る（px_in と同じ）
    input  wire        ovl_en,
    output wire [7:0]  ovl_x,
    output wire [5:0]  ovl_y,
    input  wire        ovl_px,

    // OLED
    output reg        oled_sclk,
    output reg        oled_sdin,
    output reg        oled_dc,       // 0 = コマンド、1 = データ
    output reg        oled_cs_n,
    output reg        oled_res_n,

    output reg        ready,         // 表示オンまで終わった

    // 切り分け用
    output wire [3:0] dbg_st,
    output wire       dbg_slow
);
    // ---- 初期化のコマンド列（Pi 版と同じ順・同じ値）------------------------
    // {DC, バイト}。DC=0 がコマンド、DC=1 がそのパラメータ。
    localparam [5:0] INIT_LEN = 6'd35;

    function [8:0] init_rom(input [5:0] i);
        case (i)
            6'd0:  init_rom = 9'h0FD;   // コマンドロック
            6'd1:  init_rom = 9'h112;   //   解除
            6'd2:  init_rom = 9'h0AE;   // 表示オフ
            6'd3:  init_rom = 9'h0B3;   // クロック分周と発振周波数
            6'd4:  init_rom = 9'h191;
            6'd5:  init_rom = 9'h0CA;   // 多重化率
            6'd6:  init_rom = 9'h13F;   //   64 行
            6'd7:  init_rom = 9'h0A2;   // 表示オフセット
            6'd8:  init_rom = 9'h100;
            6'd9:  init_rom = 9'h0A1;   // 開始行
            6'd10: init_rom = 9'h100;
            6'd11: init_rom = 9'h0A0;   // 再マップ
            6'd12: init_rom = 9'h114;
            6'd13: init_rom = 9'h111;
            6'd14: init_rom = 9'h0AB;   // 機能選択
            6'd15: init_rom = 9'h101;
            6'd16: init_rom = 9'h0B4;   // 表示強調 A
            6'd17: init_rom = 9'h1A0;
            6'd18: init_rom = 9'h1FD;
            6'd19: init_rom = 9'h0C1;   // コントラスト
            6'd20: init_rom = 9'h180;   //   Pi 版は 0x80
            6'd21: init_rom = 9'h0C7;   // マスターコントラスト
            6'd22: init_rom = 9'h10F;
            6'd23: init_rom = 9'h0B1;   // 位相長
            6'd24: init_rom = 9'h1E2;
            6'd25: init_rom = 9'h0D1;   // 表示強調 B
            6'd26: init_rom = 9'h182;
            6'd27: init_rom = 9'h120;
            6'd28: init_rom = 9'h0BB;   // プリチャージ電圧
            6'd29: init_rom = 9'h11F;
            6'd30: init_rom = 9'h0B6;   // 第 2 プリチャージ期間
            6'd31: init_rom = 9'h108;
            6'd32: init_rom = 9'h0BE;   // VCOMH
            6'd33: init_rom = 9'h107;
            6'd34: init_rom = 9'h0A6;   // 通常表示
            default: init_rom = 9'h0E3; // NOP
        endcase
    endfunction

    // RAM を消すときの指定（Pi 版と同じく RAM の全域）
    localparam [5:0] CLR_LEN = 6'd7;
    function [8:0] clr_rom(input [5:0] i);
        case (i)
            6'd0: clr_rom = 9'h015;     // 列アドレス
            6'd1: clr_rom = 9'h100;     //   0x00 から
            6'd2: clr_rom = 9'h177;     //   0x77 まで（480 画素）
            6'd3: clr_rom = 9'h075;     // 行アドレス
            6'd4: clr_rom = 9'h100;     //   0 から
            6'd5: clr_rom = 9'h17F;     //   127 まで
            default: clr_rom = 9'h05C;  // RAM 書き込み開始
        endcase
    endfunction
    localparam integer CLR_BYTES = 128 * 120;   // Pi 版と同じ数だけ 0 を書く

    // 毎フレームの頭: 明るさと書き込み範囲（Pi 版の描画と同じ 0x1C〜0x5B）。
    // 明るさは 1 番目のパラメータを contrast に差し替える（frm_cur）。
    localparam [5:0] FRM_LEN = 6'd9;
    function [8:0] frm_rom(input [5:0] i);
        case (i)
            6'd0: frm_rom = 9'h0C1;     // コントラスト
            6'd1: frm_rom = 9'h180;     //   （contrast に差し替え）
            6'd2: frm_rom = 9'h015;     // 列アドレス
            6'd3: frm_rom = 9'h11C;     //   0x1C から
            6'd4: frm_rom = 9'h15B;     //   0x5B まで（256 画素）
            6'd5: frm_rom = 9'h075;     // 行アドレス
            6'd6: frm_rom = 9'h100;     //   0 から
            6'd7: frm_rom = 9'h13F;     //   63 まで
            default: frm_rom = 9'h05C;  // RAM 書き込み開始
        endcase
    endfunction

    // ---- 切り分け用の覗き窓 ------------------------------------------------
    reg [18:0] byte_cnt;
    assign dbg_slow = byte_cnt[18];

    // ---- SPI の送信（モード 3・CS は 1 バイトごと）-------------------------
    // 1 ビットを 4 拍で送る。
    //   0: SCLK を下げて SDIN を出す   2: SCLK を上げる（相手が取り込む）
    // 待機中は SCLK を H に保つ（モード 3）。
    localparam integer NBITS = (THREE_WIRE != 0) ? 9 : 8;

    reg [8:0] sh;
    reg [3:0] bit_cnt;
    reg [1:0] phase;
    reg       spi_busy, spi_start, spi_dc;
    reg [7:0] spi_byte;
    reg [7:0] gap_cnt;        // CS の前後に空ける拍数
    reg [1:0] spi_stage;      // 0=CS前 1=送信中 2=CS後
    reg [7:0] pre_cnt;        // 1 拍を伸ばすための数え

    always @(posedge clk) begin
        if (!rst_n) begin
            oled_sclk <= 1'b1;          // モード 3 は H で待機
            oled_sdin <= 1'b0;
            oled_cs_n <= 1'b1;
            oled_dc   <= 1'b0;
            spi_busy  <= 1'b0;
            bit_cnt   <= 4'd0;
            phase     <= 2'd0;
            byte_cnt  <= 19'd0;
            gap_cnt   <= 8'd0;
            spi_stage <= 2'd0;
            pre_cnt   <= 8'd0;
        end else if (!spi_busy) begin
            oled_sclk <= 1'b1;
            oled_cs_n <= 1'b1;          // 1 バイトごとに上げる
            phase     <= 2'd0;
            if (spi_start) begin
                // 3 線なら先頭に D/C を付けて 9 ビット、4 線なら 8 ビット
                sh        <= (THREE_WIRE != 0) ? {spi_dc, spi_byte}
                                               : {spi_byte, 1'b0};
                oled_dc   <= spi_dc;    // D/C は CS より先に確定させる
                oled_cs_n <= 1'b0;      // 下げる
                spi_busy  <= 1'b1;
                bit_cnt   <= 4'd0;
                gap_cnt   <= CS_GAP[7:0];
                spi_stage <= 2'd0;      // まず間隔を空ける
                pre_cnt   <= 8'd0;
            end
        end else if (spi_stage == 2'd0) begin
            // CS を下げてから最初のクロックまで待つ
            if (gap_cnt == 8'd0) spi_stage <= 2'd1;
            else gap_cnt <= gap_cnt - 8'd1;
        end else if (spi_stage == 2'd2) begin
            // 最後のビットのあと、CS を上げてから次まで待つ
            oled_cs_n <= 1'b1;
            if (gap_cnt == 8'd0) spi_busy <= 1'b0;
            else gap_cnt <= gap_cnt - 8'd1;
        end else if (pre_cnt != 8'd0) begin
            pre_cnt <= pre_cnt - 8'd1;      // 1 拍を伸ばす
        end else begin
            pre_cnt <= PRESCALE[7:0] - 8'd1;
            phase   <= phase + 2'd1;
            case (phase)
                2'd0: begin
                    oled_sclk <= 1'b0;              // 下げて
                    oled_sdin <= sh[8];             // 値を出す
                end
                2'd2: oled_sclk <= 1'b1;            // 立ち上がりで取り込まれる
                2'd3: begin
                    if (bit_cnt == NBITS[3:0] - 4'd1) begin
                        spi_stage <= 2'd2;          // CS を上げて間隔を空ける
                        gap_cnt   <= CS_GAP[7:0];
                        byte_cnt  <= byte_cnt + 19'd1;
                    end else begin
                        sh      <= {sh[7:0], 1'b0};
                        bit_cnt <= bit_cnt + 4'd1;
                    end
                end
                default: ;
            endcase
        end
    end

    // ---- 状態 --------------------------------------------------------------
    localparam S_RESET  = 4'd0,   // RES# を下げて待つ
               S_WAIT   = 4'd1,   // RES# を上げて待つ
               S_INIT   = 4'd2,   // 初期化コマンド
               S_CLRCMD = 4'd3,   // RAM 消去の範囲指定
               S_CLRDAT = 4'd4,   // RAM を 0 で埋める
               S_ON     = 4'd5,   // 表示オン
               S_FRM    = 4'd6,   // 毎フレームの範囲指定
               S_PIX0   = 4'd7,   // 左の画素
               S_PIX0W  = 4'd8,
               S_PIX1   = 4'd9,   // 右の画素
               S_PIX1W  = 4'd10,
               S_SEND   = 4'd11,  // 1 バイト送る
               S_NEXT   = 4'd12;

    reg [3:0] st;
    assign dbg_st = st;

    // ---- 画素の取り出し ----------------------------------------------------
    // 1 バイトに 2 画素入るので out_x は 2 ずつ進み、右の画素は out_x+1。
    reg [7:0] out_x;          // 0..254（偶数）
    reg [5:0] out_y;          // 0..63

    wire [8:0] cur_x = {1'b0, out_x} +
                       (((st == S_PIX1) || (st == S_PIX1W)) ? 9'd1 : 9'd0);
    localparam [8:0] PIC_X = WITH_INDICATORS ? 9'd16 : 9'd8;
    wire       in_pic = (cur_x >= PIC_X) && (cur_x < PIC_X + 9'd240);
    assign px_x = cur_x[7:0] - PIC_X[7:0];
    assign px_y = out_y[5:1];
    reg [23:0] frame_symbols;
    reg [7:0]  frame_contrast;
    reg        frame_ovl;
    assign ovl_x = cur_x[7:0];
    assign ovl_y = out_y;
    wire indicator_dot;
    generate if (WITH_INDICATORS) begin : g_indicators
        lcd_indicators u_indicators (
            .x(cur_x[3:0]), .y(out_y), .symbols(frame_symbols), .dot(indicator_dot));
    end else begin : g_no_indicators
        assign indicator_dot = 1'b0;
    end endgenerate

    localparam integer T_RESET = (CLK_HZ / 1000) * RESET_MS;
    localparam integer T_WAIT  = (CLK_HZ / 1000) * WAIT_MS;

    reg [25:0] timer;
    reg [5:0]  idx;
    reg [14:0] clr_cnt;
    reg [3:0]  pix_l, pix_r;

    wire [8:0] init_cur = init_rom(idx);
    wire [8:0] clr_cur  = clr_rom(idx);
    wire [8:0] frm_cur  = (idx == 6'd1) ? {1'b1, frame_contrast} : frm_rom(idx);

    always @(posedge clk) begin
        if (!rst_n) begin
            st <= S_RESET; timer <= 26'd0; idx <= 6'd0; clr_cnt <= 15'd0;
            oled_res_n <= 1'b0;
            out_x <= 8'd0; out_y <= 6'd0;
            spi_start <= 1'b0; ready <= 1'b0;
            frame_symbols <= 24'd0;
            frame_contrast <= 8'h80;
            frame_ovl <= 1'b0;
        end else begin
            spi_start <= 1'b0;

            case (st)
                // RES# を長めに下げる
                S_RESET: begin
                    oled_res_n <= 1'b0;
                    if (timer == T_RESET[25:0]) begin
                        timer      <= 26'd0;
                        oled_res_n <= 1'b1;
                        st         <= S_WAIT;
                    end else timer <= timer + 26'd1;
                end
                // 上げてからさらに待つ
                S_WAIT: if (timer == T_WAIT[25:0]) begin
                    timer <= 26'd0;
                    idx   <= 6'd0;
                    st    <= S_INIT;
                end else timer <= timer + 26'd1;
                // 初期化
                S_INIT: if (!spi_busy && !spi_start) begin
                    if (idx == INIT_LEN) begin
                        idx <= 6'd0;
                        st  <= S_CLRCMD;
                    end else begin
                        spi_dc    <= init_cur[8];
                        spi_byte  <= init_cur[7:0];
                        spi_start <= 1'b1;
                        idx       <= idx + 6'd1;
                    end
                end
                // RAM 消去の範囲指定
                S_CLRCMD: if (!spi_busy && !spi_start) begin
                    spi_dc    <= clr_cur[8];
                    spi_byte  <= clr_cur[7:0];
                    spi_start <= 1'b1;
                    if (idx == CLR_LEN - 6'd1) begin
                        idx     <= 6'd0;
                        clr_cnt <= 15'd0;
                        st      <= S_CLRDAT;
                    end else idx <= idx + 6'd1;
                end
                // RAM を 0 で埋める
                S_CLRDAT: if (!spi_busy && !spi_start) begin
                    spi_dc    <= 1'b1;
                    spi_byte  <= 8'h00;
                    spi_start <= 1'b1;
                    if (clr_cnt == CLR_BYTES[14:0] - 15'd1) st <= S_ON;
                    else clr_cnt <= clr_cnt + 15'd1;
                end
                // 表示オン
                S_ON: if (!spi_busy && !spi_start) begin
                    spi_dc    <= 1'b0;
                    spi_byte  <= 8'hAF;
                    spi_start <= 1'b1;
                    ready     <= 1'b1;
                    idx       <= 6'd0;
                    st        <= S_FRM;
                end
                // 毎フレームの範囲指定
                S_FRM: if (!spi_busy && !spi_start) begin
                    if (idx == 0) begin
                        frame_symbols  <= symbols;
                        frame_contrast <= contrast;
                        frame_ovl      <= ovl_en;
                    end
                    spi_dc    <= frm_cur[8];
                    spi_byte  <= frm_cur[7:0];
                    spi_start <= 1'b1;
                    if (idx == FRM_LEN - 6'd1) begin
                        idx   <= 6'd0;
                        out_x <= 8'd0;
                        out_y <= 6'd0;
                        st    <= S_PIX0;
                    end else idx <= idx + 6'd1;
                end
                // 左の画素。読み出し口が空いている拍に読む。
                S_PIX0: if (frame_ovl) begin
                    st <= S_PIX0W;                  // 重ね表示は画面全体。次の拍に来る
                end else if (!in_pic) begin
                    pix_l <= indicator_dot ? BRIGHT : 4'd0;
                    st    <= S_PIX1;
                end else if (px_grant) begin
                    st <= S_PIX0W;
                end
                S_PIX0W: begin
                    pix_l <= (frame_ovl ? ovl_px : px_in) ? BRIGHT : 4'd0;
                    st    <= S_PIX1;
                end
                // 右の画素
                S_PIX1: if (frame_ovl) begin
                    st <= S_PIX1W;
                end else if (!in_pic) begin
                    pix_r <= indicator_dot ? BRIGHT : 4'd0;
                    st    <= S_SEND;
                end else if (px_grant) begin
                    st <= S_PIX1W;
                end
                S_PIX1W: begin
                    pix_r <= (frame_ovl ? ovl_px : px_in) ? BRIGHT : 4'd0;
                    st    <= S_SEND;
                end
                // 2 画素を 1 バイトにして送る
                S_SEND: if (!spi_busy && !spi_start) begin
                    spi_dc    <= 1'b1;
                    spi_byte  <= {pix_l, pix_r};
                    spi_start <= 1'b1;
                    st        <= S_NEXT;
                end
                default: begin                   // S_NEXT
                    if (out_x == 8'd254) begin   // 1 行 = 128 バイト
                        out_x <= 8'd0;
                        if (out_y == 6'd63) begin
                            out_y <= 6'd0;
                            idx   <= 6'd0;
                            st    <= S_FRM;      // 1 枚終わり。次の枚へ
                        end else begin
                            out_y <= out_y + 6'd1;
                            st    <= S_PIX0;
                        end
                    end else begin
                        out_x <= out_x + 8'd2;
                        st    <= S_PIX0;
                    end
                end
            endcase
        end
    end
endmodule
