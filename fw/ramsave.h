#pragma once
#include <stdint.h>

extern uint32_t sys_bits;                 // SYS_CTRL に最後に書いた値
void sys_set(uint32_t v);                 // SYS_CTRL に書く（sys_bits も更新）

void sdram_write(uint32_t addr, const uint8_t *p, uint32_t n);
void sdram_read(uint32_t addr, uint8_t *p, uint32_t n);

void ram_restore(int e650, uint32_t int_kb, uint32_t card_kb);   // 起動時。ファイルがあれば読む
void ram_service(void);
void ram_save_now(void);                  // いますぐ保存する（中身が前回と同じなら書かない）                   // 待機中に呼ぶ。OFF になったら保存する
