// RP2040-Zero のピン（docs/SERIAL.md）。端のピン（GP0〜GP15、GP26〜GP29）だけを使う。
// USB は基板の USB-C（ネイティブ）を、PC かキーボードかで使い分ける（main.c）。
#pragma once

// FPGA とのつなぎ（UART0）
#define LINK_UART      uart0
#define PIN_LINK_TX    0    // → FPGA 31 番（link_rx、J6-14）
#define PIN_LINK_RX    1    // ← FPGA 42 番（link_tx）

// 基板の WS2812（RP2040-Zero は GP16）。様子を出す（main.c）
#define PIN_STATUS_LED 16
