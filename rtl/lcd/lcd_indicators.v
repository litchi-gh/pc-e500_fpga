// OLED左端16x64ドット用。本文は縮めず、ROMが更新した実際の状態だけを点灯する。
// symbols = {s5,s4,s0}, e500_symbols(index=5,4,0) と同じ並び。
// y=0..59: 3x5文字 / 6ドット行送り。x=15は本文との間の空白。
// y=60..63: 3x4の P=PRINT, E=error, B=BATT。
module lcd_indicators (
    input wire [3:0] x,
    input wire [5:0] y,
    input wire [23:0] symbols,
    output reg dot
);
    wire [7:0] s0 = symbols[7:0];
    wire [7:0] s4 = symbols[15:8];
    wire [7:0] s5 = symbols[23:16];
    reg [3:0] slot;
    reg [5:0] row;
    reg [31:0] label;
    reg active;
    reg [7:0] ch;
    reg [14:0] glyph;
    reg [2:0] line_bits;
    reg [3:0] small_x;
    reg [11:0] small_glyph;

    function [14:0] font(input [7:0] c);
        begin
            case (c)
                "A": font=15'b010_101_111_101_101;
                "B": font=15'b110_101_110_101_110;
                "C": font=15'b011_100_100_100_011;
                "D": font=15'b110_101_101_101_110;
                "E": font=15'b111_100_110_100_111;
                "F": font=15'b111_100_110_100_100;
                "G": font=15'b011_100_101_101_011;
                "H": font=15'b101_101_111_101_101;
                "K": font=15'b101_101_110_101_101;
                "L": font=15'b100_100_100_100_111;
                "M": font=15'b101_111_111_101_101;
                "N": font=15'b101_111_111_111_101;
                "O": font=15'b010_101_101_101_010;
                "P": font=15'b110_101_110_100_100;
                "R": font=15'b110_101_110_101_101;
                "S": font=15'b011_100_010_001_110;
                "U": font=15'b101_101_101_101_111;
                "Y": font=15'b101_101_010_010_010;
                "2": font=15'b110_001_010_100_111;
                "n": font=15'b000_000_110_101_101;
                "d": font=15'b001_001_011_101_011;
                default: font=15'd0;
            endcase
        end
    endfunction

    always @(*) begin
        slot=4'd10; row=6'd0;
        if      (y <  6) begin slot=0; row=y; end
        else if (y < 12) begin slot=1; row=y-6'd6; end
        else if (y < 18) begin slot=2; row=y-6'd12; end
        else if (y < 24) begin slot=3; row=y-6'd18; end
        else if (y < 30) begin slot=4; row=y-6'd24; end
        else if (y < 36) begin slot=5; row=y-6'd30; end
        else if (y < 42) begin slot=6; row=y-6'd36; end
        else if (y < 48) begin slot=7; row=y-6'd42; end
        else if (y < 54) begin slot=8; row=y-6'd48; end
        else if (y < 60) begin slot=9; row=y-6'd54; end
        label="    "; active=1'b0;
        case (slot)
            0: begin label="BUSY"; active=s0[0]; end
            1: begin label="DBL "; active=s0[3]; end
            2: begin label="RUN "; active=s0[1]; end
            3: begin label="PRO "; active=s0[2]; end
            4: begin
                // DEG / RAD / G+RAD(=GRAD) は同じ角度単位欄にまとめる。
                // 非標準の複数ビット組合せも、D/G/Rの各文字で情報を残す。
                case (s5[4:2])
                    // 実ROMの通常RUN/PROではDEGとGが同時に立つ(0x18)。
                    3'b100, 3'b110: begin label="DEG "; active=1'b1; end
                    3'b001: begin label="RAD "; active=1'b1; end
                    3'b010: begin label="G   "; active=1'b1; end
                    3'b011: begin label="GRAD"; active=1'b1; end
                    default: begin
                        label={s5[4]?8'h44:8'h20,s5[3]?8'h47:8'h20,s5[2]?8'h52:8'h20,8'h20};
                        active=|s5[4:2];
                    end
                endcase
            end
            5: begin label="HYP "; active=s4[2]; end
            6: begin label="2ndF"; active=s4[4]; end
            7: begin label="CAPS"; active=s4[3]; end
            8: begin label="KANA"; active=s4[1]; end
            9: begin label="SML "; active=s4[0]; end
            default: ;
        endcase
        case (x[3:2])
            0: ch=label[31:24];
            1: ch=label[23:16];
            2: ch=label[15:8];
            default: ch=label[7:0];
        endcase
        glyph=font(ch);
        case (row)
            0: line_bits=glyph[14:12];
            1: line_bits=glyph[11:9];
            2: line_bits=glyph[8:6];
            3: line_bits=glyph[5:3];
            4: line_bits=glyph[2:0];
            default: line_bits=3'd0;
        endcase
        dot=active && (x[1:0] < 3) && line_bits[2'd2-x[1:0]];
        small_x=4'd15; small_glyph=12'd0;
        if (y >= 60) begin
            if (x < 4) begin small_x=x; if(s5[0]) small_glyph=12'b110_101_110_100; end
            else if (x >= 5 && x < 9) begin small_x=x-4'd5; if(s5[1]) small_glyph=12'b111_100_110_111; end
            else if (x >= 10 && x < 14) begin small_x=x-4'd10; if(s5[7]) small_glyph=12'b110_111_101_110; end
            case(y[1:0])
                0: line_bits=small_glyph[11:9];
                1: line_bits=small_glyph[8:6];
                2: line_bits=small_glyph[5:3];
                default: line_bits=small_glyph[2:0];
            endcase
            dot=(small_x < 3) && line_bits[2'd2-small_x[1:0]];
        end
    end
endmodule
