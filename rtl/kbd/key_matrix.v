// キー行列。CPU が出すストローブ（KO）で選ばれた列の押し下げを KI に返す。
//
// 配線は PC-E500 のキーマトリクスそのまま。一次資料は既存エミュレータの
// `Emulator/src/desktop/Keyboard.cs`（PockEmul の e500.cpp 由来で、
// スモークテストで実際に打てることが確かめられている表）。
//
//   列 = ストローブのビット   KOL = F0h のビット 0-7、KOH = F1h のビット 0-3
//   行 = KI（F2h）のビット
//   キー番号 = 列 * 8 + 行
//
//   列 0 : TEXT  Q     MENU  A     BASIC Z     SHIFT CTRL
//   列 1 : W     E     S     D     X     C     CAPS  KANA
//   列 2 : R     T     F     G     V     B     SPACE DOWN
//   列 3 : Y     U     H     J     N     M     UP    LEFT
//   列 4 : I     O     K     L     ,     ;     RIGHT ENTER
//   列 5 : RCL   HYP   HEX   EXP   7     4     1     0
//   列 6 : STO   SIN   DEG   ^     8     5     2     +/-
//   列 7 : C-CE  COS   LN    SQRT  9     6     3     .
//   列 8 : STAT  TAN   LOG   x2    /     *     -     +
//   列 9 : )     FSE   1/x   (     DEL   BS    INS   =
//   列 10: P     2ndF  F5    F4    F3    F2    F1    -
//   列 11: OFF   ON/BRK -    -     -     -     -     -
//
// 押し下げは 96 ビット（12 列 × 8 行）で受ける。入口を 2 つ持たせてあり、
// シリアル経由と USB HID を同時に繋いでも取り合いにならない（OR するだけ）。
//
// 同時押しのゴースト（押していないキーが押されていると出る回り込み）は
// 再現しない。実機では起こるが、エミュレータ側も再現していない。
module key_matrix (
    input  wire [7:0]  kol,        // F0h。列 0-7 のストローブ
    input  wire [7:0]  koh,        // F1h。列 8-11 のストローブ
    input  wire [95:0] keys_a,     // 入口 1（シリアル経由）
    input  wire [95:0] keys_b,     // 入口 2（USB HID）

    output wire [7:0]  ki,         // F2h として CPU が読む
    output wire        any_key,    // いま選ばれている列に押し下げがある
    output wire        break_key   // ON/BRK が押されている（列 11 行 1）
);
    wire [95:0] keys   = keys_a | keys_b;
    wire [11:0] strobe = {koh[3:0], kol};

    // 選ばれた列をまとめる
    reg [7:0] sense;
    integer c;
    always @(*) begin
        sense = 8'd0;
        for (c = 0; c < 12; c = c + 1)
            if (strobe[c]) sense = sense | keys[c*8 +: 8];
    end

    assign ki        = sense;
    assign any_key   = (sense != 8'd0);
    assign break_key = keys[11*8 + 1];
endmodule
