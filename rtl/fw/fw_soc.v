// 周辺用の小さな RISC-V（PicoRV32）とその RAM・I/O。
//
// 役目
//   1. 起動時に microSD（FAT）から ROM ファイルを読み、SDRAM へ書いて
//      SC62015 を走らせる
//   2. CE-140F（E-PORT の先のディスクドライブ）を演じる
//
// プログラムは fw/ で作り、RAM の初期値としてビットストリームに焼き込む
// （fw_ram_b0〜b3.hex。1 バイト幅ずつ 4 つに分けてある）。
//
// 番地
//   0000_0000-0000_7FFF  RAM 32KB（プログラム・データ・スタック）
//   1000_0000            SPI データ   W: 1 バイト送る（同時に受ける）  R: 受けたバイト
//   1000_0004            SPI 制御     W: [0] CS（1 で選択）、[15:8] 分周
//                                     R: [31] 送受信中
//                                     SCLK = clk / (2 * (分周 + 1))
//   1000_0008            SDRAM 番地   W: 読み書きする番地（23bit）
//   1000_000C            SDRAM データ W: 1 バイト書く（終わると番地が 1 進む）
//                                     R: [31] 読み書き中、[30] SDRAM 初期化済み
//   1000_0020            SDRAM 読み   W: 番地から 1 バイト読む（終わると番地が 1 進む）
//                                     R: [31] 読み書き中、[7:0] 読んだバイト
//   SC62015 が走り出した後に SDRAM を使うときは、起動制御の [6] で借りて、
//   [6] が読めるようになって（貸してもらって）から使う。
//   1000_0010            起動制御     W: [0] SC62015 を走らせる、[1] cfg_ram64、
//                                        [2] cfg_rom_ext、[3] ROM が無い・壊れている、
//                                        [4] SD のエラー、[5] SD 初期化済み、
//                                        [6] SDRAM を借りる（内蔵 RAM の保存用）
//                                        [10:8] 内蔵 RAM 0..5 = 8,16,32,64,128,256KB
//                                        [14:12] RAM カード 0 = 無し、1..6 = 8..256KB
//                                     R: 書いた値に加えて [6] 借りられた、[7] SC62015 が OFF
//   1000_0014            UART 送信    W: 1 バイト送る  R: [31] 送信中
//   1000_0018            時刻         R: クロック数（clk ごとに 1 増える）
//   1000_001C            E-PORT       R: [7:0] EOL、[15:8] EOH、[16] XOUT（PC → CE-140F）
//                                     W: [0] ACK、[7:4] データ（CE-140F → PC）
//                                     CE-140F の線との対応は fw/ce140f.c
//
//   メンテナンスメニュー（fw/menu.c）
//   1000_0024            重ね表示     W: [7:0] データ、[18:8] 番地（0〜2047）。OLED 256x64 の 1 バイト
//                                        （1 行 32 バイト、ビット 7 が左の画素）
//   1000_0028            メニュー     W: [0] メニュー中（OLED を重ね表示に、キーを ROM に渡さず、
//                                        シリアルをファームウェアへ）、[1] 1 で「開く合図」を消す、
//                                        [8] 1 で明るさを [7:4] にする、
//                                        [11] 1 で CPU の速度を [10:9] にする（0 = x1、1 = x2、2 = x4。3 も x4）
//                                        [12] 1 で USB 配列を [13] にする（0 = US、1 = JP109）
//                                     R: [0] メニュー中、[1] 開く合図（F10 / メニューボタン）、[7:4] 明るさ、
//                                        [10:9] CPU の速度、[13] USB 配列
//   1000_002C            シリアル受信 R: [8] あり、[7:0] バイト（読むと次へ）。メニュー中だけ溜まる
//   1000_0030〜0038      キー         R: 96 キーの押し下げ（キー番号 0〜31 / 32〜63 / 64〜95）。
//                                        本物のキーボードと USB キーボード（メニュー中も読める）
module fw_soc #(
    parameter CLK_HZ  = 24_000_000,
    parameter BAUD    = 115_200,
    parameter MEM_HEX = "fw_ram"      // fw_ram_b0.hex 〜 fw_ram_b3.hex
) (
    input  wire        clk,
    input  wire        rst_n,

    // microSD（SPI）
    output reg         sd_clk,
    output wire        sd_mosi,
    input  wire        sd_miso,
    output wire        sd_cs_n,

    // SDRAM への書き込み（ROM の転送）
    output reg  [22:0] mem_addr,
    output reg         mem_req,
    output reg         mem_we,
    output reg  [7:0]  mem_din,
    input  wire [7:0]  mem_dout,
    input  wire        mem_ack,
    input  wire        mem_init_done,
    output reg         bus_req,        // 走り出した後に SDRAM を借りる
    input  wire        bus_grant,
    input  wire        cpu_off,        // SC62015 が OFF（内蔵 RAM を保存する合図）

    // 起動制御
    output reg         run,            // 1 で SC62015 を走らせる
    output reg         cfg_ram64,
    output reg         cfg_rom_ext,
    output reg  [2:0]  cfg_ram_sz,
    output reg  [2:0]  cfg_card_sz,
    output reg         rom_bad,
    output reg         sd_error,
    output reg         sd_ready,

    // E-PORT（CE-140F）
    input  wire [7:0]  ep_eol,
    input  wire [7:0]  ep_eoh,
    input  wire        ep_xout,
    output reg         ep_ack,
    output reg  [3:0]  ep_lines,

    // ログ出力
    output wire        uart_tx,

    // メンテナンスメニュー
    output reg         ovl_we,
    output reg  [10:0] ovl_waddr,
    output reg  [7:0]  ovl_wdata,
    output reg         ui_menu,        // メニュー中
    output reg         bright_set,     // 1 拍: 明るさを bright_val にする
    output reg  [3:0]  bright_val,
    input  wire [3:0]  bright_cur,
    output reg         speed_set,      // 1 拍: CPU の速度を speed_val にする
    output reg  [1:0]  speed_val,
    input  wire [1:0]  speed_cur,
    output reg         keyboard_jp,    // USB 配列: 0 = US、1 = JP109
    input  wire        menu_req,       // 1 拍: メニューを開く合図
    input  wire        rx_valid,       // メニュー中のシリアル受信
    input  wire [7:0]  rx_byte,
    input  wire [95:0] keys_in
);
    // ---- CPU ---------------------------------------------------------------
    wire        mem_valid, mem_instr;
    reg         mem_ready;
    wire [31:0] cpu_addr, cpu_wdata;
    wire [3:0]  cpu_wstrb;
    reg  [31:0] io_rdata;
    reg         rd_ram;               // 返す値が RAM のものか
    wire [31:0] cpu_rdata;

    picorv32 #(
        .ENABLE_COUNTERS(0), .ENABLE_COUNTERS64(0), .ENABLE_REGS_DUALPORT(0),
        .TWO_STAGE_SHIFT(0), .BARREL_SHIFTER(0),
        .CATCH_MISALIGN(0), .CATCH_ILLINSN(0),
        .COMPRESSED_ISA(1),
        .PROGADDR_RESET(32'h0000_0000), .STACKADDR(32'h0000_8000)
    ) u_cpu (
        .clk(clk), .resetn(rst_n),
        .mem_valid(mem_valid), .mem_instr(mem_instr), .mem_ready(mem_ready),
        .mem_addr(cpu_addr), .mem_wdata(cpu_wdata), .mem_wstrb(cpu_wstrb),
        .mem_rdata(cpu_rdata));

    wire sel_ram = (cpu_addr[31:28] == 4'h0);
    wire sel_io  = (cpu_addr[31:28] == 4'h1);
    wire [4:0] io_reg = cpu_addr[6:2];

    // ---- RAM 32KB（バイトごとに分けて BSRAM に載せる）--------------------------
    reg [7:0] ram0 [0:8191];
    reg [7:0] ram1 [0:8191];
    reg [7:0] ram2 [0:8191];
    reg [7:0] ram3 [0:8191];
    initial begin
        $readmemh({MEM_HEX, "_b0.hex"}, ram0);
        $readmemh({MEM_HEX, "_b1.hex"}, ram1);
        $readmemh({MEM_HEX, "_b2.hex"}, ram2);
        $readmemh({MEM_HEX, "_b3.hex"}, ram3);
    end
    wire [12:0] ram_a = cpu_addr[14:2];
    wire        ram_go = mem_valid && sel_ram && !mem_ready;
    reg  [31:0] ram_q;
    always @(posedge clk) begin
        if (ram_go && cpu_wstrb[0]) ram0[ram_a] <= cpu_wdata[7:0];
        if (ram_go && cpu_wstrb[1]) ram1[ram_a] <= cpu_wdata[15:8];
        if (ram_go && cpu_wstrb[2]) ram2[ram_a] <= cpu_wdata[23:16];
        if (ram_go && cpu_wstrb[3]) ram3[ram_a] <= cpu_wdata[31:24];
        ram_q <= {ram3[ram_a], ram2[ram_a], ram1[ram_a], ram0[ram_a]};
    end

    // ---- SPI ---------------------------------------------------------------
    // モード 0。SCLK が L で待ち、立ち上がりで受け、立ち下がりで次を出す。
    reg  [7:0] spi_sh, spi_rx;
    reg  [7:0] spi_div, spi_cnt;
    reg  [3:0] spi_bit;
    reg        spi_busy, spi_cs;
    assign sd_mosi = spi_sh[7];
    assign sd_cs_n = ~spi_cs;

    // ---- UART 送信（8N1）---------------------------------------------------
    localparam integer BAUD_DIV = CLK_HZ / BAUD;
    reg  [9:0]  tx_sh;
    reg  [3:0]  tx_bits;
    reg  [15:0] tx_cnt;
    wire        tx_busy = (tx_bits != 4'd0);
    assign uart_tx = tx_busy ? tx_sh[0] : 1'b1;

    // ---- 時刻 --------------------------------------------------------------
    reg [31:0] cycles;

    // ---- SDRAM への書き込み -------------------------------------------------
    // sdram_ctrl は req を ack まで保ち、一度下げてから次を出す決まり。
    reg       mem_busy;
    reg [7:0] mem_rd;

    // ---- メニュー中のシリアル受信（16 バイト）--------------------------------
    reg [7:0] rxq [0:15];
    reg [3:0] rxw, rxr;
    reg [4:0] rxn;
    reg       menu_flag;

    // ---- バス --------------------------------------------------------------
    wire io_go = mem_valid && sel_io && !mem_ready;
    wire rx_pop  = io_go && !io_wr && (io_reg == 5'd11) && (rxn != 5'd0);
    wire rx_push = rx_valid && (rxn != 5'd16);
    always @(posedge clk) if (rx_push) rxq[rxw] <= rx_byte;
    wire io_wr = io_go && (cpu_wstrb != 4'd0);

    always @(posedge clk) begin
        if (!rst_n) begin
            mem_ready <= 1'b0;
            io_rdata  <= 32'd0;
            rd_ram    <= 1'b0;
            sd_clk    <= 1'b0;
            spi_sh    <= 8'hff;  spi_rx <= 8'd0;
            spi_div   <= 8'd29;  spi_cnt <= 8'd0;   // 起動時は 400kHz
            spi_bit   <= 4'd0;   spi_busy <= 1'b0;  spi_cs <= 1'b0;
            tx_sh     <= 10'h3ff; tx_bits <= 4'd0;  tx_cnt <= 16'd0;
            cycles    <= 32'd0;
            mem_addr  <= 23'd0;  mem_req <= 1'b0;   mem_din <= 8'd0;  mem_busy <= 1'b0;
            mem_we    <= 1'b1;   mem_rd <= 8'd0;    bus_req <= 1'b0;
            run       <= 1'b0;   cfg_ram64 <= 1'b0; cfg_rom_ext <= 1'b0;
            cfg_ram_sz <= 3'd2;  cfg_card_sz <= 3'd0;
            rom_bad   <= 1'b0;   sd_error <= 1'b0;  sd_ready <= 1'b0;
            ep_ack    <= 1'b0;   ep_lines <= 4'd0;
            ovl_we    <= 1'b0;   ovl_waddr <= 11'd0; ovl_wdata <= 8'd0;
            ui_menu   <= 1'b0;   menu_flag <= 1'b0;
            bright_set <= 1'b0;  bright_val <= 4'd7;
            speed_set  <= 1'b0;  speed_val  <= 2'd0;
            keyboard_jp <= 1'b1;
            rxw <= 4'd0; rxr <= 4'd0; rxn <= 5'd0;
        end else begin
            cycles <= cycles + 32'd1;
            ovl_we     <= 1'b0;
            bright_set <= 1'b0;
            speed_set  <= 1'b0;
            if (menu_req) menu_flag <= 1'b1;
            if (rx_push) rxw <= rxw + 4'd1;
            if (rx_pop)  rxr <= rxr + 4'd1;
            rxn <= rxn + (rx_push ? 5'd1 : 5'd0) - (rx_pop ? 5'd1 : 5'd0);

            // SPI の送受信
            if (spi_busy) begin
                if (spi_cnt != 8'd0) spi_cnt <= spi_cnt - 8'd1;
                else begin
                    spi_cnt <= spi_div;
                    if (!sd_clk) begin
                        sd_clk <= 1'b1;
                        spi_rx <= {spi_rx[6:0], sd_miso};
                    end else begin
                        sd_clk <= 1'b0;
                        if (spi_bit == 4'd7) begin
                            spi_busy <= 1'b0;
                            spi_sh   <= 8'hff;
                        end else begin
                            spi_bit <= spi_bit + 4'd1;
                            spi_sh  <= {spi_sh[6:0], 1'b1};
                        end
                    end
                end
            end

            // UART
            if (tx_busy) begin
                if (tx_cnt != 16'd0) tx_cnt <= tx_cnt - 16'd1;
                else begin
                    tx_cnt  <= BAUD_DIV[15:0] - 16'd1;
                    tx_sh   <= {1'b1, tx_sh[9:1]};
                    tx_bits <= tx_bits - 4'd1;
                end
            end

            // SDRAM
            if (mem_req && mem_ack) begin
                mem_req  <= 1'b0;
                mem_busy <= 1'b0;
                mem_addr <= mem_addr + 23'd1;
                if (!mem_we) mem_rd <= mem_dout;
            end

            // CPU からの読み書き
            mem_ready <= 1'b0;
            if (mem_valid && sel_ram && !mem_ready) begin
                mem_ready <= 1'b1;            // 同期読み出しなので次の拍で返す
                rd_ram    <= 1'b1;
            end
            if (io_go) begin
                mem_ready <= 1'b1;
                rd_ram    <= 1'b0;
                io_rdata  <= 32'd0;
                case (io_reg)
                5'd0: if (io_wr) begin
                          spi_sh <= cpu_wdata[7:0]; spi_bit <= 4'd0;
                          spi_cnt <= spi_div; spi_busy <= 1'b1;
                      end else io_rdata <= {24'd0, spi_rx};
                5'd1: if (io_wr) begin
                          spi_cs  <= cpu_wdata[0];
                          spi_div <= cpu_wdata[15:8];
                      end else io_rdata <= {spi_busy, 31'd0};
                5'd2: if (io_wr) mem_addr <= cpu_wdata[22:0];
                5'd3: if (io_wr) begin
                          mem_din <= cpu_wdata[7:0]; mem_we <= 1'b1;
                          mem_req <= 1'b1; mem_busy <= 1'b1;
                      end else io_rdata <= {mem_busy, mem_init_done, 30'd0};
                5'd8: if (io_wr) begin
                          mem_we <= 1'b0; mem_req <= 1'b1; mem_busy <= 1'b1;
                      end else io_rdata <= {mem_busy, 23'd0, mem_rd};
                5'd4: if (io_wr) begin
                          run <= cpu_wdata[0]; cfg_ram64 <= cpu_wdata[1];
                          cfg_rom_ext <= cpu_wdata[2]; rom_bad <= cpu_wdata[3];
                          sd_error <= cpu_wdata[4]; sd_ready <= cpu_wdata[5];
                          bus_req <= cpu_wdata[6];
                          cfg_ram_sz <= cpu_wdata[10:8]; cfg_card_sz <= cpu_wdata[14:12];
                      end else io_rdata <= {17'd0, cfg_card_sz, 1'b0, cfg_ram_sz, cpu_off, bus_grant, sd_ready, sd_error, rom_bad,
                                             cfg_rom_ext, cfg_ram64, run};
                5'd5: if (io_wr) begin
                          tx_sh <= {1'b1, cpu_wdata[7:0], 1'b0};
                          tx_bits <= 4'd10; tx_cnt <= BAUD_DIV[15:0] - 16'd1;
                      end else io_rdata <= {tx_busy, 31'd0};
                5'd6: io_rdata <= cycles;
                5'd7: if (io_wr) begin
                          ep_ack <= cpu_wdata[0]; ep_lines <= cpu_wdata[7:4];
                      end else io_rdata <= {15'd0, ep_xout, ep_eoh, ep_eol};
                5'd9: if (io_wr) begin
                          ovl_we <= 1'b1; ovl_waddr <= cpu_wdata[18:8]; ovl_wdata <= cpu_wdata[7:0];
                      end
                5'd10: if (io_wr) begin
                          ui_menu <= cpu_wdata[0];
                          if (cpu_wdata[1]) menu_flag <= 1'b0;
                          if (cpu_wdata[8]) begin bright_set <= 1'b1; bright_val <= cpu_wdata[7:4]; end
                          if (cpu_wdata[11]) begin speed_set <= 1'b1; speed_val <= cpu_wdata[10:9]; end
                          if (cpu_wdata[12]) keyboard_jp <= cpu_wdata[13];
                      end else io_rdata <= {18'd0, keyboard_jp, 2'd0, speed_cur, 1'b0, bright_cur, 2'd0, menu_flag, ui_menu};
                5'd11: io_rdata <= {23'd0, rxn != 5'd0, rxq[rxr]};
                5'd12: io_rdata <= keys_in[31:0];
                5'd13: io_rdata <= keys_in[63:32];
                5'd14: io_rdata <= keys_in[95:64];
                default: ;
                endcase
            end
        end
    end

    // RAM は同期読み出しの出力をそのまま返す
    assign cpu_rdata = rd_ram ? ram_q : io_rdata;
endmodule
