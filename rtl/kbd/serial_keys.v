// PC のターミナルから来た文字を、キーを押して離す動きに変える。
//
// キーは「押しっぱなしにする時間」と「離しておく時間」の両方が要る。
// ROM はサブタイマ（64Hz = 15.6ms）ごとにキーを見に行くので、短いと
// 取りこぼす。ゴールデンモデルで測った境界は次のとおり（sim/kbd）。
//
//   押し 30ms 以下 … 1 つも届かない
//   押し 40ms      … 届くが、離し 20ms だと次のキーが落ちる
//   離し 40ms 以上 … 連続して打てる
//
// 余裕を見て 60ms 押し / 40ms 離しにする。1 文字 100ms なので 10 文字/秒。
// 速く打たれたぶんは FIFO に溜める。
//
// SHIFT が要る記号は、SHIFT だけを先に SHIFT_MS 押してから文字のキーを足す。
// 同時に押すと ROM は SHIFT を見落とし、" が W になる（sim/hw の CE-140F 試験で発覚。
// 参照エミュレータでも同じ）。先行 20ms で効いたので、サブタイマ 2 周期以上の 40ms にした。
//
// 注意: F1 や BASIC のように画面の作り直しを伴うキーは、ROM が落ち着くまで
// 1 秒ほどかかる。その間に打った文字は落ちる（実機でも同じ）。
//
// 対応表（キー番号 = 列 * 8 + 行。rtl/kbd/key_matrix.v の表を参照）
//   英字      大文字・小文字とも同じキー（大小は機械側の CAPS が決める）
//   数字・記号 刻印どおり。SHIFT が要る記号は SHIFT を先に押してから押す
//   改行      ENTER（LF は捨てるので CRLF でも 1 回）
//   Ctrl-C    ON/BRK      Ctrl-B BASIC   Ctrl-N MENU
//   Ctrl-F    2ndF        Ctrl-L CAPS    Ctrl-K KANA    Ctrl-O OFF
//   BS / DEL  BS / DEL    ^      ^（べき乗）
//   ESC [ A/B/C/D  上下右左
//   ESC O P..T     F1..F5（Tera Term は F1〜F4 をこれで送る）
//   ESC [ 11~..15~ F1..F5（VT220 / xterm 形式。Tera Term の F5 は ESC [15~）
//   ESC O A/B/C/D  上下右左（アプリケーションモードの端末）
//   ESC [ 1~ / ESC [ H / ESC O H  ↕（MENU の上のメニュー切り替えキー。Home キー）
//   ESC [ 2~  INS（Insert キー）   ESC [ 3~  DEL（Delete キー）
//   ESC [ 17~ 18~ 19~ 20~  MENU / BASIC / 2ndF / KANA（F6〜F9。USB キーボードと同じ）
//   ESC 単独  ON/BRK（Esc キー。USB キーボードと同じ）
//   ESC [5~ / ESC [6~（PageUp / PageDown）、ESC [1;5A / ESC [1;5B（Ctrl+↑ / Ctrl+↓）
//             OLED を明るく / 暗く（キーは押さない。Tera Term は Ctrl+↑↓ をスクロールに使う）
//   ESC [21~（F10）/ ESC [23~（F11）  メンテナンスメニューを開く（キーは押さない）
//   Ctrl-R    RESET ボタン（SC62015 をリセット。内蔵 RAM・カードは残る）
//   ESC [ 24~（F12）/ ESC Ctrl-R（Alt+Ctrl-R）  ALL RESET（ON を押したまま RESET。
//             ROM が「スベテノ データヲ ショウキョ シマスカ?」と Y/N で聞く）
//
// 本体だけにあるキーは Alt + 文字（端末は ESC + 文字を送る）。大文字小文字は問わない。
//   Alt-S SIN    Alt-C COS    Alt-T TAN    Alt-N LN     Alt-G LOG
//   Alt-Q √      Alt-2 x²     Alt-I 1/x    Alt-E EXP    Alt-H HYP
//   Alt-D DEG    Alt-X HEX    Alt-F FSE    Alt-P +/-    Alt-R RCL
//   Alt-M STO    Alt-Z C·CE   Alt-A STAT   Alt-o / Alt-0 OFF   Alt-B ON/BRK
//   Alt-J  次のキーを SHIFT と一緒に押す（SHIFT + 関数キーなど）
//   Alt-K  次のキーを CTRL と一緒に押す
// 大文字の ESC O は F1〜F5 の始まりなので、OFF は小文字の Alt-o（ESC o）か Alt-0、Ctrl-O。
// Tera Term などで Alt + 数字が送れない端末向けに、Ctrl-O（制御文字 1 つ）でも切れる。
//
// ESC のあと ESC_MS 何も来なければ、単独の ESC（ON/BRK）とみなす。
// 速く打って FIFO に溜まっていると、ESC の直後の文字は Alt + 文字として読まれる。
module serial_keys #(
    parameter CLK_HZ  = 27_000_000,
    parameter HOLD_MS = 60,
    parameter GAP_MS  = 40,
    parameter SHIFT_MS = 40,
    parameter ESC_MS  = 30,
    parameter RESET_MS = 10,           // RESET ボタンを押している時間
    parameter ALLRESET_ON_MS = 2000,   // ALL RESET でリセット後も ON を押し続ける時間（参照と同じ）
    parameter FIFO_AW = 8
) (
    input  wire       clk,
    input  wire       rst_n,

    input  wire [7:0] din,
    input  wire       din_valid,

    output reg [95:0] keys,       // 12 列 × 8 行。bit = 列 * 8 + 行
    output reg        overflow,   // 満杯で捨てた記録。リセットまで保持する。
    output reg        cpu_reset,  // 本体の RESET ボタン（SC62015 をリセットする。RAM は残る）
    output reg        bright_up,  // OLED を明るく / 暗く（1 拍のパルス）
    output reg        bright_dn,
    output reg        menu_req    // F10（ESC [21~）: メンテナンスメニューを開く（1 拍のパルス）
);
    // ---- キー番号 ----------------------------------------------------------
    localparam [6:0] K_SHIFT = 7'd6,  K_CTRL = 7'd7,  K_MENU  = 7'd2,
                     K_BASIC = 7'd4,  K_CAPS = 7'd14, K_KANA  = 7'd15,
                     K_SPACE = 7'd22, K_DOWN = 7'd23, K_UP    = 7'd30,
                     K_LEFT  = 7'd31, K_RIGHT= 7'd38, K_ENTER = 7'd39,
                     K_DEL   = 7'd76, K_BS   = 7'd77, K_INS   = 7'd78,
                     K_2NDF  = 7'd81, K_F5   = 7'd82, K_F4    = 7'd83,
                     K_F3    = 7'd84, K_F2   = 7'd85, K_F1    = 7'd86,
                     K_BRK   = 7'd89, K_OFF  = 7'd88, K_TEXT  = 7'd0;   // TEXT = MENU の上の ↕（メニューの切り替え）

    // ---- Alt + 文字 → 本体だけにあるキー ------------------------------------
    // 戻り値 {使える, キー番号}。J / K（次のキーに SHIFT / CTRL）は別に扱う。
    function [7:0] alt_key(input [7:0] ch);
        reg [7:0] c;
        begin
            c = (ch >= 8'h61 && ch <= 8'h7a) ? (ch & 8'hdf) : ch;
            case (c)
                "S": alt_key = {1'b1, 7'd49};   // SIN
                "C": alt_key = {1'b1, 7'd57};   // COS
                "T": alt_key = {1'b1, 7'd65};   // TAN
                "N": alt_key = {1'b1, 7'd58};   // LN
                "G": alt_key = {1'b1, 7'd66};   // LOG
                "Q": alt_key = {1'b1, 7'd59};   // √
                "2": alt_key = {1'b1, 7'd67};   // x²
                "I": alt_key = {1'b1, 7'd74};   // 1/x
                "E": alt_key = {1'b1, 7'd43};   // EXP
                "H": alt_key = {1'b1, 7'd41};   // HYP
                "D": alt_key = {1'b1, 7'd50};   // DEG
                "X": alt_key = {1'b1, 7'd42};   // HEX
                "F": alt_key = {1'b1, 7'd73};   // FSE
                "P": alt_key = {1'b1, 7'd55};   // +/-
                "R": alt_key = {1'b1, 7'd40};   // RCL
                "M": alt_key = {1'b1, 7'd48};   // STO
                "Z": alt_key = {1'b1, 7'd56};   // C·CE
                "A": alt_key = {1'b1, 7'd64};   // STAT
                "0": alt_key = {1'b1, K_OFF};   // OFF
                "O": alt_key = {1'b1, K_OFF};   // OFF（小文字の o。大文字の ESC O は F1〜F5 へ）
                "B": alt_key = {1'b1, K_BRK};   // ON/BRK
                default: alt_key = 8'd0;
            endcase
        end
    endfunction

    // ---- 文字 → キー -------------------------------------------------------
    // 戻り値 {使える, SHIFT が要る, キー番号}
    function [8:0] ascii_key(input [7:0] ch);
        reg [7:0] c;
        begin
            // 小文字は大文字と同じキー
            c = (ch >= 8'h61 && ch <= 8'h7a) ? (ch & 8'hdf) : ch;
            case (c)
                // 英字
                "A": ascii_key = {2'b10, 7'd3};
                "B": ascii_key = {2'b10, 7'd21};
                "C": ascii_key = {2'b10, 7'd13};
                "D": ascii_key = {2'b10, 7'd11};
                "E": ascii_key = {2'b10, 7'd9};
                "F": ascii_key = {2'b10, 7'd18};
                "G": ascii_key = {2'b10, 7'd19};
                "H": ascii_key = {2'b10, 7'd26};
                "I": ascii_key = {2'b10, 7'd32};
                "J": ascii_key = {2'b10, 7'd27};
                "K": ascii_key = {2'b10, 7'd34};
                "L": ascii_key = {2'b10, 7'd35};
                "M": ascii_key = {2'b10, 7'd29};
                "N": ascii_key = {2'b10, 7'd28};
                "O": ascii_key = {2'b10, 7'd33};
                "P": ascii_key = {2'b10, 7'd80};
                "Q": ascii_key = {2'b10, 7'd1};
                "R": ascii_key = {2'b10, 7'd16};
                "S": ascii_key = {2'b10, 7'd10};
                "T": ascii_key = {2'b10, 7'd17};
                "U": ascii_key = {2'b10, 7'd25};
                "V": ascii_key = {2'b10, 7'd20};
                "W": ascii_key = {2'b10, 7'd8};
                "X": ascii_key = {2'b10, 7'd12};
                "Y": ascii_key = {2'b10, 7'd24};
                "Z": ascii_key = {2'b10, 7'd5};
                // 数字
                "0": ascii_key = {2'b10, 7'd47};
                "1": ascii_key = {2'b10, 7'd46};
                "2": ascii_key = {2'b10, 7'd54};
                "3": ascii_key = {2'b10, 7'd62};
                "4": ascii_key = {2'b10, 7'd45};
                "5": ascii_key = {2'b10, 7'd53};
                "6": ascii_key = {2'b10, 7'd61};
                "7": ascii_key = {2'b10, 7'd44};
                "8": ascii_key = {2'b10, 7'd52};
                "9": ascii_key = {2'b10, 7'd60};
                // 記号（刻印そのまま）
                ".": ascii_key = {2'b10, 7'd63};
                "/": ascii_key = {2'b10, 7'd68};
                "*": ascii_key = {2'b10, 7'd69};
                "-": ascii_key = {2'b10, 7'd70};
                "+": ascii_key = {2'b10, 7'd71};
                "=": ascii_key = {2'b10, 7'd79};
                "(": ascii_key = {2'b10, 7'd75};
                ")": ascii_key = {2'b10, 7'd72};
                ",": ascii_key = {2'b10, 7'd36};
                ";": ascii_key = {2'b10, 7'd37};
                "^": ascii_key = {2'b10, 7'd51};    // べき乗（本体の ^ キー）
                " ": ascii_key = {2'b10, K_SPACE};
                // SHIFT と一緒に押す記号（ROM 7.3 の変換表どおり）
                "!":  ascii_key = {2'b11, 7'd1};    // SHIFT + Q
                8'h22: ascii_key = {2'b11, 7'd8};   // "  SHIFT + W
                "#":  ascii_key = {2'b11, 7'd9};    // SHIFT + E
                "$":  ascii_key = {2'b11, 7'd16};   // SHIFT + R
                "%":  ascii_key = {2'b11, 7'd17};   // SHIFT + T
                "&":  ascii_key = {2'b11, 7'd24};   // SHIFT + Y
                8'h27: ascii_key = {2'b11, 7'd25};  // '  SHIFT + U
                "<":  ascii_key = {2'b11, 7'd32};   // SHIFT + I
                ">":  ascii_key = {2'b11, 7'd33};   // SHIFT + O
                "@":  ascii_key = {2'b11, 7'd80};   // SHIFT + P
                "[":  ascii_key = {2'b11, 7'd3};    // SHIFT + A
                "]":  ascii_key = {2'b11, 7'd10};   // SHIFT + S
                "{":  ascii_key = {2'b11, 7'd11};   // SHIFT + D
                "}":  ascii_key = {2'b11, 7'd18};   // SHIFT + F
                8'h5c: ascii_key = {2'b11, 7'd19};  // \  SHIFT + G
                "|":  ascii_key = {2'b11, 7'd26};   // SHIFT + H
                "~":  ascii_key = {2'b11, 7'd27};   // SHIFT + J
                "_":  ascii_key = {2'b11, 7'd34};   // SHIFT + K
                8'h60: ascii_key = {2'b11, 7'd29};  // `  SHIFT + M
                "?":  ascii_key = {2'b11, 7'd36};   // SHIFT + ,
                ":":  ascii_key = {2'b11, 7'd37};   // SHIFT + ;
                // 制御文字
                8'h0d: ascii_key = {2'b10, K_ENTER};
                8'h08: ascii_key = {2'b10, K_BS};
                8'h7f: ascii_key = {2'b10, K_DEL};
                8'h03: ascii_key = {2'b10, K_BRK};    // Ctrl-C
                8'h02: ascii_key = {2'b10, K_BASIC};  // Ctrl-B
                8'h0e: ascii_key = {2'b10, K_MENU};   // Ctrl-N
                8'h06: ascii_key = {2'b10, K_2NDF};   // Ctrl-F
                8'h0c: ascii_key = {2'b10, K_CAPS};   // Ctrl-L
                8'h0b: ascii_key = {2'b10, K_KANA};   // Ctrl-K
                8'h0f: ascii_key = {2'b10, K_OFF};    // Ctrl-O
                default: ascii_key = 9'd0;            // 使えない文字は捨てる
            endcase
        end
    endfunction

    // ---- 受け取った文字を溜める（既定 256 バイト + 読み出しレジスタ）-------
    // 満杯を検査せずに書くと、未処理文字を上書きし、ポインタ一周で空にも見える。
    reg [7:0] fifo [0:(1 << FIFO_AW)-1];
    reg [FIFO_AW:0] wp, rp;
    wire      empty = (wp == rp);
    wire      full = (wp[FIFO_AW] != rp[FIFO_AW]) &&
                     (wp[FIFO_AW-1:0] == rp[FIFO_AW-1:0]);
    reg [7:0] head;
    reg       head_valid;

    // ---- 動きの時間 --------------------------------------------------------
    localparam integer HOLD_CYC = (CLK_HZ / 1000) * HOLD_MS;
    localparam integer GAP_CYC  = (CLK_HZ / 1000) * GAP_MS;
    localparam integer ESC_CYC  = (CLK_HZ / 1000) * ESC_MS;
    localparam integer SHIFT_CYC = (CLK_HZ / 1000) * SHIFT_MS;

    localparam integer RST_CYC  = (CLK_HZ / 1000) * RESET_MS;
    localparam integer ALL_CYC  = (CLK_HZ / 1000) * ALLRESET_ON_MS;

    localparam S_GET = 4'd0, S_ESC = 4'd1, S_CSI = 4'd2, S_SS3 = 4'd3,
               S_HOLD = 4'd4, S_GAP = 4'd5, S_SHIFT = 4'd6, S_RST = 4'd7;

    reg [3:0]  st;
    reg [26:0] timer;             // ALL RESET の ON 押し続け（2 秒）が入る幅
    reg        all_reset;         // いまのリセットが ALL RESET か
    reg [8:0]  dec;
    reg [7:0]  alt;
    reg [6:0]  pend;              // SHIFT / CTRL のあとに押すキー
    reg [4:0]  csi_num;           // ESC [ に続く数字
    reg        csi_ctrl;          // ESC [ 1 ; 5 の「;」を見た（2 つ目の数は修飾キー。5 = Ctrl）
    reg        next_shift, next_ctrl;   // Alt-J / Alt-K の指定（次の 1 キーだけ）

    // RESET ボタン。ALL RESET は実機の「ON を押したまま RESET」で、ON を先に押して
    // リセットし、離したあとも ON を押し続ける。消すかどうかは ROM が Y/N で聞く。
    task reset_button(input all);
        begin
            keys <= 96'd0;
            if (all) keys[K_BRK] <= 1'b1;
            next_shift <= 1'b0;
            next_ctrl  <= 1'b0;
            cpu_reset  <= 1'b1;
            all_reset  <= all;
            timer <= RST_CYC[26:0];
            st    <= S_RST;
        end
    endtask

    // 修飾キー（SHIFT / CTRL）が要るときは、それだけを先に押してからキーを足す
    task press(input [6:0] code, input shift);
        begin
            keys <= 96'd0;
            next_shift <= 1'b0;
            next_ctrl  <= 1'b0;
            if (shift || next_shift || next_ctrl) begin
                if (shift || next_shift) keys[K_SHIFT] <= 1'b1;
                if (next_ctrl)           keys[K_CTRL]  <= 1'b1;
                pend  <= code;
                timer <= SHIFT_CYC[26:0];
                st    <= S_SHIFT;
            end else begin
                keys[code] <= 1'b1;
                timer <= HOLD_CYC[26:0];
                st    <= S_HOLD;
            end
        end
    endtask

    always @(posedge clk) begin
        if (!rst_n) begin
            wp    <= 0;
            rp    <= 0;
            head_valid <= 1'b0;
            overflow <= 1'b0;
            keys  <= 96'd0;
            st    <= S_GET;
            timer <= 27'd0;
            csi_num <= 5'd0;
            next_shift <= 1'b0;
            next_ctrl  <= 1'b0;
            cpu_reset  <= 1'b0;
            all_reset  <= 1'b0;
            bright_up  <= 1'b0;
            bright_dn  <= 1'b0;
            menu_req   <= 1'b0;
            csi_ctrl   <= 1'b0;
        end else begin
            if (din_valid) begin
                if (!full) begin
                    fifo[wp[FIFO_AW-1:0]] <= din;
                    wp <= wp + 1'b1;
                end else overflow <= 1'b1;
            end

            // 同期読み出しにして、FIFO を BSRAM に収められる形にする。
            if (!head_valid && !empty) begin
                head <= fifo[rp[FIFO_AW-1:0]];
                rp <= rp + 1'b1;
                head_valid <= 1'b1;
            end

            if (timer != 27'd0) timer <= timer - 27'd1;
            bright_up <= 1'b0;
            bright_dn <= 1'b0;
            menu_req  <= 1'b0;

            case (st)
                S_GET: if (head_valid) begin
                    head_valid <= 1'b0;
                    dec  = ascii_key(head);
                    if (head == 8'h1b) begin
                        timer <= ESC_CYC[26:0];
                        st    <= S_ESC;
                    end else if (head == 8'h12) begin
                        reset_button(1'b0);            // Ctrl-R = RESET
                    end else if (dec[8]) begin
                        press(dec[6:0], dec[7]);
                    end
                end
                S_ESC: begin
                    if (head_valid) begin
                        head_valid <= 1'b0;
                        alt = alt_key(head);
                        timer <= ESC_CYC[26:0];
                        if (head == "[")      begin st <= S_CSI; csi_num <= 5'd0; csi_ctrl <= 1'b0; end
                        else if (head == "O") st <= S_SS3;
                        else if (head == "j" || head == "J") begin next_shift <= 1'b1; st <= S_GET; end
                        else if (head == "k" || head == "K") begin next_ctrl  <= 1'b1; st <= S_GET; end
                        else if (head == 8'h12) reset_button(1'b1);   // Alt + Ctrl-R = ALL RESET
                        else if (alt[7])      press(alt[6:0], 1'b0);
                        else begin
                            // 割り当ての無い Alt + 文字は、ESC を捨てて文字として扱う
                            head_valid <= 1'b1;
                            st <= S_GET;
                        end
                    end else if (timer == 27'd0) begin
                        press(K_BRK, 1'b0);   // ESC 単独 = Esc キー → ON/BRK
                    end
                end
                S_CSI: begin
                    if (head_valid) begin
                        head_valid <= 1'b0;
                        timer <= ESC_CYC[26:0];
                        if (head >= "0" && head <= "9") begin
                            csi_num <= csi_num * 5'd10 + head[4:0] - 5'd16;   // "0" = 30h
                        end else if (head == ";") begin
                            csi_num  <= 5'd0;          // 修飾キーの数を読み直す
                            csi_ctrl <= 1'b1;
                        end else if (csi_ctrl && csi_num == 5'd5 && (head == "A" || head == "B")) begin
                            // Ctrl+↑ / Ctrl+↓（xterm 形式 ESC [1;5A）= OLED の明るさ
                            if (head == "A") bright_up <= 1'b1; else bright_dn <= 1'b1;
                            st <= S_GET;
                        end else case (head)
                            "A": press(K_UP,    1'b0);
                            "B": press(K_DOWN,  1'b0);
                            "C": press(K_RIGHT, 1'b0);
                            "D": press(K_LEFT,  1'b0);
                            "H": press(K_TEXT,  1'b0);      // Home
                            "~": case (csi_num)
                                     5'd1:  press(K_TEXT,  1'b0);   // Home
                                     5'd11: press(K_F1,    1'b0);   // F1〜F5（VT220 / xterm 形式。
                                     5'd12: press(K_F2,    1'b0);   //   Tera Term の F5 は ESC [15~）
                                     5'd13: press(K_F3,    1'b0);
                                     5'd14: press(K_F4,    1'b0);
                                     5'd15: press(K_F5,    1'b0);
                                     5'd2:  press(K_INS,   1'b0);   // Insert
                                     5'd3:  press(K_DEL,   1'b0);   // Delete
                                     5'd5:  begin bright_up <= 1'b1; st <= S_GET; end   // PageUp   = 明るく
                                     5'd6:  begin bright_dn <= 1'b1; st <= S_GET; end   // PageDown = 暗く
                                     5'd17: press(K_MENU,  1'b0);   // F6
                                     5'd18: press(K_BASIC, 1'b0);   // F7
                                     5'd19: press(K_2NDF,  1'b0);   // F8
                                     5'd20: press(K_KANA,  1'b0);   // F9
                                     5'd21, 5'd23: begin menu_req <= 1'b1; st <= S_GET; end   // F10 / F11 = メンテナンスメニュー（Tera Term は F10 を Windows のメニューに取られることがある）
                                     5'd24: reset_button(1'b1);     // F12 = ALL RESET
                                     default: st <= S_GET;
                                 endcase
                            default: st <= S_GET;
                        endcase
                    end else if (timer == 27'd0) st <= S_GET;
                end
                S_SS3: begin
                    if (head_valid) begin
                        head_valid <= 1'b0;
                        case (head)
                            "P": press(K_F1, 1'b0);
                            "Q": press(K_F2, 1'b0);
                            "R": press(K_F3, 1'b0);
                            "S": press(K_F4, 1'b0);
                            "T": press(K_F5, 1'b0);
                            "H": press(K_TEXT, 1'b0);   // Home（アプリケーションモードの端末）
                            "A": press(K_UP,    1'b0);  // 矢印（アプリケーションモード）
                            "B": press(K_DOWN,  1'b0);
                            "C": press(K_RIGHT, 1'b0);
                            "D": press(K_LEFT,  1'b0);
                            default: st <= S_GET;
                        endcase
                    end else if (timer == 27'd0) st <= S_GET;
                end
                S_SHIFT: if (timer == 27'd0) begin
                    keys[pend] <= 1'b1;   // SHIFT / CTRL を押したまま文字のキーを足す
                    timer <= HOLD_CYC[26:0];
                    st    <= S_HOLD;
                end
                S_HOLD: if (timer == 27'd0) begin
                    keys  <= 96'd0;       // 離す
                    timer <= GAP_CYC[26:0];
                    st    <= S_GAP;
                end
                S_RST: if (timer == 27'd0) begin
                    cpu_reset <= 1'b0;    // RESET を離す
                    if (all_reset) begin
                        timer <= ALL_CYC[26:0];   // ON は押したまま。S_HOLD で離す
                        st    <= S_HOLD;
                    end else begin
                        timer <= GAP_CYC[26:0];
                        st    <= S_GAP;
                    end
                end
                default: if (timer == 27'd0) st <= S_GET;
            endcase
        end
    end
endmodule
