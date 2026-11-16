// 外部メモリ空間のアドレス振り分け。
//
//   (addr & 0x6000) == 0x2000 かつ 0x10000 未満 : LCD コントローラ
//   0x40000-0x7FFFF : RAM カード（未装着なら読みは FF、書きは無視）
//   0x80000-0xBFFFF : 内蔵 RAM を折り返して割り当て
//                     PC-E500 は 32KB、PC-E650 は 64KB（RAM_EXT = 1 なら 8-256KB）
//   0xC0000-0xFFFFF : ROM（外から供給する。実機では SDRAM、検証では直接）
//   0x20000-0x3FFFF : PC-E650 のみ。拡張ぶんの ROM 128KB
//   それ以外        : 読みは FF、書きは無視
//
// ROM のアドレスは CPU のアドレスそのままを渡す。SDRAM 側にメモリマップと
// 同じ配置で置いておけば、機種による違いは配置の仕方だけで済む。
//
// 内蔵 RAM は既定では BSRAM（iram）に置き、読み出しが 1 サイクル遅れる。
// RAM_EXT = 1 のときは外（SDRAM、ext_port）に出し、読み出しは ram_ready を待つ。
// 書き込みは外の FIFO が受け、一杯のときは ram_wstall で CPU を待たせる。
// 外に出すときは内蔵 RAM の容量と RAM カードを選べる（cfg_ram_sz・cfg_card_sz）。
// ram_addr は折り返した後の番地で、SDRAM 上もこの番地に置く:
//   内蔵 RAM : (C0000 - 容量) + (addr & (容量 - 1))   例: 32KB なら B8000-BFFFF
//   カード   : 40000 + (addr & (容量 - 1))
// ROM 側は待たされることがあるので ready を見る。
module membus #(
    parameter RAM_EXT = 0
) (
    input  wire        clk,
    input  wire        rst_n,

    // CPU 側
    input  wire [19:0] cpu_addr,
    input  wire        cpu_re,
    input  wire        cpu_we,
    input  wire [7:0]  cpu_wdata,
    output reg  [7:0]  cpu_rdata,
    output wire        cpu_ready,

    // 機種の違い
    input  wire        cfg_ram64,     // 内蔵 RAM が 64KB（PC-E650）
    input  wire        cfg_rom_ext,   // 拡張 ROM あり（PC-E650）
    input  wire [2:0]  cfg_ram_sz,    // RAM_EXT のみ: 内蔵 RAM 0..5 = 8,16,32,64,128,256KB
    input  wire [2:0]  cfg_card_sz,   // RAM_EXT のみ: カード 0 = 無し、1..6 = 8..256KB

    // ROM 側
    output wire [19:0] rom_addr,
    output wire        rom_re,
    input  wire [7:0]  rom_rdata,
    input  wire        rom_ready,

    // 内蔵 RAM を外に置くとき（RAM_EXT = 1）
    output wire [19:0] ram_addr,
    output wire        ram_re,
    output wire        ram_we,
    output wire [7:0]  ram_wdata,
    input  wire [7:0]  ram_rdata,
    input  wire        ram_ready,
    input  wire        ram_wstall,
    output wire        cpu_wstall,

    // LCD 側
    output wire        lcd_sel,
    output wire [3:0]  lcd_cmd,
    output wire        lcd_re,
    output wire        lcd_we,
    output wire [7:0]  lcd_wdata,
    input  wire [7:0]  lcd_rdata,
    input  wire        lcd_ready
);
    wire access = cpu_re | cpu_we;

    wire is_lcd = (cpu_addr < 20'h10000) && ((cpu_addr & 20'h6000) == 20'h2000);
    wire is_rom = (cpu_addr >= 20'hc0000) ||
                  (cfg_rom_ext && (cpu_addr >= 20'h20000) && (cpu_addr < 20'h40000));
    wire is_iram = (cpu_addr >= 20'h80000) && (cpu_addr < 20'hc0000);
    wire is_card = (RAM_EXT != 0) && (cfg_card_sz != 3'd0) &&
                   (cpu_addr >= 20'h40000) && (cpu_addr < 20'h80000);
    wire is_ram  = is_iram || is_card;

    // ---- LCD --------------------------------------------------------------
    assign lcd_sel   = access && is_lcd;
    assign lcd_cmd   = cpu_addr[3:0];
    assign lcd_re    = cpu_re && is_lcd;
    assign lcd_we    = cpu_we && is_lcd;
    assign lcd_wdata = cpu_wdata;

    // ---- ROM --------------------------------------------------------------
    assign rom_addr = cpu_addr;
    assign rom_re   = cpu_re && is_rom;

    // ---- 内蔵 RAM ---------------------------------------------------------
    // 折り返しの幅が機種で変わる。32KB なら下位 15bit、64KB なら 16bit。
    wire [15:0] iram_addr = cfg_ram64 ? cpu_addr[15:0] : {1'b0, cpu_addr[14:0]};
    // 外に出すときは容量から折り返しを決める
    wire [19:0] int_size  = 20'h02000 << cfg_ram_sz;
    wire [19:0] int_mask  = int_size - 20'd1;
    wire [19:0] card_mask = (20'h01000 << cfg_card_sz) - 20'd1;
    // 先頭は C0000 - 容量（C0000 & ~mask ではない。それだと C0000 になり ROM を壊す）
    assign ram_addr  = is_card ? (20'h40000 | (cpu_addr & card_mask))
                               : ((20'hc0000 - int_size) | (cpu_addr & int_mask));
    assign ram_wdata = cpu_wdata;
    wire [7:0]  ram_dout;
    wire        ram_rd_ok;

    generate if (RAM_EXT) begin : g_ext
        assign ram_re     = cpu_re && is_ram;
        assign ram_we     = cpu_we && is_ram;
        assign ram_dout   = ram_rdata;
        assign ram_rd_ok  = ram_ready;
        assign cpu_wstall = ram_wstall;
    end else begin : g_bsram
        assign ram_re     = 1'b0;
        assign ram_we     = 1'b0;
        assign cpu_wstall = 1'b0;
        iram u_iram (
            .clk(clk), .addr(iram_addr), .we(cpu_we && is_ram),
            .din(cpu_wdata), .dout(ram_dout));

        // 内蔵 RAM の読み出しは 1 サイクル待つ
        reg rd_phase;
        always @(posedge clk) begin
            if (!rst_n) rd_phase <= 1'b0;
            else        rd_phase <= cpu_re && is_ram && !rd_phase;
        end
        assign ram_rd_ok = rd_phase;
    end endgenerate

    assign cpu_ready = !access             ? 1'b1 :
                       is_lcd              ? lcd_ready :
                       (is_rom && cpu_re)  ? rom_ready :
                       (is_ram && cpu_re)  ? ram_rd_ok : 1'b1;

    always @(*) begin
        if (is_lcd)      cpu_rdata = lcd_rdata;
        else if (is_rom) cpu_rdata = rom_rdata;
        else if (is_ram) cpu_rdata = ram_dout;
        else             cpu_rdata = 8'hff;   // 未配置は FF
    end
endmodule
