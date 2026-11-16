// LCD の表示 RAM 512 バイト（コントローラ 1 個ぶん）。
//
// 真のデュアルポートにしてある。ポート A は CPU（HD61102 互換の読み書き）、
// ポート B は表示側の読み出し専用。表示側（SSD1322 ドライバ）は
// CPU と独立に読むので、VRAM をコントローラのロジックに埋め込まない。
// ポート B は別のクロックで動かせる。
module lcd_vram (
    input  wire       clka,
    input  wire [8:0] addra,
    input  wire       wea,
    input  wire [7:0] dina,
    output reg  [7:0] douta,

    input  wire       clkb,
    input  wire [8:0] addrb,
    output reg  [7:0] doutb
);
    reg [7:0] mem [0:511];

    // 書き込みの最中は douta を更新しない。else を外すと Gowin の DPB が
    // 持たない書き込みモード（read-before-write）になり、配置配線で弾かれる。
    // コントローラ側は読みと書きを同じサイクルに出さないので、これで困らない。
    always @(posedge clka) begin
        if (wea) mem[addra] <= dina;
        else     douta <= mem[addra];
    end

    always @(posedge clkb) begin
        doutb <= mem[addrb];
    end
endmodule
