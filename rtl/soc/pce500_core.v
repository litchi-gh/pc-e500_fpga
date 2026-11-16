// 実機の中身。クロック生成と IO バッファ（PLL・IOBUF）を
// 除いた全部をここに入れる。こうすると同じものをシミュレーションで動かせる。
//
// 起動の流れ（周辺用 RISC-V のファームウェア fw/ が行う）
//   1. SDRAM の初期化を待ち、microSD を初期化して FAT をマウントする
//   2. ROM ファイル（PC-E500.ROM / PC-E650.ROM）で機種を決める
//   3. ROM をメモリマップと同じ位置へ書く
//   4. 書き終わったら SC62015 のリセットを解く
//
// SDRAM は読み込みが終わるまで RISC-V が使い、終わったら SC62015 の ROM 読み出しに
// 切り替える。SC62015 はそれまでリセットのままなので取り合いにはならない。
`default_nettype none
module pce500_core #(
    // CPU のテンポ。実機は 2.304MHz を 3 クロックで 1 ステート = 768kHz。
    // 分数分周（アキュムレータ方式）なので、kHz 単位の比で与える。
    // 検証で速く回したいときは TICK_INC = TICK_MOD にする（毎サイクル進む）。
    parameter TICK_INC  = 768,
    parameter TICK_MOD  = 24000,
    parameter CLK_HZ    = 24_000_000,
    parameter T_REFI    = 187,       // 7.8us 相当
    // 周辺用 RISC-V のプログラム（fw/ で作る。<名前>_b0.hex 〜 _b3.hex）
    parameter FW_HEX     = "fw_ram",
    // メインタイマ（実機は 2Hz）。検証で自動電源断を早めるときだけ変える
    parameter TIMER_MAIN_HZ = 2
) (
    input  wire        clk,
    input  wire        rst_n,

    // SDRAM（双方向バスは外で IOBUF にする）
    output wire        sdram_cke,
    output wire        sdram_cs_n,
    output wire        sdram_ras_n,
    output wire        sdram_cas_n,
    output wire        sdram_we_n,
    output wire [10:0] sdram_addr,
    output wire [1:0]  sdram_ba,
    output wire [3:0]  sdram_dqm,
    input  wire [31:0] sdram_dq_in,
    output wire [31:0] sdram_dq_out,
    output wire        sdram_dq_oe,

    // microSD（SPI モード）
    output wire        sd_clk,
    output wire        sd_mosi,
    input  wire        sd_miso,
    output wire        sd_cs_n,

    // キー入力。シリアル（PC のターミナル）・USB キーボード・本物のキーの 3 系統。
    // どれも 12 列 × 8 行の押し下げとして受ける（OR される）。
    input  wire        uart_rx,
    output wire        fw_uart_tx,     // 周辺用 RISC-V のログ
    // RP2040 とのつなぎ（rtl/io/rp_link.v）。USB キーボードと、ポケコンの COM:（PC の USB シリアル）
    input  wire        link_rx,
    output wire        link_tx,
    // 本物のキー（74HC595 x 2 で KO、74HC165 で KI。rtl/kbd/kbd_scan.v）
    output wire        kbd_ser,
    output wire        kbd_clk,
    output wire        kbd_lat,
    input  wire        kbd_qh,

    // 表示側（画素クロックで読む）
    input  wire        pclk,
    input  wire [7:0]  px_x,
    input  wire [4:0]  px_y,
    output wire        px_out,

    // 様子
    output wire        sd_init_done,
    output wire        mem_init_done,
    output wire        load_done,
    output wire        bad_header,
    output wire        sd_error,
    output wire        fault,
    output wire        cfg_ram64,
    output wire        cfg_rom_ext,
    output wire [3:0]  serial_debug, // {overflow, UART受信, キー押下, 選択列で検出}
    output wire [23:0] lcd_symbols,

    // ブザー（圧電素子を 2 本で逆相に駆動）。beep_xout は検証用の XOUT そのもの
    output wire        beep_p,
    output wire        beep_n,
    output wire        beep_xout,
    // OLED: 明るさ（コントラスト）と、メンテナンスメニューの重ね表示
    output wire [7:0]  oled_contrast,
    output wire        ovl_en,
    input  wire [7:0]  ovl_x,
    input  wire [5:0]  ovl_y,
    output wire        ovl_px
);
    // ---- SDRAM コントローラ ------------------------------------------------
    wire [22:0] mem_addr;
    wire        mem_req, mem_we;
    wire [7:0]  mem_din, mem_dout;
    wire        mem_ack;

    sdram_ctrl #(.CLK_HZ(CLK_HZ), .T_REFI(T_REFI)) u_sdram (
        .clk(clk), .rst_n(rst_n),
        .addr(mem_addr), .req(mem_req), .we(mem_we), .din(mem_din),
        .dout(mem_dout), .ack(mem_ack), .init_done(mem_init_done),
        .sdram_cke(sdram_cke), .sdram_cs_n(sdram_cs_n),
        .sdram_ras_n(sdram_ras_n), .sdram_cas_n(sdram_cas_n),
        .sdram_we_n(sdram_we_n), .sdram_addr(sdram_addr),
        .sdram_ba(sdram_ba), .sdram_dqm(sdram_dqm),
        .sdram_dq_in(sdram_dq_in), .sdram_dq_out(sdram_dq_out),
        .sdram_dq_oe(sdram_dq_oe));

    // ---- 周辺用の RISC-V（ROM の読み込みと CE-140F）--------------------------
    wire [7:0] io_scr, io_eol, io_eoh;
    wire       cpu_off;
    wire       ce_ack;            // CE-140F → PC の ACK（EIL bit7）
    wire [3:0] ce_lines;          // CE-140F → PC のデータ（EIH bit7-4）
    // microSD（FAT）から ROM ファイルを読んで SDRAM に置き、終わったら
    // load_done を立てて SC62015 を走らせる。
    wire [22:0] ld_addr;
    wire        ld_req, ld_we;
    wire [7:0]  ld_din;

    // 走り出した後も、周辺用 RISC-V が SDRAM を借りられる（内蔵 RAM の保存）。
    // SC62015 側の口（ext_port）に要求も溜めた書き込みも無いときだけ貸す。
    // 貸している間、SC62015 の読み出しは ready を待ち、書き込みは FIFO に溜まる。
    wire fw_bus_req, ext_idle;
    wire [2:0] cfg_ram_sz, cfg_card_sz;
    wire rp_req;                 // SC62015 側の口の要求（下の ext_port）
    reg  fw_grant;
    always @(posedge clk) begin
        if (!rst_n || !load_done || !fw_bus_req) fw_grant <= 1'b0;
        else if (ext_idle && !rp_req)            fw_grant <= 1'b1;
    end
    wire sel_fw = !load_done || fw_grant;

    // fw_soc とキー・メニューの間の線。使う場所より前に宣言しておく
    // （Gowin は宣言より前に出てきた線を 1 ビットの線として扱い、あとの宣言を無視する）
    wire        ovl_we;
    wire [10:0] ovl_waddr;
    wire [7:0]  ovl_wdata;
    wire        ui_menu;
    wire        bright_set;
    wire [3:0]  bright_val;
    wire        ser_menu_req;
    wire        menu_req;
    wire        bright_up, bright_dn;
    reg  [3:0]  bright;
    wire        speed_set;
    wire [1:0]  speed_val;
    reg  [1:0]  cpu_speed;
    wire        keyboard_jp;
    wire [7:0]  uart_byte;
    wire        uart_valid;
    wire [95:0] kbd_keys;
    wire [95:0] hid_keys;          // USB キーボード（RP2040 から。下の hid_to_matrix）
    wire        kb_report;         // RP2040 からキーボードの報告が届いた（1 サイクル）
    localparam  K_MAINT = 90;      // 本物のキーボードのメニューボタン（KO11 x KI2）

    fw_soc #(.CLK_HZ(CLK_HZ), .MEM_HEX(FW_HEX)) u_fw (
        .clk(clk), .rst_n(rst_n),
        .sd_clk(sd_clk), .sd_mosi(sd_mosi), .sd_miso(sd_miso), .sd_cs_n(sd_cs_n),
        .mem_addr(ld_addr), .mem_req(ld_req), .mem_we(ld_we), .mem_din(ld_din),
        .mem_dout(mem_dout), .mem_ack(mem_ack & sel_fw), .mem_init_done(mem_init_done),
        .bus_req(fw_bus_req), .bus_grant(fw_grant), .cpu_off(cpu_off),
        .run(load_done), .cfg_ram64(cfg_ram64), .cfg_rom_ext(cfg_rom_ext),
        .cfg_ram_sz(cfg_ram_sz), .cfg_card_sz(cfg_card_sz),
        .ep_eol(io_eol), .ep_eoh(io_eoh), .ep_xout(beep_xout),
        .ep_ack(ce_ack), .ep_lines(ce_lines),
        .rom_bad(bad_header), .sd_error(sd_error), .sd_ready(sd_init_done),
        .uart_tx(fw_uart_tx),
        .ovl_we(ovl_we), .ovl_waddr(ovl_waddr), .ovl_wdata(ovl_wdata),
        .ui_menu(ui_menu), .bright_set(bright_set), .bright_val(bright_val), .bright_cur(bright),
        .speed_set(speed_set), .speed_val(speed_val), .speed_cur(cpu_speed),
        .keyboard_jp(keyboard_jp),
        .menu_req(menu_req), .rx_valid(uart_valid & ui_menu), .rx_byte(uart_byte),
        .keys_in(hid_keys | kbd_keys));

    // ---- メンテナンスメニュー（fw/menu.c）----------------------------------
    // メニュー中は OLED を重ね表示にし、キーを ROM に渡さず、シリアルをファームウェアへ回す。
    // 開く合図: シリアルの F10、本物のキーボードのメニューボタン（KO11 x KI2 = キー 90。ROM には渡さない）
    reg         maint_prev;
    always @(posedge clk) maint_prev <= kbd_keys[K_MAINT] | hid_keys[K_MAINT];
    assign      menu_req = ser_menu_req | ((kbd_keys[K_MAINT] | hid_keys[K_MAINT]) & ~maint_prev);

    oled_overlay u_ovl (
        .clk(clk), .we(ovl_we), .waddr(ovl_waddr), .wdata(ovl_wdata),
        .x(ovl_x), .y(ovl_y), .px(ovl_px));
    assign ovl_en = ui_menu;

    // OLED の明るさ。16 段階で、コントラストは {段階, F}（0x0F-0xFF）。
    // シリアルの PageUp / PageDown と、ファームウェア（メニュー・CONFIG.TXT の BRIGHT=）が変える
    always @(posedge clk) begin
        if (!rst_n)                              bright <= 4'd7;
        else if (bright_set)                     bright <= bright_val;
        else if (bright_up && bright != 4'd15)   bright <= bright + 4'd1;
        else if (bright_dn && bright != 4'd0)    bright <= bright - 4'd1;
    end
    assign oled_contrast = {bright, 4'hF};

    // CPU の速度倍率（ファームウェアが決める。CE-140F の転送中は x1 に戻す）
    always @(posedge clk) begin
        if (!rst_n)         cpu_speed <= 2'd0;
        else if (speed_set) cpu_speed <= speed_val;
    end

    // ---- CPU の外部メモリ（ROM と内蔵 RAM）---------------------------------
    // 内蔵 RAM と RAM カードも SDRAM（CPU と同じ番地）に置く。BSRAM を周辺用 RISC-V に回すため。
    wire [19:0] rom_addr;
    wire        rom_re;
    wire [7:0]  rom_rdata;
    wire        rom_ready;
    wire [19:0] ram_addr;
    wire        ram_re, ram_we, ram_ready, ram_wstall;
    wire [7:0]  ram_wdata, ram_rdata;
    wire [22:0] rp_addr;
    wire        rp_we;
    wire [7:0]  rp_din;

    ext_port u_ext (
        .clk(clk), .rst_n(rst_n & load_done),
        .rom_re(rom_re), .rom_addr(rom_addr), .rom_rdata(rom_rdata), .rom_ready(rom_ready),
        .ram_re(ram_re), .ram_we(ram_we), .ram_addr(ram_addr), .ram_wdata(ram_wdata),
        .ram_rdata(ram_rdata), .ram_ready(ram_ready), .ram_wstall(ram_wstall), .idle(ext_idle),
        .mem_addr(rp_addr), .mem_req(rp_req), .mem_we(rp_we), .mem_din(rp_din),
        .mem_dout(mem_dout), .mem_ack(mem_ack & ~sel_fw));

    assign mem_addr = sel_fw ? ld_addr : rp_addr;
    assign mem_req  = sel_fw ? ld_req  : rp_req;
    assign mem_we   = sel_fw ? ld_we   : rp_we;
    assign mem_din  = sel_fw ? ld_din  : rp_din;

    // ---- CPU のテンポ ------------------------------------------------------
    // 速度倍率（メンテナンスメニュー・CONFIG.TXT の SPEED=）: 0 = x1、1 = x2、2 = x4（3 も x4）。
    // 増分を可変にすると、合成が「刻みは 2 拍続かない」ことを使えなくなり CPU 側の論理が
    // 約 900 LUT 増えた。そこで決まった増分の刻みを 3 つ作り、どれを使うかを選ぶ。
    // タイマ（時計・自動電源断）は実時間のまま。BEEP は刻みで音を作るので速くすると高く短くなる
    localparam [23:0] INC = TICK_INC[23:0];
    localparam [23:0] MOD = TICK_MOD[23:0];
    localparam [23:0] INC2 = (TICK_INC * 2 > TICK_MOD) ? MOD : INC * 24'd2;
    localparam [23:0] INC4 = (TICK_INC * 4 > TICK_MOD) ? MOD : INC * 24'd4;
    reg [23:0] acc1, acc2, acc4;
    reg        tick1, tick2, tick4;
    always @(posedge clk) begin
        if (!rst_n) begin
            acc1 <= 24'd0; acc2 <= 24'd0; acc4 <= 24'd0;
            tick1 <= 1'b0; tick2 <= 1'b0; tick4 <= 1'b0;
        end else begin
            if (acc1 + INC >= MOD)  begin acc1 <= acc1 + INC - MOD;  tick1 <= 1'b1; end
            else                    begin acc1 <= acc1 + INC;        tick1 <= 1'b0; end
            if (acc2 + INC2 >= MOD) begin acc2 <= acc2 + INC2 - MOD; tick2 <= 1'b1; end
            else                    begin acc2 <= acc2 + INC2;       tick2 <= 1'b0; end
            if (acc4 + INC4 >= MOD) begin acc4 <= acc4 + INC4 - MOD; tick4 <= 1'b1; end
            else                    begin acc4 <= acc4 + INC4;       tick4 <= 1'b0; end
        end
    end
    reg  state_tick;           // 選んだ刻みをレジスタで受けてから CPU へ（1 拍遅れるだけ）
    always @(posedge clk) state_tick <= rst_n & (cpu_speed[1] ? tick4 : cpu_speed[0] ? tick2 : tick1);

    // ---- キー ---------------------------------------------------------------
    // CPU が出すストローブ（KOL/KOH）で選ばれた列の押し下げを KI に返す。
    wire [7:0]  io_kol, io_koh;
    wire [7:0]  io_ki;
    wire        key_hit, break_key;
    wire [95:0] ser_keys;
    wire        reset_button;      // 本体の RESET ボタン（シリアルの Ctrl-R / F12）

    // SC62015 とその周り（タイマ・ブザー・I/O 番地）のリセット。RESET ボタンでもかかる。
    // SDRAM の口（ext_port）は止めない。溜まっている RAM への書き込みを捨てないため。
    wire        run_n = rst_n & load_done & ~reset_button;

    uart_rx #(.CLK_HZ(CLK_HZ)) u_uart (
        .clk(clk), .rst_n(rst_n), .rx(uart_rx),
        .dout(uart_byte), .dout_valid(uart_valid));

    serial_keys #(.CLK_HZ(CLK_HZ)) u_serkeys (
        .clk(clk), .rst_n(rst_n),
        .din(uart_byte), .din_valid(uart_valid & ~ui_menu),
        .keys(ser_keys), .overflow(serial_debug[3]), .cpu_reset(reset_button),
        .bright_up(bright_up), .bright_dn(bright_dn), .menu_req(ser_menu_req));

    assign serial_debug[2] = uart_valid | kb_report;   // LED2: シリアルの 1 文字か、USB キーボードの報告
    assign serial_debug[1] = |ser_keys;
    assign serial_debug[0] = (|ser_keys) && key_hit;

    // 本物のキー。自分で列を回して 96 キーの状態を持ち、USB キーボードと OR して行列に入れる
    kbd_scan #(.CLK_HZ(CLK_HZ)) u_kbd (
        .clk(clk), .rst_n(rst_n),
        .kb_ser(kbd_ser), .kb_clk(kbd_clk), .kb_lat(kbd_lat), .kb_qh(kbd_qh),
        .keys(kbd_keys));

    key_matrix u_matrix (
        .kol(io_kol), .koh(io_koh),
        .keys_a(ui_menu ? 96'd0 : ser_keys),
        .keys_b(ui_menu ? 96'd0 : ((hid_keys | kbd_keys) & ~(96'd1 << K_MAINT))),
        .ki(io_ki), .any_key(key_hit), .break_key(break_key));

    // ---- 内部 RAM の I/O 番地 ----------------------------------------------
    // E-PORT の入力（F5h / F6h）は CPU が書いた値を覚えておき、
    // CE-140F（周辺用 RISC-V）が ACK（EIL bit7）とデータ（EIH bit7-4）を重ねる。
    // 参照実装の machine.cpp と同じ合わせ方。SIO の CS（EIL bit2）・CD（bit1）は RP2040 から。
    // SSR は BREAK キーの状態（bit3）だけ外から入れる。
    wire       io_we;
    wire [7:0] io_addr, io_wdata;
    reg  [7:0] io_eil, io_eih, ssr_reg;
    always @(posedge clk) begin
        if (!run_n) begin
            io_eil <= 8'd0; io_eih <= 8'd0; ssr_reg <= 8'd0;
        end else if (io_we) begin
            case (io_addr)
                8'hf5: io_eil <= io_wdata;
                8'hf6: io_eih <= io_wdata;
                8'hff: ssr_reg <= io_wdata;
                default: ;
            endcase
        end
    end
    wire [7:0] io_ssr = {ssr_reg[7:4], break_key, ssr_reg[2:0]};

    // 割込み要因（ISR）はタイマとキーが立て、CPU が書いて落とす。
    // CPU は命令の終わりに ISR と IMR を見て、受け付けるかを決める。
    wire [7:0] io_isr;
    wire       sio_rx_irq, sio_tx_irq;
    // タイマは SC62015 と同時に動き出す（ROM を読み込んでいる間に ISR に印が溜まらないように）。
    // 溜まっていると、保存した RAM を戻して起動したとき ROM が直ちに OFF に入った。
    irq_timer #(.CLK_HZ(CLK_HZ), .MAIN_HZ(TIMER_MAIN_HZ)) u_irq (
        .clk(clk), .rst_n(run_n),
        .io_we(io_we), .io_addr(io_addr), .io_wdata(io_wdata),
        .key_hit(key_hit), .break_hit(break_key),
        .sio_rx(sio_rx_irq), .sio_tx(sio_tx_irq),
        .isr(io_isr));

    // ---- SIO（COM:）と RP2040 -----------------------------------------------
    // SC62015 の UART をバイト単位でまねて、RP2040 経由で PC の USB シリアルにつなぐ。
    // RS / RR / ER は KOH（F1h）の bit4-6。docs/SERIAL.md
    wire [7:0] io_ucr, io_usr, io_rxd;
    wire [7:0] com_in_byte, com_out_byte;
    wire       com_in_valid, com_in_ready, com_out_valid, com_out_hold;
    wire       line_cs, line_cd;
    sio #(.CLK_HZ(CLK_HZ)) u_sio (
        .clk(clk), .rst_n(run_n),
        .ucr(io_ucr), .io_we(io_we), .io_addr(io_addr), .io_wdata(io_wdata), .isr(io_isr),
        .usr(io_usr), .rxd(io_rxd), .rx_irq(sio_rx_irq), .tx_irq(sio_tx_irq),
        .in_byte(com_in_byte), .in_valid(com_in_valid), .in_ready(com_in_ready),
        .out_byte(com_out_byte), .out_valid(com_out_valid), .out_hold(com_out_hold));

    wire [7:0] kb_mod, kb_k1, kb_k2, kb_k3, kb_k4;
    rp_link #(.CLK_HZ(CLK_HZ)) u_link (
        .clk(clk), .rst_n(rst_n), .rx(link_rx), .tx(link_tx),
        .com_in_byte(com_in_byte), .com_in_valid(com_in_valid), .com_in_ready(com_in_ready),
        .com_out_byte(com_out_byte), .com_out_valid(com_out_valid), .com_out_hold(com_out_hold),
        .line_cs(line_cs), .line_cd(line_cd),
        .ucr(load_done ? io_ucr : 8'd0), .out_lines(io_koh[6:4]),
        .kb_report(kb_report), .kb_mod(kb_mod),
        .kb_k1(kb_k1), .kb_k2(kb_k2), .kb_k3(kb_k3), .kb_k4(kb_k4));

    // USB キーボードの報告（RP2040 が受けたブート形式）をキー行列の押し下げに
    hid_to_matrix #(.CLK_HZ(CLK_HZ)) u_hid (
        .clk(clk), .rst_n(rst_n),
        .keyboard_jp(keyboard_jp),
        .typ(2'd1), .report(kb_report), .key_modifiers(kb_mod),
        .key1(kb_k1), .key2(kb_k2), .key3(kb_k3), .key4(kb_k4),
        .keys(hid_keys));

    // ---- 本体 --------------------------------------------------------------
    pce500_soc #(.RAM_EXT(1), .RESET_TO_VECTOR(1)) u_soc (
        .clk(clk), .rst_n(run_n),
        .cfg_ram64(cfg_ram64), .cfg_rom_ext(cfg_rom_ext),
        .cfg_ram_sz(cfg_ram_sz), .cfg_card_sz(cfg_card_sz),
        .state_tick(state_tick), .off_wake(break_key),
        .rom_addr(rom_addr), .rom_re(rom_re),
        .rom_rdata(rom_rdata), .rom_ready(rom_ready),
        .ram_addr(ram_addr), .ram_re(ram_re), .ram_we(ram_we), .ram_wdata(ram_wdata),
        .ram_rdata(ram_rdata), .ram_ready(ram_ready), .ram_wstall(ram_wstall),
        .pclk(pclk), .px_x(px_x), .px_y(px_y), .px_out(px_out),
        .io_ki(io_ki), .io_eil({ce_ack, io_eil[6:3], line_cs, line_cd, io_eil[0]}), .io_eih({ce_lines, io_eih[3:0]}),
        .io_usr(io_usr), .io_rxd(io_rxd), .io_isr(io_isr), .io_ssr(io_ssr),
        .io_kol(io_kol), .io_koh(io_koh), .io_ucr(io_ucr), .io_imr(), .io_scr(io_scr), .io_eol(io_eol), .io_eoh(io_eoh),
        .io_we(io_we), .io_addr(io_addr), .io_wdata(io_wdata),
        .instr_done(), .instr_cycles(), .fault(fault), .halt(), .cpu_off(cpu_off), .lcd_symbols(lcd_symbols));

    // ---- ブザー ------------------------------------------------------------
    // SCR は CPU がリセット中の値を当てにしないよう、ROM を読み終えてから見る。
    beep #(.CLK_HZ(CLK_HZ)) u_beep (
        .clk(clk), .rst_n(run_n), .state_tick(state_tick),
        .scr(io_scr), .cpu_off(cpu_off),
        .xout(beep_xout), .beep_p(beep_p), .beep_n(beep_n));
endmodule
`default_nettype wire
