// USB HID キーボードの報告を、PC-E500 のキー行列の押し下げに変える。
//
// RP2040 がキーボードから受けたブート形式の報告（rp_link.v）を、「いま押されているキー」
// 最大 4 つと修飾キーのビットにして渡してくる（report が立つたびに更新される）。
// 押し下げの時間は本物のキーボードの解放報告まで保持する。短い押下・解放は下で整形する。
//
// 数字・記号は選択された US / JP 配列の刻印に合わせて変換する。
// 英字・制御キーの Shift と Alt + 関数は、PC-E500 の SHIFT として使う。
//
//   Esc      → ON/BRK      F1-F5 → F1-F5
//   F6       → MENU        F7    → BASIC      F8 → 2ndF
//   CapsLock → CAPS        矢印  → 上下左右
//   Shift / Ctrl → SHIFT / CTRL       Insert → INS     Home → ↕（メニューの切り替え）
//
// 本体だけにあるキーは Alt + キー（シリアル入力 serial_keys.v と同じ割り当て）
//   Alt-S SIN    Alt-C COS    Alt-T TAN    Alt-N LN     Alt-G LOG
//   Alt-Q √      Alt-2 x²     Alt-I 1/x    Alt-E EXP    Alt-H HYP
//   Alt-D DEG    Alt-X HEX    Alt-F FSE    Alt-P +/-    Alt-R RCL
//   Alt-M STO    Alt-Z C·CE   Alt-A STAT   Alt-O / Alt-0 OFF   Alt-B ON/BRK
//   Alt-6 ^
// Alt を押している間は、割り当てのあるキーだけをそれに置き換える。
//
// F11（F10 も可）→ メンテナンスメニュー（ROM には渡さないキー 90）。
module hid_to_matrix #(
    parameter CLK_HZ = 24_000_000
) (
    input  wire       clk,
    input  wire       rst_n,
    input  wire       keyboard_jp,    // 0 = US、1 = JP109（サービスメニューで設定）

    input  wire [1:0] typ,            // 1 = キーボード
    input  wire       report,         // 報告が来たら 1 サイクル立つ
    input  wire [7:0] key_modifiers,
    input  wire [7:0] key1, key2, key3, key4,

    output reg [95:0] keys            // 12 列 × 8 行。bit = 列 * 8 + 行
);
    localparam [6:0] K_SHIFT = 7'd6,  K_CTRL = 7'd7,  K_MENU  = 7'd2,
                     K_BASIC = 7'd4,  K_CAPS = 7'd14, K_KANA  = 7'd15,
                     K_SPACE = 7'd22, K_DOWN = 7'd23, K_UP    = 7'd30,
                     K_LEFT  = 7'd31, K_RIGHT= 7'd38, K_ENTER = 7'd39,
                     K_DEL   = 7'd76, K_BS   = 7'd77, K_INS   = 7'd78,
                     K_2NDF  = 7'd81, K_F5   = 7'd82, K_F4    = 7'd83,
                     K_F3    = 7'd84, K_F2   = 7'd85, K_F1    = 7'd86,
                     K_BRK   = 7'd89, K_OFF  = 7'd88, K_TEXT  = 7'd0;   // TEXT = MENU の上の ↕（メニューの切り替え）

    // Alt + キー → 本体だけにあるキー。戻り値 {使える, キー番号}
    function [7:0] alt_key(input [7:0] u);
        case (u)
            8'h16: alt_key = {1'b1, 7'd49};   // S → SIN
            8'h06: alt_key = {1'b1, 7'd57};   // C → COS
            8'h17: alt_key = {1'b1, 7'd65};   // T → TAN
            8'h11: alt_key = {1'b1, 7'd58};   // N → LN
            8'h0a: alt_key = {1'b1, 7'd66};   // G → LOG
            8'h14: alt_key = {1'b1, 7'd59};   // Q → √
            8'h1f: alt_key = {1'b1, 7'd67};   // 2 → x²
            8'h0c: alt_key = {1'b1, 7'd74};   // I → 1/x
            8'h08: alt_key = {1'b1, 7'd43};   // E → EXP
            8'h0b: alt_key = {1'b1, 7'd41};   // H → HYP
            8'h07: alt_key = {1'b1, 7'd50};   // D → DEG
            8'h1b: alt_key = {1'b1, 7'd42};   // X → HEX
            8'h09: alt_key = {1'b1, 7'd73};   // F → FSE
            8'h13: alt_key = {1'b1, 7'd55};   // P → +/-
            8'h15: alt_key = {1'b1, 7'd40};   // R → RCL
            8'h10: alt_key = {1'b1, 7'd48};   // M → STO
            8'h1d: alt_key = {1'b1, 7'd56};   // Z → C·CE
            8'h04: alt_key = {1'b1, 7'd64};   // A → STAT
            8'h27: alt_key = {1'b1, K_OFF};   // 0 → OFF
            8'h12: alt_key = {1'b1, K_OFF};   // O → OFF
            8'h05: alt_key = {1'b1, K_BRK};   // B → ON/BRK
            8'h23: alt_key = {1'b1, 7'd51};   // 6 → ^
            default: alt_key = 8'd0;
        endcase
    endfunction

    // HID の用途コード → {使える, SHIFT が要る, キー番号}
    function [8:0] hid_key(input [7:0] u);
        case (u)
            // a-z（HID は 04h から abc... の順）
            8'h04: hid_key = {2'b10, 7'd3};    // A
            8'h05: hid_key = {2'b10, 7'd21};   // B
            8'h06: hid_key = {2'b10, 7'd13};   // C
            8'h07: hid_key = {2'b10, 7'd11};   // D
            8'h08: hid_key = {2'b10, 7'd9};    // E
            8'h09: hid_key = {2'b10, 7'd18};   // F
            8'h0a: hid_key = {2'b10, 7'd19};   // G
            8'h0b: hid_key = {2'b10, 7'd26};   // H
            8'h0c: hid_key = {2'b10, 7'd32};   // I
            8'h0d: hid_key = {2'b10, 7'd27};   // J
            8'h0e: hid_key = {2'b10, 7'd34};   // K
            8'h0f: hid_key = {2'b10, 7'd35};   // L
            8'h10: hid_key = {2'b10, 7'd29};   // M
            8'h11: hid_key = {2'b10, 7'd28};   // N
            8'h12: hid_key = {2'b10, 7'd33};   // O
            8'h13: hid_key = {2'b10, 7'd80};   // P
            8'h14: hid_key = {2'b10, 7'd1};    // Q
            8'h15: hid_key = {2'b10, 7'd16};   // R
            8'h16: hid_key = {2'b10, 7'd10};   // S
            8'h17: hid_key = {2'b10, 7'd17};   // T
            8'h18: hid_key = {2'b10, 7'd25};   // U
            8'h19: hid_key = {2'b10, 7'd20};   // V
            8'h1a: hid_key = {2'b10, 7'd8};    // W
            8'h1b: hid_key = {2'b10, 7'd12};   // X
            8'h1c: hid_key = {2'b10, 7'd24};   // Y
            8'h1d: hid_key = {2'b10, 7'd5};    // Z
            // 1-9, 0
            8'h1e: hid_key = {2'b10, 7'd46};   // 1
            8'h1f: hid_key = {2'b10, 7'd54};   // 2
            8'h20: hid_key = {2'b10, 7'd62};   // 3
            8'h21: hid_key = {2'b10, 7'd45};   // 4
            8'h22: hid_key = {2'b10, 7'd53};   // 5
            8'h23: hid_key = {2'b10, 7'd61};   // 6
            8'h24: hid_key = {2'b10, 7'd44};   // 7
            8'h25: hid_key = {2'b10, 7'd52};   // 8
            8'h26: hid_key = {2'b10, 7'd60};   // 9
            8'h27: hid_key = {2'b10, 7'd47};   // 0
            // 編集・制御
            8'h28: hid_key = {2'b10, K_ENTER};
            8'h29: hid_key = {2'b10, K_BRK};   // Esc → ON/BRK
            8'h2a: hid_key = {2'b10, K_BS};
            8'h2c: hid_key = {2'b10, K_SPACE};
            8'h2d: hid_key = {2'b10, 7'd70};   // -
            8'h2e: hid_key = {2'b10, 7'd79};   // =
            8'h2f: hid_key = {2'b11, 7'd3};    // [ → SHIFT + A
            8'h30: hid_key = {2'b11, 7'd10};   // ] → SHIFT + S
            8'h31: hid_key = {2'b11, 7'd19};   // \ → SHIFT + G
            8'h33: hid_key = {2'b10, 7'd37};   // ;
            8'h34: hid_key = {2'b11, 7'd25};   // ' → SHIFT + U
            8'h35: hid_key = {2'b11, 7'd29};   // ` → SHIFT + M
            8'h36: hid_key = {2'b10, 7'd36};   // ,
            8'h37: hid_key = {2'b10, 7'd63};   // .
            8'h38: hid_key = {2'b10, 7'd68};   // /
            8'h39: hid_key = {2'b10, K_CAPS};
            // ファンクション
            8'h3a: hid_key = {2'b10, K_F1};
            8'h3b: hid_key = {2'b10, K_F2};
            8'h3c: hid_key = {2'b10, K_F3};
            8'h3d: hid_key = {2'b10, K_F4};
            8'h3e: hid_key = {2'b10, K_F5};
            8'h3f: hid_key = {2'b10, K_MENU};  // F6
            8'h40: hid_key = {2'b10, K_BASIC}; // F7
            8'h41: hid_key = {2'b10, K_2NDF};  // F8
            8'h42: hid_key = {2'b10, K_KANA};  // F9
            8'h43, 8'h44: hid_key = {2'b10, 7'd90}; // F10 / F11 → メンテナンス
            // 編集キーと矢印
            8'h49: hid_key = {2'b10, K_INS};
            8'h4a: hid_key = {2'b10, K_TEXT};  // Home
            8'h4c: hid_key = {2'b10, K_DEL};
            8'h4f: hid_key = {2'b10, K_RIGHT};
            8'h50: hid_key = {2'b10, K_LEFT};
            8'h51: hid_key = {2'b10, K_DOWN};
            8'h52: hid_key = {2'b10, K_UP};
            // テンキー
            8'h54: hid_key = {2'b10, 7'd68};   // /
            8'h55: hid_key = {2'b10, 7'd69};   // *
            8'h56: hid_key = {2'b10, 7'd70};   // -
            8'h57: hid_key = {2'b10, 7'd71};   // +
            8'h58: hid_key = {2'b10, K_ENTER};
            8'h59: hid_key = {2'b10, 7'd46};   // 1
            8'h5a: hid_key = {2'b10, 7'd54};   // 2
            8'h5b: hid_key = {2'b10, 7'd62};   // 3
            8'h5c: hid_key = {2'b10, 7'd45};   // 4
            8'h5d: hid_key = {2'b10, 7'd53};   // 5
            8'h5e: hid_key = {2'b10, 7'd61};   // 6
            8'h5f: hid_key = {2'b10, 7'd44};   // 7
            8'h60: hid_key = {2'b10, 7'd52};   // 8
            8'h61: hid_key = {2'b10, 7'd60};   // 9
            8'h62: hid_key = {2'b10, 7'd47};   // 0
            8'h63: hid_key = {2'b10, 7'd63};   // .
            default: hid_key = 9'd0;
        endcase
    endfunction

    // {配列で解釈済み, 有効, PC-E500 の SHIFT が必要, キー番号}。
    // 解釈済みの記号には PC の Shift を重ねず、必要な SHIFT だけを生成する。
    // JP の位置: QMK keymap_japanese.h / USB HID Usage Tables に照合。
    function [9:0] symbol_key(input [7:0] u, input sh, input jp);
        begin
            symbol_key = 10'd0;
            case (u)
                8'h1e: symbol_key = sh ? {3'b111, 7'd1}  : {3'b110, 7'd46}; // 1 !
                8'h1f: symbol_key = sh ? {3'b111, jp ? 7'd8 : 7'd80} : {3'b110, 7'd54}; // 2 " / @
                8'h20: symbol_key = sh ? {3'b111, 7'd9}  : {3'b110, 7'd62}; // 3 #
                8'h21: symbol_key = sh ? {3'b111, 7'd16} : {3'b110, 7'd45}; // 4 $
                8'h22: symbol_key = sh ? {3'b111, 7'd17} : {3'b110, 7'd53}; // 5 %
                8'h23: symbol_key = sh ? (jp ? {3'b111, 7'd24} : {3'b110, 7'd51}) : {3'b110, 7'd61}; // 6 & / ^
                8'h24: symbol_key = sh ? {3'b111, jp ? 7'd25 : 7'd24} : {3'b110, 7'd44}; // 7 ' / &
                8'h25: symbol_key = sh ? {3'b110, jp ? 7'd75 : 7'd69} : {3'b110, 7'd52}; // 8 ( / *
                8'h26: symbol_key = sh ? {3'b110, jp ? 7'd72 : 7'd75} : {3'b110, 7'd60}; // 9 ) / (
                8'h27: symbol_key = sh ? (jp ? {3'b100, 7'd0} : {3'b110, 7'd72}) : {3'b110, 7'd47}; // 0 / )
                8'h2d: symbol_key = sh ? (jp ? {3'b110, 7'd79} : {3'b111, 7'd34}) : {3'b110, 7'd70}; // - = / _
                8'h2e: symbol_key = jp ? (sh ? {3'b111, 7'd27} : {3'b110, 7'd51})
                                      : (sh ? {3'b110, 7'd71} : {3'b110, 7'd79}); // JP ^ ~ / US = +
                8'h2f: symbol_key = jp ? (sh ? {3'b111, 7'd29} : {3'b111, 7'd80})
                                      : (sh ? {3'b111, 7'd11} : {3'b111, 7'd3}); // JP @ ` / US [ {
                8'h30: symbol_key = jp ? (sh ? {3'b111, 7'd11} : {3'b111, 7'd3})
                                      : (sh ? {3'b111, 7'd18} : {3'b111, 7'd10}); // JP [ { / US ] }
                8'h31: symbol_key = jp ? (sh ? {3'b111, 7'd18} : {3'b111, 7'd10})
                                      : (sh ? {3'b111, 7'd26} : {3'b111, 7'd19}); // JP ] } alias / US backslash
                8'h32: if (jp) symbol_key = sh ? {3'b111, 7'd18} : {3'b111, 7'd10}; // JP ] }
                8'h33: symbol_key = sh ? (jp ? {3'b110, 7'd71} : {3'b111, 7'd37}) : {3'b110, 7'd37}; // ; + / :
                8'h34: symbol_key = jp ? (sh ? {3'b110, 7'd69} : {3'b111, 7'd37})
                                      : (sh ? {3'b111, 7'd8} : {3'b111, 7'd25}); // JP : * / US ' "
                8'h35: symbol_key = jp ? {3'b110, K_KANA}
                                      : (sh ? {3'b111, 7'd27} : {3'b111, 7'd29}); // JP 半角/全角 / US ` ~
                8'h36: symbol_key = sh ? {3'b111, 7'd32} : {3'b110, 7'd36}; // , <
                8'h37: symbol_key = sh ? {3'b111, 7'd33} : {3'b110, 7'd63}; // . >
                8'h38: symbol_key = sh ? {3'b111, 7'd36} : {3'b110, 7'd68}; // / ?
                8'h87: if (jp) symbol_key = sh ? {3'b111, 7'd34} : {3'b111, 7'd19}; // ろ backslash / _
                8'h89: if (jp) symbol_key = sh ? {3'b111, 7'd26} : {3'b111, 7'd19}; // yen / pipe
                8'h88, 8'h90, 8'h94: if (jp) symbol_key = {3'b110, K_KANA};
                default: ;
            endcase
        end
    endfunction

    function [9:0] decode_key(input [7:0] u, input sh, input jp);
        reg [9:0] s;
        begin
            s = symbol_key(u, sh, jp);
            decode_key = s[9] ? s : {1'b0, hid_key(u)};
        end
    endfunction

    reg [9:0] d1, d2, d3, d4;
    reg [7:0] a1, a2, a3, a4;
    reg       alt, shift_key, literal_any, native_any;
    reg       layout_q;
    reg [95:0] decoded_keys;
    reg decoded_valid;

    always @(posedge clk) begin
        if (!rst_n) begin
            decoded_keys <= 96'd0;
            decoded_valid <= 1'b0;
            layout_q <= keyboard_jp;
        end else if (layout_q != keyboard_jp) begin
            // 配列を変えたとき、以前の配列の押し下げを残さない。
            decoded_keys <= 96'd0;
            decoded_valid <= 1'b0;
            layout_q <= keyboard_jp;
        end else if (report) begin
            decoded_valid <= 1'b1;
            // 報告が来たら、押されているキーだけを立て直す
            shift_key = key_modifiers[1] || key_modifiers[5];
            d1 = decode_key(key1, shift_key, keyboard_jp);
            d2 = decode_key(key2, shift_key, keyboard_jp);
            d3 = decode_key(key3, shift_key, keyboard_jp);
            d4 = decode_key(key4, shift_key, keyboard_jp);
            // Alt を押していれば、割り当てのあるキーを本体だけのキーに置き換える
            alt = key_modifiers[2] || key_modifiers[6];
            a1 = alt_key(key1); a2 = alt_key(key2); a3 = alt_key(key3); a4 = alt_key(key4);
            if (alt && a1[7]) d1 = {3'b010, a1[6:0]};
            if (alt && a2[7]) d2 = {3'b010, a2[6:0]};
            if (alt && a3[7]) d3 = {3'b010, a3[6:0]};
            if (alt && a4[7]) d4 = {3'b010, a4[6:0]};
            literal_any = d1[9] || d2[9] || d3[9] || d4[9];
            native_any = (d1[8] && !d1[9]) || (d2[8] && !d2[9]) ||
                         (d3[8] && !d3[9]) || (d4[8] && !d4[9]);

            decoded_keys <= 96'd0;
            if (typ == 2'd1) begin
                if (d1[8]) decoded_keys[d1[6:0]] <= 1'b1;
                if (d2[8]) decoded_keys[d2[6:0]] <= 1'b1;
                if (d3[8]) decoded_keys[d3[6:0]] <= 1'b1;
                if (d4[8]) decoded_keys[d4[6:0]] <= 1'b1;
                // SHIFT は修飾キーか、記号のために要るとき
                if ((shift_key && (native_any || !literal_any)) ||
                    (d1[8] && d1[7]) || (d2[8] && d2[7]) ||
                    (d3[8] && d3[7]) || (d4[8] && d4[7])) decoded_keys[K_SHIFT] <= 1'b1;
                if (key_modifiers[0] || key_modifiers[4]) decoded_keys[K_CTRL] <= 1'b1;
            end
        end else decoded_valid <= 1'b0;
    end

    // ROM は SHIFT / CTRL を文字より先に読む必要がある。状態変化を溜め、
    // 修飾キーを 40ms 先行させる。短い押下・解放も各 40ms 保ち、取りこぼさない。
    // 押したままなら解放の報告が来るまで保持するので、ROM のリピートも使える。
    localparam [95:0] MOD_MASK = (96'd1 << K_SHIFT) | (96'd1 << K_CTRL);
    localparam integer WAIT_COUNT = (CLK_HZ / 25 > 0) ? CLK_HZ / 25 - 1 : 0;
    localparam integer CW = (WAIT_COUNT > 0) ? $clog2(WAIT_COUNT + 2) : 1;
    localparam S_IDLE = 2'd0, S_MOD = 2'd1, S_HOLD = 2'd2;
    reg [95:0] event_q [0:15];
    reg [95:0] last_event, pending;
    reg [3:0] event_w, event_r;
    reg [4:0] event_n;
    reg [1:0] state;
    reg [CW-1:0] wait_count;
    wire take = state == S_IDLE && event_n != 0;
    wire changed = decoded_valid && decoded_keys != last_event;
    wire put = changed && (event_n < 5'd16 || take);
    wire [95:0] next_keys = event_q[event_r];
    always @(posedge clk) if (put) event_q[event_w] <= decoded_keys;

    always @(posedge clk) begin
        if (!rst_n || layout_q != keyboard_jp || (changed && !put)) begin
            // 配列変更や入力の溜め溢れでは、押しっぱなしを残さず全解放する。
            keys <= 96'd0; pending <= 96'd0; last_event <= 96'd0;
            event_w <= 0; event_r <= 0; event_n <= 0;
            state <= S_IDLE; wait_count <= 0;
        end else begin
            event_n <= event_n + (put ? 5'd1 : 5'd0) - (take ? 5'd1 : 5'd0);
            if (put) begin event_w <= event_w + 4'd1; last_event <= decoded_keys; end
            if (take) event_r <= event_r + 4'd1;
            case (state)
                S_IDLE: if (take && next_keys != keys) begin
                    pending <= next_keys;
                    wait_count <= WAIT_COUNT[CW-1:0];
                    if ((next_keys & MOD_MASK) != (keys & MOD_MASK)) begin
                        keys <= next_keys & MOD_MASK;
                        state <= S_MOD;
                    end else begin
                        keys <= next_keys;
                        state <= S_HOLD;
                    end
                end
                S_MOD: if (wait_count != 0) wait_count <= wait_count - 1'b1;
                       else begin
                           keys <= pending;
                           if (|(pending & ~MOD_MASK)) begin
                               wait_count <= WAIT_COUNT[CW-1:0];
                               state <= S_HOLD;
                           end else state <= S_IDLE;
                       end
                default: if (wait_count != 0) wait_count <= wait_count - 1'b1;
                         else state <= S_IDLE;
            endcase
        end
    end
endmodule
