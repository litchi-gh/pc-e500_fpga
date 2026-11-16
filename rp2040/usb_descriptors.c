// PC から見た RP2040: USB シリアル（CDC）が 1 つ。ポケコンの COM: になる。
//
// VID / PID は TinyUSB の例と同じ試験用の値（個人の工作用。配るなら取り直すこと）。
#include "pico/unique_id.h"
#include "tusb.h"

#define USB_VID 0xCafe
#define USB_PID 0x4e50   // "PN"（PC-E500）

static const tusb_desc_device_t desc_device = {
    .bLength            = sizeof(tusb_desc_device_t),
    .bDescriptorType    = TUSB_DESC_DEVICE,
    .bcdUSB             = 0x0200,
    // CDC は IAD を使うので、複合機器の書き方にする
    .bDeviceClass       = TUSB_CLASS_MISC,
    .bDeviceSubClass    = MISC_SUBCLASS_COMMON,
    .bDeviceProtocol    = MISC_PROTOCOL_IAD,
    .bMaxPacketSize0    = CFG_TUD_ENDPOINT0_SIZE,
    .idVendor           = USB_VID,
    .idProduct          = USB_PID,
    .bcdDevice          = 0x0100,
    .iManufacturer      = 0x01,
    .iProduct           = 0x02,
    .iSerialNumber      = 0x03,
    .bNumConfigurations = 0x01,
};

const uint8_t *tud_descriptor_device_cb(void) {
    return (const uint8_t *)&desc_device;
}

enum { ITF_NUM_CDC = 0, ITF_NUM_CDC_DATA, ITF_NUM_TOTAL };

#define EPNUM_CDC_NOTIF 0x81
#define EPNUM_CDC_OUT   0x02
#define EPNUM_CDC_IN    0x82
#define CONFIG_TOTAL_LEN (TUD_CONFIG_DESC_LEN + TUD_CDC_DESC_LEN)

static const uint8_t desc_configuration[] = {
    TUD_CONFIG_DESCRIPTOR(1, ITF_NUM_TOTAL, 0, CONFIG_TOTAL_LEN, 0x00, 100),
    TUD_CDC_DESCRIPTOR(ITF_NUM_CDC, 4, EPNUM_CDC_NOTIF, 8, EPNUM_CDC_OUT, EPNUM_CDC_IN, 64),
};

const uint8_t *tud_descriptor_configuration_cb(uint8_t index) {
    (void)index;
    return desc_configuration;
}

static const char *const string_desc[] = {
    NULL,                 // 0: 言語（下で 0x0409 を返す）
    "pc-e500_fpga",       // 1: 製造者
    "PC-E500 COM:",       // 2: 製品
    NULL,                 // 3: シリアル番号（チップの固有番号から作る）
    "PC-E500 COM:",       // 4: CDC
};

static uint16_t desc_str[33];

const uint16_t *tud_descriptor_string_cb(uint8_t index, uint16_t langid) {
    (void)langid;
    size_t n;
    if (index == 0) {
        desc_str[1] = 0x0409;
        n = 1;
    } else if (index == 3) {
        char serial[2 * 8 + 1];
        pico_get_unique_board_id_string(serial, sizeof serial);
        for (n = 0; serial[n]; n++) desc_str[1 + n] = (uint8_t)serial[n];
    } else {
        if (index >= sizeof string_desc / sizeof string_desc[0] || !string_desc[index]) return NULL;
        const char *s = string_desc[index];
        for (n = 0; s[n] && n < 32; n++) desc_str[1 + n] = (uint8_t)s[n];
    }
    desc_str[0] = (uint16_t)((TUSB_DESC_STRING << 8) | (2 * n + 2));
    return desc_str;
}
