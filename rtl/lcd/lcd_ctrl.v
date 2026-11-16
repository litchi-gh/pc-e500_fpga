// HD61102 互換の LCD コントローラ 2 個ぶん。
//
// CPU から見ると、外部メモリのアドレス下位 4bit で操作対象と種類が決まる。
//   0: 両方へコマンド     2: 両方へデータ書き込み
//   4: 1 へコマンド       6: 1 へデータ書き込み
//   8: 0 へコマンド      10: 0 へデータ書き込み
//   5: 1 の状態読み出し   7: 1 のデータ読み出し
//   9: 0 の状態読み出し  11: 0 のデータ読み出し
//
// コマンドの種類（上位ビットで判別）:
//   11xxxxxx 表示開始ライン    10111xxx ページ指定
//   01xxxxxx 列指定            0011111x 表示 ON/OFF
//
// データ読み出しは「1 つ前の列の値を返してから列を進める」という
// HD61102 の癖をそのまま再現する。表示 RAM は同期読み出しなので
// RAM出力をrdataへ取り込んでからreadyを返す。
module lcd_ctrl (
    input  wire        clk,
    input  wire        rst_n,

    // CPU バス
    input  wire        sel,
    input  wire [3:0]  cmd,
    input  wire        re,
    input  wire        we,
    input  wire [7:0]  wdata,
    output reg  [7:0]  rdata,
    output wire        ready,

    // 表示側（別クロックで読める）
    input  wire        pclk,
    input  wire [8:0]  disp_addr,
    input  wire        disp_ctrl,
    output wire [7:0]  disp_data,
    output wire [5:0]  start0,
    output wire [5:0]  start1,
    output wire        on0,
    output wire        on1,
    output wire [23:0] symbols     // {index5, index4, index0}; ROMの表示RAMにある状態
);
    reg [2:0] page [0:1];
    reg [5:0] column [0:1];
    reg [5:0] startl [0:1];
    reg       disp_on [0:1];
    // コントローラ0の列63は本文ではなく、実機のインジケーター用。
    // 書き込みを同じ条件で記録し、表示RAMの読み口を追加せず取り出す。
    reg [7:0] symbol_ram [0:7];
    wire [2:0] symbol_page0 = startl[1][5:3];
    wire [2:0] symbol_page4 = symbol_page0 + 3'd4;
    wire [2:0] symbol_page5 = symbol_page0 + 3'd5;
    // 参照実装 e500_symbols と同じく、開始ページは controller1、ON判定は0。
    assign symbols = disp_on[0] ? {symbol_ram[symbol_page5], symbol_ram[symbol_page4],
                                  symbol_ram[symbol_page0]} : 24'd0;

    assign start0 = startl[0];
    assign start1 = startl[1];
    assign on0    = disp_on[0];
    assign on1    = disp_on[1];

    // どのコントローラに効くか
    wire hit0 = (cmd == 4'd0) || (cmd == 4'd2) || (cmd == 4'd8) ||
                (cmd == 4'd10) || (cmd == 4'd9) || (cmd == 4'd11);
    wire hit1 = (cmd == 4'd0) || (cmd == 4'd2) || (cmd == 4'd4) ||
                (cmd == 4'd6) || (cmd == 4'd5) || (cmd == 4'd7);

    wire is_cmd   = (cmd == 4'd0) || (cmd == 4'd4) || (cmd == 4'd8);
    wire is_wdata = (cmd == 4'd2) || (cmd == 4'd6) || (cmd == 4'd10);
    wire is_stat  = (cmd == 4'd5) || (cmd == 4'd9);
    wire is_rdata = (cmd == 4'd7) || (cmd == 4'd11);

    wire access = sel && (re || we);

    // readyが立つ受理エッジより前に、rdataが確定していなければならない。
    // RAM同期読み出し -> rdata確定 -> CPU受理の3段階に分ける。
    // 状態読み出しも、rdataの更新と同時にCPUへ受理させない。
    localparam [1:0] RD_IDLE = 2'd0, RD_MEM = 2'd1, RD_DONE = 2'd2;
    reg [1:0] rd_phase;
    reg rd_ctrl;
    assign ready = !(access && (is_rdata || is_stat)) || (rd_phase == RD_DONE);

    // 読み出しは 1 つ前の列を返す
    wire [5:0] prev_col0 = column[0] - 6'd1;
    wire [5:0] prev_col1 = column[1] - 6'd1;

    // 表示 RAM。ポート A が CPU、ポート B が表示側。
    //
    // アドレスと書き込みは組合せで出す。レジスタに入れると読み出しが
    // 1 サイクル遅れ、待ち合わせの勘定が合わなくなる。
    wire [8:0] a_addr [0:1];
    wire       a_we   [0:1];
    wire [7:0] a_dout [0:1];
    wire [7:0] b_dout [0:1];

    assign a_addr[0] = (access && is_rdata && hit0) ? {page[0], prev_col0}
                                                   : {page[0], column[0]};
    assign a_addr[1] = (access && is_rdata && hit1) ? {page[1], prev_col1}
                                                   : {page[1], column[1]};
    assign a_we[0] = access && is_wdata && hit0 && (rd_phase == RD_IDLE);
    assign a_we[1] = access && is_wdata && hit1 && (rd_phase == RD_IDLE);

    lcd_vram vram0 (
        .clka(clk), .addra(a_addr[0]), .wea(a_we[0]), .dina(wdata), .douta(a_dout[0]),
        .clkb(pclk), .addrb(disp_addr), .doutb(b_dout[0]));
    lcd_vram vram1 (
        .clka(clk), .addra(a_addr[1]), .wea(a_we[1]), .dina(wdata), .douta(a_dout[1]),
        .clkb(pclk), .addrb(disp_addr), .doutb(b_dout[1]));

    // RAM のデータと、どちらの RAM を選ぶかを同じ 1 拍だけ遅らせる。
    // 現在の disp_ctrl で選ぶと、座標変更直後に別コントローラの値が混ざる。
    reg disp_ctrl_q;
    always @(posedge pclk) disp_ctrl_q <= disp_ctrl;
    assign disp_data = disp_ctrl_q ? b_dout[1] : b_dout[0];

    integer i;
    always @(posedge clk) begin
        if (!rst_n) begin
            for (i = 0; i < 2; i = i + 1) begin
                page[i]    <= 3'd0;
                column[i]  <= 6'd0;
                startl[i]  <= 6'd0;
                disp_on[i] <= 1'b0;
            end
            for (i = 0; i < 8; i = i + 1) symbol_ram[i] <= 8'd0;
            rdata   <= 8'd0;
            rd_phase <= RD_IDLE;
            rd_ctrl <= 1'b0;
        end else begin
            if (rd_phase == RD_MEM) begin
                rdata   <= rd_ctrl ? a_dout[1] : a_dout[0];
                rd_phase <= RD_DONE;
            end else if (rd_phase == RD_DONE) begin
                // このエッジでCPUが確定済みrdataを受け取る。同じ要求を再実行しない。
                rd_phase <= RD_IDLE;
            end else if (access) begin
                if (is_cmd) begin
                    // コマンドの解釈。両方に効く場合は 2 つとも更新する。
                    if (hit0) begin
                        if (wdata[7:6] == 2'b11)        startl[0]  <= wdata[5:0];
                        else if (wdata[7:3] == 5'b10111) page[0]   <= wdata[2:0];
                        else if (wdata[7:6] == 2'b01)   column[0]  <= wdata[5:0];
                        else if (wdata[7:1] == 7'b0011111) disp_on[0] <= wdata[0];
                    end
                    if (hit1) begin
                        if (wdata[7:6] == 2'b11)        startl[1]  <= wdata[5:0];
                        else if (wdata[7:3] == 5'b10111) page[1]   <= wdata[2:0];
                        else if (wdata[7:6] == 2'b01)   column[1]  <= wdata[5:0];
                        else if (wdata[7:1] == 7'b0011111) disp_on[1] <= wdata[0];
                    end
                    rdata <= 8'd0;
                end else if (is_wdata) begin
                    // 書き込み自体は組合せの a_we で行う。ここでは列を進める。
                    if (hit0) column[0] <= column[0] + 6'd1;
                    if (hit1) column[1] <= column[1] + 6'd1;
                    if (hit0 && column[0] == 6'd63) symbol_ram[page[0]] <= wdata;
                    rdata <= 8'd0;
                end else if (is_stat) begin
                    rdata <= hit1 ? (disp_on[1] ? 8'd0 : 8'h20)
                                  : (disp_on[0] ? 8'd0 : 8'h20);
                    rd_phase <= RD_DONE;
                end else if (is_rdata) begin
                    // アドレスは組合せで出ている。ここでは列を進めるだけ。
                    if (hit0) column[0] <= column[0] + 6'd1;
                    if (hit1) column[1] <= column[1] + 6'd1;
                    rd_ctrl <= hit1;
                    rd_phase <= RD_MEM;
                end else begin
                    rdata <= 8'd0;
                end
            end
        end
    end
endmodule
