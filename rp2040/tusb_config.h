// TinyUSB の設定。ネイティブの USB（rhport 0）1 つを、挿された相手でデバイスかホストに使い分ける
// （main.c）。デバイスは PC への USB シリアル（CDC 1 つ）、ホストはキーボード。
// 両方を組み込んでおき、起動時に tud_init(0) か tuh_init(0) のどちらかだけを呼ぶ。
#pragma once

#define CFG_TUSB_MCU            OPT_MCU_RP2040
#define CFG_TUSB_OS             OPT_OS_PICO
#define CFG_TUSB_DEBUG          0
#define CFG_TUSB_MEM_ALIGN      __attribute__((aligned(4)))

// ---- デバイス（PC を挿したとき）------------------------------------------------
#define CFG_TUD_ENABLED         1
#define CFG_TUD_ENDPOINT0_SIZE  64
#define CFG_TUD_CDC             1
#define CFG_TUD_CDC_RX_BUFSIZE  256
#define CFG_TUD_CDC_TX_BUFSIZE  256
#define CFG_TUD_CDC_EP_BUFSIZE  64

// ---- ホスト（キーボードを挿したとき）--------------------------------------------
#define CFG_TUH_ENABLED             1
#define CFG_TUH_ENUMERATION_BUFSIZE 256
#define CFG_TUH_HUB                 1                  // ハブ越しのキーボードも
#define CFG_TUH_DEVICE_MAX          (CFG_TUH_HUB ? 4 : 1)
#define CFG_TUH_HID                 4                  // 複合機器（キーボード + マウスなど）も受ける
#define CFG_TUH_HID_EPIN_BUFSIZE    64
#define CFG_TUH_HID_EPOUT_BUFSIZE   64
