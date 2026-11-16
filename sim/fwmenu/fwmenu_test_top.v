// 実物の周辺ファーム + SD + RP2040 リンクでメニューと設定保存を確認する。
// SC62015 は不要。ROM / RAM のロード書き込みは即時応答する。
module fwmenu_test_top (
    input wire clk, rst_n,
    input wire link_rx,
    output wire uart_tx,
    output wire ready, ui_menu, keyboard_jp,
    output wire ovl_we,
    output wire [10:0] ovl_waddr,
    output wire [7:0] ovl_wdata
);
    wire sd_clk, sd_mosi, sd_miso, sd_cs_n;
    wire mem_req;
    reg mem_ack = 0;
    always @(posedge clk) begin
        if (!rst_n || !mem_req) mem_ack <= 0;
        else mem_ack <= 1;
    end
    wire bus_req;
    wire [95:0] keys;
    reg maint_prev = 0;
    always @(posedge clk) maint_prev <= rst_n && keys[90];
    wire kb_report;
    wire [7:0] kb_mod, k1, k2, k3, k4;
    rp_link u_link (
        .clk(clk), .rst_n(rst_n), .rx(link_rx), .tx(),
        .com_in_byte(), .com_in_valid(), .com_in_ready(1'b1),
        .com_out_byte(8'd0), .com_out_valid(1'b0), .com_out_hold(),
        .line_cs(), .line_cd(), .ucr(8'd0), .out_lines(3'd0),
        .kb_report(kb_report), .kb_mod(kb_mod),
        .kb_k1(k1), .kb_k2(k2), .kb_k3(k3), .kb_k4(k4));
    hid_to_matrix u_hid (
        .clk(clk), .rst_n(rst_n), .keyboard_jp(keyboard_jp),
        .typ(2'd1), .report(kb_report), .key_modifiers(kb_mod),
        .key1(k1), .key2(k2), .key3(k3), .key4(k4), .keys(keys));
    fw_soc #(.MEM_HEX("../../fw/fw_ram")) u_fw (
        .clk(clk), .rst_n(rst_n), .sd_clk(sd_clk), .sd_mosi(sd_mosi),
        .sd_miso(sd_miso), .sd_cs_n(sd_cs_n),
        .mem_addr(), .mem_req(mem_req), .mem_we(), .mem_din(),
        .mem_dout(8'd0), .mem_ack(mem_ack), .mem_init_done(1'b1),
        .bus_req(bus_req), .bus_grant(bus_req), .cpu_off(1'b0),
        .run(ready), .cfg_ram64(), .cfg_rom_ext(), .cfg_ram_sz(), .cfg_card_sz(),
        .rom_bad(), .sd_error(), .sd_ready(),
        .ep_eol(8'd0), .ep_eoh(8'd0), .ep_xout(1'b0), .ep_ack(), .ep_lines(),
        .uart_tx(uart_tx), .ovl_we(ovl_we), .ovl_waddr(ovl_waddr), .ovl_wdata(ovl_wdata),
        .ui_menu(ui_menu), .bright_set(), .bright_val(), .bright_cur(4'd7),
        .speed_set(), .speed_val(), .speed_cur(2'd0), .keyboard_jp(keyboard_jp),
        .menu_req(keys[90] && !maint_prev), .rx_valid(1'b0), .rx_byte(8'd0), .keys_in(keys));
    sd_model #(.CARD_BYTES(64 << 20)) u_card (
        .sd_clk(sd_clk), .sd_mosi(sd_mosi), .sd_miso(sd_miso), .sd_cs_n(sd_cs_n),
        .saw_cmd0(), .saw_cmd8(), .saw_acmd41(), .saw_cmd58(), .last_read_blk(), .writes());
endmodule
