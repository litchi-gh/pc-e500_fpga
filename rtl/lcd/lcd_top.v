// LCD まわりの最上位。コントローラ 2 個と画素の取り出しをまとめる。
// 表示側は (x, y) を与えると 1 サイクル後にそのドットが出る。
module lcd_top (
    input  wire        clk,       // CPU 側
    input  wire        pclk,      // 表示側（OLED ドライバ）
    input  wire        rst_n,

    input  wire        sel,
    input  wire [3:0]  cmd,
    input  wire        re,
    input  wire        we,
    input  wire [7:0]  wdata,
    output wire [7:0]  rdata,
    output wire        ready,

    input  wire [7:0]  px_x,
    input  wire [4:0]  px_y,
    output wire        px_out,
    output wire [23:0] symbols
);
    wire [5:0] start0, start1;
    wire       on0, on1;
    wire       ctrl;
    wire [8:0] addr;
    wire [2:0] bitsel;
    wire [7:0] disp_data;

    lcd_pixel pm (
        .x(px_x), .y(px_y), .start0(start0), .start1(start1),
        .ctrl(ctrl), .addr(addr), .bitsel(bitsel));

    lcd_ctrl ctl (
        .clk(clk), .rst_n(rst_n),
        .sel(sel), .cmd(cmd), .re(re), .we(we), .wdata(wdata),
        .rdata(rdata), .ready(ready),
        .pclk(pclk), .disp_addr(addr), .disp_ctrl(ctrl), .disp_data(disp_data),
        .start0(start0), .start1(start1), .on0(on0), .on1(on1), .symbols(symbols));

    // 表示 RAM は同期読み出しなので、ビット位置とコントローラも 1 拍ずらす
    reg [2:0] bitsel_q;
    reg       ctrl_q;
    always @(posedge pclk) begin
        bitsel_q <= bitsel;
        ctrl_q   <= ctrl;
    end

    assign px_out = (ctrl_q ? on1 : on0) && disp_data[bitsel_q];
endmodule
