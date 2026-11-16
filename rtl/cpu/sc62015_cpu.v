// SC62015 (ESR-L) CPU コア。
//
// 多サイクル FSM。1 命令を「フェッチ → 即値取り込み → 実行 → 内部RAMアクセス →
// ステート消化」で処理する。実機は 1 命令あたりの消費ステート数が決まっているので、
// それをそのまま命令の所要サイクル数として扱う。外部メモリは mem_ready で待てる。
//
// 内部アドレッシング:
//   内部 RAM のオペランドは PRE 修飾で 4 通りに変わる。既定は BP 相対。
//     0: n          1: n + BP        2: n + PX(PY)      3: BP + PX(PY)
//   モード 3 では n を使わない。第 1 オペランドは PX 側、第 2 オペランドは PY 側。
//   PRE 命令は pre1/pre2 を書き換えて次の 1 命令だけに効き、その命令と合わせて
//   1 命令として扱われる（消費ステート数も合算する）。
//
// 実装済みの命令は decode の case に並んでいるものだけ。未実装は fault を立てる。
// 命令を足すたびに C++ ゴールデンモデルとの差分テストにかける。
module sc62015_cpu #(
    // 1: リセットが解けたら、RESET 命令と同じくリセットベクタ（FFFFD）から P を読んで始める
    //    （参照実装の Reset() と同じ）。0: 従来どおり。差分テストなどはリセット後に
    //    テストベンチが P を直接設定するので 0 のまま使う。
    // 0 のままだと、P は電源投入時の 0 で始まり、番地 0 の 0xFF（RESET 命令）を読んで
    // たまたまベクタへ飛んでいた。リセットボタンやファームウェアのやり直しでは
    // 前の P のまま走り出してしまう（RAM の保存・復元の試験で発覚）。
    parameter RESET_TO_VECTOR = 0
) (
    input  wire        clk,
    input  wire        rst_n,

    output reg  [19:0] mem_addr,
    output reg         mem_re,
    output reg         mem_we,
    output reg  [7:0]  mem_wdata,
    input  wire [7:0]  mem_rdata,
    input  wire        mem_ready,
    // 外部メモリへの書き込みを受けられないとき 1（内蔵 RAM を SDRAM に置いたときの
    // 書き込みバッファが一杯）。書き込みを出す状態で足踏みする。0 なら従来どおり。
    input  wire        mem_wstall,

    output reg         instr_done,
    output reg  [31:0] instr_cycles,
    output reg         fault,
    output reg         halt,
    output reg         cpu_off,

    // ---- 内部 RAM の I/O 番地フック --------------------------------------
    // キーボード・シリアル・タイマ・CE-140F は、いずれも内部 RAM の
    // 特定番地に割り付けられている。それらを周辺モジュールへ出すための口。
    //
    // 読み出し: 周辺が持つ番地は、内部 RAM ではなくここの入力を返す。
    //           読んだ瞬間の値が入る（実機のキー走査と同じ振る舞い）。
    // 書き込み: 周辺が持つ番地への書き込みを 1 サイクルのパルスで知らせる。
    // 監視:     CPU 側が持つ番地のうち、周辺が見たいものを出しておく。
    input  wire [7:0]  io_ki,     // F2h キー入力
    input  wire [7:0]  io_eil,    // F5h E-PORT 入力下位
    input  wire [7:0]  io_eih,    // F6h E-PORT 入力上位
    input  wire [7:0]  io_usr,    // F8h UART 状態
    input  wire [7:0]  io_rxd,    // F9h UART 受信データ
    input  wire [7:0]  io_isr,    // FCh 割込み要因
    input  wire [7:0]  io_ssr,    // FFh システム状態（bit3 = BREAK）

    output wire [7:0]  io_kol,    // F0h キー出力下位
    output wire [7:0]  io_koh,    // F1h キー出力上位（bit4-6 は SIO の RS / RR / ER）
    output wire [7:0]  io_ucr,    // F7h UART 制御（速さ・パリティ・長さ）
    output wire [7:0]  io_imr,    // FBh 割込みマスク
    output wire [7:0]  io_scr,    // FDh システム制御（BEEP の音源選択を含む）
    output wire [7:0]  io_eol,    // F3h E-PORT 出力下位（CE-140F の BUSY など）
    output wire [7:0]  io_eoh,    // F4h E-PORT 出力上位（CE-140F のデータ）

    output reg         io_we,     // 周辺が持つ番地への書き込み
    output reg  [7:0]  io_addr,
    output reg  [7:0]  io_wdata,

    // ステートの供給。実機の CPU は 2.304MHz / 3 クロック = 768kHz で
    // 1 ステート進む。ここが 1 のサイクルだけ経過ステートを数える。
    // 1 を入れっぱなしにすると、クロックの速さそのままで走る（検証用）。
    input  wire        state_tick,

    // OFF 状態の解除。実機は ON/BRK キーで戻る（参照実装も scanKeys で
    // off を下ろしている）。CPU の外から 1 を入れると電源が入る。
    input  wire        off_wake
);

    // 周辺が値を持っている番地かどうか。FAh（UART 送信データ）は書き込みを知らせるだけ
    function io_owned(input [7:0] a);
        case (a)
            8'hf2, 8'hf5, 8'hf6, 8'hf8, 8'hf9, 8'hfa, 8'hfc, 8'hff: io_owned = 1'b1;
            default: io_owned = 1'b0;
        endcase
    endfunction

    reg [7:0]  r_a, r_b, r_il, r_ih;
    reg [15:0] r_pc;
    reg [3:0]  r_ps;
    reg [19:0] r_x, r_y, r_u, r_s;
    reg [7:0]  r_f;   // bit0=C, bit1=Z。POP F で 1 バイトまるごと入る
    reg [1:0]  pre1, pre2;
    reg [7:0]  imem [0:255];

    // 内部 RAM への書き込み要求（always の中で組み立て、最後にまとめて書く）
    reg        iw_en, jw_en;
    reg [7:0]  iw_a, iw_d, jw_a, jw_d;

    // ハードウェア割込み。IMR の bit7 が許可で、bit0-6 が要因ごとのマスク。
    // ISR は周辺が持っている（io_isr）。命令が終わった時点で見る。
    reg        irq_taken;   // いま受付の最中（二重に入らないように）
    reg [7:0]  irq_mask;    // 積む IMR の値（bit7 を落とす前のもの）

    localparam IMEM_BP = 8'hec, IMEM_PX = 8'hed, IMEM_PY = 8'hee;

    // 内部 RAM の読み出し。周辺が持つ番地はそちらの値を返す。
    function [7:0] imem_rd(input [7:0] a);
        case (a)
            8'hf2:   imem_rd = io_ki;
            8'hf5:   imem_rd = io_eil;
            8'hf6:   imem_rd = io_eih;
            8'hf8:   imem_rd = io_usr;
            8'hf9:   imem_rd = io_rxd;
            8'hfc:   imem_rd = io_isr;
            8'hff:   imem_rd = io_ssr;
            default: imem_rd = imem[a];
        endcase
    endfunction

    assign io_kol = imem[8'hf0];
    assign io_koh = imem[8'hf1];
    assign io_ucr = imem[8'hf7];
    assign io_imr = imem[8'hfb];
    assign io_scr = imem[8'hfd];
    assign io_eol = imem[8'hf3];
    assign io_eoh = imem[8'hf4];

    localparam ST_FETCH   = 5'd0,
               ST_IMM     = 5'd1,
               ST_EXEC    = 5'd2,
               ST_IMEM_RD = 5'd3,
               ST_IMEM_WR = 5'd4,
               ST_EA2     = 5'd5,
               ST_MEM_RD  = 5'd6,
               ST_MEM_WR  = 5'd7,
               ST_WB      = 5'd8,
               ST_DISP    = 5'd9,
               ST_IND     = 5'd10,
               ST_RMW_RD  = 5'd11,
               ST_RMW_EX  = 5'd12,
               ST_BCD_RD1 = 5'd13,
               ST_BCD_RD2 = 5'd14,
               ST_BCD_EX  = 5'd15,
               ST_COPY    = 5'd17,
               ST_CMP     = 5'd18,
               ST_PTR     = 5'd19,
               ST_PTR_RD  = 5'd20,
               ST_XRMW    = 5'd21,
               ST_MVL_RD  = 5'd22,
               ST_MVL_WR  = 5'd23,
               ST_BX_RD   = 5'd24,
               ST_BX_WR   = 5'd25,
               ST_IRVEC   = 5'd26,
               ST_DONE    = 5'd16;

    reg [4:0]  state;
    reg [7:0]  opcode;
    reg [31:0] imm;
    reg [2:0]  imm_len, imm_idx;
    reg [31:0] budget, elapsed, carry;

    reg [7:0]  ea;        // 内部 RAM の実効アドレス（第 1 オペランド＝書き戻し先）
    reg [7:0]  ea_b;      // 第 2 オペランドの実効アドレス
    reg [19:0] maddr;     // 外部メモリの実効アドレス
    reg [23:0] acc;
    reg [7:0]  iaddr;     // 内部 RAM アクセス中のアドレス
    reg [23:0] tmp;       // EX / CMP 用の退避（最大 3 バイト）
    reg        imem_wr_mask;
    reg        mem_wr_mask;   // 外部メモリ 3 バイト書き込みの最上位をマスクするか
    reg [1:0]  cmp_size;
    reg [7:0]  disp;       // 変位付きアドレッシングの d8   // 比較の幅 0:8bit 1:16bit 2:20bit 3:24bit  // 3 バイト書き込みの最上位をマスクするか
    reg [1:0]  blen, bidx;
    // 内部 RAM を使う命令の進行段階
    localparam P_LOAD  = 4'd0,   // 1 回読んでレジスタへ
               P_MVSRC = 4'd1,   // 元を読んで宛先へ書く
               P_EXD   = 4'd2,   // 交換: 宛先を読む
               P_EXS   = 4'd3,   // 交換: 元を読む
               P_EXW   = 4'd4,   // 交換: 宛先へ書いたあと
               P_CMPD  = 4'd5,   // 比較: 第 1 を読む
               P_CMPS  = 4'd6,   // 比較: 第 2 を読む
               P_FIN   = 4'd7,
               P_PTR   = 4'd8,
               P_XRMW  = 4'd9,    // 外部メモリを読んで演算して書き戻す
               P_X2I   = 4'd10,   // 外部メモリ → 内部 RAM
               P_I2X   = 4'd11,   // 内部 RAM → 外部メモリ
               P_RETI1 = 4'd12,   // RETI: IMR を読んだところ
               P_RETI2 = 4'd13,   // RETI: F を読んだところ
               P_IR1   = 4'd14,   // IR: 戻り先を積んだところ
               P_IR2   = 4'd15;   // IR: F を積んだところ
    reg [3:0]  phase;
    // ロード結果の書き戻し方。命令群ごとにレジスタの対応が違う。
    localparam WB_MV = 3'd0, WB_POP = 3'd1, WB_PC16 = 3'd2, WB_PC20 = 3'd3, WB_F = 3'd4;
    reg [2:0]  wb_kind;

    // ---- 命令の分類 --------------------------------------------------------
    function is_pre(input [7:0] op);
        is_pre = ((op[7:3] == 5'b00100) && (op[2:0] != 3'b000)) ||
                 (op[7:3] == 5'b00110);
    endfunction

    function is_ld_imem(input [7:0] op); is_ld_imem = (op[7:3] == 5'b10000); endfunction
    function is_st_imem(input [7:0] op); is_st_imem = (op[7:3] == 5'b10100); endfunction
    // MV reg,[lmn] / MV [lmn],reg （20bit 絶対アドレス）
    function is_ld_abs(input [7:0] op);  is_ld_abs  = (op[7:3] == 5'b10001); endfunction
    function is_st_abs(input [7:0] op);  is_st_abs  = (op[7:3] == 5'b10101); endfunction
    // MV reg,[r] / MV [r],reg （レジスタ間接。ポスト増 / プリ減 / 変位付き）
    function is_ld_ind(input [7:0] op);  is_ld_ind  = (op >= 8'h90) && (op <= 8'h96); endfunction
    function is_st_ind(input [7:0] op);  is_st_ind  = (op >= 8'hb0) && (op <= 8'hb6); endfunction
    // MV (n),[r±] / MV [r±],(n) : レジスタ間接と内部 RAM の間で 1〜3 バイト移す
    function is_x2i_ind(input [7:0] op); is_x2i_ind = (op >= 8'he0) && (op <= 8'he2); endfunction
    function is_i2x_ind(input [7:0] op); is_i2x_ind = (op >= 8'he8) && (op <= 8'hea); endfunction

    // レジスタ番号から値を読む。幅はレジスタごとに違う。
    function [19:0] get_r(input [2:0] r);
        case (r)
            3'd0: get_r = {12'd0, r_a};
            3'd1: get_r = {12'd0, r_il};
            3'd2: get_r = {4'd0, r_b, r_a};
            3'd3: get_r = {4'd0, r_ih, r_il};
            3'd4: get_r = r_x;
            3'd5: get_r = r_y;
            3'd6: get_r = r_u;
            default: get_r = r_s;
        endcase
    endfunction

    function [1:0] imem_size(input [7:0] op);
        case (op[2:0])
            3'd0, 3'd1: imem_size = 2'd1;
            3'd2, 3'd3: imem_size = 2'd2;
            default:    imem_size = 2'd3;
        endcase
    endfunction

    function [2:0] need_imm(input [7:0] op);
        case (op)
            8'h00:    need_imm = 3'd0;
            8'h02:    need_imm = 3'd2;
            8'h03:    need_imm = 3'd3;
            8'h08:    need_imm = 3'd1;
            8'h09:    need_imm = 3'd1;
            8'h0a:    need_imm = 3'd2;
            8'h0b:    need_imm = 3'd2;
            8'h0c, 8'h0d, 8'h0e, 8'h0f: need_imm = 3'd3;
            8'h12, 8'h13: need_imm = 3'd1;
            8'h20:    need_imm = 3'd0;
            8'hc0, 8'hc8, 8'hcc, 8'hc1, 8'hc2, 8'hc9, 8'hca,
            8'hb7, 8'hc6, 8'hc7: need_imm = 3'd2;
            8'hcd: need_imm = 3'd3;
            8'hce, 8'hdd, 8'hde, 8'hdf, 8'hbf: need_imm = 3'd0;
            8'h98, 8'h99, 8'h9a, 8'h9b, 8'h9c, 8'h9d, 8'h9e,
            8'hb8, 8'hb9, 8'hba, 8'hbb, 8'hbc, 8'hbd, 8'hbe: need_imm = 3'd2;
            8'hd6, 8'hd7: need_imm = 3'd2;
            8'h62, 8'h66, 8'h6a, 8'h72, 8'h7a: need_imm = 3'd4;
            8'hd0, 8'hd1, 8'hd2, 8'hd8, 8'hd9, 8'hda, 8'hdc: need_imm = 3'd4;
            8'h54, 8'h5c: need_imm = 3'd2;
            8'h55, 8'h5d, 8'hec, 8'hfc, 8'hfd: need_imm = 3'd1;
            8'h01, 8'hff: need_imm = 3'd0;
            8'hc3, 8'hcb, 8'hcf: need_imm = 3'd2;
            8'he0, 8'he1, 8'he2, 8'he8, 8'he9, 8'hea: need_imm = 3'd2;
            8'hf0, 8'hf1, 8'hf2, 8'hf8, 8'hf9, 8'hfa: need_imm = 3'd3;
            8'h56, 8'h5e, 8'he3, 8'heb: need_imm = 3'd2;
            8'hfe: need_imm = 3'd0;
            8'hd3, 8'hdb: need_imm = 3'd4;
            8'hf3, 8'hfb: need_imm = 3'd3;
            8'h97, 8'h9f: need_imm = 3'd0;
            8'h40, 8'h48, 8'h44, 8'h45, 8'h46, 8'h4c, 8'h4d, 8'h4e: need_imm = 3'd1;
            8'h70, 8'h78: need_imm = 3'd1;
            8'h74, 8'h75: need_imm = 3'd0;
            8'h42, 8'h4a, 8'h43, 8'h4b, 8'h73, 8'h77, 8'h7b, 8'h7d, 8'h7f: need_imm = 3'd1;
            8'h41, 8'h49, 8'h47, 8'h71, 8'h79, 8'h76, 8'h7e: need_imm = 3'd2;
            8'h60, 8'h64, 8'h68, 8'h6c, 8'h7c: need_imm = 3'd1;
            8'h10, 8'h11: need_imm = 3'd1;
            8'he4, 8'he6, 8'hee, 8'hef, 8'h4f, 8'h5f, 8'hf4, 8'hf6: need_imm = 3'd0;
            8'h50, 8'h58, 8'h52, 8'h53, 8'h57, 8'h5a, 8'h5b, 8'hf5, 8'hf7: need_imm = 3'd1;
            8'h51, 8'h59: need_imm = 3'd2;
            8'he5, 8'he7, 8'hed: need_imm = 3'd1;
            8'h14, 8'h15, 8'h16, 8'h17: need_imm = 3'd2;
            8'h18, 8'h19, 8'h1a, 8'h1b, 8'h1c, 8'h1d, 8'h1e, 8'h1f: need_imm = 3'd1;
            8'h04: need_imm = 3'd2;
            8'h05: need_imm = 3'd3;
            8'h06, 8'h07: need_imm = 3'd0;
            8'h63, 8'h67, 8'h6b, 8'h6d, 8'h6f: need_imm = 3'd1;
            8'h61, 8'h65, 8'h69, 8'h6e: need_imm = 3'd2;
            8'hc4, 8'hd4: need_imm = 3'd2;
            8'hc5, 8'hd5: need_imm = 3'd1;
            8'h90, 8'h91, 8'h92, 8'h93, 8'h94, 8'h95, 8'h96,
            8'hb0, 8'hb1, 8'hb2, 8'hb3, 8'hb4, 8'hb5, 8'hb6: need_imm = 3'd1;
            default:  need_imm = (is_pre(op)) ? 3'd0 :
                                 (is_ld_imem(op) || is_st_imem(op)) ? 3'd1 :
                                 (is_ld_abs(op) || is_st_abs(op))   ? 3'd3 : 3'd0;
        endcase
    endfunction

    function [7:0] op_cycles(input [7:0] op);
        case (op)
            8'h00: op_cycles = 8'd1;
            8'h02: op_cycles = 8'd4;
            8'h03: op_cycles = 8'd5;
            8'h08: op_cycles = 8'd2;
            8'h09, 8'h0a, 8'h0b: op_cycles = 8'd3;
            8'h0c, 8'h0d, 8'h0e, 8'h0f: op_cycles = 8'd4;
            8'h12, 8'h13: op_cycles = 8'd3;
            8'h20: op_cycles = 8'd1;
            8'hc0: op_cycles = 8'd7;
            8'hc8: op_cycles = 8'd6;
            8'hcc: op_cycles = 8'd3;
            8'hcd: op_cycles = 8'd4;
            8'hce, 8'hbf: op_cycles = 8'd1;
            8'h98: op_cycles = 8'd9;
            8'h99, 8'h9a, 8'h9b: op_cycles = 8'd10;
            8'h9c, 8'h9d, 8'h9e: op_cycles = 8'd11;
            8'hb8, 8'hb9: op_cycles = 8'd9;
            8'hba, 8'hbb: op_cycles = 8'd10;
            8'hbc, 8'hbd, 8'hbe: op_cycles = 8'd11;
            8'hdd: op_cycles = 8'd3;
            8'hde, 8'hdf: op_cycles = 8'd2;
            8'hd6: op_cycles = 8'd7;
            8'h62, 8'h66, 8'hd8: op_cycles = 8'd6;
            8'h6a, 8'h72, 8'h7a, 8'hd0, 8'hd9: op_cycles = 8'd7;
            8'hd1, 8'hda: op_cycles = 8'd8;
            8'hd2: op_cycles = 8'd9;
            8'hdc: op_cycles = 8'd5;
            8'hd7: op_cycles = 8'd9;
            8'h54, 8'h5c: op_cycles = 8'd5;
            8'h55, 8'h5d, 8'hec, 8'hfc: op_cycles = 8'd4;
            8'hfd: op_cycles = 8'd2;
            8'hff: op_cycles = 8'd1;
            8'h01: op_cycles = 8'd7;
            8'hc3, 8'hcb, 8'hcf: op_cycles = 8'd5;
            8'he0, 8'he8: op_cycles = 8'd6;
            8'he1, 8'he9: op_cycles = 8'd7;
            8'he2, 8'hea: op_cycles = 8'd8;
            8'hf0, 8'hf8: op_cycles = 8'd11;
            8'hf1, 8'hf9: op_cycles = 8'd12;
            8'hf2, 8'hfa: op_cycles = 8'd13;
            8'h56, 8'h5e: op_cycles = 8'd5;
            8'he3, 8'heb: op_cycles = 8'd10;
            8'hfe: op_cycles = 8'd1;
            8'hd3, 8'hdb: op_cycles = 8'd6;
            8'hf3, 8'hfb: op_cycles = 8'd10;
            8'hb7: op_cycles = 8'd6;
            8'hc1, 8'hc7, 8'hca: op_cycles = 8'd10;
            8'hc2: op_cycles = 8'd13;
            8'hc6, 8'hc9: op_cycles = 8'd8;
            8'h97, 8'h9f: op_cycles = 8'd1;
            8'h40, 8'h48, 8'h46, 8'h4e: op_cycles = 8'd3;
            8'h44, 8'h4c: op_cycles = 8'd5;
            8'h45, 8'h4d: op_cycles = 8'd7;
            8'h74, 8'h75: op_cycles = 8'd1;
            8'h70, 8'h78, 8'h7d: op_cycles = 8'd3;
            8'h41, 8'h42, 8'h43, 8'h47, 8'h49, 8'h4a, 8'h4b,
            8'h71, 8'h73, 8'h77, 8'h79, 8'h7b, 8'h7f: op_cycles = 8'd4;
            8'h76, 8'h7e: op_cycles = 8'd6;
            // BCD ブロック演算。ここは 1 回目ぶんだけ。繰り返しぶんは実行中に足す。
            8'h60, 8'h64, 8'h68, 8'h6c, 8'h7c, 8'h6d: op_cycles = 8'd3;
            8'h10: op_cycles = 8'd6;
            8'he4, 8'he6, 8'hf4, 8'hf6, 8'h5f: op_cycles = 8'd2;
            8'h50, 8'h58, 8'h4f, 8'hf5, 8'hf7: op_cycles = 8'd3;
            8'h51, 8'h52, 8'h53, 8'h57, 8'h59, 8'h5a, 8'h5b: op_cycles = 8'd4;
            8'hee: op_cycles = 8'd3;
            8'he5, 8'he7: op_cycles = 8'd3;
            8'hed: op_cycles = 8'd4;
            8'hef: op_cycles = 8'd1;
            8'h11: op_cycles = 8'd4;
            // 条件分岐は不成立のときの値。成立したら実行時に 1 足す。
            8'h14, 8'h15, 8'h16, 8'h17: op_cycles = 8'd3;
            8'h18, 8'h19, 8'h1a, 8'h1b, 8'h1c, 8'h1d, 8'h1e, 8'h1f: op_cycles = 8'd2;
            8'h04: op_cycles = 8'd6;
            8'h05: op_cycles = 8'd8;
            8'h06: op_cycles = 8'd4;
            8'h07: op_cycles = 8'd5;
            8'h61, 8'h63, 8'h65, 8'h67, 8'h69, 8'h6b, 8'h6f: op_cycles = 8'd4;
            8'h6e: op_cycles = 8'd6;
            8'hc4, 8'hd4: op_cycles = 8'd5;
            8'hc5, 8'hd5: op_cycles = 8'd4;
            // レジスタ間接の基本ステート数。アドレッシングの種類による加算は
            // オペランドバイトを読んでから足す。
            8'h90, 8'hb0, 8'hb1: op_cycles = 8'd4;
            8'h91, 8'h92, 8'h93, 8'hb2, 8'hb3: op_cycles = 8'd5;
            8'h94, 8'h95, 8'h96, 8'hb4, 8'hb5, 8'hb6: op_cycles = 8'd6;
            default: begin
                if (is_push(op))         op_cycles = (op[2:0] <= 3'd1 || op[2:0] >= 3'd6) ? 8'd3 :
                                                     (op[2:0] <= 3'd3) ? 8'd4 : 8'd5;
                else if (is_pop(op))     op_cycles = (op[2:0] == 3'd0 || op[2:0] >= 3'd6) ? 8'd2 :
                                                     (op[2:0] <= 3'd3) ? 8'd3 : 8'd4;
                else if (is_pre(op))     op_cycles = 8'd1;
                else if (is_ld_abs(op))  op_cycles = (op[2:0] <= 3'd1) ? 8'd6 :
                                                     (op[2:0] <= 3'd3) ? 8'd7 : 8'd8;
                else if (is_st_abs(op))  op_cycles = (op[2:0] <= 3'd1) ? 8'd5 :
                                                     (op[2:0] <= 3'd3) ? 8'd6 : 8'd7;
                else if (is_ld_imem(op)) op_cycles = (op[2:0] == 3'd0) ? 8'd3 :
                                                     (op[2:0] <= 3'd3) ? 8'd4 : 8'd5;
                else if (is_st_imem(op)) op_cycles = (op[2:0] <= 3'd1) ? 8'd3 :
                                                     (op[2:0] <= 3'd3) ? 8'd4 : 8'd5;
                else                     op_cycles = 8'd1;
            end
        endcase
    endfunction

    function implemented(input [7:0] op);
        case (op)
            8'h00, 8'h02, 8'h03, 8'h08, 8'h09, 8'h0a, 8'h0b,
            8'h0c, 8'h0d, 8'h0e, 8'h0f, 8'h12, 8'h13, 8'h20,
            8'hc0, 8'hc8, 8'hcc, 8'h97, 8'h9f,
            8'h40, 8'h48, 8'h44, 8'h45, 8'h46, 8'h4c, 8'h4d, 8'h4e,
            8'h70, 8'h74, 8'h75, 8'h78,
            8'hc4, 8'hc5, 8'hd4, 8'hd5,
            8'h60, 8'h64, 8'h68, 8'h6c, 8'h7c,
            8'h10, 8'h11, 8'h14, 8'h15, 8'h16, 8'h17,
            8'h18, 8'h19, 8'h1a, 8'h1b, 8'h1c, 8'h1d, 8'h1e, 8'h1f,
            8'h04, 8'h05, 8'h06, 8'h07,
            8'he4, 8'he6, 8'hed, 8'hee, 8'hef,
            8'h50, 8'h58, 8'h4f, 8'h5f, 8'hf4, 8'hf6,
            8'hb7, 8'hc1, 8'hc2, 8'hc6, 8'hc7, 8'hc9, 8'hca, 8'hcd, 8'hce,
            8'hdd, 8'hde, 8'hdf, 8'hd6, 8'hd7,
            8'h54, 8'h55, 8'h5c, 8'h5d, 8'hbf,
            8'h62, 8'h66, 8'h6a, 8'h72, 8'h7a,
            8'hd0, 8'hd1, 8'hd2, 8'hd8, 8'hd9, 8'hda, 8'hdc,
            8'hec, 8'hfc, 8'hfd, 8'hff, 8'h01,
            8'hc3, 8'hcb, 8'hcf,
            8'h56, 8'h5e, 8'hd3, 8'hdb, 8'hf3, 8'hfb,
            8'he3, 8'heb, 8'hfe: implemented = 1'b1;
            default: implemented = is_pre(op) || is_ld_imem(op) || is_st_imem(op) ||
                                   is_ld_abs(op) || is_st_abs(op) ||
                                   is_ld_ind(op) || is_st_ind(op) || is_rmw(op) ||
                                   is_push(op) || is_pop(op) || is_ptr(op) ||
                                   is_x2i_ind(op) || is_i2x_ind(op);
        endcase
    endfunction

    // 内部 RAM の実効アドレス。sel=0 が第 1 オペランド（PX 側）、1 が第 2（PY 側）。
    function [7:0] conv_imem(input [7:0] n, input sel);
        case (sel ? pre2 : pre1)
            2'd0: conv_imem = n;
            2'd1: conv_imem = n + imem[IMEM_BP];
            2'd2: conv_imem = n + (sel ? imem[IMEM_PY] : imem[IMEM_PX]);
            default: conv_imem = imem[IMEM_BP] + (sel ? imem[IMEM_PY] : imem[IMEM_PX]);
        endcase
    endfunction

    // 内部 RAM への書き込み。周辺が持つ番地なら外へも知らせる。
    //
    // ここで直に imem[a] <= d と書くと、呼んだ場所ごとに 256 バイトぶんの
    // 書き込み回路ができてしまう（合成すると LUT が一桁変わる）。
    // 要求だけ受け取って、実際に書くのは always の最後の 1 か所にする。
    // 同じサイクルに 2 バイト書く命令（EX (m),(n) の後半）があるので口は 2 つ。
    task imem_write(input [7:0] a, input [7:0] d);
        begin
            iw_en = 1'b1;
            iw_a  = a;
            iw_d  = d;
        end
    endtask

    task imem_write2(input [7:0] a, input [7:0] d);
        begin
            jw_en = 1'b1;
            jw_a  = a;
            jw_d  = d;
        end
    endtask

    // Set_r の規則どおりにレジスタへ書き戻す。幅はレジスタごとに違い、
    // IL への書き戻しは I の上位バイトを 0 にする。
    task set_reg(input [2:0] r, input [19:0] v);
        case (r)
            3'd0: r_a <= v[7:0];
            3'd1: begin r_il <= v[7:0]; r_ih <= 8'd0; end
            3'd2: {r_b, r_a}   <= v[15:0];
            3'd3: {r_ih, r_il} <= v[15:0];
            3'd4: r_x <= v;
            3'd5: r_y <= v;
            3'd6: r_u <= v;
            default: r_s <= v;
        endcase
    endtask

    // ---- ALU --------------------------------------------------------------
    // 21bit で計算すると、8 / 16 / 20bit いずれのキャリー（借り）も
    // そのままのビット位置に現れる。減算の借りも同じ位置に立つ。
    wire [19:0] alu_rd = get_r(imm[6:4]);   // 宛先レジスタ（オペランドの上位 4bit）
    wire [19:0] alu_rs = get_r(imm[2:0]);   // 元レジスタ

    wire [20:0] alu_imm_add = {13'd0, r_a}  + {13'd0, imm[7:0]};
    wire [20:0] alu_imm_sub = {13'd0, r_a}  - {13'd0, imm[7:0]};
    wire [20:0] alu_imm_adc = {13'd0, r_a}  + {13'd0, imm[7:0]} + {20'd0, r_f[0]};
    wire [20:0] alu_imm_sbc = {13'd0, r_a}  - {13'd0, imm[7:0]} - {20'd0, r_f[0]};
    wire [20:0] alu_rr20_add = {1'b0, alu_rd} + {1'b0, alu_rs};
    wire [20:0] alu_rr20_sub = {1'b0, alu_rd} - {1'b0, alu_rs};
    wire [20:0] alu_rr16_add = {5'd0, alu_rd[15:0]} + {5'd0, alu_rs[15:0]};
    wire [20:0] alu_rr16_sub = {5'd0, alu_rd[15:0]} - {5'd0, alu_rs[15:0]};
    wire [20:0] alu_rr8_add  = {13'd0, alu_rd[7:0]} + {13'd0, alu_rs[7:0]};
    wire [20:0] alu_rr8_sub  = {13'd0, alu_rd[7:0]} - {13'd0, alu_rs[7:0]};

    // 演算結果からフラグを決める。len は 1 / 2 / 3 バイト。
    task set_flags(input [20:0] d, input [1:0] len);
        case (len)
            2'd1: begin r_f[1] <= (d[7:0]   == 8'd0);  r_f[0] <= d[8];  end
            2'd2: begin r_f[1] <= (d[15:0]  == 16'd0); r_f[0] <= d[16]; end
            default: begin r_f[1] <= (d[19:0] == 20'd0); r_f[0] <= d[20]; end
        endcase
    endtask

    // ---- 内部 RAM を絡める演算（read-modify-write）------------------------
    // 第 2 オペランドの出どころ: 0=即値 1=A 2=内部RAM(ea_b) 3=なし（DEC）
    localparam SRC_IMM = 2'd0, SRC_A = 2'd1, SRC_MEM = 2'd2, SRC_NONE = 2'd3;

    function [1:0] rmw_src(input [7:0] op);
        case (op)
            8'h41, 8'h49, 8'h71, 8'h79, 8'h47,
            8'h61, 8'h65, 8'h69, 8'h51, 8'h59: rmw_src = SRC_IMM;
            8'h43, 8'h4b, 8'h73, 8'h7b,
            8'h42, 8'h4a, 8'h77, 8'h7f,
            8'h63, 8'h67, 8'h6b, 8'h6f,
            8'h52, 8'h53, 8'h57, 8'h5a, 8'h5b: rmw_src = SRC_A;
            8'h76, 8'h7e, 8'h6e:               rmw_src = SRC_MEM;
            default:                           rmw_src = SRC_NONE;   // 0x7d DEC
        endcase
    endfunction

    // 書き戻し先。0=内部RAM 1=A 2=書き戻さない（比較命令）
    localparam DST_MEM = 2'd0, DST_A = 2'd1, DST_NONE = 2'd2;

    function [1:0] rmw_dest(input [7:0] op);
        case (op)
            8'h42, 8'h4a, 8'h77, 8'h7f, 8'h6f,
            8'h52, 8'h5a:                      rmw_dest = DST_A;
            8'h61, 8'h63, 8'h65, 8'h67:        rmw_dest = DST_NONE;
            8'he5, 8'he7:                      rmw_dest = DST_MEM;
            default:                           rmw_dest = DST_MEM;
        endcase
    endfunction

    function is_rmw(input [7:0] op);
        case (op)
            8'h41, 8'h42, 8'h43, 8'h47, 8'h49, 8'h4a, 8'h4b,
            8'h71, 8'h73, 8'h76, 8'h77, 8'h79, 8'h7b, 8'h7d, 8'h7e, 8'h7f,
            8'h61, 8'h63, 8'h65, 8'h67, 8'h69, 8'h6b, 8'h6d, 8'h6e, 8'h6f,
            8'he5, 8'he7, 8'hf5, 8'hf7,
            8'h51, 8'h52, 8'h53, 8'h57, 8'h59, 8'h5a, 8'h5b: is_rmw = 1'b1;
            default: is_rmw = 1'b0;
        endcase
    endfunction

    // 内部 RAM から読んだ値と第 2 オペランド
    wire [7:0] rmw_a = acc[7:0];
    wire [7:0] rmw_b = (rmw_src(opcode) == SRC_IMM) ? imm[15:8] :
                       (rmw_src(opcode) == SRC_A)   ? r_a :
                       (rmw_src(opcode) == SRC_MEM) ? acc[15:8] : 8'd0;

    wire [8:0] rmw_add    = {1'b0, rmw_a} + {1'b0, rmw_b};   // (n) + 第2
    wire [8:0] rmw_sub_ma = {1'b0, rmw_a} - {1'b0, rmw_b};   // (n) - 第2
    wire [8:0] rmw_sub_am = {1'b0, r_a}   - {1'b0, rmw_a};   // A - (n)
    wire [8:0] rmw_dec    = {1'b0, rmw_a} - 9'd1;
    wire [7:0] rmw_and    = rmw_a & rmw_b;
    wire [7:0] rmw_or     = rmw_a | rmw_b;
    wire [7:0] rmw_xor    = rmw_a ^ rmw_b;
    wire [8:0] rmw_inc    = {1'b0, rmw_a} + 9'd1;
    // キャリー入りの加減算（ADC / SBC）
    wire [8:0] rmw_adc    = {1'b0, rmw_a} + {1'b0, rmw_b} + {8'd0, r_f[0]};
    wire [8:0] rmw_sbc_ma = {1'b0, rmw_a} - {1'b0, rmw_b} - {8'd0, r_f[0]};
    wire [8:0] rmw_sbc_am = {1'b0, r_a}   - {1'b0, rmw_a} - {8'd0, r_f[0]};
    // キャリー経由のローテート
    wire [7:0] rorc_m = {r_f[0], rmw_a[7:1]};
    wire [7:0] rolc_m = {rmw_a[6:0], r_f[0]};

    // INC r / DEC r。Z はレジスタの幅で見る。
    wire [20:0] reg_inc = {1'b0, get_r(imm[2:0])} + 21'd1;
    wire [20:0] reg_dec = {1'b0, get_r(imm[2:0])} - 21'd1;
    wire        reg_inc_z = (imm[2:0] <= 3'd1) ? (reg_inc[7:0]  == 8'd0) :
                            (imm[2:0] <= 3'd3) ? (reg_inc[15:0] == 16'd0)
                                               : (reg_inc[19:0] == 20'd0);
    wire        reg_dec_z = (imm[2:0] <= 3'd1) ? (reg_dec[7:0]  == 8'd0) :
                            (imm[2:0] <= 3'd3) ? (reg_dec[15:0] == 16'd0)
                                               : (reg_dec[19:0] == 20'd0);

    // ---- BCD ブロック演算 --------------------------------------------------
    // DADL / DSBL は I 回ぶん、内部 RAM をアドレスの小さい方へ向かって
    // 1 バイトずつ処理する。桁上がりは次のバイトへ持ち越す。
    reg [7:0]  bcd_d, bcd_s;    // 書き戻し先と読み出し元
    reg [7:0]  bcd_or;          // 全バイトの OR（最後に Z を決めるため）
    reg        bcd_first;
    reg [3:0]  nib;        // ニブルシフトで次のバイトへ送る 4bit

    // ブロック演算は BCD（0xc4/0xc5/0xd4/0xd5）と 2 進（0x54/0x55/0x5c/0x5d）があり、
    // 繰り返しの仕組みは同じ。違うのは計算方法と、アドレスを辿る向き。
    //   BCD : アドレスの小さい方へ    2 進: 大きい方へ
    function is_blk(input [7:0] op);
        case (op)
            8'hc4, 8'hc5, 8'hd4, 8'hd5,
            8'h54, 8'h55, 8'h5c, 8'h5d,
            8'hec, 8'hfc: is_blk = 1'b1;
            default: is_blk = 1'b0;
        endcase
    endfunction

    function is_bcd(input [7:0] op);
        case (op)
            8'hc4, 8'hc5, 8'hd4, 8'hd5: is_bcd = 1'b1;
            default: is_bcd = 1'b0;
        endcase
    endfunction

    function blk_sub_f(input [7:0] op);
        case (op)
            8'hd4, 8'hd5, 8'h5c, 8'h5d: blk_sub_f = 1'b1;
            default: blk_sub_f = 1'b0;
        endcase
    endfunction

    function blk_mem_f(input [7:0] op);
        case (op)
            8'hc4, 8'hd4, 8'h54, 8'h5c: blk_mem_f = 1'b1;
            default: blk_mem_f = 1'b0;
        endcase
    endfunction

    // ニブル単位のシフト（0xec は左、0xfc は右）。桁あふれした 4bit を次へ送る。
    function is_nib(input [7:0] op);
        is_nib = (op == 8'hec) || (op == 8'hfc);
    endfunction

    // アドレスを小さい方へ辿るもの
    function blk_down_f(input [7:0] op);
        blk_down_f = is_bcd(op) || (op == 8'hec);
    endfunction

    wire bcd_sub      = blk_sub_f(opcode);
    wire bcd_mem_src  = blk_mem_f(opcode);

    // 10 進 2 桁の BCD を 2 進へ。不正な桁（A-F）でもゴールデンモデルと
    // 同じく 10 倍して足すだけにする。
    function [7:0] bcd2hex(input [7:0] d);
        bcd2hex = {4'd0, d[7:4]} * 8'd10 + {4'd0, d[3:0]};
    endfunction

    wire [7:0] bcd_dval = acc[7:0];
    wire [7:0] bcd_sval = bcd_mem_src ? acc[15:8] : (bcd_first ? r_a : 8'd0);
    wire [7:0] bcd_cin  = bcd_first ? 8'd0 : {7'd0, r_f[0]};

    // 8bit で計算する。ゴールデンモデルも BYTE に切り詰めてから戻すため。
    wire [7:0] bcd_t = bcd_sub
        ? (8'd100 + bcd2hex(bcd_dval) - bcd2hex(bcd_sval) - bcd_cin)
        : (bcd2hex(bcd_dval) + bcd2hex(bcd_sval) + bcd_cin);

    // 2 進を 10 進 3 桁へ。百の位が桁上がりになる。
    wire [1:0] bcd_hund = (bcd_t >= 8'd200) ? 2'd2 : (bcd_t >= 8'd100) ? 2'd1 : 2'd0;
    wire [7:0] bcd_rem  = (bcd_t >= 8'd200) ? (bcd_t - 8'd200)
                        : (bcd_t >= 8'd100) ? (bcd_t - 8'd100) : bcd_t;
    wire [3:0] bcd_tens = (bcd_rem >= 8'd90) ? 4'd9 : (bcd_rem >= 8'd80) ? 4'd8 :
                          (bcd_rem >= 8'd70) ? 4'd7 : (bcd_rem >= 8'd60) ? 4'd6 :
                          (bcd_rem >= 8'd50) ? 4'd5 : (bcd_rem >= 8'd40) ? 4'd4 :
                          (bcd_rem >= 8'd30) ? 4'd3 : (bcd_rem >= 8'd20) ? 4'd2 :
                          (bcd_rem >= 8'd10) ? 4'd1 : 4'd0;
    wire [7:0] bcd_ones = bcd_rem - {4'd0, bcd_tens} * 8'd10;
    wire [7:0] bcd_res  = {bcd_tens, bcd_ones[3:0]};
    // キャリー。加算は百の位の bit0、減算はその反転（1 - a を 1bit に収めた形）。
    wire       bcd_carry = bcd_sub ? ~bcd_hund[0] : bcd_hund[0];

    // 2 進のブロック加減算。桁上がりはそのまま 9bit 目に出る。
    wire [8:0] blk_bin = bcd_sub
        ? ({1'b0, bcd_dval} - {1'b0, bcd_sval} - {8'd0, bcd_cin[0]})
        : ({1'b0, bcd_dval} + {1'b0, bcd_sval} + {8'd0, bcd_cin[0]});

    // 書き戻す値とキャリーを BCD / 2 進で選ぶ
    // ニブルシフトの結果。1 回目は送り込む 4bit が 0。
    wire [3:0] nib_in  = bcd_first ? 4'd0 : nib;
    wire [7:0] nib_res = (opcode == 8'hec) ? {bcd_dval[3:0], nib_in}
                                           : {nib_in, bcd_dval[7:4]};
    wire [3:0] nib_out = (opcode == 8'hec) ? bcd_dval[7:4] : bcd_dval[3:0];

    wire [7:0] blk_res   = is_nib(opcode) ? nib_res :
                           is_bcd(opcode) ? bcd_res : blk_bin[7:0];
    wire       blk_carry = is_bcd(opcode) ? bcd_carry : blk_bin[8];

    // ---- スタック操作 ------------------------------------------------------
    function is_push(input [7:0] op); is_push = (op[7:3] == 5'b00101); endfunction  // 0x28-0x2F
    function is_pop (input [7:0] op); is_pop  = (op[7:3] == 5'b00111); endfunction  // 0x38-0x3F

    function [1:0] stack_size(input [7:0] op);
        case (op[2:0])
            3'd0, 3'd1, 3'd6, 3'd7: stack_size = 2'd1;
            3'd2, 3'd3:             stack_size = 2'd2;
            default:                stack_size = 2'd3;
        endcase
    endfunction

    function [23:0] push_src(input [7:0] op);
        case (op[2:0])
            3'd0: push_src = {16'd0, r_a};
            3'd1: push_src = {16'd0, r_il};
            3'd2: push_src = {8'd0, r_b, r_a};
            3'd3: push_src = {8'd0, r_ih, r_il};
            3'd4: push_src = {4'd0, r_x};
            3'd5: push_src = {4'd0, r_y};
            3'd6: push_src = {16'd0, r_f};
            default: push_src = {16'd0, imem[8'hfb]};   // IMR
        endcase
    endfunction

    // ---- EX r,r' 用のレジスタ対応 ------------------------------------------
    // 通常の Get_r とは違い、番号 0 と 1 が BA と I を指す（Get_r2 / Set_r2）。
    function [19:0] get_r2(input [2:0] r);
        case (r)
            3'd0, 3'd2: get_r2 = {4'd0, r_b, r_a};
            3'd1, 3'd3: get_r2 = {4'd0, r_ih, r_il};
            3'd4: get_r2 = r_x;
            3'd5: get_r2 = r_y;
            3'd6: get_r2 = r_u;
            default: get_r2 = r_s;
        endcase
    endfunction

    task set_reg2(input [2:0] r, input [19:0] v);
        case (r)
            3'd0, 3'd2: {r_b, r_a}   <= v[15:0];
            3'd1, 3'd3: {r_ih, r_il} <= v[15:0];
            3'd4: r_x <= v;
            3'd5: r_y <= v;
            3'd6: r_u <= v;
            default: r_s <= v;
        endcase
    endtask

    // ---- ローテート --------------------------------------------------------
    // キャリーを経由しない 8bit ローテート。押し出されたビットが
    // 反対側へ回り、同じ値がキャリーにも入る。
    wire [7:0] ror_a = {r_a[0], r_a[7:1]};
    wire [7:0] rol_a = {r_a[6:0], r_a[7]};
    wire [7:0] ror_m = {rmw_a[0], rmw_a[7:1]};
    wire [7:0] rol_m = {rmw_a[6:0], rmw_a[7]};
    wire [7:0] swap_a = {r_a[3:0], r_a[7:4]};
    wire [7:0] rorc_a = {r_f[0], r_a[7:1]};
    wire [7:0] rolc_a = {r_a[6:0], r_f[0]};

    // ---- 内部 RAM 同士のブロック転送・交換 ----------------------------------
    // I 回ぶん 1 バイトずつ移す。0xcb は昇順、0xcf は降順、0xc3 は交換（昇順）。
    function is_mvl(input [7:0] op);
        case (op)
            8'hc3, 8'hcb, 8'hcf: is_mvl = 1'b1;
            default: is_mvl = 1'b0;
        endcase
    endfunction

    // ---- 内部 RAM と外部メモリの間のブロック転送 ----------------------------
    // I 回ぶん 1 バイトずつ、番地を 1 つずつ上げながら移す。
    // 外部アドレスの作り方が 3 系統ある（レジスタ間接 / 絶対 / ポインタ経由）。
    function is_bxfer(input [7:0] op);
        case (op)
            8'h56, 8'h5e, 8'hd3, 8'hdb, 8'hf3, 8'hfb,
            8'he3, 8'heb: is_bxfer = 1'b1;
            default: is_bxfer = 1'b0;
        endcase
    endfunction

    // 外部メモリから内部 RAM へ運ぶもの（逆は内部 RAM から外部へ）
    function bx_to_imem(input [7:0] op);
        case (op)
            8'h56, 8'hd3, 8'hf3, 8'he3: bx_to_imem = 1'b1;
            default: bx_to_imem = 1'b0;
        endcase
    endfunction

    // 0xe3 / 0xeb だけは番地を下げる向きも選べる（オペランドの bit4）。
    // 下げる向きのとき、外部側は「1 減らしてから使う」。
    wire bx_down  = (opcode == 8'he3 || opcode == 8'heb) && imm[4];
    wire [19:0] bx_addr = bx_down ? (maddr - 20'd1) : maddr;
    wire [19:0] bx_next = bx_down ? (maddr - 20'd1) : (maddr + 20'd1);

    // ---- 内部 RAM に置いたポインタ経由の間接 --------------------------------
    // オペランドは「種類 t」「ポインタのある内部 RAM アドレス n」。
    // t の上位 4bit が 8 / C のときは変位 d8 が続く。
    function is_ptr_ld(input [7:0] op); is_ptr_ld = (op >= 8'h98) && (op <= 8'h9e); endfunction
    function is_ptr_st(input [7:0] op); is_ptr_st = (op >= 8'hb8) && (op <= 8'hbe); endfunction
    // MV (n),[(m)] / MV [(m)],(n) : ポインタ経由で外部メモリと内部 RAM を行き来する
    function is_x2i_ptr(input [7:0] op); is_x2i_ptr = (op >= 8'hf0) && (op <= 8'hf2); endfunction
    function is_i2x_ptr(input [7:0] op); is_i2x_ptr = (op >= 8'hf8) && (op <= 8'hfa); endfunction

    function is_ptr(input [7:0] op);
        is_ptr = is_ptr_ld(op) || is_ptr_st(op) || is_x2i_ptr(op) || is_i2x_ptr(op) ||
                 (op == 8'hf3) || (op == 8'hfb);
    endfunction

    // ---- 条件分岐 ----------------------------------------------------------
    function is_cond_jp(input [7:0] op); is_cond_jp = (op >= 8'h14) && (op <= 8'h17); endfunction
    function is_cond_jr(input [7:0] op); is_cond_jr = (op >= 8'h18) && (op <= 8'h1f); endfunction

    // 分岐するか。0x14/0x18/0x19 は Z、0x16/0x1C/0x1D は C、奇数側は否定。
    function branch_taken(input [7:0] op);
        case (op)
            8'h14: branch_taken =  r_f[1];
            8'h15: branch_taken = ~r_f[1];
            8'h16: branch_taken =  r_f[0];
            8'h17: branch_taken = ~r_f[0];
            8'h18, 8'h19: branch_taken =  r_f[1];
            8'h1a, 8'h1b: branch_taken = ~r_f[1];
            8'h1c, 8'h1d: branch_taken =  r_f[0];
            default:      branch_taken = ~r_f[0];
        endcase
    endfunction

    // 外部メモリ 1 バイトと即値の演算（0x62 / 0x66 / 0x6a / 0x72 / 0x7a）
    wire [7:0] xm_a  = acc[7:0];
    wire [7:0] xm_b  = imm[31:24];
    wire [8:0] xm_sub = {1'b0, xm_a} - {1'b0, xm_b};
    wire [7:0] xm_and = xm_a & xm_b;
    wire [7:0] xm_or  = xm_a | xm_b;
    wire [7:0] xm_xor = xm_a ^ xm_b;

    // 比較（CMP (n),(m)）の結果。バイト数ぶんの借りがそのまま出るよう 25bit で引く。
    wire [24:0] cmp_res = {1'b0, tmp} - {1'b0, acc};
    wire [19:0] cmp_reg = get_r(imm[2:0]);   // CMP (n),r の比較相手

    function [23:0] store_src(input [7:0] op);
        case (op[2:0])
            3'd0: store_src = {16'd0, r_a};
            3'd1: store_src = {16'd0, r_il};
            3'd2: store_src = {8'd0, r_b, r_a};
            3'd3: store_src = {8'd0, r_ih, r_il};
            3'd4: store_src = {4'd0, r_x};
            3'd5: store_src = {4'd0, r_y};
            3'd6: store_src = {4'd0, r_u};
            default: store_src = {4'd0, r_s};
        endcase
    endfunction

    // 割込みを受け付ける条件。IMR も ISR も内部 RAM の番地で、
    // IMR は CPU 側（imem）、ISR は周辺側（io_isr）が持っている。
    wire       irq_hit = imem[8'hfb][7] && ((imem[8'hfb][6:0] & io_isr[6:0]) != 7'd0);

    // ---- 内部 RAM の読み出し口 --------------------------------------------
    // 書き込みと同じ理由で、読む場所も 2 つに絞る。番地はすべてレジスタから
    // 作れるので、状態で選ぶだけで済む。
    //   A: 一般の読み出し          B: ブロック転送で宛先側も同時に読むとき
    reg [7:0] ra_addr;
    always @(*) begin
        case (state)
            ST_BCD_RD1: ra_addr = bcd_d;
            ST_BCD_RD2: ra_addr = bcd_s;
            ST_BX_RD:   ra_addr = bcd_d;
            ST_MVL_RD:  ra_addr = bcd_s;
            ST_RMW_RD:  ra_addr = (bidx == 2'd0) ? ea : ea_b;
            default:    ra_addr = iaddr + {6'd0, bidx};
        endcase
    end
    wire [7:0] ra_q = imem_rd(ra_addr);
    wire [7:0] rb_q = imem_rd(bcd_d);

    always @(posedge clk) begin
        if (!rst_n) begin
            state        <= ST_FETCH;
            mem_re       <= 1'b0;
            mem_we       <= 1'b0;
            mem_addr     <= 20'd0;
            mem_wdata    <= 8'd0;
            instr_done   <= 1'b0;
            instr_cycles <= 32'd0;
            fault        <= 1'b0;
            halt         <= 1'b0;
            cpu_off      <= 1'b0;
            io_we        <= 1'b0;
            io_addr      <= 8'd0;
            io_wdata     <= 8'd0;
            pre1         <= 2'd1;
            pre2         <= 2'd1;
            elapsed      <= 32'd0;
            carry        <= 32'd0;
            imm          <= 32'd0;
            imm_idx      <= 3'd0;
            imm_len      <= 3'd0;
            opcode       <= 8'd0;
            budget       <= 32'd1;
            phase        <= 4'd0;
            bidx         <= 2'd0;
            blen         <= 2'd1;
            ea           <= 8'd0;
            acc          <= 24'd0;
            tmp          <= 24'd0;
            iaddr        <= 8'd0;
            imem_wr_mask <= 1'b0;
            mem_wr_mask  <= 1'b1;
            cmp_size     <= 2'd0;
            disp         <= 8'd0;
            maddr        <= 20'd0;
            irq_taken    <= 1'b0;
            irq_mask     <= 8'd0;
            // リセット処理の最後に置く（上で maddr などを 0 にしているので、後に書いた方が勝つ）
            if (RESET_TO_VECTOR) begin
                // RESET 命令（0xFF）と同じ: FFFFD から 3 バイト読んで P にする
                maddr   <= 20'hffffd;
                blen    <= 2'd3;
                bidx    <= 2'd0;
                wb_kind <= WB_PC20;
                phase   <= P_LOAD;
                state   <= ST_MEM_RD;
            end
        end else begin
            instr_done <= 1'b0;
            mem_we     <= 1'b0;
            io_we      <= 1'b0;
            if (off_wake) cpu_off <= 1'b0;
            if (state_tick) elapsed <= elapsed + 32'd1;
            iw_en      = 1'b0;
            jw_en      = 1'b0;

            case (state)
            ST_FETCH: begin
                // 停止中は命令を取りに行かず、3 ステートだけ消費する
                if (halt || cpu_off) begin
                    budget <= carry + 32'd3;
                    carry  <= 32'd0;
                    mem_re <= 1'b0;
                    state  <= ST_DONE;
                end else begin
                mem_addr <= {r_ps, r_pc};
                mem_re   <= 1'b1;
                if (mem_re && mem_ready) begin
                    opcode   <= mem_rdata;
                    r_pc     <= r_pc + 16'd1;
                    imm_len  <= need_imm(mem_rdata);
                    imm_idx  <= 3'd0;
                    imm      <= 32'd0;
                    budget   <= carry + {24'd0, op_cycles(mem_rdata)};
                    carry    <= 32'd0;
                    phase    <= P_LOAD;
                    mem_re   <= (need_imm(mem_rdata) != 3'd0);
                    mem_addr <= {r_ps, r_pc + 16'd1};
                    state    <= (need_imm(mem_rdata) == 3'd0) ? ST_EXEC : ST_IMM;
                end
                end
            end

            ST_IMM: begin
                mem_addr <= {r_ps, r_pc};
                mem_re   <= 1'b1;
                if (mem_re && mem_ready) begin
                    case (imm_idx)
                        3'd0:    imm[7:0]   <= mem_rdata;
                        3'd1:    imm[15:8]  <= mem_rdata;
                        3'd2:    imm[23:16] <= mem_rdata;
                        default: imm[31:24] <= mem_rdata;
                    endcase
                    r_pc     <= r_pc + 16'd1;
                    imm_idx  <= imm_idx + 3'd1;
                    mem_addr <= {r_ps, r_pc + 16'd1};
                    if (imm_idx + 3'd1 == imm_len) begin
                        mem_re <= 1'b0;
                        state  <= ST_EXEC;
                    end
                end
            end

            ST_EXEC: begin
                state   <= ST_DONE;
                bidx    <= 2'd0;
                acc     <= 24'd0;
                wb_kind <= WB_MV;
                phase   <= P_FIN;
                imem_wr_mask <= 1'b0;
                mem_wr_mask  <= 1'b1;   // 既定は Set_20（最上位をマスク）

                if (is_pre(opcode)) begin
                    // PRE は次の命令と合わせて 1 命令。ステート数を繰り越す。
                    pre1   <= {opcode[2], ~opcode[4]};
                    pre2   <= {opcode[0], ~opcode[1]};
                    carry  <= budget;
                    mem_re <= 1'b0;
                    state  <= ST_FETCH;
                end else if (is_ld_imem(opcode)) begin
                    ea    <= conv_imem(imm[7:0], 1'b0);
                    iaddr <= conv_imem(imm[7:0], 1'b0);
                    blen  <= imem_size(opcode);
                    phase <= P_LOAD;
                    state <= ST_IMEM_RD;
                end else if (is_st_imem(opcode)) begin
                    ea    <= conv_imem(imm[7:0], 1'b0);
                    iaddr <= conv_imem(imm[7:0], 1'b0);
                    blen  <= imem_size(opcode);
                    acc   <= store_src(opcode);
                    imem_wr_mask <= (imem_size(opcode) == 2'd3);   // Set_i20
                    phase <= P_FIN;
                    state <= ST_IMEM_WR;
                end else if (is_push(opcode)) begin
                    // U を書き込むバイト数だけ減らしてから積む
                    maddr   <= r_u - {18'd0, stack_size(opcode)};
                    r_u     <= r_u - {18'd0, stack_size(opcode)};
                    acc     <= push_src(opcode);
                    blen    <= stack_size(opcode);
                    bidx    <= 2'd0;
                    state   <= ST_MEM_WR;
                    // PUSH IMR は積んだあと bit7 を落とす
                    if (opcode[2:0] == 3'd7) imem_write(8'hfb, imem[8'hfb] & 8'h7f);
                end else if (is_pop(opcode)) begin
                    maddr   <= r_u;
                    r_u     <= r_u + {18'd0, stack_size(opcode)};
                    blen    <= stack_size(opcode);
                    bidx    <= 2'd0;
                    wb_kind <= WB_POP;
                    state   <= ST_MEM_RD;
                end else if (is_mvl(opcode)) begin
                    bcd_d <= conv_imem(imm[7:0], 1'b0);
                    bcd_s <= conv_imem(imm[15:8], 1'b1);
                    state <= ST_MVL_RD;
                end else if (is_blk(opcode)) begin
                    bcd_d     <= conv_imem(imm[7:0], 1'b0);
                    bcd_s     <= conv_imem(imm[15:8], 1'b1);
                    bcd_or    <= 8'd0;
                    bcd_first <= 1'b1;
                    state     <= ST_BCD_RD1;
                end else if (is_rmw(opcode)) begin
                    // 内部 RAM を読んで演算し、A か同じ場所へ書き戻す
                    ea    <= conv_imem(imm[7:0], 1'b0);
                    ea_b  <= conv_imem(imm[15:8], 1'b1);
                    bidx  <= 2'd0;
                    blen  <= 2'd1;
                    state <= ST_RMW_RD;
                end else if (opcode == 8'he3 || opcode == 8'heb) begin
                    // レジスタが指す先と内部 RAM の間のブロック転送
                    bcd_d <= conv_imem(imm[15:8], 1'b0);
                    maddr <= get_r(imm[2:0]);
                    state <= ST_BX_RD;
                end else if (opcode == 8'hfe) begin
                    // IR : 戻り先・F・IMR を積んでから割込みベクタへ飛ぶ
                    maddr <= r_s - 20'd3;
                    r_s   <= r_s - 20'd5;
                    acc   <= {4'd0, r_ps, r_pc} - 24'd1;
                    blen  <= 2'd3;
                    phase <= P_IR1;
                    state <= ST_MEM_WR;
                end else if (opcode == 8'hd3 || opcode == 8'hdb) begin
                    // 絶対アドレスのブロック転送
                    bcd_d <= (opcode == 8'hd3) ? conv_imem(imm[7:0], 1'b0)
                                               : conv_imem(imm[31:24], 1'b0);
                    maddr <= (opcode == 8'hd3) ? imm[27:8] : imm[19:0];
                    state <= ST_BX_RD;
                end else if (opcode == 8'h56 || opcode == 8'h5e) begin
                    // レジスタ間接のブロック転送。先に ST_IND で外部アドレスを作る。
                    blen <= 2'd1;
                    if (imm[7:4] == 4'h8 || imm[7:4] == 4'hc) begin
                        budget <= budget + 32'd2;
                        state  <= ST_DISP;
                    end else begin
                        if (imm[7:4] == 4'h3) budget <= budget + 32'd1;
                        state <= ST_IND;
                    end
                end else if (is_ptr(opcode)) begin
                    // 変位付きなら 1 バイト読んでから、ポインタの読み出しへ
                    if (imm[7:4] == 4'h8 || imm[7:4] == 4'hc) begin
                        budget <= budget + 32'd2;
                        state  <= ST_DISP;
                    end else begin
                        state  <= ST_PTR_RD;
                    end
                end else if (is_ld_ind(opcode) || is_st_ind(opcode) ||
                             is_x2i_ind(opcode) || is_i2x_ind(opcode)) begin
                    // オペランドバイト t の上位 4bit がアドレッシングを決める。
                    //   2: ポスト増   3: プリ減   8: +d8   C: -d8   他: そのまま
                    blen <= (is_x2i_ind(opcode) || is_i2x_ind(opcode))
                            ? ((opcode[1:0] == 2'd0) ? 2'd1 : (opcode[1:0] == 2'd1) ? 2'd2 : 2'd3)
                            : imem_size(opcode);
                    if (is_st_ind(opcode)) acc <= store_src(opcode);
                    if (imm[7:4] == 4'h8 || imm[7:4] == 4'hc) begin
                        budget <= budget + 32'd2;
                        state  <= ST_DISP;
                    end else begin
                        if (imm[7:4] == 4'h3) budget <= budget + 32'd1;
                        state <= ST_IND;
                    end
                end else if (is_ld_abs(opcode)) begin
                    maddr <= imm[19:0];
                    blen  <= imem_size(opcode);
                    state <= ST_MEM_RD;
                end else if (is_st_abs(opcode)) begin
                    maddr <= imm[19:0];
                    blen  <= imem_size(opcode);
                    acc   <= store_src(opcode);
                    state <= ST_MEM_WR;
                end else begin
                    case (opcode)
                        8'h00: ;
                        8'h02: r_pc <= imm[15:0];
                        8'h03: {r_ps, r_pc} <= imm[19:0];
                        8'h08: r_a  <= imm[7:0];
                        8'h09: begin r_il <= imm[7:0]; r_ih <= 8'd0; end
                        8'h0a: begin r_a  <= imm[7:0]; r_b  <= imm[15:8]; end
                        8'h0b: begin r_il <= imm[7:0]; r_ih <= imm[15:8]; end
                        8'h0c: r_x <= imm[19:0];
                        8'h0d: r_y <= imm[19:0];
                        8'h0e: r_u <= imm[19:0];
                        8'h0f: r_s <= imm[19:0];
                        8'h12: r_pc <= r_pc + {8'd0, imm[7:0]};
                        8'h13: r_pc <= r_pc - {8'd0, imm[7:0]};
                        8'h20: ;
                        // JP (n) : 内部 RAM の 3 バイトが飛び先
                        8'h10: begin
                            iaddr   <= conv_imem(imm[7:0], 1'b0);
                            blen    <= 2'd3;
                            phase   <= P_LOAD;
                            wb_kind <= WB_PC20;
                            state   <= ST_IMEM_RD;
                        end
                        8'h11: {r_ps, r_pc} <= get_r(imm[2:0]);   // JP r
                        // 条件分岐（絶対 16bit）。成立したら 1 ステート増える。
                        8'h14, 8'h15, 8'h16, 8'h17:
                            if (branch_taken(opcode)) begin
                                r_pc   <= imm[15:0];
                                budget <= budget + 32'd1;
                            end
                        // 条件分岐（相対）。偶数が前方、奇数が後方。
                        8'h18, 8'h1a, 8'h1c, 8'h1e:
                            if (branch_taken(opcode)) begin
                                r_pc   <= r_pc + {8'd0, imm[7:0]};
                                budget <= budget + 32'd1;
                            end
                        8'h19, 8'h1b, 8'h1d, 8'h1f:
                            if (branch_taken(opcode)) begin
                                r_pc   <= r_pc - {8'd0, imm[7:0]};
                                budget <= budget + 32'd1;
                            end
                        // CALL mn : 戻り先 16bit を S へ積む
                        8'h04: begin
                            maddr <= r_s - 20'd2;
                            r_s   <= r_s - 20'd2;
                            acc   <= {8'd0, r_pc};
                            blen  <= 2'd2;
                            r_pc  <= imm[15:0];
                            state <= ST_MEM_WR;
                        end
                        // CALLF lmn : 戻り先 20bit（ページ込み）を S へ積む
                        8'h05: begin
                            maddr <= r_s - 20'd3;
                            r_s   <= r_s - 20'd3;
                            acc   <= {4'd0, r_ps, r_pc};
                            blen  <= 2'd3;
                            {r_ps, r_pc} <= imm[19:0];
                            state <= ST_MEM_WR;
                        end
                        // RET / RETF
                        8'h06: begin
                            maddr   <= r_s;
                            r_s     <= r_s + 20'd2;
                            blen    <= 2'd2;
                            wb_kind <= WB_PC16;
                            state   <= ST_MEM_RD;
                        end
                        8'h07: begin
                            maddr   <= r_s;
                            r_s     <= r_s + 20'd3;
                            blen    <= 2'd3;
                            wb_kind <= WB_PC20;
                            state   <= ST_MEM_RD;
                        end
                        // ADD / SUB A,n
                        8'h40: begin r_a <= alu_imm_add[7:0]; set_flags(alu_imm_add, 2'd1); end
                        8'h48: begin r_a <= alu_imm_sub[7:0]; set_flags(alu_imm_sub, 2'd1); end
                        // ADD / SUB レジスタ同士。オペランドの上位 4bit が宛先、下位 3bit が元。
                        // 演算結果はサイズで切らずにそのまま渡す。幅の切り詰めは
                        // set_reg（Set_r の規則）側で行う。借りが出たときに
                        // 上位ビットが残るのはゴールデンモデルと同じ挙動。
                        8'h44: begin set_reg(imm[6:4], alu_rr16_add[19:0]);
                                     set_flags(alu_rr16_add, 2'd2); end
                        8'h4c: begin set_reg(imm[6:4], alu_rr16_sub[19:0]);
                                     set_flags(alu_rr16_sub, 2'd2); end
                        8'h45: begin set_reg(imm[6:4], alu_rr20_add[19:0]);
                                     set_flags(alu_rr20_add, 2'd3); end
                        8'h4d: begin set_reg(imm[6:4], alu_rr20_sub[19:0]);
                                     set_flags(alu_rr20_sub, 2'd3); end
                        8'h46: begin set_reg(imm[6:4], alu_rr8_add[19:0]);
                                     set_flags(alu_rr8_add, 2'd1); end
                        8'h4e: begin set_reg(imm[6:4], alu_rr8_sub[19:0]);
                                     set_flags(alu_rr8_sub, 2'd1); end
                        // AND / OR A,n（キャリーは変化しない）
                        8'h70: begin r_a <= r_a & imm[7:0];
                                     r_f[1] <= ((r_a & imm[7:0]) == 8'd0); end
                        8'h78: begin r_a <= r_a | imm[7:0];
                                     r_f[1] <= ((r_a | imm[7:0]) == 8'd0); end
                        // CMP A,n（結果は捨ててフラグだけ）
                        8'h60: begin r_f[1] <= (alu_imm_sub[7:0] == 8'd0);
                                     r_f[0] <= alu_imm_sub[8]; end
                        // TEST A,n（Z だけ）
                        8'h64: r_f[1] <= ((r_a & imm[7:0]) == 8'd0);
                        // XOR A,n
                        8'h68: begin r_a <= r_a ^ imm[7:0];
                                     r_f[1] <= ((r_a ^ imm[7:0]) == 8'd0); end
                        // INC r / DEC r（Z だけ。幅はレジスタごと）
                        8'h6c: begin set_reg(imm[2:0], reg_inc[19:0]); r_f[1] <= reg_inc_z; end
                        8'h7c: begin set_reg(imm[2:0], reg_dec[19:0]); r_f[1] <= reg_dec_z; end
                        8'h74: r_a <= r_b;
                        8'h75: r_b <= r_a;
                        // ROR / ROL A。押し出したビットがキャリーにも入る。
                        8'he4: begin r_a <= ror_a; r_f[0] <= r_a[0];
                                     r_f[1] <= (ror_a == 8'd0); end
                        8'he6: begin r_a <= rol_a; r_f[0] <= r_a[7];
                                     r_f[1] <= (rol_a == 8'd0); end
                        // SWAP A（上下のニブル入れ替え。Z だけ）
                        8'hee: begin r_a <= swap_a; r_f[1] <= (swap_a == 8'd0); end
                        // EX r,r'（番号 0 と 1 が BA と I を指す対応）
                        8'hed: begin
                            set_reg2(imm[2:0], get_r2(imm[6:4]));
                            set_reg2(imm[6:4], get_r2(imm[2:0]));
                        end
                        // 時間稼ぎ。I 回ぶん待って I は 0 になる。
                        8'hef: begin
                            budget <= budget + (({r_ih, r_il} == 16'd0)
                                                ? 32'd65535
                                                : ({16'd0, r_ih, r_il} - 32'd1));
                            {r_ih, r_il} <= 16'd0;
                        end
                        // ADC / SBC A,n（キャリー込みの加減算）
                        8'h50: begin r_a <= alu_imm_adc[7:0]; set_flags(alu_imm_adc, 2'd1); end
                        8'h58: begin r_a <= alu_imm_sbc[7:0]; set_flags(alu_imm_sbc, 2'd1); end
                        // キャリー経由のローテート。押し出したビットが新しいキャリーになる。
                        8'hf4: begin r_a <= rorc_a; r_f[0] <= r_a[0];
                                     r_f[1] <= (rorc_a == 8'd0); end
                        8'hf6: begin r_a <= rolc_a; r_f[0] <= r_a[7];
                                     r_f[1] <= (rolc_a == 8'd0); end
                        // PUSHS F / POPS F（S を使う）
                        8'h4f: begin
                            maddr <= r_s - 20'd1;
                            r_s   <= r_s - 20'd1;
                            acc   <= {16'd0, r_f};
                            blen  <= 2'd1;
                            state <= ST_MEM_WR;
                        end
                        8'h5f: begin
                            maddr   <= r_s;
                            r_s     <= r_s + 20'd1;
                            blen    <= 2'd1;
                            wb_kind <= WB_F;
                            state   <= ST_MEM_RD;
                        end
                        8'h97: r_f[0] <= 1'b1;   // SC
                        8'h9f: r_f[0] <= 1'b0;   // RC
                        // MV (n),(m) 1 / 2 / 3 バイト
                        8'hc8, 8'hc9, 8'hca: begin
                            ea    <= conv_imem(imm[7:0], 1'b0);
                            ea_b  <= conv_imem(imm[15:8], 1'b1);
                            iaddr <= conv_imem(imm[15:8], 1'b1);
                            blen  <= (opcode == 8'hc8) ? 2'd1 : (opcode == 8'hc9) ? 2'd2 : 2'd3;
                            phase <= P_MVSRC;
                            state <= ST_IMEM_RD;
                        end
                        // MV (n),imm8 / MV (n),imm16
                        8'hcc: begin
                            iaddr <= conv_imem(imm[7:0], 1'b0);
                            blen  <= 2'd1;
                            acc   <= {16'd0, imm[15:8]};
                            phase <= P_FIN;
                            state <= ST_IMEM_WR;
                        end
                        8'hcd: begin
                            iaddr <= conv_imem(imm[7:0], 1'b0);
                            blen  <= 2'd2;
                            acc   <= {8'd0, imm[23:8]};
                            phase <= P_FIN;
                            state <= ST_IMEM_WR;
                        end
                        8'hce, 8'hbf: ;   // 何もしない
                        // MV r,r'（番号 0 と 1 が BA と I を指す対応）
                        8'hfd: set_reg2(imm[6:4], get_r2(imm[2:0]));
                        // RESET : リセットベクタへ飛ぶ
                        8'hff: begin
                            maddr   <= 20'hffffd;
                            blen    <= 2'd3;
                            wb_kind <= WB_PC20;
                            phase   <= P_LOAD;
                            state   <= ST_MEM_RD;
                        end
                        // RETI : IMR → F → PC の順に 5 バイト取り出す
                        8'h01: begin
                            maddr <= r_s;
                            r_s   <= r_s + 20'd5;
                            blen  <= 2'd1;
                            phase <= P_RETI1;
                            state <= ST_MEM_RD;
                        end
                        // 外部メモリ 1 バイトと即値の演算
                        8'h62, 8'h66, 8'h6a, 8'h72, 8'h7a: begin
                            maddr <= imm[19:0];
                            blen  <= 2'd1;
                            phase <= P_XRMW;
                            state <= ST_MEM_RD;
                        end
                        // MV (n),[lmn] : 外部メモリから内部 RAM へ
                        8'hd0, 8'hd1, 8'hd2: begin
                            ea    <= conv_imem(imm[7:0], 1'b0);
                            maddr <= imm[27:8];
                            blen  <= (opcode == 8'hd0) ? 2'd1 : (opcode == 8'hd1) ? 2'd2 : 2'd3;
                            phase <= P_X2I;
                            state <= ST_MEM_RD;
                        end
                        // MV [lmn],(n) : 内部 RAM から外部メモリへ
                        8'hd8, 8'hd9, 8'hda: begin
                            mem_wr_mask <= 1'b0;   // Set_24（マスクしない）
                            iaddr <= conv_imem(imm[31:24], 1'b0);
                            maddr <= imm[19:0];
                            blen  <= (opcode == 8'hd8) ? 2'd1 : (opcode == 8'hd9) ? 2'd2 : 2'd3;
                            phase <= P_I2X;
                            state <= ST_IMEM_RD;
                        end
                        // MV (n),lmn : 3 バイト即値を内部 RAM へ（上位をマスクしない）
                        8'hdc: begin
                            iaddr <= conv_imem(imm[7:0], 1'b0);
                            blen  <= 2'd3;
                            acc   <= imm[31:8];
                            phase <= P_FIN;
                            state <= ST_IMEM_WR;
                        end
                        8'hdd: begin r_a <= r_b; r_b <= r_a; end   // EX A,B
                        8'hde: halt    <= 1'b1;                    // HALT
                        8'hdf: begin cpu_off <= 1'b1; imem_write(8'hfc, 8'd0); end   // OFF
                        // CMP (n),r : 1 バイト目がレジスタ番号、2 バイト目が内部 RAM
                        8'hd6, 8'hd7: begin
                            iaddr    <= conv_imem(imm[15:8], 1'b0);
                            blen     <= (opcode == 8'hd6) ? 2'd2 : 2'd3;
                            cmp_size <= (opcode == 8'hd6) ? 2'd1 : 2'd2;
                            phase    <= P_CMPD;
                            state    <= ST_IMEM_RD;
                        end
                        // EX (n),(m) 1 / 2 / 3 バイト
                        8'hc0, 8'hc1, 8'hc2: begin
                            ea    <= conv_imem(imm[7:0], 1'b0);
                            ea_b  <= conv_imem(imm[15:8], 1'b1);
                            iaddr <= conv_imem(imm[7:0], 1'b0);
                            blen  <= (opcode == 8'hc0) ? 2'd1 : (opcode == 8'hc1) ? 2'd2 : 2'd3;
                            phase <= P_EXD;
                            state <= ST_IMEM_RD;
                        end
                        // CMP (n),(m) 1 / 2 / 3 バイト
                        8'hb7, 8'hc6, 8'hc7: begin
                            ea    <= conv_imem(imm[7:0], 1'b0);
                            ea_b  <= conv_imem(imm[15:8], 1'b1);
                            iaddr <= conv_imem(imm[7:0], 1'b0);
                            blen  <= (opcode == 8'hb7) ? 2'd1 : (opcode == 8'hc6) ? 2'd2 : 2'd3;
                            cmp_size <= (opcode == 8'hb7) ? 2'd0 : (opcode == 8'hc6) ? 2'd1 : 2'd3;
                            phase <= P_CMPD;
                            state <= ST_IMEM_RD;
                        end
                        default: fault <= 1'b1;
                    endcase
                end
            end

            // --- 内部 RAM 読み出し --------------------------------------
            ST_IMEM_RD: begin
                case (bidx)
                    2'd0:    acc[7:0]   <= ra_q;
                    2'd1:    acc[15:8]  <= ra_q;
                    default: acc[23:16] <= ra_q;
                endcase
                bidx <= bidx + 2'd1;
                if (bidx + 2'd1 >= blen) begin
                    bidx <= 2'd0;
                    case (phase)
                    P_LOAD:  state <= ST_WB;                      // レジスタへ書き戻す
                    P_PTR:   state <= ST_PTR;                     // 読んだ 3 バイトが外部アドレス
                    P_I2X: begin                                  // 読んだ値を外部メモリへ
                        phase <= P_FIN;
                        state <= ST_MEM_WR;
                    end
                    P_MVSRC: begin                                // 読んだ元を宛先へ
                        iaddr <= ea;
                        phase <= P_FIN;
                        state <= ST_IMEM_WR;
                    end
                    P_EXD: begin                                  // 交換: 宛先を退避して元を読む
                        phase <= P_EXS;
                        state <= ST_COPY;
                    end
                    P_EXS: begin                                  // 交換: 元を宛先へ書く
                        iaddr <= ea;
                        phase <= P_EXW;
                        state <= ST_IMEM_WR;
                    end
                    P_CMPD: begin                                 // 比較: 第 1 を退避して第 2 を読む
                        phase <= P_CMPS;
                        state <= ST_COPY;
                    end
                    // P_CMPS: 最後のバイトを取り込んだ次のサイクルで比較する。
                    // 同じサイクルで計算すると、いま読んだバイトがまだ反映されない。
                    default: state <= ST_CMP;
                    endcase
                end
            end

            // --- 内部 RAM 書き込み --------------------------------------
            ST_IMEM_WR: begin
                case (bidx)
                    2'd0:    imem_write(iaddr, acc[7:0]);
                    2'd1:    imem_write(iaddr + 8'd1, acc[15:8]);
                    // Set_i20 は最上位をマスクし、Set_i24 はそのまま書く
                    default: imem_write(iaddr + 8'd2, imem_wr_mask ? {4'd0, acc[19:16]}
                                                                   : acc[23:16]);
                endcase
                bidx <= bidx + 2'd1;
                if (bidx + 2'd1 >= blen) begin
                    bidx <= 2'd0;
                    if (phase == P_EXW) begin
                        // 交換の後半。退避した値を第 2 オペランドへ書く。
                        // ここで実効アドレスを計算し直すのが重要。1 回目の書き込みが
                        // BP / PX / PY を書き換えていると、第 2 オペランドの
                        // アドレスが変わる（ゴールデンモデルも書き込み後に計算する）。
                        phase <= P_FIN;
                        state <= ST_EA2;
                    end else begin
                        state <= ST_DONE;
                    end
                end
            end

            // 直前の書き込みを反映した内部 RAM で実効アドレスを計算し直す
            // 直前の書き込みを反映した内部 RAM で第 2 オペランドのアドレスを取り直す
            ST_EA2: begin
                iaddr <= conv_imem(imm[15:8], 1'b1);
                acc   <= tmp;
                bidx  <= 2'd0;
                state <= ST_IMEM_WR;
            end

            // 外部メモリ 1 バイトと即値の演算。書き戻すものと戻さないものがある。
            ST_XRMW: begin
                bidx <= 2'd0;
                blen <= 2'd1;
                case (opcode)
                    8'h62: begin   // 比較
                        r_f[1] <= (xm_sub[7:0] == 8'd0);
                        r_f[0] <= xm_sub[8];
                        state  <= ST_DONE;
                    end
                    8'h66: begin   // TEST（書き戻さない）
                        r_f[1] <= (xm_and == 8'd0);
                        state  <= ST_DONE;
                    end
                    8'h6a: begin
                        acc    <= {16'd0, xm_xor};
                        r_f[1] <= (xm_xor == 8'd0);
                        state  <= ST_MEM_WR;
                    end
                    8'h72: begin
                        acc    <= {16'd0, xm_and};
                        r_f[1] <= (xm_and == 8'd0);
                        state  <= ST_MEM_WR;
                    end
                    default: begin   // 0x7a
                        acc    <= {16'd0, xm_or};
                        r_f[1] <= (xm_or == 8'd0);
                        state  <= ST_MEM_WR;
                    end
                endcase
            end

            // ポインタのある内部 RAM アドレスを決めて 3 バイト読む
            ST_PTR_RD: begin
                // ポインタの置き場所はオペランドの並びで変わる
                iaddr <= (is_x2i_ptr(opcode) || opcode == 8'hf3)
                         ? conv_imem(imm[23:16], 1'b1)
                         : conv_imem(imm[15:8], 1'b0);
                blen  <= 2'd3;
                bidx  <= 2'd0;
                acc   <= 24'd0;
                phase <= P_PTR;
                state <= ST_IMEM_RD;
            end

            // 読んだポインタに変位を足し引きして外部メモリへ向かう
            ST_PTR: begin
                case (imm[7:4])
                    4'h8:    maddr <= acc[19:0] + {12'd0, disp};
                    4'hc:    maddr <= acc[19:0] - {12'd0, disp};
                    default: maddr <= acc[19:0];
                endcase
                bidx <= 2'd0;
                blen <= (is_x2i_ptr(opcode) || is_i2x_ptr(opcode))
                        ? ((opcode[1:0] == 2'd0) ? 2'd1 : (opcode[1:0] == 2'd1) ? 2'd2 : 2'd3)
                        : imem_size(opcode);
                if (is_bxfer(opcode)) begin            // ブロック転送
                    bcd_d <= bx_to_imem(opcode) ? conv_imem(imm[15:8], 1'b0)
                                                : conv_imem(imm[23:16], 1'b1);
                    state <= ST_BX_RD;
                end else if (is_x2i_ptr(opcode)) begin  // 外部 → 内部 RAM
                    ea    <= conv_imem(imm[15:8], 1'b0);
                    imem_wr_mask <= 1'b0;
                    phase <= P_X2I;
                    state <= ST_MEM_RD;
                end else if (is_i2x_ptr(opcode)) begin // 内部 RAM → 外部
                    iaddr <= conv_imem(imm[23:16], 1'b1);
                    mem_wr_mask <= 1'b0;
                    phase <= P_I2X;
                    state <= ST_IMEM_RD;
                end else if (is_ptr_st(opcode)) begin
                    acc   <= store_src(opcode);
                    state <= ST_MEM_WR;
                end else begin
                    state <= ST_MEM_RD;
                end
            end

            // IR : 最後の 1 バイトを積んでから割込みベクタを読む
            ST_IRVEC: if (!mem_wstall) begin
                mem_addr  <= maddr;
                mem_wdata <= acc[7:0];
                mem_we    <= 1'b1;
                maddr     <= 20'hffffa;
                blen      <= 2'd3;
                bidx      <= 2'd0;
                wb_kind   <= WB_PC20;
                phase     <= P_LOAD;
                state     <= ST_MEM_RD;
            end

            // 比較。バイト数ぶんの借りがそのままキャリーになる。
            ST_CMP: begin
                case (cmp_size)
                    2'd0: begin r_f[1] <= (cmp_res[7:0]  == 8'd0);  r_f[0] <= cmp_res[8];  end
                    2'd1: begin r_f[1] <= (cmp_res[15:0] == 16'd0); r_f[0] <= cmp_res[16]; end
                    2'd2: begin r_f[1] <= (cmp_res[19:0] == 20'd0); r_f[0] <= cmp_res[20]; end
                    default: begin r_f[1] <= (cmp_res[23:0] == 24'd0); r_f[0] <= cmp_res[24]; end
                endcase
                state <= ST_DONE;
            end

            // 読み終えた値を退避し、第 2 オペランドの読み出しへ移る
            ST_COPY: begin
                acc   <= 24'd0;   // 次の読み出しで使わない桁に前の値を残さない
                iaddr <= ea_b;
                bidx  <= 2'd0;
                if (opcode == 8'hd6) begin
                    // CMP (n),r（16bit）。第 2 オペランドはレジスタの下位 16bit。
                    tmp   <= acc;
                    acc   <= {8'd0, cmp_reg[15:0]};
                    state <= ST_CMP;
                end else if (opcode == 8'hd7) begin
                    // CMP (n),r（20bit）。内部 RAM 側は 20bit に丸める。
                    tmp   <= {4'd0, acc[19:0]};
                    acc   <= {4'd0, cmp_reg};
                    state <= ST_CMP;
                end else begin
                    tmp   <= acc;
                    state <= ST_IMEM_RD;
                end
            end

            // --- BCD: 書き戻し先のバイトを読む --------------------------
            ST_BCD_RD1: begin
                acc[7:0] <= ra_q;
                state    <= bcd_mem_src ? ST_BCD_RD2 : ST_BCD_EX;
            end

            // --- BCD: 元のバイトを読む ----------------------------------
            ST_BCD_RD2: begin
                acc[15:8] <= ra_q;
                bcd_s     <= blk_down_f(opcode) ? (bcd_s - 8'd1) : (bcd_s + 8'd1);
                state     <= ST_BCD_EX;
            end

            // --- BCD: 1 バイト計算して書き戻し、残りがあれば繰り返す ----
            ST_BCD_EX: begin
                imem_write(bcd_d, blk_res);
                // BCD はアドレスの小さい方へ、2 進は大きい方へ進む
                bcd_d       <= blk_down_f(opcode) ? (bcd_d - 8'd1) : (bcd_d + 8'd1);
                bcd_or      <= bcd_or | blk_res;
                bcd_first   <= 1'b0;
                nib         <= nib_out;
                // ニブルシフトはキャリーを触らない
                if (!is_nib(opcode)) r_f[0] <= blk_carry;

                // I を 1 減らしてから続きがあるか見る（0 なら 65535 回まわる）
                {r_ih, r_il} <= {r_ih, r_il} - 16'd1;
                if ({r_ih, r_il} - 16'd1 == 16'd0) begin
                    // 全バイトの OR が 0 かどうかで Z を決める
                    r_f[1] <= ((bcd_or | blk_res) == 8'd0);
                    state  <= ST_DONE;
                end else begin
                    budget <= budget + (bcd_mem_src ? 32'd2 : 32'd1);
                    state  <= ST_BCD_RD1;
                end
            end

            // --- 内外ブロック転送: 1 バイト読む -------------------------
            ST_BX_RD: begin
                if (bx_to_imem(opcode)) begin
                    mem_addr <= bx_addr;
                    mem_re   <= 1'b1;
                    if (mem_re && mem_ready) begin
                        acc[7:0] <= mem_rdata;
                        mem_re   <= 1'b0;
                        state    <= ST_BX_WR;
                    end
                end else begin
                    acc[7:0] <= ra_q;
                    state    <= ST_BX_WR;
                end
            end

            // --- 内外ブロック転送: 1 バイト書いて次へ進む ---------------
            ST_BX_WR: if (bx_to_imem(opcode) || !mem_wstall) begin
                if (bx_to_imem(opcode)) begin
                    imem_write(bcd_d, acc[7:0]);
                end else begin
                    mem_addr  <= bx_addr;
                    mem_wdata <= acc[7:0];
                    mem_we    <= 1'b1;
                end
                bcd_d <= bx_down ? (bcd_d - 8'd1) : (bcd_d + 8'd1);
                maddr <= bx_next;

                {r_ih, r_il} <= {r_ih, r_il} - 16'd1;
                if ({r_ih, r_il} - 16'd1 == 16'd0) begin
                    // 0xe3 / 0xeb は進めたあとの外部アドレスをレジスタへ戻す
                    if (opcode == 8'he3 || opcode == 8'heb) set_reg(imm[2:0], bx_next);
                    state <= ST_DONE;
                end else begin
                    budget <= budget + 32'd2;
                    state  <= ST_BX_RD;
                end
            end

            // --- ブロック転送: 元を読む（交換なら宛先も退避） ------------
            ST_MVL_RD: begin
                acc[7:0] <= ra_q;
                tmp[7:0] <= rb_q;
                state    <= ST_MVL_WR;
            end

            // --- ブロック転送: 書いて次へ進む ---------------------------
            ST_MVL_WR: begin
                imem_write(bcd_d, acc[7:0]);
                if (opcode == 8'hc3) imem_write2(bcd_s, tmp[7:0]);  // 交換
                // 0xcf だけ降順
                bcd_d <= (opcode == 8'hcf) ? (bcd_d - 8'd1) : (bcd_d + 8'd1);
                bcd_s <= (opcode == 8'hcf) ? (bcd_s - 8'd1) : (bcd_s + 8'd1);

                {r_ih, r_il} <= {r_ih, r_il} - 16'd1;
                if ({r_ih, r_il} - 16'd1 == 16'd0) begin
                    state <= ST_DONE;
                end else begin
                    budget <= budget + ((opcode == 8'hc3) ? 32'd3 : 32'd2);
                    state  <= ST_MVL_RD;
                end
            end

            // --- 演算のために内部 RAM を読む ----------------------------
            ST_RMW_RD: begin
                if (bidx == 2'd0) begin
                    acc[7:0] <= ra_q;
                    if (rmw_src(opcode) == SRC_MEM) bidx <= 2'd1;
                    else                            state <= ST_RMW_EX;
                end else begin
                    acc[15:8] <= ra_q;
                    state     <= ST_RMW_EX;
                end
            end

            // --- 演算してフラグを決め、A か内部 RAM へ書き戻す ----------
            ST_RMW_EX: begin
                bidx  <= 2'd0;
                blen  <= 2'd1;
                phase <= P_LOAD;
                iaddr <= ea;
                phase <= P_FIN;
                imem_wr_mask <= 1'b0;
                state <= (rmw_dest(opcode) == DST_MEM) ? ST_IMEM_WR : ST_DONE;

                case (opcode)
                    // 加減算はキャリーと Z の両方を更新する
                    8'h41, 8'h43: begin
                        acc <= {16'd0, rmw_add[7:0]};
                        r_f[1] <= (rmw_add[7:0] == 8'd0); r_f[0] <= rmw_add[8];
                    end
                    8'h42: begin
                        r_a <= rmw_add[7:0];
                        r_f[1] <= (rmw_add[7:0] == 8'd0); r_f[0] <= rmw_add[8];
                    end
                    8'h49, 8'h4b: begin
                        acc <= {16'd0, rmw_sub_ma[7:0]};
                        r_f[1] <= (rmw_sub_ma[7:0] == 8'd0); r_f[0] <= rmw_sub_ma[8];
                    end
                    8'h4a: begin
                        r_a <= rmw_sub_am[7:0];
                        r_f[1] <= (rmw_sub_am[7:0] == 8'd0); r_f[0] <= rmw_sub_am[8];
                    end
                    // 0x47 だけはフラグを変えない
                    8'h47: acc <= {16'd0, rmw_add[7:0]};
                    // 論理演算は Z だけ。キャリーは変化しない
                    8'h71, 8'h73, 8'h76: begin
                        acc <= {16'd0, rmw_and};
                        r_f[1] <= (rmw_and == 8'd0);
                    end
                    8'h77: begin
                        r_a <= rmw_and;
                        r_f[1] <= (rmw_and == 8'd0);
                    end
                    8'h79, 8'h7b, 8'h7e: begin
                        acc <= {16'd0, rmw_or};
                        r_f[1] <= (rmw_or == 8'd0);
                    end
                    8'h7f: begin
                        r_a <= rmw_or;
                        r_f[1] <= (rmw_or == 8'd0);
                    end
                    // XOR 系は Z だけ
                    8'h69, 8'h6b, 8'h6e: begin
                        acc <= {16'd0, rmw_xor};
                        r_f[1] <= (rmw_xor == 8'd0);
                    end
                    8'h6f: begin
                        r_a <= rmw_xor;
                        r_f[1] <= (rmw_xor == 8'd0);
                    end
                    // 比較。結果は捨ててフラグだけ残す
                    8'h61, 8'h63: begin
                        r_f[1] <= (rmw_sub_ma[7:0] == 8'd0);
                        r_f[0] <= rmw_sub_ma[8];
                    end
                    8'h65: r_f[1] <= (rmw_and == 8'd0);
                    8'h67: r_f[1] <= (rmw_and == 8'd0);
                    // ADC / SBC（内部 RAM 絡み）
                    8'h51, 8'h53: begin
                        acc <= {16'd0, rmw_adc[7:0]};
                        r_f[1] <= (rmw_adc[7:0] == 8'd0); r_f[0] <= rmw_adc[8];
                    end
                    8'h52: begin
                        r_a <= rmw_adc[7:0];
                        r_f[1] <= (rmw_adc[7:0] == 8'd0); r_f[0] <= rmw_adc[8];
                    end
                    8'h59, 8'h5b: begin
                        acc <= {16'd0, rmw_sbc_ma[7:0]};
                        r_f[1] <= (rmw_sbc_ma[7:0] == 8'd0); r_f[0] <= rmw_sbc_ma[8];
                    end
                    8'h5a: begin
                        r_a <= rmw_sbc_am[7:0];
                        r_f[1] <= (rmw_sbc_am[7:0] == 8'd0); r_f[0] <= rmw_sbc_am[8];
                    end
                    // 0x57 はフラグを変えない ADD (n),A
                    8'h57: acc <= {16'd0, rmw_add[7:0]};
                    // キャリー経由のローテート（内部 RAM）
                    8'hf5: begin
                        acc <= {16'd0, rorc_m};
                        r_f[0] <= rmw_a[0];
                        r_f[1] <= (rorc_m == 8'd0);
                    end
                    8'hf7: begin
                        acc <= {16'd0, rolc_m};
                        r_f[0] <= rmw_a[7];
                        r_f[1] <= (rolc_m == 8'd0);
                    end
                    // ROR / ROL (n)
                    8'he5: begin
                        acc <= {16'd0, ror_m};
                        r_f[0] <= rmw_a[0];
                        r_f[1] <= (ror_m == 8'd0);
                    end
                    8'he7: begin
                        acc <= {16'd0, rol_m};
                        r_f[0] <= rmw_a[7];
                        r_f[1] <= (rol_m == 8'd0);
                    end
                    // INC (n) は Z だけ
                    8'h6d: begin
                        acc <= {16'd0, rmw_inc[7:0]};
                        r_f[1] <= (rmw_inc[7:0] == 8'd0);
                    end
                    // DEC (n) は Z だけ
                    default: begin
                        acc <= {16'd0, rmw_dec[7:0]};
                        r_f[1] <= (rmw_dec[7:0] == 8'd0);
                    end
                endcase
            end

            // --- 変位バイト d8 を取り込む（アドレッシング 8 / C） --------
            ST_DISP: begin
                mem_addr <= {r_ps, r_pc};
                mem_re   <= 1'b1;
                if (mem_re && mem_ready) begin
                    disp   <= mem_rdata;
                    r_pc   <= r_pc + 16'd1;
                    mem_re <= 1'b0;
                    state  <= is_ptr(opcode) ? ST_PTR_RD : ST_IND;
                end
            end

            // --- レジスタ間接の実効アドレスを決め、必要ならレジスタを更新 ---
            ST_IND: begin
                case (imm[7:4])
                    4'h2: maddr <= get_r(imm[2:0]);                                  // ポスト増
                    4'h3: maddr <= get_r(imm[2:0]) - {18'd0, blen};                  // プリ減
                    4'h8: maddr <= get_r(imm[2:0]) + {12'd0, disp};                  // +d8
                    4'hc: maddr <= get_r(imm[2:0]) - {12'd0, disp};                  // -d8
                    default: maddr <= get_r(imm[2:0]);
                endcase

                // ポスト増 / プリ減はレジスタを書き換える。
                // Set_r の規則どおり、幅はレジスタごとに違う（IL への書き戻しは
                // I の上位バイトを 0 にする）。
                if (imm[7:4] == 4'h2 || imm[7:4] == 4'h3) begin
                    set_reg(imm[2:0], (imm[7:4] == 4'h2)
                            ? (get_r(imm[2:0]) + {18'd0, blen})
                            : (get_r(imm[2:0]) - {18'd0, blen}));
                end

                bidx <= 2'd0;
                if (is_bxfer(opcode)) begin            // ブロック転送
                    bcd_d <= conv_imem(imm[15:8], 1'b0);
                    state <= ST_BX_RD;
                end else if (is_x2i_ind(opcode)) begin // 外部 → 内部 RAM
                    ea    <= conv_imem(imm[15:8], 1'b0);
                    imem_wr_mask <= 1'b0;              // Set_i24（マスクしない）
                    phase <= P_X2I;
                    state <= ST_MEM_RD;
                end else if (is_i2x_ind(opcode)) begin // 内部 RAM → 外部
                    iaddr <= conv_imem(imm[15:8], 1'b0);
                    mem_wr_mask <= 1'b0;               // Set_24（マスクしない）
                    phase <= P_I2X;
                    state <= ST_IMEM_RD;
                end else begin
                    state <= is_ld_ind(opcode) ? ST_MEM_RD : ST_MEM_WR;
                end
            end

            // --- 外部メモリ読み出し（複数バイト） -----------------------
            ST_MEM_RD: begin
                mem_addr <= maddr + {18'd0, bidx};
                mem_re   <= 1'b1;
                if (mem_re && mem_ready) begin
                    case (bidx)
                        2'd0:    acc[7:0]   <= mem_rdata;
                        2'd1:    acc[15:8]  <= mem_rdata;
                        default: acc[23:16] <= mem_rdata;
                    endcase
                    bidx     <= bidx + 2'd1;
                    mem_addr <= maddr + {18'd0, bidx} + 20'd1;
                    if (bidx + 2'd1 >= blen) begin
                        bidx   <= 2'd0;
                        mem_re <= 1'b0;
                        case (phase)
                            P_XRMW: state <= ST_XRMW;
                            P_RETI1: begin             // 読んだ 1 バイトは IMR
                                // acc への取り込みは次のサイクルなので、
                                // ここでは読み出し線から直接取る
                                imem_write(8'hfb, mem_rdata);
                                maddr <= maddr + 20'd1;
                                blen  <= 2'd1;
                                phase <= P_RETI2;
                                state <= ST_MEM_RD;
                            end
                            P_RETI2: begin             // 次の 1 バイトは F、その先が PC
                                r_f     <= mem_rdata;
                                maddr   <= maddr + 20'd1;
                                blen    <= 2'd3;
                                wb_kind <= WB_PC20;
                                phase   <= P_LOAD;
                                state   <= ST_MEM_RD;
                            end
                            P_X2I: begin          // 読んだ値を内部 RAM へ
                                iaddr <= ea;
                                phase <= P_FIN;
                                state <= ST_IMEM_WR;
                            end
                            default: state <= ST_WB;
                        endcase
                    end
                end
            end

            // --- 外部メモリ書き込み（複数バイト） -----------------------
            ST_MEM_WR: if (!mem_wstall) begin
                mem_addr <= maddr + {18'd0, bidx};
                mem_we   <= 1'b1;
                case (bidx)
                    2'd0:    mem_wdata <= acc[7:0];
                    2'd1:    mem_wdata <= acc[15:8];
                    // Set_20 は上位をマスクし、Set_24 はそのまま書く
                    default: mem_wdata <= mem_wr_mask ? {4'd0, acc[19:16]} : acc[23:16];
                endcase
                bidx <= bidx + 2'd1;
                if (bidx + 2'd1 >= blen) begin
                    bidx <= 2'd0;
                    if (phase == P_IR1) begin          // IR: 次は F を積む
                        maddr <= maddr - 20'd1;
                        acc   <= {16'd0, r_f};
                        blen  <= 2'd1;
                        phase <= P_IR2;
                        state <= ST_MEM_WR;
                    end else if (phase == P_IR2) begin // IR: 次は IMR を積んでベクタへ
                        maddr <= maddr - 20'd1;
                        // ハードウェア割込みのときは bit7 を落とす前の値を積む
                        acc   <= {16'd0, irq_taken ? irq_mask : imem[8'hfb]};
                        blen  <= 2'd1;
                        phase <= P_FIN;
                        state <= ST_IRVEC;
                    end else begin
                        state <= ST_DONE;
                    end
                end
            end

            // --- ロードの書き戻し。内部 RAM からも外部メモリからも通る ---
            ST_WB: begin
                case (wb_kind)
                WB_PC16: r_pc <= acc[15:0];
                WB_F:    r_f  <= acc[7:0];
                WB_PC20: {r_ps, r_pc} <= acc[19:0];
                WB_POP: case (opcode[2:0])
                    3'd0: r_a <= acc[7:0];
                    3'd1: begin r_il <= acc[7:0];  r_ih <= 8'd0; end
                    3'd2: begin r_a  <= acc[7:0];  r_b  <= acc[15:8]; end
                    3'd3: begin r_il <= acc[7:0];  r_ih <= acc[15:8]; end
                    3'd4: r_x <= acc[19:0];
                    3'd5: r_y <= acc[19:0];
                    3'd6: r_f <= acc[7:0];
                    default: imem_write(8'hfb, acc[7:0]);   // POP IMR
                endcase
                default: case (opcode[2:0])
                    3'd0: r_a <= acc[7:0];
                    3'd1: begin r_il <= acc[7:0];  r_ih <= 8'd0; end
                    3'd2: begin r_a  <= acc[7:0];  r_b  <= acc[15:8]; end
                    3'd3: begin r_il <= acc[7:0];  r_ih <= acc[15:8]; end
                    3'd4: r_x <= acc[19:0];
                    3'd5: r_y <= acc[19:0];
                    3'd6: r_u <= acc[19:0];
                    default: r_s <= acc[19:0];
                endcase
                endcase
                state <= ST_DONE;
            end

            ST_DONE: begin
                mem_re <= 1'b0;
                if (elapsed + {31'd0, state_tick} >= budget) begin
                    // 命令が終わったところで割込みを見る。位置も手順も
                    // 参照実装（Machine::step）に合わせてある。
                    //   ISR に何か立っていれば HALT から戻る
                    //   IMR bit7 が許可で、マスクに合う要因があれば受け付ける
                    if (!cpu_off && io_isr != 8'd0) halt <= 1'b0;
                    if (!cpu_off && !irq_taken && irq_hit) begin
                        // 戻り先・F・IMR を積んでベクタへ飛ぶ。
                        // 積み方は IR 命令と同じで、積む番地も同じ並び。
                        // 違いは「戻り先が P そのもの」と「IMR bit7 を落とす」。
                        irq_taken <= 1'b1;
                        irq_mask  <= imem[8'hfb];
                        imem_write(8'hfb, imem[8'hfb] & 8'h7f);
                        maddr <= r_s - 20'd3;
                        r_s   <= r_s - 20'd5;
                        acc   <= {4'd0, r_ps, r_pc};
                        blen  <= 2'd3;
                        bidx  <= 2'd0;
                        phase <= P_IR1;
                        state <= ST_MEM_WR;
                    end else begin
                        // 受付は 1 命令につき 1 回まで（連続して入らない）
                        irq_taken    <= 1'b0;
                        instr_done   <= 1'b1;
                        instr_cycles <= budget;
                        elapsed      <= 32'd0;
                        pre1         <= 2'd1;
                        pre2         <= 2'd1;
                        state        <= ST_FETCH;
                    end
                end
            end

            default: state <= ST_FETCH;
            endcase

            // ---- 内部 RAM へ実際に書くのはここだけ ------------------------
            // 同じ番地に 2 つ来たら後ろ（B）が勝つ。書いた値が周辺の持ち物
            // なら、外へも知らせる。
            if (iw_en) begin
                imem[iw_a] <= iw_d;
                if (io_owned(iw_a)) begin
                    io_we    <= 1'b1;
                    io_addr  <= iw_a;
                    io_wdata <= iw_d;
                end
            end
            if (jw_en) begin
                imem[jw_a] <= jw_d;
                if (io_owned(jw_a)) begin
                    io_we    <= 1'b1;
                    io_addr  <= jw_a;
                    io_wdata <= jw_d;
                end
            end
        end
    end
endmodule
