// HID の報告を入れて、キー行列のストローブ読み出しまでを見る最上位。
module hid_test_top (
    input  wire       clk,
    input  wire       rst_n,
    input  wire       keyboard_jp,

    input  wire [1:0] typ,
    input  wire       report,
    input  wire [7:0] key_modifiers,
    input  wire [7:0] key1, key2, key3, key4,

    input  wire [7:0] kol,
    input  wire [7:0] koh,
    output wire [7:0] ki,
    output wire       any_key,
    output wire       break_key
);
    wire [95:0] keys;

    hid_to_matrix #(.CLK_HZ(1000)) u_hid (
        .clk(clk), .rst_n(rst_n),
        .keyboard_jp(keyboard_jp),
        .typ(typ), .report(report), .key_modifiers(key_modifiers),
        .key1(key1), .key2(key2), .key3(key3), .key4(key4),
        .keys(keys));

    key_matrix u_matrix (
        .kol(kol), .koh(koh), .keys_a(keys), .keys_b(96'd0),
        .ki(ki), .any_key(any_key), .break_key(break_key));
endmodule
