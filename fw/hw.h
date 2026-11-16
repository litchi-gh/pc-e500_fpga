// 周辺用 RISC-V から見た I/O（rtl/fw/fw_soc.v と同じ番地）。RAM は 32KB。
#pragma once
#include <stdint.h>

#define IO(off) (*(volatile uint32_t *)(0x10000000u + (off)))

#define SPI_DATA   IO(0x00)   // W: 1 バイト送る  R: 受けたバイト
#define SPI_CTRL   IO(0x04)   // W: [0] CS, [15:8] 分周  R: [31] 送受信中
#define MEM_ADDR   IO(0x08)   // W: SDRAM の番地
#define MEM_DATA   IO(0x0c)   // W: 1 バイト書く  R: [31] 書き込み中, [30] SDRAM 初期化済み
#define SYS_CTRL   IO(0x10)   // 起動制御
#define UART_TX    IO(0x14)   // W: 1 バイト送る  R: [31] 送信中
#define TIMER      IO(0x18)   // R: クロック数
#define MEM_READ   IO(0x20)   // W: SDRAM から 1 バイト読む  R: [31] 読み書き中, [7:0] 読んだバイト

// メンテナンスメニュー（rtl/fw/fw_soc.v、fw/menu.c）
#define OVL        IO(0x24)   // W: [7:0] データ、[18:8] 番地。OLED の重ね表示 256x64
#define UI_CTRL    IO(0x28)   // W: [0] メニュー中、[1] 開く合図を消す、[8] 明るさを [7:4] に
                              // W: [11] 速度設定、[12] 配列設定、[13] JP=1 / US=0
                              // R: [0] メニュー中、[1] 開く合図、[7:4] 明るさ、[10:9] 速度、[13] 配列
#define UI_RX      IO(0x2c)   // R: [8] あり、[7:0] シリアル受信（メニュー中だけ）
#define KEYS0      IO(0x30)   // R: キー 0〜31 の押し下げ（本物のキーボード + USB）
#define KEYS1      IO(0x34)   // R: キー 32〜63
#define KEYS2      IO(0x38)   // R: キー 64〜95
#define UI_MENU      (1u << 0)
#define UI_REQ       (1u << 1)
#define UI_SET_BRIGHT (1u << 8)
#define UI_SET_SPEED  (1u << 11)  // CPU の速度を [10:9] に（0 = x1、1 = x2、2 = x4）
#define UI_SET_KEYBOARD (1u << 12) // USB キーボード配列を [13] に（0 = US、1 = JP）
#define UI_KEYBOARD_JP  (1u << 13)

#define CLK_HZ     24000000u

// SYS_CTRL のビット
#define SYS_RUN      (1u << 0)   // SC62015 を走らせる
#define SYS_RAM64    (1u << 1)   // 内蔵 RAM 64KB（PC-E650）
#define SYS_ROM_EXT  (1u << 2)   // ROM を 20000-3FFFF にも置く（PC-E650）
#define SYS_ROM_BAD  (1u << 3)   // ROM ファイルが無い・大きさが違う
#define SYS_SD_ERR   (1u << 4)   // SD を初期化できない・FAT が読めない
#define SYS_SD_READY (1u << 5)   // SD を初期化できた
#define SYS_BUSREQ   (1u << 6)   // W: SDRAM を借りる
#define SYS_GRANT    (1u << 6)   // R: 借りられた
#define SYS_CPUOFF   (1u << 7)   // R: SC62015 が OFF
#define SYS_RAMSZ(n) ((uint32_t)(n) << 8)    // 内蔵 RAM 0..5 = 8,16,32,64,128,256KB
#define SYS_CARDSZ(n) ((uint32_t)(n) << 12)  // RAM カード 0 = 無し、1..6 = 8..256KB

#define MEM_BUSY     (1u << 31)
#define MEM_READY    (1u << 30)

static inline uint32_t now(void) { return TIMER; }
static inline uint32_t ms_to_clk(uint32_t ms) { return ms * (CLK_HZ / 1000u); }

void log_puts(const char *s);
void log_hex(uint32_t v, int digits);
void log_dec(uint32_t v);
