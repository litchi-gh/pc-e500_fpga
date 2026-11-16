// 内蔵 RAM と RAM カードの保存と復元。
//
// 本物の PC-E500 は電池で RAM を保つ。ここでは USB を抜くと消えるので、
// SDRAM 上の内蔵 RAM と RAM カードを microSD のファイルに写しておく。
// SDRAM 上の置き場所は CPU から見た番地そのまま（rtl/bus/membus.v）:
//   内蔵 RAM : C0000 - 容量 から（32KB なら B8000-BFFFF）
//   RAM カード: 40000 から
//
//   ファイル: 内蔵 RAM は PC-E500.RAM / PC-E650.RAM、カードは RAMCARD.RAM
//   復元: 起動時、ファイルがあって大きさが設定と同じなら読み込む。
//         無い・大きさが違うときは内蔵 RAM は 0、カードは FF（新品のカード）で埋める。
//         ROM は RAM の中身が正しければ消さずに使う（参照エミュレータで確かめた）。
//         中身が無効なら ROM が「NEW CARD」と出すので PF1 で初期化する
//   保存: SC62015 が OFF になって 0.2 秒たったら書く（Ctrl-O・自動電源断・OFF 命令）。
//         前回と同じ中身なら書かない。一度 .TMP に書いてから付け替えるので、
//         書いている途中で電源が切れても前のファイルが残る。
//
// 保存中は SDRAM を借りるので、SC62015 が ON で起こされても RAM の読み出しが
// 少し待たされるだけで、中身は壊れない（書き込みは ext_port の FIFO に溜まる）。
#include "hw.h"
#include "ramsave.h"
#include "fatfs/ff.h"

uint32_t sys_bits;
static uint8_t buf[512];

struct region {
    uint32_t    base, size;           // size = 0 なら無し
    uint8_t     fill;                 // ファイルが無いときに埋める値
    const char *name, *tmp;
    uint32_t    sum;
    int         have_sum;
};
static struct region rg[2];           // [0] 内蔵 RAM、[1] RAM カード

void sys_set(uint32_t v) { sys_bits = v; SYS_CTRL = v; }

void sdram_write(uint32_t addr, const uint8_t *p, uint32_t n) {
    while (MEM_DATA & MEM_BUSY) ;
    MEM_ADDR = addr;
    while (n--) {
        while (MEM_DATA & MEM_BUSY) ;
        MEM_DATA = *p++;                 // 書き終わると番地が 1 進む
    }
    while (MEM_DATA & MEM_BUSY) ;
}

void sdram_read(uint32_t addr, uint8_t *p, uint32_t n) {
    while (MEM_DATA & MEM_BUSY) ;
    MEM_ADDR = addr;
    while (n--) {
        MEM_READ = 0;                    // 読み終わると番地が 1 進む
        uint32_t v;
        while ((v = MEM_READ) & MEM_BUSY) ;
        *p++ = (uint8_t)v;
    }
}

static uint32_t sum_add(uint32_t s, const uint8_t *p, uint32_t n) {
    while (n--) s = s * 33u + *p++;
    return s;
}

static void fill(struct region *r) {
    for (uint32_t i = 0; i < sizeof buf; i++) buf[i] = r->fill;
    for (uint32_t a = 0; a < r->size; a += sizeof buf) sdram_write(r->base + a, buf, sizeof buf);
}

static void restore(struct region *r) {
    r->have_sum = 0;
    if (!r->size) return;
    fill(r);
    FIL f;
    log_puts("RAM: "); log_puts(r->name);
    if (f_open(&f, r->name, FA_READ) != FR_OK) { log_puts(" none, cleared\n"); return; }
    if (f_size(&f) != r->size) { f_close(&f); log_puts(" size mismatch, cleared\n"); return; }
    uint32_t s = 5381;
    for (uint32_t a = 0; a < r->size; a += sizeof buf) {
        UINT got;
        if (f_read(&f, buf, sizeof buf, &got) != FR_OK || got != sizeof buf) {
            f_close(&f); fill(r); log_puts(" read error, cleared\n");
            return;
        }
        sdram_write(r->base + a, buf, sizeof buf);
        s = sum_add(s, buf, sizeof buf);
    }
    f_close(&f);
    r->sum = s; r->have_sum = 1;
    log_puts(" restored\n");
}

void ram_restore(int e650, uint32_t int_kb, uint32_t card_kb) {
    rg[0].size = int_kb * 1024u;
    rg[0].base = 0xC0000u - rg[0].size;
    rg[0].fill = 0x00;
    rg[0].name = e650 ? "PC-E650.RAM" : "PC-E500.RAM";
    rg[0].tmp  = e650 ? "PC-E650.TMP" : "PC-E500.TMP";
    rg[1].size = card_kb * 1024u;
    rg[1].base = 0x40000u;
    rg[1].fill = 0xFF;
    rg[1].name = "RAMCARD.RAM";
    rg[1].tmp  = "RAMCARD.TMP";
    restore(&rg[0]);
    restore(&rg[1]);
}

// SDRAM を借りる / 返す
static int borrow(void) {
    sys_set(sys_bits | SYS_BUSREQ);
    uint32_t t0 = now();
    while (!(SYS_CTRL & SYS_GRANT)) if (now() - t0 > ms_to_clk(1000)) { sys_set(sys_bits & ~SYS_BUSREQ); return 0; }
    return 1;
}
static void give_back(void) { sys_set(sys_bits & ~SYS_BUSREQ); }

static void save(struct region *r) {
    if (!r->size) return;
    uint32_t t0 = now();
    if (!borrow()) { log_puts("RAM: bus busy, not saved\n"); return; }
    // 中身が前回と同じなら書かない
    uint32_t s = 5381;
    for (uint32_t a = 0; a < r->size; a += sizeof buf) {
        sdram_read(r->base + a, buf, sizeof buf);
        s = sum_add(s, buf, sizeof buf);
    }
    if (r->have_sum && s == r->sum) { give_back(); return; }

    // 書き出しの間は借りっぱなしにする（ファイルと保存の合計が食い違わないように）
    FIL f;
    int ok = f_open(&f, r->tmp, FA_WRITE | FA_CREATE_ALWAYS) == FR_OK;
    for (uint32_t a = 0; ok && a < r->size; a += sizeof buf) {
        UINT n;
        sdram_read(r->base + a, buf, sizeof buf);
        ok = f_write(&f, buf, sizeof buf, &n) == FR_OK && n == sizeof buf;
    }
    give_back();
    if (ok) ok = f_close(&f) == FR_OK; else f_close(&f);
    if (ok) {
        f_unlink(r->name);
        ok = f_rename(r->tmp, r->name) == FR_OK;
    }
    log_puts("RAM: "); log_puts(r->name);
    if (ok) {
        r->sum = s; r->have_sum = 1;
        log_puts(" saved in "); log_dec((now() - t0) / (CLK_HZ / 1000)); log_puts(" ms\n");
    } else {
        log_puts(" save failed\n");
    }
}

// いまの内蔵 RAM とカードをすぐ保存する（メンテナンスメニューで再起動する前）
void ram_save_now(void) { save(&rg[0]); save(&rg[1]); }

void ram_service(void) {
    static int prev_off, pending;
    static uint32_t t_off;
    int off = (SYS_CTRL & SYS_CPUOFF) != 0;
    if (off && !prev_off) { pending = 1; t_off = now(); }
    if (!off) pending = 0;
    prev_off = off;
    if (pending && now() - t_off >= ms_to_clk(200)) { pending = 0; save(&rg[0]); save(&rg[1]); }
}
