// 手順を文字列で与えて、RTL と参照エミュレータを同じように操作し、要所で画面を比べる。
// 実機で報告された症状をシミュレーションで再現するための道具。
//
//   tb_script <rom> "<手順>"
//     Knn     キー番号 nn を押す（参照はキー行列、RTL は UART からその文字を送る）
//     T"..."  文字列を打つ（^ は ENTER）。区切りは T の次の 1 文字（T|...| など）
//     Wms     ms だけ待つ
//     S       画面を比べる（違えば両方を表示）
//     E<16進> RTL にだけ生のバイトを送る（例: E1b5b32317e = F10。メンテナンスメニューの操作用）
//     V       OLED の重ね表示（メニュー）を文字で出す
//     P       明るさとメニュー中かどうかを出す
//     X       RESET ボタン（RTL は Ctrl-R、参照は e500_reset(0)）
//     Y       ALL RESET（RTL は F12、参照は e500_reset(0) のあと ON/BRK を 2 秒押し続ける）
//     O       両方を自動電源断（CPU の OFF）まで回す。RTL はメインタイマを速めたビルド
//             （make run-apo、-GTIMER_MAIN_HZ=128）で約 10 秒、参照は実時間で約 10 分
//     Maaaaa+n  内蔵 RAM の 16bit 値（リトルエンディアン）を両方で n 進める
//             例: MBF9C2+1180 で自動電源断（約 10 分）の直前まで時計を進める
//     R       内蔵 RAM と RAM カードの全体を比べる（RTL は SDRAM の同じ番地）。
//             カードは違えば失敗。内蔵 RAM は作業領域がタイミングで変わるので違う番地を出すだけ
//
//   環境変数 MEM="内蔵KB カードKB" で参照の容量を変える（RTL 側は SD の CONFIG.TXT。make run-mem）
//
//   RTL 側で送れるキー: 89 ON/BRK（Ctrl-C） 2 MENU（Ctrl-N） 4 BASIC（Ctrl-B）
//                       本体だけのキー（SIN 49、OFF 88 など。Alt + 文字で送る）
//                       39 ENTER  86〜82 F1〜F5（ESC O P〜T）  23/30/31/38 下上左右
//
// テンポは実機と同じ（-GTICK_INC=768 -GTICK_MOD=24000）。
#include "Vhw_test_top.h"
#include "Vhw_test_top___024root.h"
#include "verilated.h"
#include "card.h"

#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

typedef unsigned char BYTE;
struct Machine;
extern "C" Machine *e500_create(const BYTE *rom, int size);
extern "C" Machine *e500_create_config(const BYTE *rom, int size, int ram, int card);
extern "C" int      e500_memory(Machine *m, int card, BYTE *data, int size, int write);
extern "C" void     e500_destroy(Machine *m);
extern "C" void     e500_reset(Machine *m, int cold);
extern "C" int      e500_run(Machine *m, int cycles);
extern "C" void     e500_key(Machine *m, int row, int bit, int down);
extern "C" void     e500_pixels(Machine *m, BYTE *out);
extern "C" int      e500_status(Machine *m);
extern "C" int      e500_dump(Machine *m, int address, BYTE *out, int length);
extern "C" int      e500_write(Machine *m, int address, const BYTE *data, int length);

#define CARD   root->hw_test_top__DOT__u_card__DOT__card
#define CPUOFF root->hw_test_top__DOT__u_core__DOT__u_soc__DOT__u_cpu__DOT__cpu_off
#define CPUHLT root->hw_test_top__DOT__u_core__DOT__u_soc__DOT__u_cpu__DOT__halt
#define SMEM   root->hw_test_top__DOT__u_mem__DOT__mem
#define OVLMEM root->hw_test_top__DOT__u_core__DOT__u_ovl__DOT__mem
#define BRIGHT root->hw_test_top__DOT__u_core__DOT__bright
#define MENU   root->hw_test_top__DOT__u_core__DOT__u_fw__DOT__ui_menu
#define SPEED  root->hw_test_top__DOT__u_core__DOT__cpu_speed
#define INSTR  root->hw_test_top__DOT__u_core__DOT__u_soc__DOT__u_cpu__DOT__instr_done
#define SCACHE root->hw_test_top__DOT__u_core__DOT__u_sdram__DOT__cache_valid

static const int kClkHz = 24000000;
static Vhw_test_top           *top;
static Vhw_test_top___024root *root;
static FwLog                   fwlog;
static Machine                *gold;

static void tick() {
    top->clk = 0; top->eval();
    top->clk = 1; top->eval();
    fwlog.step(top->fw_uart_tx);
}
static void runMs(int ms) { for (long long i = 0; i < (long long)(kClkHz / 1000) * ms; i++) tick(); }
static void sendByte(uint8_t b) {
    auto bit = [](int v) { top->uart_rx = v; for (int i = 0; i < 208; i++) tick(); };
    bit(0);
    for (int i = 0; i < 8; i++) bit((b >> i) & 1);
    bit(1);
    for (int i = 0; i < 208; i++) tick();
}

typedef std::vector<uint8_t> Frame;
static Frame rtlFrame() {
    Frame f(240 * 32);
    for (int y = 0; y < 32; y++)
        for (int x = 0; x < 240; x++) {
            top->px_x = uint8_t(x); top->px_y = uint8_t(y);
            tick(); tick();
            f[y * 240 + x] = top->px_out ? 1 : 0;
        }
    return f;
}
static Frame goldFrame() {
    Frame f(240 * 32);
    e500_pixels(gold, f.data());
    for (auto &v : f) v = v ? 1 : 0;
    return f;
}
// カーソルの点滅に振られないよう、250ms 離して 2 回取り、両方光った画素だけ残す
static void stable(Frame &r, Frame &g) {
    Frame r1 = rtlFrame(), g1 = goldFrame();
    runMs(250); e500_run(gold, 1024 * 250);
    r = rtlFrame(); g = goldFrame();
    for (size_t i = 0; i < r.size(); i++) { r[i] &= r1[i]; g[i] &= g1[i]; }
}
static void print(const Frame &f) {
    for (int y = 0; y < 32; y++) {
        std::string line;
        for (int x = 0; x < 240; x++) line += f[y * 240 + x] ? '#' : ' ';
        while (!line.empty() && line.back() == ' ') line.pop_back();
        if (!line.empty()) std::printf("    |%s\n", line.c_str());
    }
}

// キー番号 → UART に送る文字列
static std::string serialOf(int code) {
    switch (code) {
    case 89: return "\x03";
    case 2:  return "\x0e";
    case 4:  return "\x02";
    case 39: return "\r";
    case 86: return "\x1bOP"; case 85: return "\x1bOQ"; case 84: return "\x1bOR";
    case 83: return "\x1bOS"; case 82: return "\x1bOT";
    case 23: return "\x1b[B"; case 30: return "\x1b[A"; case 31: return "\x1b[D"; case 38: return "\x1b[C";
    // 本体だけにあるキー（serial_keys.v の Alt + 文字など）
    case 49: return "\x1bs"; case 57: return "\x1b" "c"; case 65: return "\x1bt"; case 58: return "\x1bn";
    case 66: return "\x1bg"; case 59: return "\x1bq"; case 67: return "\x1b" "2"; case 74: return "\x1bi";
    case 43: return "\x1b" "e"; case 41: return "\x1bh"; case 50: return "\x1b" "d"; case 42: return "\x1bx";
    case 73: return "\x1b" "f"; case 55: return "\x1bp"; case 40: return "\x1br"; case 48: return "\x1bm";
    case 56: return "\x1bz"; case 64: return "\x1b" "a"; case 88: return "\x1b" "0";
    case 51: return "^"; case 78: return "\x1b[2~"; case 0: return "\x1b[1~";
    }
    return "";
}
// 文字 → {SHIFT, キー番号}
static int asciiKey(char ch, bool &shift) {
    shift = false;
    switch (ch) {
    case '1': return 46; case '2': return 54; case '3': return 62; case '4': return 45;
    case '5': return 53; case '6': return 61; case '7': return 44; case '8': return 52;
    case '9': return 60; case '0': return 47; case '.': return 63; case ' ': return 22;
    case '=': return 79; case '+': return 71; case '-': return 70;
    case '^': return 39;
    case '(': return 75; case ')': return 72;
    case '"': shift = true; return 8;
    case ':': shift = true; return 37;
    }
    static const int az[26] = {3, 21, 13, 11, 9, 18, 19, 26, 32, 27, 34, 35, 29,
                               28, 33, 80, 1, 16, 10, 17, 25, 20, 8, 12, 24, 5};
    if (ch >= 'A' && ch <= 'Z') return az[ch - 'A'];
    return -1;
}
static void goldKey(int code, bool shift) {
    if (shift) { e500_key(gold, 0, 6, 1); e500_run(gold, 1024 * 40); }
    e500_key(gold, code / 8, code % 8, 1);
    e500_run(gold, 1024 * 60);
    e500_key(gold, code / 8, code % 8, 0);
    if (shift) e500_key(gold, 0, 6, 0);
    e500_run(gold, 1024 * 40);
}

int main(int argc, char **argv) {
    Verilated::commandArgs(argc, argv);
    if (argc < 3) { std::fprintf(stderr, "usage: tb_script <rom> \"<手順>\"\n"); return 1; }
    std::vector<uint8_t> rom;
    { std::FILE *f = std::fopen(argv[1], "rb"); for (int c; (c = std::fgetc(f)) != EOF;) rom.push_back(uint8_t(c)); std::fclose(f); }
    if (rom.size() % 1024 == 16) rom.erase(rom.begin(), rom.begin() + 16);

    int memInt = rom.size() > 256 * 1024 ? 64 : 32, memCard = 0;
    if (const char *e = std::getenv("MEM")) std::sscanf(e, "%d %d", &memInt, &memCard);
    gold = e500_create_config(rom.data(), int(rom.size()), memInt, memCard);
    if (!gold) { std::printf("  参照が受け付けない容量 %d / %d\n", memInt, memCard); return 1; }
    std::printf("  内蔵 RAM %dKB、カード %dKB\n", memInt, memCard);
    e500_reset(gold, 1);
    {   // 参照は内蔵 RAM を FF で始めるが、ファームウェアは 0 で埋める。R で比べられるようにそろえる
        // （どちらで始めても ROM の動きは同じことを確かめてある）
        std::vector<BYTE> z(memInt * 1024, 0);
        e500_memory(gold, 0, z.data(), int(z.size()), 1);
    }

    top  = new Vhw_test_top;
    root = top->rootp;
    fwlog.quiet = true;
    top->clk = 0; top->rst_n = 0; top->uart_rx = 1; top->link_rx = 1; top->px_x = 0; top->px_y = 0;
    for (int i = 0; i < 8; i++) tick();
    if (!loadCard(&CARD[0])) return 1;
    top->rst_n = 1;
    long long n = 0;
    while (!top->load_done && n++ < 200000000) tick();
    if (!top->load_done) { std::puts("  読み込みが終わらない"); return 1; }
    runMs(400); e500_run(gold, 1024 * 400);

    int bad = 0, step = 0;
    const char *p = argv[2];
    while (*p) {
        while (*p == ' ') p++;
        if (!*p) break;
        char c = *p++;
        if (c == 'K') {
            int code = int(std::strtol(p, (char **)&p, 10));
            std::string s = serialOf(code);
            if (s.empty()) { std::printf("  RTL に送れないキー %d\n", code); return 1; }
            goldKey(code, false);
            for (char ch : s) sendByte(uint8_t(ch));
            runMs(100);
        } else if (c == 'W') {
            int ms = int(std::strtol(p, (char **)&p, 10));
            runMs(ms); e500_run(gold, 1024 * ms);
        } else if (c == 'T') {
            char delim = *p++;           // T の次の 1 文字が区切り（T"..." でも T|...| でもよい）
            std::string text;
            while (*p && *p != delim) text += *p++;
            if (*p) p++;
            for (char ch : text) {
                bool sh; int k = asciiKey(ch, sh);
                if (k < 0) { std::printf("  打てない文字 %c\n", ch); return 1; }
                goldKey(k, sh);
                sendByte(uint8_t(ch == '^' ? '\r' : ch));
            }
            runMs(100 * int(text.size()) + 40);
        } else if (c == 'E') {
            // E<16 進>: RTL にだけ生のバイトを送る（メンテナンスメニューの操作など。参照には送らない）
            //   例: E1b5b32317e = ESC [21~（F10）
            while (std::isxdigit((unsigned char)p[0]) && std::isxdigit((unsigned char)p[1])) {
                char h[3] = {p[0], p[1], 0};
                sendByte(uint8_t(std::strtol(h, nullptr, 16)));
                p += 2;
            }
            runMs(50);
        } else if (c == 'V') {
            // OLED の重ね表示（256x64）を文字で出す。横は 2 画素を 1 文字にまとめる
            std::printf("  V: 重ね表示（メニュー %s）\n", MENU ? "中" : "外");
            for (int y = 0; y < 64; y++) {
                std::string l;
                for (int x = 0; x < 256; x += 2) {
                    auto px = [&](int xx) { return (OVLMEM[y * 32 + (xx >> 3)] >> (7 - (xx & 7))) & 1; };
                    l += (px(x) || px(x + 1)) ? '#' : ' ';
                }
                while (!l.empty() && l.back() == ' ') l.pop_back();
                std::printf("    |%s\n", l.c_str());
            }
        } else if (c == 'L') {
            // ここまでのファームウェアのログを出して消す（メニューの画面消去の ESC は見やすく置き換える）
            std::string t = fwlog.text;
            for (auto &ch : t) if (ch == '\x1b') ch = '^';
            std::printf("  L: ファームウェアのログ\n%s\n", t.c_str());
            fwlog.text.clear();
        } else if (c == 'Z') {
            // Z<0〜3>: CPU の速度倍率を直接変える（0 = x1、1 = x2、2 = x4、3 = 最大）。測定用
            SPEED = uint8_t(std::strtol(p, (char **)&p, 10) & 3);
        } else if (c == 'I') {
            // I<ms>: その間に CPU が終えた命令の数（1 秒あたりに直す）。測定用
            int ms = int(std::strtol(p, (char **)&p, 10));
            long long n = 0;
            for (long long i = 0; i < (long long)(kClkHz / 1000) * ms; i++) { tick(); n += INSTR; }
            e500_run(gold, 1024 * ms);
            std::printf("  I: 速度 %d で %lld 命令/秒\n", int(SPEED), n * 1000 / ms);
        } else if (c == 'P') {
            std::printf("  P: 明るさ %d、メニュー %s\n", int(BRIGHT), MENU ? "中" : "外");
        } else if (c == 'X' || c == 'Y') {
            // X: RESET ボタン（RTL は Ctrl-R）。Y: ALL RESET（RTL は F12 = ESC [24~）。
            // 参照はデスクトップ版と同じ: e500_reset(0) のあと、ALL RESET は ON/BRK を 2 秒押し続ける
            bool all = c == 'Y';
            for (char ch : std::string(all ? "\x1b[24~" : "\x12")) sendByte(uint8_t(ch));
            e500_reset(gold, 0);
            if (all) { e500_key(gold, 89 / 8, 89 % 8, 1); e500_run(gold, 1024 * 2000); e500_key(gold, 89 / 8, 89 % 8, 0); }
            runMs(all ? 2100 : 100);
        } else if (c == 'O') {
            int rms = 0, gms = 0;
            while (!CPUOFF && rms < 20000) { runMs(10); rms += 10; }
            while (!(e500_status(gold) & 1) && gms < 900000) { e500_run(gold, 1024 * 1000); gms += 1000; }
            std::printf("  O: RTL %s（%d ms）/ 参照 %s（%d ms）\n", CPUOFF ? "OFF" : "OFF にならない", rms,
                        (e500_status(gold) & 1) ? "OFF" : "OFF にならない", gms);
            if (!CPUOFF || !(e500_status(gold) & 1)) bad++;
        } else if (c == 'M') {
            // 内蔵 RAM（B8000-BFFFF、32KB）は SDRAM でも同じ番地（B8000-）にある
            int addr = int(std::strtol(p, (char **)&p, 16));
            int n = (*p == '+') ? int(std::strtol(p + 1, (char **)&p, 10)) : 0;
            BYTE g2[2];
            e500_dump(gold, addr, g2, 2);
            int gv = g2[0] | (g2[1] << 8), gn = (gv + n) & 0xffff;
            g2[0] = BYTE(gn); g2[1] = BYTE(gn >> 8);
            e500_write(gold, addr, g2, 2);
            auto sa = [&](int a) { return 0x0B8000 + (a & 0x7fff); };
            auto rd = [&](int a) { int x = sa(a); return int(uint8_t(SMEM[x >> 2] >> ((x & 3) * 8))); };
            auto wr = [&](int a, int v) {
                int x = sa(a);
                uint32_t w = SMEM[x >> 2];
                w = (w & ~(0xffu << ((x & 3) * 8))) | (uint32_t(v & 0xff) << ((x & 3) * 8));
                SMEM[x >> 2] = w;
            };
            int rv = rd(addr) | (rd(addr + 1) << 8), rn = (rv + n) & 0xffff;
            wr(addr, rn); wr(addr + 1, rn >> 8);
            SCACHE = 0;
            std::printf("  M %05X: 参照 %04X→%04X / RTL %04X→%04X\n", addr, gv, gn, rv, rn);
        } else if (c == 'R') {
            for (int card = 0; card < 2; card++) {
                int size = (card ? memCard : memInt) * 1024;
                if (!size) continue;
                int base = card ? 0x40000 : 0xC0000 - size;
                std::vector<BYTE> g(size);
                e500_memory(gold, card, g.data(), size, 0);
                int cnt = 0;
                std::string ranges;          // 違う番地を範囲でまとめる
                for (int i = 0, from = -1; i <= size; i++) {
                    int x = base + i;
                    bool d = i < size && uint8_t(SMEM[x >> 2] >> ((x & 3) * 8)) != g[i];
                    if (d) { cnt++; if (from < 0) from = x; }
                    else if (from >= 0) {
                        char t[32];
                        std::snprintf(t, sizeof t, from == x - 1 ? " %05X" : " %05X-%05X", from, x - 1);
                        if (ranges.size() < 400) ranges += t;
                        from = -1;
                    }
                }
                std::printf("  R %s %05X-%05X: 違い %d バイト\n", card ? "カード" : "内蔵", base, base + size - 1, cnt);
                if (cnt) std::printf("    違う番地:%s\n", ranges.c_str());
                // 内蔵 RAM は BF4xx-BFCxx の作業領域（スタックなど）が操作のタイミングで変わる。
                // 参照どうしでも待ち時間を数 ms ずらすだけで同じ番地が変わるので、表示だけにする。
                // カードはタイミングで変わる所が無いので、1 バイトでも違えば失敗
                if (cnt && card) bad++;
            }
        } else if (c == 'S') {
            Frame r, g;
            stable(r, g);
            int diff = 0;
            for (size_t i = 0; i < r.size(); i++) diff += r[i] != g[i];
            int gs = e500_status(gold);
            std::printf("  S%d: 不一致 %d 画素  RTL off=%d halt=%d / 参照 off=%d halt=%d\n",
                        ++step, diff, int(CPUOFF), int(CPUHLT), gs & 1, (gs >> 1) & 1);
            if (diff) { std::puts("   RTL:"); print(r); std::puts("   参照:"); print(g); bad++; }
        }
    }
    if (top->fault) { std::puts("  RTL が fault"); bad++; }
    e500_destroy(gold);
    top->final();
    delete top;
    std::printf(bad ? "SCRIPT FAIL\n" : "SCRIPT PASS\n");
    return bad ? 1 : 0;
}
