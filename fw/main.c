// 周辺用 RISC-V のファームウェア。
//
// 起動
//   1. SDRAM の初期化を待つ
//   2. microSD の FAT をマウントし、ROM ファイルを探す
//        PC-E500.ROM（256KB）→ PC-E500
//        PC-E650.ROM（384KB）→ PC-E650（PC-E500.ROM が無いとき）
//      先頭に 16 バイトの SAVEM ヘッダが付いたもの（+16 バイト）も受け付ける
//   3. CPU のアドレスと同じ位置へ SDRAM に書く
//        PC-E500 : 256KB → C0000
//        PC-E650 : 先頭 128KB → 20000、続く 256KB → C0000
//   4. CONFIG.TXT（無くてよい）でメモリの大きさを決める
//        RAM=32     内蔵 RAM（KB）。PC-E500 は 8/16/32/64/128/256（既定 32）、
//                   PC-E650 は 64/128/256（既定 64）
//        CARD=64    RAM カード（KB）。0（既定、無し）/8/16/32/64/128/256
//        BRIGHT=7   OLED の明るさ 0〜15（既定 7）。メンテナンスメニュー（menu.c）でも変えられる
//        SPEED=1    CPU の速度倍率 1 / 2 / 4（既定 1）。BEEP は速くすると音が高くなる
//        KEYBOARD=JP USB キーボード配列 JP / US（既定 JP）
//   5. 内蔵 RAM とカードを、保存ファイル（PC-E500.RAM・RAMCARD.RAM）か 0 / FF で埋めて、
//      SC62015 を走らせる。以後、OFF になるたびに保存する（ramsave.c）
//
// 失敗したら SYS_CTRL のエラービットを立てて止まる（LED5 が点く）。
// 起動後は CE-140F（ce140f.c）として、SD の CE140F フォルダを X: ドライブにする。
// 経過は UART（115200bps）に出す。
#include "hw.h"
#include "fatfs/ff.h"
#include "ce140f.h"
#include "ramsave.h"
#include "menu.h"

struct machine_cfg mcfg;

static FATFS fs;
static FIL   rom;
static uint8_t buf[512];

// ROM ファイルの n バイトを SDRAM の addr から書く
static int copy_rom(uint32_t addr, uint32_t n) {
    while (n) {
        UINT want = n < sizeof buf ? n : sizeof buf, got;
        if (f_read(&rom, buf, want, &got) != FR_OK || got != want) return 0;
        sdram_write(addr, buf, got);
        addr += got; n -= got;
    }
    return 1;
}

// CONFIG.TXT を読む。行ごとに「名前=数」。大文字小文字は問わず、# から後は無視する。
// 知らない名前・合わない値は無視して既定のままにする。
uint32_t size_code(uint32_t kb) {         // 8,16,...,256 → 0..5、それ以外は 7
    for (uint32_t c = 0; c < 6; c++) if (kb == (8u << c)) return c;
    return 7;
}

static int value_end(char c) { return !c || c == ' ' || c == '\t' || c == '\r' || c == '\n' || c == '#'; }

static void read_config(int e650, uint32_t *int_kb, uint32_t *card_kb, uint32_t *bright, uint32_t *speed,
                        uint32_t *keyboard_jp) {
    FIL f;
    UINT n;
    if (f_open(&f, "CONFIG.TXT", FA_READ) != FR_OK) return;
    if (f_read(&f, buf, sizeof buf - 1, &n) != FR_OK) n = 0;
    f_close(&f);
    buf[n] = 0;
    // 文字コードは ASCII の範囲だけ見る（UTF-8・Shift_JIS ともコメントに日本語を書いてよい）。
    // メモ帳の「UTF-8 (BOM 付き)」で保存すると先頭に EF BB BF が付くので飛ばす
    char *p = (char *)buf;
    if (n >= 3 && buf[0] == 0xEF && buf[1] == 0xBB && buf[2] == 0xBF) p += 3;
    while (*p) {
        char key[12];
        uint32_t k = 0, v = 0;
        int digits = 0;
        while (*p == ' ' || *p == '\t') p++;
        while (*p && *p != '=' && *p != '\n' && *p != '#') {
            char c = *p++;
            if (c >= 'a' && c <= 'z') c -= 32;
            if (c != ' ' && c != '\t' && c != '\r' && k < sizeof key - 1) key[k++] = c;
        }
        key[k] = 0;
        int is_keyboard = k == 8 && key[0] == 'K' && key[1] == 'E' && key[2] == 'Y' && key[3] == 'B' &&
                          key[4] == 'O' && key[5] == 'A' && key[6] == 'R' && key[7] == 'D';
        if (*p == '=') {
            p++;
            while (*p == ' ' || *p == '\t') p++;
            if (is_keyboard && (p[0] == 'J' || p[0] == 'j') && (p[1] == 'P' || p[1] == 'p') && value_end(p[2])) {
                v = 1; digits = 1;
            } else if (is_keyboard && (p[0] == 'U' || p[0] == 'u') && (p[1] == 'S' || p[1] == 's') && value_end(p[2])) {
                v = 0; digits = 1;
            } else while (*p >= '0' && *p <= '9') { v = v * 10 + (uint32_t)(*p++ - '0'); digits++; }
        }
        while (*p && *p != '\n') p++;           // 行の残り（コメントなど）
        if (*p) p++;
        if (!digits) continue;
        int is_ram = key[0] == 'R' && key[1] == 'A' && key[2] == 'M' && !key[3];
        int is_card = key[0] == 'C' && key[1] == 'A' && key[2] == 'R' && key[3] == 'D' && !key[4];
        int is_bright = key[0] == 'B' && key[1] == 'R' && key[2] == 'I' && key[3] == 'G' &&
                        key[4] == 'H' && key[5] == 'T' && !key[6];
        int is_speed = key[0] == 'S' && key[1] == 'P' && key[2] == 'E' && key[3] == 'E' &&
                       key[4] == 'D' && !key[5];
        if (is_ram && size_code(v) != 7 && (!e650 || v >= 64)) *int_kb = v;
        else if (is_card && (v == 0 || size_code(v) != 7)) *card_kb = v;
        else if (is_bright && v <= 15) *bright = v;
        else if (is_speed && (v == 1 || v == 2 || v == 4)) *speed = v == 4 ? 2 : v - 1;
        else if (is_keyboard && v <= 1) *keyboard_jp = v;
        else if (is_ram || is_card || is_bright || is_speed || is_keyboard) { log_puts("CONFIG: bad value "); log_dec(v); log_puts("\n"); }
    }
}

// 内蔵 RAM とカードを保存ファイルで埋めて（ramsave.c）、SC62015 を走らせる。
// メンテナンスメニューで容量を変えたときも、SC62015 を止めてからここを呼び直す
void machine_start(void) {
    log_puts("RAM "); log_dec(mcfg.int_kb); log_puts("KB, card "); log_dec(mcfg.card_kb); log_puts("KB\n");
    ram_restore(mcfg.e650, mcfg.int_kb, mcfg.card_kb);
    sys_set(SYS_SD_READY | SYS_RUN | (mcfg.e650 ? SYS_RAM64 | SYS_ROM_EXT : 0) |
            SYS_RAMSZ(size_code(mcfg.int_kb)) |
            SYS_CARDSZ(mcfg.card_kb ? size_code(mcfg.card_kb) + 1 : 0));
}

static void stop(uint32_t sys, const char *why) {
    sys_set(sys);
    log_puts("STOP: "); log_puts(why); log_puts("\n");
    for (;;) ;
}

int main(void) {
    log_puts("\nPC-E500 fw " __DATE__ " " __TIME__ "  (menu: F11 / F10)\n");
    while (!(MEM_DATA & MEM_READY)) ;

    FRESULT r = f_mount(&fs, "", 1);
    if (r != FR_OK) { log_puts("mount "); log_dec(r); log_puts("\n"); stop(SYS_SD_ERR, "SD/FAT"); }
    sys_set(SYS_SD_READY);

    int e650 = 0;
    if (f_open(&rom, "PC-E500.ROM", FA_READ) != FR_OK) {
        if (f_open(&rom, "PC-E650.ROM", FA_READ) != FR_OK)
            stop(SYS_SD_READY | SYS_ROM_BAD, "no PC-E500.ROM / PC-E650.ROM");
        e650 = 1;
    }
    uint32_t size = f_size(&rom), want = e650 ? 384u * 1024 : 256u * 1024;
    if (size == want + 16) f_lseek(&rom, 16);          // SAVEM ヘッダを読み飛ばす
    else if (size != want) stop(SYS_SD_READY | SYS_ROM_BAD, "ROM size");
    log_puts(e650 ? "PC-E650.ROM " : "PC-E500.ROM "); log_dec(size); log_puts("\n");

    uint32_t t0 = now();
    int ok = e650 ? copy_rom(0x20000, 128u * 1024) && copy_rom(0xC0000, 256u * 1024)
                  : copy_rom(0xC0000, 256u * 1024);
    f_close(&rom);
    if (!ok) stop(SYS_SD_READY | SYS_ROM_BAD, "ROM read");
    while (MEM_DATA & MEM_BUSY) ;
    log_puts("loaded in "); log_dec((now() - t0) / (CLK_HZ / 1000)); log_puts(" ms\n");

    // メモリの大きさと OLED の明るさ（CONFIG.TXT）
    mcfg.e650 = e650;
    mcfg.int_kb = e650 ? 64 : 32;
    mcfg.card_kb = 0;
    mcfg.bright = 7;
    mcfg.speed = 0;
    mcfg.keyboard_jp = 1;
    read_config(e650, &mcfg.int_kb, &mcfg.card_kb, &mcfg.bright, &mcfg.speed, &mcfg.keyboard_jp);
    bright_apply(mcfg.bright);
    speed_apply(mcfg.speed);
    keyboard_apply(mcfg.keyboard_jp);
    machine_start();

    ce140f_run();                                      // 以後は CE-140F として動く
}
