#pragma once
#include <stdint.h>

// 起動時の設定（CONFIG.TXT）。main.c が持ち、メンテナンスメニューが変える
struct machine_cfg {
    int      e650;         // PC-E650 の ROM
    uint32_t int_kb;       // 内蔵 RAM（KB）
    uint32_t card_kb;      // RAM カード（KB、0 = 無し）
    uint32_t bright;       // OLED の明るさ 0〜15
    uint32_t speed;        // CPU の速度 0 = x1、1 = x2、2 = x4
    uint32_t keyboard_jp;  // USB キーボード配列 0 = US、1 = JP109
};
extern struct machine_cfg mcfg;

uint32_t size_code(uint32_t kb);   // main.c: 8,16,...,256 → 0..5、それ以外は 7
void machine_start(void);          // main.c: RAM を戻して SC62015 を走らせる

void bright_apply(uint32_t b);     // OLED の明るさを変える（メニューの外）
void speed_apply(uint32_t s);      // CPU の速度を変える（メニューの外）
void keyboard_apply(uint32_t jp);  // USB キーボード配列を変える（メニューの外）
void speed_hold(int x1);           // 1: いまだけ x1 にする（CE-140F の転送中）、0: 元に戻す
void menu_service(void);           // 待機中に呼ぶ。USB / シリアルの F11（F10）/ メニューボタンで開く
