// コントローラと振る舞いモデルを繋いだだけの確認用の最上位。
module sdram_test_top (
    input  wire        clk,
    input  wire        rst_n,
    input  wire [22:0] addr,
    input  wire        req,
    input  wire        we,
    input  wire [7:0]  din,
    output wire [7:0]  dout,
    output wire        ack,
    output wire        init_done,
    output wire        err_no_init,
    output wire        err_no_active
);
    wire        cke, cs_n, ras_n, cas_n, we_n, dq_oe;
    wire [10:0] sa;
    wire [1:0]  ba;
    wire [3:0]  dqm;
    wire [31:0] dq_c2m, dq_m2c;

    // 起動待ちを短くして検証を速くする
    sdram_ctrl #(.CLK_HZ(81_000_000), .T_REFI(630)) u_ctrl (
        .clk(clk), .rst_n(rst_n),
        .addr(addr), .req(req), .we(we), .din(din), .dout(dout), .ack(ack),
        .init_done(init_done),
        .sdram_cke(cke), .sdram_cs_n(cs_n), .sdram_ras_n(ras_n),
        .sdram_cas_n(cas_n), .sdram_we_n(we_n), .sdram_addr(sa), .sdram_ba(ba),
        .sdram_dqm(dqm), .sdram_dq_in(dq_m2c), .sdram_dq_out(dq_c2m),
        .sdram_dq_oe(dq_oe));

    sdram_model u_model (
        .clk(clk), .cke(cke), .cs_n(cs_n), .ras_n(ras_n), .cas_n(cas_n),
        .we_n(we_n), .addr(sa), .ba(ba), .dqm(dqm),
        .dq_in(dq_c2m), .dq_oe(dq_oe), .dq_out(dq_m2c),
        .err_no_init(err_no_init), .err_no_active(err_no_active));
endmodule
