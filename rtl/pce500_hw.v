// 実機の最上位。クロックを作り、IO バッファを付け、中身（pce500_core）と
// OLED を繋ぐだけ。論理は core 側に置いてシミュレーションでも
// 同じものを動かす（sim/hw）。
//
//   27MHz ── PLL(sys) → 24MHz       : CPU・SD・SDRAM・OLED
//                     → 24MHz 180度 : SDRAM の CLK ピン
//
// 表示は OLED（SSD1322）のみ。USB キーボードと COM: は RP2040 が受け持つ（docs/SERIAL.md）。
//
// SDRAM は SIP（パッケージ内蔵）で、ポート名を O_sdram_* / IO_sdram_dq に
// しておけば配置は EDA が決める。制約ファイルに書くことはない。
module pce500_hw (
    input  wire        clk,            // 27MHz
    input  wire        rst_btn,        // S1（押すと H）

    // SDRAM（SIP。名前が決まっているので変えない）
    output wire        O_sdram_clk,
    output wire        O_sdram_cke,
    output wire        O_sdram_cs_n,
    output wire        O_sdram_cas_n,
    output wire        O_sdram_ras_n,
    output wire        O_sdram_wen_n,
    output wire [10:0] O_sdram_addr,
    output wire [1:0]  O_sdram_ba,
    output wire [3:0]  O_sdram_dqm,
    inout  wire [31:0] IO_sdram_dq,

    // microSD（SPI モードで使う。CS は DAT3）
    output wire        sd_clk,
    output wire        sd_cmd,         // MOSI
    input  wire        sd_dat0,        // MISO
    output wire        sd_dat1,        // 使わないので H に固定
    output wire        sd_dat2,        // 同じ
    output wire        sd_dat3,        // CS（負論理）

    // PC のターミナルからのキー入力（基板の BL616 が USB シリアルになる）
    input  wire        uart_rx,
    // 周辺用 RISC-V のログ
    output wire        uart_tx,

    // RP2040 とのつなぎ（UART 1Mbps）。USB キーボードと、ポケコンの COM:（PC の USB シリアル）
    input  wire        link_rx,        // RP2040 の TX から
    output wire        link_tx,        // RP2040 の RX へ

    // OLED（SSD1322 256x64、4 線 SPI）
    output wire        oled_sclk,
    output wire        oled_sdin,
    output wire        oled_dc,
    output wire        oled_cs_n,
    output wire        oled_res_n,

    // ブザー（圧電素子を 2 本で逆相に駆動。各ピン ─ 100Ω ─ 素子）
    output wire        beep_p,
    output wire        beep_n,

    output wire [5:0]  led_n,          // 負論理

    // 本物のキーボード（docs/KEYBOARD.md）。74HC595 x 2 で KO0〜KO11、KI0〜KI7 は直結。
    // ON は行列の KO11 x KI1 に置く（専用ピンは使わない）
    output wire        kbd_ser,        // 1 個目の 595 の SER
    output wire        kbd_clk,        // 595 の SRCLK と 165 の CLK
    output wire        kbd_lat,        // 595 の RCLK と 165 の SH/LD
    input  wire        kbd_qh          // 165 の QH（内部プルダウン）
);
    // ---- クロック ----------------------------------------------------------
    wire sys_clk, sdram_clk, sys_lock;
    gowin_pll_sys u_pll_sys (
        .clkin(clk), .clkout(sys_clk), .clkout_shift(sdram_clk),
        .clkout_div2(), .lock(sys_lock));

    wire pll_lock = sys_lock;

    // ---- リセット ----------------------------------------------------------
    // PLL が安定してから解く。
    reg [7:0] srst_cnt;
    wire      sys_rst_n = srst_cnt[7] & ~rst_btn;
    always @(posedge sys_clk) begin
        if (!pll_lock) srst_cnt <= 8'd0;
        else if (!srst_cnt[7]) srst_cnt <= srst_cnt + 8'd1;
    end

    // ---- SDRAM の双方向バス ------------------------------------------------
    wire [31:0] dq_in, dq_out;
    wire        dq_oe;

    assign O_sdram_clk = sdram_clk;

`ifdef VERILATOR
    assign IO_sdram_dq = dq_oe ? dq_out : 32'bz;
    assign dq_in       = IO_sdram_dq;
`else
    genvar gi;
    generate for (gi = 0; gi < 32; gi = gi + 1) begin : g_dq
        IOBUF u_io (.O(dq_in[gi]), .IO(IO_sdram_dq[gi]),
                    .I(dq_out[gi]), .OEN(~dq_oe));
    end endgenerate
`endif

    // ---- 中身 --------------------------------------------------------------
    wire [7:0] lcd_x;
    wire [4:0] lcd_y;
    wire       dot;
    wire       sd_init_done, mem_init_done, load_done, bad_header, sd_error, fault;
    wire [3:0] serial_debug;
    wire [23:0] lcd_symbols;
    wire        fw_uart_tx;

    wire [7:0] oled_contrast;          // OLED の明るさ（pce500_core が決める）
    wire       ovl_en, ovl_px;         // メンテナンスメニューの重ね表示
    wire [7:0] ovl_x;
    wire [5:0] ovl_y;
    pce500_core u_core (
        .clk(sys_clk), .rst_n(sys_rst_n),
        .sdram_cke(O_sdram_cke), .sdram_cs_n(O_sdram_cs_n),
        .sdram_ras_n(O_sdram_ras_n), .sdram_cas_n(O_sdram_cas_n),
        .sdram_we_n(O_sdram_wen_n), .sdram_addr(O_sdram_addr),
        .sdram_ba(O_sdram_ba), .sdram_dqm(O_sdram_dqm),
        .sdram_dq_in(dq_in), .sdram_dq_out(dq_out), .sdram_dq_oe(dq_oe),
        .sd_clk(sd_clk), .sd_mosi(sd_cmd), .sd_miso(sd_dat0), .sd_cs_n(sd_dat3),
        .uart_rx(uart_rx), .fw_uart_tx(fw_uart_tx), .link_rx(link_rx), .link_tx(link_tx),
        .kbd_ser(kbd_ser), .kbd_clk(kbd_clk), .kbd_lat(kbd_lat), .kbd_qh(kbd_qh),
        .pclk(sys_clk), .px_x(lcd_x), .px_y(lcd_y), .px_out(dot),
        .sd_init_done(sd_init_done), .mem_init_done(mem_init_done),
        .load_done(load_done), .bad_header(bad_header), .sd_error(sd_error),
        .fault(fault), .cfg_ram64(), .cfg_rom_ext(), .serial_debug(serial_debug), .lcd_symbols(lcd_symbols),
        .beep_p(beep_p), .beep_n(beep_n), .beep_xout(),
        .oled_contrast(oled_contrast), .ovl_en(ovl_en), .ovl_x(ovl_x), .ovl_y(ovl_y), .ovl_px(ovl_px));

    assign sd_dat1 = 1'b1;
    assign sd_dat2 = 1'b1;

    assign uart_tx = fw_uart_tx;

    // ---- OLED --------------------------------------------------------------
    // 表示 RAM の読み出し口は OLED だけが使う。CPU と同じクロックで動かす。
    wire [3:0] oled_st;
    wire       oled_ready, oled_slow;
    ssd1322_drv #(.CLK_HZ(24_000_000), .WITH_INDICATORS(1)) u_oled (
        .clk(sys_clk), .rst_n(sys_rst_n),
        .px_x(lcd_x), .px_y(lcd_y), .px_grant(1'b1), .px_in(dot),
        .symbols(lcd_symbols), .contrast(oled_contrast),
        .ovl_en(ovl_en), .ovl_x(ovl_x), .ovl_y(ovl_y), .ovl_px(ovl_px),
        .oled_sclk(oled_sclk), .oled_sdin(oled_sdin), .oled_dc(oled_dc),
        .oled_cs_n(oled_cs_n), .oled_res_n(oled_res_n), .ready(oled_ready),
        .dbg_st(oled_st), .dbg_slow(oled_slow));

    // ---- LED ---------------------------------------------------------------
    reg [24:0] beat;
    always @(posedge sys_clk) beat <= beat + 25'd1;

    // 入力不応答の切り分け。短いイベントも 200ms 点灯させて目で追えるようにする。
    // LED1: heartbeat, 2: UART受信, 3: キー押下, 4: 選択列でキー検出,
    // LED5: CPU fault / SD失敗 / FIFO overflow, 6: ROMロード完了。
    // RP2040 とのつなぎの切り分け（docs/SERIAL.md「状態の見方」）。RP2040 は 50ms ごとに状態を送るので、
    // つながっていれば LED3 と LED4 は点きっぱなしになる。
    //   LED3: 31 番（link_rx）が L になった（RP2040 が何か送っている）
    //   LED4: 31 番から 1 バイト正しく受けた（1Mbps・8N1 が合っている）
    reg  [2:0] lrx_s;
    always @(posedge sys_clk) lrx_s <= {lrx_s[1:0], link_rx};
    wire [7:0] lrx_byte;
    wire       lrx_valid;
    uart_rx #(.CLK_HZ(24_000_000), .BAUD(1_000_000)) u_link_probe (
        .clk(sys_clk), .rst_n(sys_rst_n), .rx(link_rx), .dout(lrx_byte), .dout_valid(lrx_valid));

    reg [22:0] rx_lit, key_lit, scan_lit;
    always @(posedge sys_clk) begin
        if (!sys_rst_n) begin
            rx_lit <= 0; key_lit <= 0; scan_lit <= 0;
        end else begin
            if (serial_debug[2]) rx_lit <= 23'd4_800_000;
            else if (rx_lit != 0) rx_lit <= rx_lit - 1'b1;
            if (serial_debug[1] || !lrx_s[2]) key_lit <= 23'd4_800_000;
            else if (key_lit != 0) key_lit <= key_lit - 1'b1;
            if (serial_debug[0] || lrx_valid) scan_lit <= 23'd4_800_000;
            else if (scan_lit != 0) scan_lit <= scan_lit - 1'b1;
        end
    end
    assign led_n = ~{beat[23], (rx_lit != 0), (key_lit != 0), (scan_lit != 0),
                     (fault | bad_header | sd_error | serial_debug[3]), load_done};
endmodule
