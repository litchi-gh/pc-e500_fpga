// CPU・メモリバス・LCD をまとめた本体。
//
// ROM は外から供給する。検証ではテストベンチが直接返し、
// 実機では SDRAM コントローラが返す。どちらでも同じ配線で動く。
//
// 周辺（キーボード・タイマ・シリアル）は外（pce500_core）で繋ぐので、
// 内部 RAM の I/O 番地は外へ出したままにしてある。
`default_nettype none
module pce500_soc #(
    // 1: 内蔵 RAM を外（SDRAM）に置く。0: BSRAM（検証の既定）
    parameter RAM_EXT = 0,
    // 1: CPU はリセット後にリセットベクタから始める（実機）。0: 検証で P を外から入れる
    parameter RESET_TO_VECTOR = 0
) (
    input  wire        clk,
    input  wire        rst_n,

    // 機種の違い（PC-E650 は内蔵 RAM 64KB・拡張 ROM あり）
    input  wire        cfg_ram64,
    input  wire        cfg_rom_ext,
    input  wire [2:0]  cfg_ram_sz,     // RAM_EXT のみ（membus）
    input  wire [2:0]  cfg_card_sz,

    // CPU のステート供給（1 のサイクルだけステートが進む）
    input  wire        state_tick,

    // OFF 状態の解除（ON/BRK キー）
    input  wire        off_wake,

    // ROM
    output wire [19:0] rom_addr,
    output wire        rom_re,
    input  wire [7:0]  rom_rdata,
    input  wire        rom_ready,

    // 内蔵 RAM（RAM_EXT = 1 のとき使う）
    output wire [19:0] ram_addr,
    output wire        ram_re,
    output wire        ram_we,
    output wire [7:0]  ram_wdata,
    input  wire [7:0]  ram_rdata,
    input  wire        ram_ready,
    input  wire        ram_wstall,

    // 表示側（画素クロックで読む）
    input  wire        pclk,
    input  wire [7:0]  px_x,
    input  wire [4:0]  px_y,
    output wire        px_out,

    // 内部 RAM の I/O 番地
    input  wire [7:0]  io_ki,
    input  wire [7:0]  io_eil,
    input  wire [7:0]  io_eih,
    input  wire [7:0]  io_usr,
    input  wire [7:0]  io_rxd,
    input  wire [7:0]  io_isr,
    input  wire [7:0]  io_ssr,
    output wire [7:0]  io_kol,
    output wire [7:0]  io_koh,
    output wire [7:0]  io_ucr,
    output wire [7:0]  io_imr,
    output wire [7:0]  io_scr,
    output wire [7:0]  io_eol,
    output wire [7:0]  io_eoh,
    output wire        io_we,
    output wire [7:0]  io_addr,
    output wire [7:0]  io_wdata,

    // 状態
    output wire        instr_done,
    output wire [31:0] instr_cycles,
    output wire        fault,
    output wire        halt,
    output wire        cpu_off,
    output wire [23:0] lcd_symbols
);
    wire [19:0] mem_addr;
    wire        mem_re, mem_we;
    wire [7:0]  mem_wdata, mem_rdata;
    wire        mem_ready;
    wire        cpu_wstall;     // 外の RAM の書き込み FIFO が一杯（membus から）

    sc62015_cpu #(.RESET_TO_VECTOR(RESET_TO_VECTOR)) u_cpu (
        .clk(clk), .rst_n(rst_n), .state_tick(state_tick), .off_wake(off_wake),
        .mem_addr(mem_addr), .mem_re(mem_re), .mem_we(mem_we),
        .mem_wdata(mem_wdata), .mem_rdata(mem_rdata), .mem_ready(mem_ready), .mem_wstall(cpu_wstall),
        .instr_done(instr_done), .instr_cycles(instr_cycles),
        .fault(fault), .halt(halt), .cpu_off(cpu_off),
        .io_ki(io_ki), .io_eil(io_eil), .io_eih(io_eih),
        .io_usr(io_usr), .io_rxd(io_rxd), .io_isr(io_isr), .io_ssr(io_ssr),
        .io_kol(io_kol), .io_koh(io_koh), .io_ucr(io_ucr), .io_imr(io_imr), .io_scr(io_scr), .io_eol(io_eol), .io_eoh(io_eoh),
        .io_we(io_we), .io_addr(io_addr), .io_wdata(io_wdata));

    wire       lcd_sel, lcd_re, lcd_we, lcd_ready;
    wire [3:0] lcd_cmd;
    wire [7:0] lcd_wdata, lcd_rdata;

    membus #(.RAM_EXT(RAM_EXT)) u_bus (
        .clk(clk), .rst_n(rst_n),
        .cpu_addr(mem_addr), .cpu_re(mem_re), .cpu_we(mem_we),
        .cpu_wdata(mem_wdata), .cpu_rdata(mem_rdata), .cpu_ready(mem_ready),
        .cfg_ram64(cfg_ram64), .cfg_rom_ext(cfg_rom_ext),
        .cfg_ram_sz(cfg_ram_sz), .cfg_card_sz(cfg_card_sz),
        .rom_addr(rom_addr), .rom_re(rom_re),
        .rom_rdata(rom_rdata), .rom_ready(rom_ready),
        .ram_addr(ram_addr), .ram_re(ram_re), .ram_we(ram_we), .ram_wdata(ram_wdata),
        .ram_rdata(ram_rdata), .ram_ready(ram_ready), .ram_wstall(ram_wstall),
        .cpu_wstall(cpu_wstall),
        .lcd_sel(lcd_sel), .lcd_cmd(lcd_cmd), .lcd_re(lcd_re), .lcd_we(lcd_we),
        .lcd_wdata(lcd_wdata), .lcd_rdata(lcd_rdata), .lcd_ready(lcd_ready));

    lcd_top u_lcd (
        .clk(clk), .pclk(pclk), .rst_n(rst_n),
        .sel(lcd_sel), .cmd(lcd_cmd), .re(lcd_re), .we(lcd_we), .wdata(lcd_wdata),
        .rdata(lcd_rdata), .ready(lcd_ready),
        .px_x(px_x), .px_y(px_y), .px_out(px_out), .symbols(lcd_symbols));
endmodule
`default_nettype wire
