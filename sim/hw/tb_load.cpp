// CE-140F の ASCII / バイナリ LOAD を、実機と同じ道で確かめる。
//
//   tb_load <rom> <名前> <参照のフォルダ>
//   SD イメージの CE140F/<名前> を RTL で LOAD "X:<名前>" → LIST し、
//   参照エミュレータ（CE-140F をフォルダにつないだもの）で同じファイル名を読んだ画面と比べる。
//   参照側のファイルは、参照が読める形に直したもの（例: 末尾の 0x1A を取ったもの）を置いてよい。
//
// Makefile の run-load が、FILE を SD イメージに、GOLD_FILE を参照のフォルダに入れる。
#include "Vhw_test_top.h"
#include "Vhw_test_top___024root.h"
#include "verilated.h"
#include "card.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

typedef unsigned char BYTE;
struct Machine;
extern "C" Machine *e500_create(const BYTE *rom, int size);
extern "C" void     e500_destroy(Machine *m);
extern "C" void     e500_reset(Machine *m, int cold);
extern "C" int      e500_run(Machine *m, int cycles);
extern "C" void     e500_key(Machine *m, int row, int bit, int down);
extern "C" void     e500_pixels(Machine *m, BYTE *out);
extern "C" int      e500_disk_mount(Machine *m, const wchar_t *folder, int readOnly);
extern "C" void     e500_ram(Machine *m, BYTE *out);

#define CARD root->hw_test_top__DOT__u_card__DOT__card
#define SMEM root->hw_test_top__DOT__u_mem__DOT__mem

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
static void goldWait(int ms) { while (ms > 0) { int d = ms > 5000 ? 5000 : ms; e500_run(gold, 1024 * d); ms -= d; } }
static void goldKey(int code, bool shift = false) {
    if (shift) { e500_key(gold, 0, 6, 1); goldWait(40); }
    e500_key(gold, code / 8, code % 8, 1); goldWait(60);
    e500_key(gold, code / 8, code % 8, 0);
    if (shift) e500_key(gold, 0, 6, 0);
    goldWait(40);
}
static int asciiKey(char ch, bool &sh) {
    sh = false;
    switch (ch) {
    case '1': return 46; case '2': return 54; case '3': return 62; case '4': return 45;
    case '5': return 53; case '6': return 61; case '7': return 44; case '8': return 52;
    case '9': return 60; case '0': return 47; case '.': return 63; case ' ': return 22;
    case '\r': return 39;
    case '"': sh = true; return 8;
    case ':': sh = true; return 37;
    case '&': sh = true; return 24;
    case ',': return 36;
    }
    static const int az[26] = {3, 21, 13, 11, 9, 18, 19, 26, 32, 27, 34, 35, 29, 28, 33, 80, 1, 16, 10, 17, 25, 20, 8, 12, 24, 5};
    if (ch >= 'A' && ch <= 'Z') return az[ch - 'A'];
    return -1;
}
static void type(const std::string &s) {
    for (char ch : s) {
        bool sh; int k = asciiKey(ch, sh);
        if (k < 0) { std::printf("  打てない文字 %c\n", ch); std::exit(1); }
        goldKey(k, sh);
        sendByte(uint8_t(ch));
    }
    runMs(100 * int(s.size()) + 200);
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
// カーソルの点滅（メインタイマ 2Hz ごとに切り替わり、0.5 秒点いて 0.5 秒消える）に振られないよう、
// 300ms おきに 3 回取り、すべてで光っていた画素だけを残す（どの 0.5 秒の点灯にも 3 回は収まらない）
static void stable(Frame &r, Frame &g) {
    r.assign(240 * 32, 1); g.assign(240 * 32, 1);
    for (int k = 0; k < 3; k++) {
        if (k) { runMs(300); goldWait(300); }
        Frame rf = rtlFrame(), gf(240 * 32);
        e500_pixels(gold, gf.data());
        for (size_t i = 0; i < r.size(); i++) { r[i] &= rf[i]; g[i] = (g[i] && gf[i]) ? 1 : 0; }
    }
}
static void print(const Frame &f) {
    for (int y = 0; y < 32; y++) {
        std::string line;
        for (int x = 0; x < 240; x++) line += f[y * 240 + x] ? '#' : ' ';
        while (!line.empty() && line.back() == ' ') line.pop_back();
        if (!line.empty()) std::printf("    |%s\n", line.c_str());
    }
}
// CE-140F の受け渡しが静かになるまで待つ（ログが maxQuietMs 増えなければ終わり）
static void waitQuiet(int quietMs, int maxMs) {
    size_t len = fwlog.text.size();
    int quiet = 0;
    for (int t = 0; t < maxMs && quiet < quietMs; t += 50) {
        runMs(50);
        if (fwlog.text.size() != len) { len = fwlog.text.size(); quiet = 0; } else quiet += 50;
    }
}

int main(int argc, char **argv) {
    Verilated::commandArgs(argc, argv);
    if (argc < 4) { std::fprintf(stderr, "usage: tb_load <rom> <名前> <参照のフォルダ>\n"); return 1; }
    std::vector<uint8_t> rom;
    { std::FILE *f = std::fopen(argv[1], "rb"); for (int c; (c = std::fgetc(f)) != EOF;) rom.push_back(uint8_t(c)); std::fclose(f); }
    if (rom.size() % 1024 == 16) rom.erase(rom.begin(), rom.begin() + 16);
    std::string name = argv[2];

    gold = e500_create(rom.data(), int(rom.size()));
    e500_reset(gold, 1);
    std::wstring w(argv[3], argv[3] + std::strlen(argv[3]));
    if (!e500_disk_mount(gold, w.c_str(), 1)) { std::puts("  参照側のマウント失敗"); return 1; }

    top  = new Vhw_test_top;
    root = top->rootp;
    top->clk = 0; top->rst_n = 0; top->uart_rx = 1; top->link_rx = 1; top->px_x = 0; top->px_y = 0;
    for (int i = 0; i < 8; i++) tick();
    if (!loadCard(&CARD[0])) return 1;
    top->rst_n = 1;
    long long n = 0;
    while (!top->load_done && n++ < 200000000) tick();
    runMs(400); goldWait(400);

    // F1 → BASIC（RUN）→ BASIC（PRO）
    sendByte(0x1b); sendByte('O'); sendByte('P'); goldKey(86); runMs(1000); goldWait(1000);
    sendByte(0x02); goldKey(4); runMs(1000); goldWait(1000);

    // LOADM=1: 機械語のファイルを LOAD M する。先に機械語の領域を確保する（ファイルの readme と同じ手順）
    //   POKE &BFE03,&1A,&FD,&B,0,&4C,0:CALL &FFFD8 → メインメニュー → BASIC → LOAD M"X:名前"
    // 読み込んだ先（ヘッダの番地。HMM.BIN は BB000）がファイルの中身と一致するかを見る。
    if (std::getenv("LOADM")) {
        type("POKE &BFE03,&1A,&FD,&B,0,&4C,0:CALL &FFFD8\r");
        runMs(3000); goldWait(3000);
        sendByte(0x02); goldKey(4); runMs(1000); goldWait(1000);
        size_t at = fwlog.text.size();
        type("LOAD M\"X:" + name + "\"\r");
        goldWait(120000);
        waitQuiet(5000, 240000);
        std::string lg = fwlog.text.substr(at);
        std::vector<uint8_t> bin;
        std::string path = std::string(argv[3]) + "/" + name;
        { std::FILE *f = std::fopen(path.c_str(), "rb"); for (int c; f && (c = std::fgetc(f)) != EOF;) bin.push_back(uint8_t(c)); if (f) std::fclose(f); }
        uint32_t addr = uint32_t(bin[8]) | (uint32_t(bin[9]) << 8) | (uint32_t(bin[10]) << 16);   // ヘッダの 8-10 バイト目が番地
        int diff = 0;
        for (size_t i = 16; i < bin.size(); i++) {
            int x = 0x0B8000 + int((addr + (i - 16)) & 0x7fff);
            if (uint8_t(SMEM[x >> 2] >> ((x & 3) * 8)) != bin[i]) diff++;
        }
        Frame r, g;
        stable(r, g);
        int pd = 0;
        for (size_t i = 0; i < r.size(); i++) pd += r[i] != g[i];
        std::printf("  LOAD M: 番地 %05X に %zu バイト、ファイルとの違い %d バイト、画面は参照と不一致 %d 画素、エラー %s\n",
                    addr, bin.size() - 16, diff, pd, lg.find("ERR") == std::string::npos ? "なし" : "あり");
        print(r);
        if (pd) { std::puts("   参照:"); print(g); }
        int ok = diff == 0 && pd == 0 && lg.find("ERR") == std::string::npos;
        if (lg.find("ERR") != std::string::npos) std::printf("%s", lg.c_str());
        top->final(); delete top; e500_destroy(gold);
        std::printf(ok ? "LOAD PASS\n" : "LOAD FAIL\n");
        return ok ? 0 : 1;
    }
    sendByte(0x02); goldKey(4); runMs(1000); goldWait(1000);

    size_t logAt = fwlog.text.size();

    // MISSING=名前: 無いファイルを LOAD して、I/O error のあと操作を受け付けるか（固まらないか）を見る。
    // 参照エミュレータは 1 バイトの FF を返して固まるので、ここでは比べない。
    if (const char *miss = std::getenv("MISSING")) {
        std::string cmd = std::string("LOAD \"X:") + miss + "\"\r";
        for (char ch : cmd) sendByte(uint8_t(ch));
        runMs(100 * int(cmd.size()) + 200);
        waitQuiet(2000, 15000);
        Frame a = rtlFrame();
        for (char ch : std::string("PRINT 1\r")) sendByte(uint8_t(ch));
        runMs(2000);
        Frame b = rtlFrame();
        std::string lg = fwlog.text.substr(logAt);
        bool named = lg.find(std::string("fopen error CE140F/") + miss) != std::string::npos;
        std::printf("  無いファイル %s: ログにファイル名 %s、PRINT 1 を%s\n", miss, named ? "あり" : "なし",
                    a != b ? "受け付けた" : "受け付けない（固まっている）");
        print(b);
        int ok = named && a != b;
        top->final(); delete top; e500_destroy(gold);
        std::printf(ok ? "LOAD PASS\n" : "LOAD FAIL\n");
        return ok ? 0 : 1;
    }

    type("LOAD \"X:" + name + "\"\r");
    goldWait(20000);
    waitQuiet(3000, 30000);
    std::string log = fwlog.text.substr(logAt);
    int lines = 0;
    for (size_t p = 0; (p = log.find("cmd 12", p)) != std::string::npos; p++) lines++;
    std::printf("  RTL: ASCII の行の要求 %d 回、エラー %s\n", lines, log.find("ERR") == std::string::npos ? "なし" : "あり");

    int bad = 0;
    Frame r, g;
    stable(r, g);
    int diff = 0;
    for (size_t i = 0; i < r.size(); i++) diff += r[i] != g[i];
    std::printf("  LOAD の後: 参照と不一致 %d 画素\n", diff);
    print(r);
    if (diff) { std::puts("   参照:"); print(g); bad++; }

    type("LIST\r");
    runMs(2000); goldWait(2000);
    stable(r, g);
    diff = 0;
    for (size_t i = 0; i < r.size(); i++) diff += r[i] != g[i];
    std::printf("  LIST の後: 参照と不一致 %d 画素\n", diff);
    print(r);
    if (diff) { std::puts("   参照:"); print(g); bad++; }
    // 内蔵 RAM を比べる（どこが違うかを見る）
    {
        std::vector<BYTE> gr(32768);
        e500_ram(gold, gr.data());
        int shown = 0, cnt = 0;
        for (int i = 0; i < 32768; i++) {
            int x = 0x0B8000 + i;
            int rv = int(uint8_t(SMEM[x >> 2] >> ((x & 3) * 8)));
            if (rv != gr[i]) {
                cnt++;
                if (shown++ < 40) std::printf("    RAM %05X: RTL %02X 参照 %02X\n", 0xB8000 + i, rv, gr[i]);
            }
        }
        std::printf("  内蔵 RAM の違い: %d バイト\n", cnt);
    }
    if (log.find("ERR") != std::string::npos) {
        std::printf("  ファームウェアのエラー:\n%s", log.c_str());
        bad++;
    }

    e500_destroy(gold);
    top->final();
    delete top;
    std::printf(bad ? "LOAD FAIL\n" : "LOAD PASS\n");
    return bad ? 1 : 0;
}
