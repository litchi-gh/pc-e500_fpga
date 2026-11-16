// SSD1322 の振る舞いモデル。SPI で受けた内容を 256x64（1 画素 4 ビット）の
// 絵として組み立てる。コマンドの解釈は本機が使うぶんだけ。
//
//   0x15 列アドレス（1 列 = 4 画素）  0x75 行アドレス  0x5C RAM 書き込み
//   0xAF 表示オン                     0xA6 通常表示
//
// 初期化の前に書き込まれた、範囲外へ書かれた、といった作法違反は印を立てる。
module ssd1322_model (
    input wire sclk,
    input wire sdin,
    input wire dc,
    input wire cs_n,
    input wire res_n,

    output reg        display_on,
    output reg [7:0]  n_cmd,        // 受け取ったコマンド数
    output reg [31:0] n_data,       // 受け取ったデータ数
    output reg        err_early,    // 初期化の前に RAM へ書いた
    output reg        err_range     // 範囲外へ書いた
);
    // 1 画素 4 ビット。256x64 = 16384 画素。
    reg [3:0] fb [0:16383];

    reg [7:0]  sh;
    reg [3:0]  bit_cnt;
    reg [7:0]  cmd;           // 直前のコマンド
    reg [3:0]  argn;          // そのコマンドの何個目の引数か
    reg        writing;       // 0x5C のあと

    reg [7:0]  col_start, col_end, row_start, row_end;
    reg [7:0]  col;           // いまの列（4 画素単位）
    reg [7:0]  row;
    reg        half;          // 1 列 = 2 バイト。その 1 バイト目か 2 バイト目か

    integer i;
    initial begin
        for (i = 0; i < 16384; i = i + 1) fb[i] = 4'd0;
        display_on = 1'b0; n_cmd = 8'd0; n_data = 32'd0;
        err_early = 1'b0; err_range = 1'b0;
        bit_cnt = 4'd0; writing = 1'b0; argn = 4'd0;
        col_start = 8'd0; col_end = 8'd0; row_start = 8'd0; row_end = 8'd0;
        col = 8'd0; row = 8'd0; half = 1'b0; cmd = 8'd0; sh = 8'd0;
    end

    always @(negedge res_n) begin
        display_on <= 1'b0;
        writing    <= 1'b0;
    end

    // CS が上がったらビットの位置を忘れる（実物と同じ）
    always @(posedge cs_n) bit_cnt <= 4'd0;

    // 立ち上がりで取り込む
    always @(posedge sclk) begin
        if (!cs_n && res_n) begin
            sh <= {sh[6:0], sdin};
            if (bit_cnt == 4'd7) begin
                bit_cnt <= 4'd0;
                handle({sh[6:0], sdin}, dc);
            end else bit_cnt <= bit_cnt + 4'd1;
        end
    end

    task handle(input [7:0] b, input is_data);
        begin
            if (!is_data) begin
                // コマンド
                n_cmd   <= n_cmd + 8'd1;
                cmd     <= b;
                argn    <= 4'd0;
                writing <= 1'b0;
                case (b)
                    8'hAF: display_on <= 1'b1;
                    8'hAE: display_on <= 1'b0;
                    8'h5C: begin
                        writing <= 1'b1;
                        col     <= col_start;
                        row     <= row_start;
                        half    <= 1'b0;
                        // 書き込み範囲を指定せずに書き始めたら作法違反
                        if (col_end == 8'd0 && row_end == 8'd0) err_early <= 1'b1;
                    end
                    default: ;
                endcase
            end else begin
                n_data <= n_data + 32'd1;
                if (writing) begin
                    store(b);
                end else begin
                    // コマンドの引数
                    case (cmd)
                        8'h15: if (argn == 0) col_start <= b; else col_end <= b;
                        8'h75: if (argn == 0) row_start <= b; else row_end <= b;
                        default: ;
                    endcase
                    argn <= argn + 4'd1;
                end
            end
        end
    endtask

    // 1 バイト = 2 画素。1 列（4 画素）は 2 バイトで埋まる。
    task store(input [7:0] b);
        reg [13:0] base;
        begin
            if (col > col_end || row > row_end) begin
                err_range <= 1'b1;
            end else begin
                base = row * 256 + (col - col_start) * 4 + (half ? 2 : 0);
                fb[base]     = b[7:4];
                fb[base + 1] = b[3:0];
            end
            if (half) begin
                half <= 1'b0;
                if (col == col_end) begin
                    col <= col_start;
                    row <= (row == row_end) ? row_start : row + 8'd1;
                end else col <= col + 8'd1;
            end else half <= 1'b1;
        end
    endtask
endmodule
