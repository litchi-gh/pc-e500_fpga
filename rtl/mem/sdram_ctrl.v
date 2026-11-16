// Tang Nano 20K に同梱の SDRAM（32bit 幅・11bit 行・8bit 列・4 バンク・8MB）。
//
// ROM を置くだけなので、要求は 1 ワードずつの読み書きで足りる。
// 自動プリチャージ付きで ACTIVE → READ/WRITE と進める。
//
// 32bit 幅なので 1 回の読み出しで 4 バイト取れる。直前の 1 ワードを覚えておくと
// 命令フェッチの 4 回に 3 回はメモリに行かずに済む（連続したアドレスを読むため）。
module sdram_ctrl #(
    parameter CLK_HZ   = 81_000_000,
    parameter CAS      = 3,     // モードレジスタに設定する CAS レイテンシ
    parameter T_RP     = 2,     // プリチャージ → ACTIVE
    parameter T_RCD    = 2,     // ACTIVE → 読み書き
    parameter T_RC     = 6,     // リフレッシュ / ACTIVE の間隔
    parameter T_MRD    = 2,
    parameter T_REFI   = 630    // リフレッシュの間隔（7.8us 相当）
) (
    input  wire        clk,
    input  wire        rst_n,

    // 要求側。req を立てたまま ack を待つ。
    input  wire [22:0] addr,      // バイトアドレス
    input  wire        req,
    input  wire        we,
    input  wire [7:0]  din,
    output reg  [7:0]  dout,
    output reg         ack,
    output wire        init_done,

    // SDRAM
    output wire        sdram_cke,
    output reg         sdram_cs_n,
    output reg         sdram_ras_n,
    output reg         sdram_cas_n,
    output reg         sdram_we_n,
    output reg  [10:0] sdram_addr,
    output reg  [1:0]  sdram_ba,
    output reg  [3:0]  sdram_dqm,
    input  wire [31:0] sdram_dq_in,
    output reg  [31:0] sdram_dq_out,
    output reg         sdram_dq_oe
);
    assign sdram_cke = 1'b1;

    // 起動時の待ち（200us 相当）
    localparam INIT_WAIT = CLK_HZ / 5000;

    localparam S_WAIT = 4'd0, S_PRE = 4'd1, S_REF = 4'd2, S_MRS = 4'd3,
               S_IDLE = 4'd4, S_ACT = 4'd5, S_RW = 4'd6, S_CAS = 4'd7,
               S_WRDONE = 4'd8, S_REFRESH = 4'd9;

    reg [3:0]  state;
    reg [15:0] delay;
    reg [3:0]  ref_init;
    reg [15:0] ref_cnt;
    reg        ref_due;
    reg        done;
    assign init_done = done;

    reg [22:0] cur_addr;
    reg        cur_we;
    reg [7:0]  cur_din;
    reg        armed;

    wire [20:0] word = cur_addr[22:2];
    wire [1:0]  bank = word[20:19];
    wire [10:0] row  = word[18:8];
    wire [7:0]  col  = word[7:0];
    wire [1:0]  bsel = cur_addr[1:0];

    // 直前に読んだ 1 ワードを覚えておく
    reg [31:0] cache_data;
    reg [20:0] cache_word;
    reg        cache_valid;
    wire       cache_hit = cache_valid && (cache_word == word) && !cur_we;

    // モードレジスタ: バースト長 1、順次、CAS レイテンシ、書き込みは単発
    localparam [2:0]  CAS_BITS = CAS;      // モードレジスタに入れる値
    localparam [15:0] CAS_WAIT = CAS;      // 読み出しの待ちサイクル
    wire [10:0] mode_word = {1'b0, 1'b1, 2'b00, CAS_BITS, 1'b0, 3'b000};

    // コマンド（CS/RAS/CAS/WE の組合せ）
    localparam [3:0] C_NOP = 4'b0111, C_ACT = 4'b0011, C_READ = 4'b0101,
                     C_WRITE = 4'b0100, C_PRE = 4'b0010, C_REF = 4'b0001,
                     C_MRS = 4'b0000;
    reg [3:0] cmd;
    always @(*) begin
        sdram_cs_n  = cmd[3];
        sdram_ras_n = cmd[2];
        sdram_cas_n = cmd[1];
        sdram_we_n  = cmd[0];
    end

    always @(posedge clk) begin
        if (!rst_n) begin
            state       <= S_WAIT;
            delay       <= INIT_WAIT[15:0];
            ref_init    <= 4'd8;
            ref_cnt     <= 16'd0;
            ref_due     <= 1'b0;
            done        <= 1'b0;
            ack         <= 1'b0;
            armed       <= 1'b1;
            cmd         <= C_NOP;
            sdram_dq_oe <= 1'b0;
            sdram_dqm   <= 4'hf;
            sdram_addr  <= 11'd0;
            sdram_ba    <= 2'd0;
            cache_valid <= 1'b0;
            dout        <= 8'd0;
        end else begin
            ack         <= 1'b0;
            cmd         <= C_NOP;
            sdram_dq_oe <= 1'b0;
            sdram_dqm   <= 4'h0;

            if (ref_cnt >= T_REFI[15:0]) begin
                ref_cnt <= 16'd0;
                ref_due <= 1'b1;
            end else begin
                ref_cnt <= ref_cnt + 16'd1;
            end

            if (delay != 16'd0) delay <= delay - 16'd1;

            // req が下がっていれば、どの状態にいても次の要求を受け付けられる
            // ようにしておく。S_IDLE にいるときだけ再武装していると、
            // ack の直後がリフレッシュ中だった場合に取りこぼして止まる。
            if (!req) armed <= 1'b1;

            case (state)
            // ---- 起動手順 --------------------------------------------------
            S_WAIT: if (delay == 16'd0) begin
                sdram_addr <= 11'd1 << 10;     // 全バンクをプリチャージ
                cmd   <= C_PRE;
                delay <= T_RP[15:0];
                state <= S_PRE;
            end
            S_PRE: if (delay == 16'd0) begin
                cmd   <= C_REF;
                delay <= T_RC[15:0];
                state <= S_REF;
            end
            S_REF: if (delay == 16'd0) begin
                if (ref_init != 4'd0) begin
                    ref_init <= ref_init - 4'd1;
                    cmd      <= C_REF;
                    delay    <= T_RC[15:0];
                end else begin
                    sdram_addr <= mode_word;
                    sdram_ba   <= 2'd0;
                    cmd        <= C_MRS;
                    delay      <= T_MRD[15:0];
                    state      <= S_MRS;
                end
            end
            S_MRS: if (delay == 16'd0) begin
                done  <= 1'b1;
                state <= S_IDLE;
            end

            // ---- 通常動作 --------------------------------------------------
            S_IDLE: begin
                if (ref_due) begin
                    cmd     <= C_REF;
                    ref_due <= 1'b0;
                    delay   <= T_RC[15:0];
                    state   <= S_REFRESH;
                end else if (req && armed) begin
                    cur_addr <= addr;
                    cur_we   <= we;
                    cur_din  <= din;
                    state    <= S_ACT;
                end
            end

            S_REFRESH: if (delay == 16'd0) state <= S_IDLE;

            S_ACT: begin
                if (cache_hit) begin
                    // 直前に読んだワードと同じなら、メモリに行かずに返す
                    case (bsel)
                        2'd0: dout <= cache_data[7:0];
                        2'd1: dout <= cache_data[15:8];
                        2'd2: dout <= cache_data[23:16];
                        default: dout <= cache_data[31:24];
                    endcase
                    ack   <= 1'b1;
                    armed <= 1'b0;
                    state <= S_IDLE;
                end else begin
                    sdram_addr <= row;
                    sdram_ba   <= bank;
                    cmd        <= C_ACT;
                    delay      <= T_RCD[15:0];
                    state      <= S_RW;
                end
            end

            S_RW: if (delay == 16'd0) begin
                // 自動プリチャージは A10。並び順を間違えると効かない。
                sdram_addr <= {1'b1, 2'b00, col};
                sdram_ba   <= bank;
                if (cur_we) begin
                    cmd          <= C_WRITE;
                    sdram_dq_out <= {cur_din, cur_din, cur_din, cur_din};
                    sdram_dq_oe  <= 1'b1;
                    sdram_dqm    <= ~(4'd1 << bsel);   // 書くバイトだけ開ける
                    cache_valid  <= 1'b0;
                    delay        <= T_RP[15:0];
                    state        <= S_WRDONE;
                end else begin
                    cmd <= C_READ;
                    // コマンド自体が 1 拍遅れて出るので、その分を足して待つ
                    delay <= CAS_WAIT + 16'd1;
                    state <= S_CAS;
                end
            end

            S_CAS: if (delay == 16'd0) begin
                cache_data  <= sdram_dq_in;
                cache_word  <= word;
                cache_valid <= 1'b1;
                case (bsel)
                    2'd0: dout <= sdram_dq_in[7:0];
                    2'd1: dout <= sdram_dq_in[15:8];
                    2'd2: dout <= sdram_dq_in[23:16];
                    default: dout <= sdram_dq_in[31:24];
                endcase
                ack   <= 1'b1;
                armed <= 1'b0;
                state <= S_IDLE;
            end

            S_WRDONE: if (delay == 16'd0) begin
                ack   <= 1'b1;
                armed <= 1'b0;
                state <= S_IDLE;
            end

            default: state <= S_IDLE;
            endcase
        end
    end
endmodule
