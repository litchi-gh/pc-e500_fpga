// 検証用の SDRAM 振る舞いモデル（32bit 幅・11bit 行・8bit 列・4 バンク）。
// 本物の代わりにコントローラへ繋ぎ、読み書きが成り立つかを確かめる。
// 起動手順を踏まずに読み書きしたら印を立てる。
module sdram_model (
    input  wire        clk,
    input  wire        cke,
    input  wire        cs_n,
    input  wire        ras_n,
    input  wire        cas_n,
    input  wire        we_n,
    input  wire [10:0] addr,
    input  wire [1:0]  ba,
    input  wire [3:0]  dqm,
    input  wire [31:0] dq_in,
    input  wire        dq_oe,
    output reg  [31:0] dq_out,

    output reg         err_no_init,   // 起動手順の前に読み書きした
    output reg         err_no_active  // ACTIVE していない行を読み書きした
);
    // 4 バンク x 2048 行 x 256 列 = 2M ワード
    reg [31:0] mem [0:2097151];

    reg [10:0] active_row [0:3];
    reg        row_open [0:3];
    reg        mode_set;

    // CAS レイテンシぶんの読み出しパイプライン
    reg [31:0] pipe_data [0:3];
    reg [3:0]  pipe_valid;
    reg [2:0]  cas_latency;

    wire [3:0] cmd = {cs_n, ras_n, cas_n, we_n};

    integer i;
    initial begin
        for (i = 0; i < 4; i = i + 1) begin
            active_row[i] = 11'd0;
            row_open[i]   = 1'b0;
        end
        mode_set    = 1'b0;
        err_no_init = 1'b0;
        err_no_active = 1'b0;
        pipe_valid  = 4'd0;
        cas_latency = 3'd3;
        dq_out      = 32'd0;
    end

    wire [20:0] word_addr = {ba, active_row[ba], addr[7:0]};

    always @(posedge clk) if (cke) begin
        // 読み出しパイプラインを進める
        dq_out     <= pipe_data[0];
        pipe_data[0] <= pipe_data[1];
        pipe_data[1] <= pipe_data[2];
        pipe_data[2] <= pipe_data[3];
        pipe_data[3] <= 32'd0;
        pipe_valid <= {1'b0, pipe_valid[3:1]};

        case (cmd)
            4'b0000: begin                      // モードレジスタ設定
                mode_set    <= 1'b1;
                cas_latency <= addr[6:4];
            end
            4'b0011: begin                      // ACTIVE
                active_row[ba] <= addr;
                row_open[ba]   <= 1'b1;
            end
            4'b0010: begin                      // PRECHARGE
                if (addr[10]) begin
                    row_open[0] <= 1'b0; row_open[1] <= 1'b0;
                    row_open[2] <= 1'b0; row_open[3] <= 1'b0;
                end else begin
                    row_open[ba] <= 1'b0;
                end
            end
            4'b0101: begin                      // READ
                if (!mode_set) err_no_init <= 1'b1;
                if (!row_open[ba]) err_no_active <= 1'b1;
                // CAS レイテンシぶん後ろに置く
                case (cas_latency)
                    3'd2: begin pipe_data[1] <= mem[word_addr]; pipe_valid[1] <= 1'b1; end
                    default: begin pipe_data[2] <= mem[word_addr]; pipe_valid[2] <= 1'b1; end
                endcase
                if (addr[10]) row_open[ba] <= 1'b0;   // 自動プリチャージ
            end
            4'b0100: begin                      // WRITE
                if (!mode_set) err_no_init <= 1'b1;
                if (!row_open[ba]) err_no_active <= 1'b1;
                if (!dqm[0]) mem[word_addr][7:0]   <= dq_in[7:0];
                if (!dqm[1]) mem[word_addr][15:8]  <= dq_in[15:8];
                if (!dqm[2]) mem[word_addr][23:16] <= dq_in[23:16];
                if (!dqm[3]) mem[word_addr][31:24] <= dq_in[31:24];
                if (addr[10]) row_open[ba] <= 1'b0;
            end
            default: ;                          // NOP / リフレッシュ
        endcase
    end
endmodule
