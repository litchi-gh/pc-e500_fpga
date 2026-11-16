// FPGA とのつなぎ（rtl/io/rp_link.v と対）。UART 1Mbps 8N1。
// 1 つの知らせは 2 バイト: {1, 種類[5:0], データ bit7}、{0, データ bit6-0}
#pragma once
#include <stdbool.h>
#include <stdint.h>

// RP2040 → FPGA
enum {
    LINK_TO_COM_DATA = 0x01,   // COM: へ（PC → ポケコン）
    LINK_TO_LINES    = 0x02,   // bit0 = CS、bit1 = CD
    LINK_TO_HOLD     = 0x03,   // bit0 = 1 でポケコンからの送り出しを止める
    LINK_TO_KB0      = 0x08,   // キーボードの報告 0〜7 バイト目（0x08〜0x0F）
};
// FPGA → RP2040
enum {
    LINK_FROM_COM_DATA = 0x01, // COM: から（ポケコン → PC）
    LINK_FROM_UCR      = 0x02, // UART の設定（bit6-4 = 0 なら閉じている）
    LINK_FROM_LINES    = 0x03, // bit0 = RS、bit1 = RR、bit2 = ER
    LINK_FROM_READY    = 0x04, // bit0 = 1 なら COM: へ送ってよい
};

void link_init(void);
void link_send(uint8_t type, uint8_t data);
// 届いた知らせを 1 つ取り出す。無ければ false
bool link_poll(uint8_t *type, uint8_t *data);
