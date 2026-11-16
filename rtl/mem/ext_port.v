// CPU の外部メモリ（ROM と内蔵 RAM）を SDRAM コントローラにつなぐ。
//
// SDRAM 上の置き場所
//   ROM      : CPU のアドレスそのまま（C0000-FFFFF、PC-E650 は 20000-3FFFF も）
//   内蔵 RAM : 折り返した後の CPU の番地（membus が作る。32KB なら B8000-BFFFF）
//   RAM カード: 同じく 40000-
//
// 書き込み
//   CPU は書き込みを 1 拍で出して待たない。ここで 512 件の FIFO（BSRAM）に
//   溜め、空いている拍に SDRAM へ流す。FIFO が一杯に近づいたら wstall を
//   立てて CPU に書き込みを待たせる（ブロック転送は最大 65535 バイト続く）。
//
// 読み出し
//   ROM は FIFO と関係ないので、すぐ読みに行く（書き込みより優先）。
//   RAM は FIFO が空になってから読む。書いた直後の値を読むことがあるため。
//
// SDRAM コントローラは「ack を返したら req が下がるのを見てから次を受ける」
// 作りなので、1 回ごとに req を下げて 1 拍空ける。
module ext_port (
    input  wire        clk,
    input  wire        rst_n,

    // ROM の読み出し（CPU のアドレス）
    input  wire        rom_re,
    input  wire [19:0] rom_addr,
    output reg  [7:0]  rom_rdata,
    output reg         rom_ready,

    // 内蔵 RAM と RAM カード（折り返した後の番地）
    input  wire        ram_re,
    input  wire        ram_we,
    input  wire [19:0] ram_addr,
    input  wire [7:0]  ram_wdata,
    output reg  [7:0]  ram_rdata,
    output reg         ram_ready,
    output wire        ram_wstall,
    output wire        idle,          // 要求も溜めた書き込みも無い（SDRAM を貸してよい）

    // SDRAM コントローラ
    output reg  [22:0] mem_addr,
    output reg         mem_req,
    output reg         mem_we,
    output reg  [7:0]  mem_din,
    input  wire [7:0]  mem_dout,
    input  wire        mem_ack
);
    // ---- 書き込み FIFO（{番地 20bit, データ 8bit}）---------------------------
    reg [27:0] fifo [0:511];
    reg [8:0]  wp, rp;
    reg [9:0]  count;
    reg [27:0] head;                  // rp の中身（1 拍遅れて出る）
    wire       pop;

    always @(posedge clk) begin
        if (ram_we) fifo[wp] <= {ram_addr, ram_wdata};
        head <= fifo[rp];
    end

    always @(posedge clk) begin
        if (!rst_n) begin
            wp <= 9'd0; count <= 10'd0;
        end else begin
            if (ram_we) wp <= wp + 9'd1;
            count <= count + (ram_we ? 10'd1 : 10'd0) - (pop ? 10'd1 : 10'd0);
        end
    end
    // 残り 8 件で止める（止めた拍に出かかっている書き込みを受けられるように）
    assign ram_wstall = (count >= 10'd504);

    // ---- SDRAM への要求 -----------------------------------------------------
    localparam S_IDLE = 3'd0, S_FETCH = 3'd1, S_READ = 3'd2, S_WRITE = 3'd3, S_GAP = 3'd4;
    reg [2:0] st;
    reg       rd_ram;                 // いま読んでいるのが RAM か

    assign pop = (st == S_WRITE) && mem_ack;
    assign idle = (st == S_IDLE) && (count == 10'd0) && !mem_req;

    always @(posedge clk) begin
        if (!rst_n) begin
            st <= S_IDLE; rp <= 9'd0; rd_ram <= 1'b0;
            mem_req <= 1'b0; mem_we <= 1'b0; mem_addr <= 23'd0; mem_din <= 8'd0;
            rom_rdata <= 8'hff; rom_ready <= 1'b0;
            ram_rdata <= 8'hff; ram_ready <= 1'b0;
        end else begin
            rom_ready <= 1'b0;
            ram_ready <= 1'b0;
            case (st)
            S_IDLE:
                if (rom_re) begin
                    mem_addr <= {3'b000, rom_addr}; mem_we <= 1'b0; mem_req <= 1'b1;
                    rd_ram <= 1'b0; st <= S_READ;
                end else if (ram_re && count == 10'd0 && !ram_we) begin
                    mem_addr <= {3'b000, ram_addr}; mem_we <= 1'b0; mem_req <= 1'b1;
                    rd_ram <= 1'b1; st <= S_READ;
                end else if (count != 10'd0) begin
                    st <= S_FETCH;            // head が rp の中身になるのを待つ
                end
            S_FETCH: begin
                mem_addr <= {3'b000, head[27:8]};
                mem_din  <= head[7:0];
                mem_we   <= 1'b1;
                mem_req  <= 1'b1;
                st       <= S_WRITE;
            end
            S_READ: if (mem_ack) begin
                if (rd_ram) begin ram_rdata <= mem_dout; ram_ready <= 1'b1; end
                else        begin rom_rdata <= mem_dout; rom_ready <= 1'b1; end
                mem_req <= 1'b0;
                st      <= S_GAP;
            end
            S_WRITE: if (mem_ack) begin
                mem_req <= 1'b0;
                mem_we  <= 1'b0;
                rp      <= rp + 9'd1;
                st      <= S_GAP;
            end
            default: st <= S_IDLE;
            endcase
        end
    end
endmodule
