// microSD を SPI モードで読み書きする。
//
// 初期化は 400kHz、終わったら 12MHz に上げる。SDSC（バイト番地）と
// SDHC/SDXC（ブロック番地）の両方に対応する。1 回に 1 セクタずつ扱う。
#include "sd.h"
#include "hw.h"

#define DIV_SLOW  29   // 24MHz / (2 * 30) = 400kHz
#define DIV_FAST  0    // 24MHz / 2 = 12MHz

static int      cs_on;
static uint32_t div_now = DIV_SLOW;
static int      block_addr;   // 1: SDHC/SDXC（番地がブロック単位）

static void spi_ctrl(void) { SPI_CTRL = (div_now << 8) | (uint32_t)cs_on; }

static uint8_t xfer(uint8_t b) {
    SPI_DATA = b;
    while (SPI_CTRL & 0x80000000u) ;
    return (uint8_t)SPI_DATA;
}

static void deselect(void) { cs_on = 0; spi_ctrl(); xfer(0xff); }

// カードが忙しくなくなる（0xFF を返す）まで待つ
static int wait_ready(uint32_t ms) {
    uint32_t t0 = now(), lim = ms_to_clk(ms);
    do { if (xfer(0xff) == 0xff) return 1; } while (now() - t0 < lim);
    return 0;
}

static int select(void) {
    cs_on = 1; spi_ctrl(); xfer(0xff);
    if (wait_ready(500)) return 1;
    deselect();
    return 0;
}

// コマンドを送り R1 を返す。ACMD は CMD55 を先に送る。
static uint8_t cmd(uint8_t c, uint32_t arg) {
    if (c & 0x80) {
        c &= 0x7f;
        uint8_t r = cmd(55, 0);
        if (r > 1) return r;
    }
    deselect();
    if (!select()) return 0xff;
    xfer(0x40 | c);
    xfer(arg >> 24); xfer(arg >> 16); xfer(arg >> 8); xfer(arg);
    xfer(c == 0 ? 0x95 : c == 8 ? 0x87 : 0x01);
    uint8_t r;
    for (int i = 0; i < 10; i++) { r = xfer(0xff); if (!(r & 0x80)) break; }
    return r;
}
#define ACMD(n) (0x80 | (n))

int sd_init(void) {
    div_now = DIV_SLOW; cs_on = 0; spi_ctrl();
    for (int i = 0; i < 10; i++) xfer(0xff);          // 80 クロック以上、CS を上げたまま
    // リセットボタンなどでカードの電源が切れずにやり直したとき、カードが書きかけの
    // セクタのデータを待っていることがある。0xFF を 1 セクタぶん以上送って終わらせる
    // （CRC が合わないので書き込みは捨てられる）。普段のカードには何も起きない。
    cs_on = 1; spi_ctrl();
    for (int i = 0; i < 520; i++) xfer(0xff);
    cs_on = 0; spi_ctrl();
    xfer(0xff);

    int ok = 0;
    if (cmd(0, 0) == 1) {
        uint32_t t0 = now(), lim = ms_to_clk(1000);
        if (cmd(8, 0x1aa) == 1) {                     // SD v2
            uint8_t ocr[4];
            for (int i = 0; i < 4; i++) ocr[i] = xfer(0xff);
            if (ocr[2] == 0x01 && ocr[3] == 0xaa) {
                while (now() - t0 < lim && cmd(ACMD(41), 1u << 30)) ;
                if (now() - t0 < lim && cmd(58, 0) == 0) {
                    for (int i = 0; i < 4; i++) ocr[i] = xfer(0xff);
                    block_addr = (ocr[0] & 0x40) != 0;
                    ok = 1;
                }
            }
        } else {                                      // SD v1
            while (now() - t0 < lim && cmd(ACMD(41), 0)) ;
            if (now() - t0 < lim && cmd(16, 512) == 0) { block_addr = 0; ok = 1; }
        }
    }
    deselect();
    if (ok) { div_now = DIV_FAST; spi_ctrl(); }
    return ok;
}

int sd_read(uint32_t lba, uint8_t *buf) {
    int ok = 0;
    if (cmd(17, block_addr ? lba : lba * 512) == 0) {
        uint32_t t0 = now(), lim = ms_to_clk(200);
        uint8_t t;
        do { t = xfer(0xff); } while (t == 0xff && now() - t0 < lim);
        if (t == 0xfe) {
            for (int i = 0; i < 512; i++) buf[i] = xfer(0xff);
            xfer(0xff); xfer(0xff);                   // CRC は見ない
            ok = 1;
        }
    }
    deselect();
    return ok;
}

int sd_write(uint32_t lba, const uint8_t *buf) {
    int ok = 0;
    if (cmd(24, block_addr ? lba : lba * 512) == 0) {
        xfer(0xff);
        xfer(0xfe);
        for (int i = 0; i < 512; i++) xfer(buf[i]);
        xfer(0xff); xfer(0xff);                       // CRC（見られない）
        if ((xfer(0xff) & 0x1f) == 0x05 && wait_ready(500)) ok = 1;
    }
    deselect();
    return ok;
}

int sd_sync(void) {
    int ok = select();
    deselect();
    return ok;
}
