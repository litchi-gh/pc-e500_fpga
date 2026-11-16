// メンテナンスメニュー。
//
//   開く: USB / シリアルの F11（F10 も可）、本物のキーボードのメニューボタン（KO11 x KI2 = キー 90）
//   表示: OLED（256x64 の重ね表示。6x8 の字で 42 文字 x 8 行）と UART（Tera Term）の両方
//   操作: ↑↓ で項目、←→ で値、ENTER で決定。
//         保存せずに戻る: ON/BRK・C·CE・メニューボタン（本体）、Esc・F10・F11・q（シリアル）
//   項目: 明るさ・CPU の速度・USB 配列（その場で反映）、内蔵 RAM、RAM カード、保存して戻る、保存せずに戻る
//
// メニュー中は SC62015 にキーが届かず（RTL）、シリアルの文字はここに来る。SC62015 は動いたまま。
// 保存は CONFIG.TXT を書き直す（RAM= / CARD= / BRIGHT= / SPEED= / KEYBOARD=。コメントなどは残らない）。
// 内蔵 RAM・カードの容量を変えたときは、いまの中身を保存してから SC62015 を止め、
// 新しい容量で起動し直す。容量が変わった方は空から始まる（ROM が NEW CARD と出すので PF1）。
#include "hw.h"
#include "menu.h"
#include "ramsave.h"
#include "fatfs/ff.h"

// ---- 字（5x7、ASCII 0x20〜0x7E。1 バイトが 1 列で、ビット 0 が上）-----------
static const uint8_t font[95][5] = {
    {0x00,0x00,0x00,0x00,0x00}, {0x00,0x00,0x5f,0x00,0x00}, {0x00,0x07,0x00,0x07,0x00}, // sp ! "
    {0x14,0x7f,0x14,0x7f,0x14}, {0x24,0x2a,0x7f,0x2a,0x12}, {0x23,0x13,0x08,0x64,0x62}, // # $ %
    {0x36,0x49,0x55,0x22,0x50}, {0x00,0x05,0x03,0x00,0x00}, {0x00,0x1c,0x22,0x41,0x00}, // & ' (
    {0x00,0x41,0x22,0x1c,0x00}, {0x14,0x08,0x3e,0x08,0x14}, {0x08,0x08,0x3e,0x08,0x08}, // ) * +
    {0x00,0x50,0x30,0x00,0x00}, {0x08,0x08,0x08,0x08,0x08}, {0x00,0x60,0x60,0x00,0x00}, // , - .
    {0x20,0x10,0x08,0x04,0x02}, {0x3e,0x51,0x49,0x45,0x3e}, {0x00,0x42,0x7f,0x40,0x00}, // / 0 1
    {0x42,0x61,0x51,0x49,0x46}, {0x21,0x41,0x45,0x4b,0x31}, {0x18,0x14,0x12,0x7f,0x10}, // 2 3 4
    {0x27,0x45,0x45,0x45,0x39}, {0x3c,0x4a,0x49,0x49,0x30}, {0x01,0x71,0x09,0x05,0x03}, // 5 6 7
    {0x36,0x49,0x49,0x49,0x36}, {0x06,0x49,0x49,0x29,0x1e}, {0x00,0x36,0x36,0x00,0x00}, // 8 9 :
    {0x00,0x56,0x36,0x00,0x00}, {0x08,0x14,0x22,0x41,0x00}, {0x14,0x14,0x14,0x14,0x14}, // ; < =
    {0x00,0x41,0x22,0x14,0x08}, {0x02,0x01,0x51,0x09,0x06}, {0x32,0x49,0x79,0x41,0x3e}, // > ? @
    {0x7e,0x11,0x11,0x11,0x7e}, {0x7f,0x49,0x49,0x49,0x36}, {0x3e,0x41,0x41,0x41,0x22}, // A B C
    {0x7f,0x41,0x41,0x22,0x1c}, {0x7f,0x49,0x49,0x49,0x41}, {0x7f,0x09,0x09,0x01,0x01}, // D E F
    {0x3e,0x41,0x41,0x51,0x32}, {0x7f,0x08,0x08,0x08,0x7f}, {0x00,0x41,0x7f,0x41,0x00}, // G H I
    {0x20,0x40,0x41,0x3f,0x01}, {0x7f,0x08,0x14,0x22,0x41}, {0x7f,0x40,0x40,0x40,0x40}, // J K L
    {0x7f,0x02,0x04,0x02,0x7f}, {0x7f,0x04,0x08,0x10,0x7f}, {0x3e,0x41,0x41,0x41,0x3e}, // M N O
    {0x7f,0x09,0x09,0x09,0x06}, {0x3e,0x41,0x51,0x21,0x5e}, {0x7f,0x09,0x19,0x29,0x46}, // P Q R
    {0x46,0x49,0x49,0x49,0x31}, {0x01,0x01,0x7f,0x01,0x01}, {0x3f,0x40,0x40,0x40,0x3f}, // S T U
    {0x1f,0x20,0x40,0x20,0x1f}, {0x7f,0x20,0x18,0x20,0x7f}, {0x63,0x14,0x08,0x14,0x63}, // V W X
    {0x03,0x04,0x78,0x04,0x03}, {0x61,0x51,0x49,0x45,0x43}, {0x00,0x00,0x7f,0x41,0x41}, // Y Z [
    {0x02,0x04,0x08,0x10,0x20}, {0x41,0x41,0x7f,0x00,0x00}, {0x04,0x02,0x01,0x02,0x04}, // \ ] ^
    {0x40,0x40,0x40,0x40,0x40}, {0x00,0x01,0x02,0x04,0x00}, {0x20,0x54,0x54,0x54,0x78}, // _ ` a
    {0x7f,0x48,0x44,0x44,0x38}, {0x38,0x44,0x44,0x44,0x20}, {0x38,0x44,0x44,0x48,0x7f}, // b c d
    {0x38,0x54,0x54,0x54,0x18}, {0x08,0x7e,0x09,0x01,0x02}, {0x08,0x14,0x54,0x54,0x3c}, // e f g
    {0x7f,0x08,0x04,0x04,0x78}, {0x00,0x44,0x7d,0x40,0x00}, {0x20,0x40,0x44,0x3d,0x00}, // h i j
    {0x00,0x7f,0x10,0x28,0x44}, {0x00,0x41,0x7f,0x40,0x00}, {0x7c,0x04,0x18,0x04,0x78}, // k l m
    {0x7c,0x08,0x04,0x04,0x78}, {0x38,0x44,0x44,0x44,0x38}, {0x7c,0x14,0x14,0x14,0x08}, // n o p
    {0x08,0x14,0x14,0x18,0x7c}, {0x7c,0x08,0x04,0x04,0x08}, {0x48,0x54,0x54,0x54,0x20}, // q r s
    {0x04,0x3f,0x44,0x40,0x20}, {0x3c,0x40,0x40,0x20,0x7c}, {0x1c,0x20,0x40,0x20,0x1c}, // t u v
    {0x3c,0x40,0x30,0x40,0x3c}, {0x44,0x28,0x10,0x28,0x44}, {0x0c,0x50,0x50,0x50,0x3c}, // w x y
    {0x44,0x64,0x54,0x4c,0x44}, {0x00,0x08,0x36,0x41,0x00}, {0x00,0x00,0x7f,0x00,0x00}, // z { |
    {0x00,0x41,0x36,0x08,0x00}, {0x02,0x01,0x02,0x04,0x02},                             // } ~
};

// ---- OLED の重ね表示（256x64、1 行 32 バイト、ビット 7 が左）---------------
#define COLS 42
static uint8_t fb[2048];

static void fb_clear(void) { for (int i = 0; i < 2048; i++) fb[i] = 0; }

static void fb_flush(void) {
    for (uint32_t i = 0; i < 2048; i++) OVL = (i << 8) | fb[i];
}

// row 行目（0〜7）に文字列を描く。inv なら白地に黒
static void draw_row(int row, const char *s, int inv) {
    int y0 = row * 8;
    if (inv) for (int i = y0 * 32; i < (y0 + 8) * 32; i++) fb[i] = 0xff;
    for (int i = 0; s[i] && i < COLS; i++) {
        int ch = (uint8_t)s[i];
        if (ch < 0x20 || ch > 0x7e) ch = '?';
        const uint8_t *g = font[ch - 0x20];
        int x0 = 2 + i * 6;
        for (int c = 0; c < 5; c++)
            for (int r = 0; r < 7; r++)
                if ((g[c] >> r) & 1) fb[(y0 + r) * 32 + ((x0 + c) >> 3)] ^= (uint8_t)(0x80 >> ((x0 + c) & 7));
    }
}

// ---- 文字列を組む ----------------------------------------------------------
static char *put_s(char *p, const char *s) { while (*s) *p++ = *s++; return p; }
static char *put_u(char *p, uint32_t v) {
    char t[10]; int n = 0;
    do { t[n++] = (char)('0' + v % 10); v /= 10; } while (v);
    while (n) *p++ = t[--n];
    return p;
}
static char *put_kb(char *p, uint32_t kb) {
    if (!kb) return put_s(p, "none");
    return put_s(put_u(p, kb), "KB");
}

// ---- 値の選び方 ------------------------------------------------------------
static const uint16_t ram_e500[] = {8, 16, 32, 64, 128, 256};
static const uint16_t ram_e650[] = {64, 128, 256};
static const uint16_t card_kb[]  = {0, 8, 16, 32, 64, 128, 256};

static uint32_t step(const uint16_t *list, int n, uint32_t cur, int dir) {
    int i = 0;
    while (i < n && list[i] != cur) i++;
    if (i == n) return list[0];
    i += dir;
    if (i < 0) i = 0;
    if (i >= n) i = n - 1;
    return list[i];
}

// ---- メニューの中身 --------------------------------------------------------
enum { IT_BRIGHT, IT_SPEED, IT_KEYBOARD, IT_RAM, IT_CARD, IT_SAVE, IT_CANCEL, N_ITEMS };
static struct machine_cfg edit;      // 編集中の値
static uint32_t saved_bright;        // CONFIG.TXT にある（または起動時の）明るさ
static const char *const speed_name[4] = {"x1", "x2", "x4", "x4"};
static int sel;

static int sizes_changed(void) { return edit.int_kb != mcfg.int_kb || edit.card_kb != mcfg.card_kb; }

// i 番目の行を組む（行の幅は COLS）
static void item_line(char *ln, int i) {
    for (int k = 0; k < COLS; k++) ln[k] = ' ';
    ln[COLS] = 0;
    char *p = ln + 2;
    char v[16], *q = v;
    int mark = 0;
    switch (i) {
    case IT_BRIGHT:
        put_s(p, "OLED brightness");
        q = put_s(q, "< "); if (edit.bright < 10) *q++ = ' '; q = put_u(q, edit.bright); q = put_s(q, " >");
        mark = edit.bright != saved_bright;
        break;
    case IT_SPEED:
        put_s(p, "CPU speed");
        q = put_s(q, "< "); q = put_s(q, speed_name[edit.speed & 3]); q = put_s(q, " >");
        mark = edit.speed != mcfg.speed;
        break;
    case IT_RAM:
        put_s(p, "Internal RAM");
        q = put_s(q, "< "); q = put_kb(q, edit.int_kb); q = put_s(q, " >");
        mark = edit.int_kb != mcfg.int_kb;
        break;
    case IT_KEYBOARD:
        put_s(p, "USB keyboard");
        q = put_s(q, edit.keyboard_jp ? "< JP109 >" : "< US >");
        mark = edit.keyboard_jp != mcfg.keyboard_jp;
        break;
    case IT_CARD:
        put_s(p, "RAM card");
        q = put_s(q, "< "); q = put_kb(q, edit.card_kb); q = put_s(q, " >");
        mark = edit.card_kb != mcfg.card_kb;
        break;
    case IT_SAVE:
        put_s(p, sizes_changed() ? "Save and restart" : "Save and exit");
        break;
    default:
        put_s(p, "Exit without saving");
        break;
    }
    *q = 0;
    for (int k = 0; v[k] && 24 + k < COLS; k++) ln[24 + k] = v[k];
    if (mark) ln[1] = '*';
}

static void render(const char *note) {
    char ln[COLS + 1], info[COLS + 1];
    char *p;

    fb_clear();
    p = put_s(info, mcfg.e650 ? " MENU  PC-E650  RAM " : " MENU  PC-E500  RAM ");
    p = put_kb(p, mcfg.int_kb);
    p = put_s(p, "  card "); p = put_kb(p, mcfg.card_kb);
    while (p < info + COLS) *p++ = ' ';
    *p = 0;
    draw_row(0, info, 1);

    // タイトルと案内を除いた 6 行に表示する。末尾の項目も選択できるようスクロール。
    int first = sel < 6 ? 0 : sel - 5;
    for (int row = 0; row < 6 && first + row < N_ITEMS; row++) {
        int i = first + row;
        item_line(ln, i); draw_row(1 + row, ln, i == sel);
    }
    draw_row(7, note ? note : "UP/DN item  LT/RT value  ENTER ok  BRK end", 0);
    fb_flush();

    // Tera Term には同じものを文字で
    log_puts("\x1b[2J\x1b[H=== PC-E500 maintenance menu ===\r\n");
    log_puts(info); log_puts("\r\n");
    if (note) log_puts(note);
    log_puts("\r\n");
    for (int i = 0; i < N_ITEMS; i++) {
        item_line(ln, i);
        ln[0] = (i == sel) ? '>' : ' ';
        log_puts(ln); log_puts("\r\n");
    }
    log_puts("\r\nUp/Down: item  Left/Right: value  Enter: ok  Esc/F11/q: exit\r\n");
}

// ---- 入力（シリアルとキー）------------------------------------------------
enum { EV_NONE, EV_UP, EV_DOWN, EV_LEFT, EV_RIGHT, EV_OK, EV_EXIT };

static int esc_st;            // 0: 普通、1: ESC のあと、2: ESC [ のあと、3: ESC O のあと
static uint32_t esc_num, esc_t;
static uint32_t keys_prev[3];

static int serial_event(void) {
    uint32_t v = UI_RX;
    if (!(v & 0x100)) {
        // ESC だけが来て続きが無ければ「戻る」
        if (esc_st == 1 && now() - esc_t > ms_to_clk(50)) { esc_st = 0; return EV_EXIT; }
        return EV_NONE;
    }
    int c = (int)(v & 0xff);
    switch (esc_st) {
    case 1:
        if (c == '[') { esc_st = 2; esc_num = 0; return EV_NONE; }
        if (c == 'O') { esc_st = 3; return EV_NONE; }
        esc_st = 0;
        return EV_EXIT;
    case 2:
        if (c >= '0' && c <= '9') { esc_num = esc_num * 10 + (uint32_t)(c - '0'); return EV_NONE; }
        esc_st = 0;
        if (c == 'A') return EV_UP;
        if (c == 'B') return EV_DOWN;
        if (c == 'C') return EV_RIGHT;
        if (c == 'D') return EV_LEFT;
        if (c == '~' && (esc_num == 21 || esc_num == 23)) return EV_EXIT;   // F10 / F11
        return EV_NONE;
    case 3:
        esc_st = 0;
        if (c == 'A') return EV_UP;
        if (c == 'B') return EV_DOWN;
        if (c == 'C') return EV_RIGHT;
        if (c == 'D') return EV_LEFT;
        return EV_NONE;
    default:
        if (c == 0x1b) { esc_st = 1; esc_t = now(); return EV_NONE; }
        if (c == '\r' || c == '\n') return EV_OK;
        if (c == 'q' || c == 'Q') return EV_EXIT;
        return EV_NONE;
    }
}

static int pressed(const uint32_t *now_k, int k) {
    return ((now_k[k >> 5] & ~keys_prev[k >> 5]) >> (k & 31)) & 1;
}

static int key_event(void) {
    uint32_t k[3] = {KEYS0, KEYS1, KEYS2};
    int ev = EV_NONE;
    if (pressed(k, 30)) ev = EV_UP;
    else if (pressed(k, 23)) ev = EV_DOWN;
    else if (pressed(k, 31)) ev = EV_LEFT;
    else if (pressed(k, 38)) ev = EV_RIGHT;
    else if (pressed(k, 39)) ev = EV_OK;
    else if (pressed(k, 89) || pressed(k, 56) || pressed(k, 90)) ev = EV_EXIT;   // ON/BRK, C·CE, メニュー
    keys_prev[0] = k[0]; keys_prev[1] = k[1]; keys_prev[2] = k[2];
    return ev;
}

// ---- CONFIG.TXT を書く -----------------------------------------------------
static int config_write(const struct machine_cfg *c) {
    char t[160], *p = t;
    p = put_s(p, "# PC-E500 on Tang Nano 20K (written by the maintenance menu)\r\n");
    p = put_s(p, "RAM="); p = put_u(p, c->int_kb); p = put_s(p, "\r\n");
    p = put_s(p, "CARD="); p = put_u(p, c->card_kb); p = put_s(p, "\r\n");
    p = put_s(p, "BRIGHT="); p = put_u(p, c->bright); p = put_s(p, "\r\n");
    p = put_s(p, "SPEED="); p = put_u(p, 1u << (c->speed > 2 ? 2 : c->speed)); p = put_s(p, "\r\n");
    p = put_s(p, c->keyboard_jp ? "KEYBOARD=JP\r\n" : "KEYBOARD=US\r\n");
    FIL f;
    UINT n;
    if (f_open(&f, "CONFIG.TXT", FA_WRITE | FA_CREATE_ALWAYS) != FR_OK) return 0;
    int ok = f_write(&f, t, (UINT)(p - t), &n) == FR_OK && n == (UINT)(p - t);
    return (f_close(&f) == FR_OK) && ok;
}

// ---- 明るさ ----------------------------------------------------------------
void bright_apply(uint32_t b) { UI_CTRL = UI_SET_BRIGHT | (b << 4); }

// ---- CPU の速度 -------------------------------------------------------------
void speed_apply(uint32_t sp) { UI_CTRL = UI_SET_SPEED | ((sp & 3) << 9); }

static void speed_live(uint32_t sp) { UI_CTRL = UI_MENU | UI_SET_SPEED | ((sp & 3) << 9); }

void keyboard_apply(uint32_t jp) { UI_CTRL = UI_SET_KEYBOARD | (jp ? UI_KEYBOARD_JP : 0); }
static void keyboard_live(uint32_t jp) { UI_CTRL = UI_MENU | UI_SET_KEYBOARD | (jp ? UI_KEYBOARD_JP : 0); }

// CE-140F の転送中は x1 にする（ROM の待ち時間で決まるタイムアウトを実機どおりにするため）
void speed_hold(int x1) {
    if (mcfg.speed == 0) return;
    speed_apply(x1 ? 0 : mcfg.speed);
}

static void bright_live(uint32_t b) { UI_CTRL = UI_MENU | UI_SET_BRIGHT | (b << 4); }

// ---- メニュー --------------------------------------------------------------
static void wait_ms(uint32_t ms) { uint32_t t0 = now(); while (now() - t0 < ms_to_clk(ms)) ; }

static void run_menu(void) {
    edit = mcfg;
    edit.bright = (UI_CTRL >> 4) & 15;            // PageUp / PageDown で変えていればその値
    saved_bright = mcfg.bright;
    sel = 0;
    esc_st = 0;
    keys_prev[0] = KEYS0; keys_prev[1] = KEYS1; keys_prev[2] = KEYS2;   // 押したままのボタンで閉じないように
    UI_CTRL = UI_MENU | UI_REQ;                   // メニューに入る（開く合図も消す）
    while (UI_RX & 0x100) ;                       // 入る前の文字を捨てる
    log_puts("menu: open\n");
    render(0);

    uint32_t orig_bright = edit.bright;
    uint32_t orig_speed = edit.speed;
    uint32_t orig_keyboard = edit.keyboard_jp;
    for (;;) {
        int ev = serial_event();
        if (ev == EV_NONE) ev = key_event();
        if (ev == EV_NONE) continue;
        if (ev == EV_EXIT) {
            bright_live(orig_bright);
            speed_live(orig_speed);
            keyboard_live(orig_keyboard);
            break;
        }
        if (ev == EV_UP && sel > 0) sel--;
        else if (ev == EV_DOWN && sel < N_ITEMS - 1) sel++;
        else if (ev == EV_LEFT || ev == EV_RIGHT) {
            int d = (ev == EV_RIGHT) ? 1 : -1;
            if (sel == IT_BRIGHT) {
                int b = (int)edit.bright + d;
                if (b >= 0 && b <= 15) { edit.bright = (uint32_t)b; bright_live(edit.bright); }
            } else if (sel == IT_SPEED) {
                int sp = (int)edit.speed + d;
                if (sp >= 0 && sp <= 2) { edit.speed = (uint32_t)sp; speed_live(edit.speed); }
            } else if (sel == IT_RAM) {
                edit.int_kb = mcfg.e650 ? step(ram_e650, 3, edit.int_kb, d) : step(ram_e500, 6, edit.int_kb, d);
            } else if (sel == IT_CARD) {
                edit.card_kb = step(card_kb, 7, edit.card_kb, d);
            } else if (sel == IT_KEYBOARD) {
                edit.keyboard_jp = (ev == EV_RIGHT) ? 1 : 0;
                keyboard_live(edit.keyboard_jp);
            }
        } else if (ev == EV_OK) {
            if (sel == IT_CANCEL) { bright_live(orig_bright); speed_live(orig_speed); keyboard_live(orig_keyboard); break; }
            if (sel == IT_SAVE) {
                int restart = sizes_changed();
                render("  saving CONFIG.TXT ...");
                if (!config_write(&edit)) {
                    render("  CONFIG.TXT write FAILED (SD?)");
                    log_puts("menu: CONFIG.TXT write failed\n");
                    wait_ms(2000);
                    render(0);
                    continue;
                }
                log_puts("menu: CONFIG.TXT saved\n");
                mcfg.bright = edit.bright;
                mcfg.speed = edit.speed;
                mcfg.keyboard_jp = edit.keyboard_jp;
                if (restart) {
                    render("  restarting (new sizes start empty)");
                    ram_save_now();                       // いまの中身を残してから
                    sys_set(sys_bits & ~SYS_RUN);         // SC62015 を止める（SDRAM はこちらへ）
                    mcfg.int_kb = edit.int_kb;
                    mcfg.card_kb = edit.card_kb;
                    machine_start();
                    log_puts("menu: restarted\n");
                }
                break;
            }
            if (sel < IT_SAVE) { sel++; }                 // 値の行で ENTER は次の行へ
        }
        render(0);
    }
    UI_CTRL = UI_REQ;                                     // メニューを出る（開く合図も消す）
    log_puts("\x1b[2J\x1b[Hmenu: closed\n");
}

void menu_service(void) {
    if (UI_CTRL & UI_REQ) run_menu();
}
