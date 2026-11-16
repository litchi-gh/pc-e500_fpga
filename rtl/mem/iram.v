// 内蔵 RAM。PC-E500 は 32KB、PC-E650 は 64KB。
// どちらも BSRAM に載る大きさなので、外部メモリを使わずに済む。
// 読み出しは 1 サイクル遅れる（同期読み出し）。
module iram (
    input  wire        clk,
    input  wire [15:0] addr,
    input  wire        we,
    input  wire [7:0]  din,
    output reg  [7:0]  dout
);
    reg [7:0] mem [0:65535];

    always @(posedge clk) begin
        if (we) mem[addr] <= din;
        dout <= mem[addr];
    end
endmodule
