// UART 送信（8N1）。uart_rx.v と対になる素直な作り。
module uart_tx #(
    parameter CLK_HZ = 27_000_000,
    parameter BAUD   = 115200
) (
    input  wire       clk,
    input  wire       rst_n,
    input  wire [7:0] din,
    input  wire       din_valid,     // busy が 0 のときに 1 サイクル立てる
    output wire       busy,
    output wire       tx
);
    localparam integer DIV = CLK_HZ / BAUD;

    reg [9:0]  sh;
    reg [3:0]  bits;
    reg [15:0] cnt;
    assign busy = bits != 4'd0;
    assign tx   = busy ? sh[0] : 1'b1;

    always @(posedge clk) begin
        if (!rst_n) begin
            sh <= 10'h3ff; bits <= 4'd0; cnt <= 16'd0;
        end else if (busy) begin
            if (cnt != 16'd0) cnt <= cnt - 16'd1;
            else begin
                cnt  <= DIV[15:0] - 16'd1;
                sh   <= {1'b1, sh[9:1]};
                bits <= bits - 4'd1;
            end
        end else if (din_valid) begin
            sh   <= {1'b1, din, 1'b0};
            bits <= 4'd10;
            cnt  <= DIV[15:0] - 16'd1;
        end
    end
endmodule
