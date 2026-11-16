// BEEP を実機と同じ道で鳴らし、ブザーの動きをゴールデンモデルと突き合わせる。
//
// 実機の中身をまるごと動かし、UART から文を打って ENTER を送る。
// ROM が SCR（FDh）の BZ2-0 を書き換える列（モードと滞在ステート数）を、
// 同じ手順を与えたゴールデンモデルの列と比べる。
//
// 時間はステート数で比べる。ソフトウェアで作る音（BEEP n,音程,長さ）は
// 命令の実行で時間を数えるので、ステート数がそのまま一致するはず。
// 長さをタイマ割込みで数えている部分は、RTL のタイマが実時間（768kHz の
// テンポ）、参照実装がステート数（1,024,000/秒 換算）で動くので
// 0.75 倍になりうる。その差は結果に比として出す。
//
// あわせて、モード 3 / 2 の間の XOUT の半周期が 128 / 256 ステートであること、
// beep_p と beep_n が逆相であることを見る。
#include "Vhw_test_top.h"
#include "Vhw_test_top___024root.h"
#include "verilated.h"
#include "card.h"

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <string>
#include <vector>

typedef unsigned char BYTE;
struct Machine;
extern "C" Machine *e500_create(const BYTE *rom, int size);
extern "C" void     e500_destroy(Machine *m);
extern "C" void     e500_reset(Machine *m, int cold);
extern "C" int      e500_run(Machine *m, int cycles);
extern "C" void     e500_key(Machine *m, int row, int bit, int down);
extern "C" int      e500_imem(Machine *m, BYTE *out);
extern "C" unsigned long long e500_cycles(Machine *m);

#define CARD  root->hw_test_top__DOT__u_card__DOT__card
#define STICK root->hw_test_top__DOT__u_core__DOT__state_tick
#define BMODE root->hw_test_top__DOT__u_core__DOT__u_beep__DOT__last_mode

static const int kHoldMs = 60, kGapMs = 40;
static const int kClkHz  = 24000000;

static Vhw_test_top           *top;
static Vhw_test_top___024root *root;
static long long               cycles = 0, states = 0;

static FwLog fwlog;
static void tick() {
    top->clk = 0; top->eval();
    top->clk = 1; top->eval();
    fwlog.step(top->fw_uart_tx);
    cycles++;
    if (STICK) states++;
}
static void runMs(int ms) {
    for (long long i = 0; i < (long long)(kClkHz / 1000) * ms; i++) tick();
}
static const int kBitCyc = 208;   // 115200bps
static void sendByte(uint8_t b) {
    auto bit = [](int v) { top->uart_rx = v; for (int i = 0; i < kBitCyc; i++) tick(); };
    bit(0);
    for (int i = 0; i < 8; i++) bit((b >> i) & 1);
    bit(1);
    for (int i = 0; i < kBitCyc; i++) tick();
}

static int keyOf(char ch) {
    switch (ch) {
    case '1': return 46; case '2': return 54; case '3': return 62;
    case '4': return 45; case '5': return 53; case '6': return 61;
    case '7': return 44; case '8': return 52; case '9': return 60;
    case '0': return 47; case ',': return 36; case ' ': return 22;
    case 'B': return 21; case 'E': return 9; case 'P': return 80;
    default:  return -1;
    }
}
static void goldKey(Machine *m, int code) {
    e500_key(m, code / 8, code % 8, 1);
    e500_run(m, 1024 * kHoldMs);
    e500_key(m, code / 8, code % 8, 0);
    e500_run(m, 1024 * kGapMs);
}
static int goldMode(Machine *m) {
    BYTE imem[256];
    e500_imem(m, imem);
    return (imem[0xfd] >> 4) & 7;
}

struct Seg { int mode; long long len; };   // モードと滞在ステート数

// 最初の変化からの列に直す。最後の区間（終わりが見えない）は捨てる。
static std::vector<Seg> segments(const std::vector<std::pair<long long, int>> &ev) {
    std::vector<Seg> s;
    for (size_t i = 1; i + 1 < ev.size(); i++)
        s.push_back({ev[i].second, ev[i + 1].first - ev[i].first});
    return s;
}

int main(int argc, char **argv) {
    Verilated::commandArgs(argc, argv);
    const char *romPath = (argc > 1) ? argv[1] : std::getenv("PCE500_ROM");
    const char *text    = (argc > 2) ? argv[2] : "BEEP 1,100,20";
    if (!romPath) { std::fprintf(stderr, "usage: tb_beep <rom> [text]\n"); return 1; }
    for (const char *p = text; *p; p++)
        if (keyOf(*p) < 0) { std::fprintf(stderr, "打てない文字: '%c'\n", *p); return 1; }

    std::FILE *f = std::fopen(romPath, "rb");
    if (!f) { std::fprintf(stderr, "ROM を開けません: %s\n", romPath); return 1; }
    std::vector<uint8_t> rom;
    for (int c; (c = std::fgetc(f)) != EOF;) rom.push_back(uint8_t(c));
    std::fclose(f);
    if (rom.size() % 1024 == 16) rom.erase(rom.begin(), rom.begin() + 16);
    bool e650 = (rom.size() == 384 * 1024);
    std::printf("機種: %s / 文: \"%s\"\n", e650 ? "PC-E650" : "PC-E500", text);

    const double kRecordSec = 4.0;

    // ---- ゴールデンモデル --------------------------------------------------
    Machine *m = e500_create(rom.data(), int(rom.size()));
    e500_reset(m, 1);
    e500_run(m, 1024 * 400);
    goldKey(m, 86); e500_run(m, 1024 * 1000);   // F1
    goldKey(m, 4);  e500_run(m, 1024 * 1000);   // BASIC
    for (const char *p = text; *p; p++) goldKey(m, keyOf(*p));
    e500_run(m, 1024 * 300);
    std::vector<std::pair<long long, int>> gev;
    {
        e500_key(m, 39 / 8, 39 % 8, 1);            // ENTER
        unsigned long long t0 = e500_cycles(m);
        unsigned long long end = t0 + (unsigned long long)(kRecordSec * 1024000);
        bool released = false;
        int mode = goldMode(m);
        gev.push_back({0, mode});
        while (e500_cycles(m) < end) {
            if (!released && e500_cycles(m) >= t0 + 1024 * kHoldMs) {
                e500_key(m, 39 / 8, 39 % 8, 0); released = true;
            }
            if (e500_run(m, 1)) { std::puts("  ゴールデンモデルが fault"); return 1; }
            int now = goldMode(m);
            if (now != mode) { mode = now; gev.push_back({(long long)(e500_cycles(m) - t0), mode}); }
        }
    }
    e500_destroy(m);

    // ---- RTL 側 ------------------------------------------------------------
    top  = new Vhw_test_top;
    root = top->rootp;
    top->clk = 0; top->rst_n = 0; top->uart_rx = 1; top->link_rx = 1; top->px_x = 0; top->px_y = 0;
    for (int i = 0; i < 8; i++) tick();
    if (!loadCard(&CARD[0])) return 1;
    top->rst_n = 1;
    while (!top->load_done && cycles < 200000000) tick();
    if (!top->load_done) { std::printf("  読み込みが終わらない\n"); return 1; }

    int bad = 0;
    // 起動前後はブザーが鳴らないこと
    runMs(400);
    sendByte(0x1b); sendByte('O'); sendByte('P'); runMs(1000);   // F1
    sendByte(0x02); runMs(1000);                                  // BASIC
    for (const char *p = text; *p; p++) sendByte(uint8_t(*p));
    runMs(100 * int(std::strlen(text)) + 300);

    std::vector<std::pair<long long, int>> rev;
    std::map<int, std::map<long long, int>> halfStates;   // モードごとの XOUT 半周期
    int pnBad = 0;
    {
        sendByte('\r');
        long long s0 = states;
        long long end = cycles + (long long)(kRecordSec * kClkHz);
        int mode = BMODE;
        rev.push_back({0, mode});
        int xq = top->beep_xout;
        long long lastEdge = states;
        while (cycles < end) {
            tick();
            int now = BMODE;
            if (now != mode) { mode = now; rev.push_back({states - s0, mode}); lastEdge = states; xq = top->beep_xout; }
            if (top->beep_xout != xq) {
                halfStates[mode][states - lastEdge]++;
                lastEdge = states; xq = top->beep_xout;
            }
            if (top->beep_p && top->beep_n) pnBad++;
        }
        // 鳴り終わったら両方 Low（直流をかけない）
        if (top->beep_p || top->beep_n) {
            std::puts("  鳴り終わっても beep_p / beep_n が Low に戻らない"); bad++;
        }
    }
    if (pnBad) { std::printf("  beep_p と beep_n が同時に High: %d サイクル\n", pnBad); bad++; }
    if (top->fault) { std::puts("  RTL が fault"); bad++; }

    // ---- 比較 --------------------------------------------------------------
    std::vector<Seg> g = segments(gev), r = segments(rev);
    std::printf("  モードの変化: golden %zu 回 / RTL %zu 回\n", gev.size() - 1, rev.size() - 1);
    size_t n = std::min(g.size(), r.size());
    bool sameSeq = g.size() == r.size();
    for (size_t i = 0; i < n; i++) if (g[i].mode != r[i].mode) sameSeq = false;
    if (!sameSeq) { std::puts("  モードの並びが違う"); bad++; }

    // 区間ごとの比（RTL / golden）を集計
    std::map<int, std::pair<double, double>> ratio;   // モード → (最小, 最大)
    for (size_t i = 0; i < n; i++) {
        if (i < 12)
            std::printf("    #%2zu mode %d  golden %7lld  RTL %7lld  (x%.3f)\n",
                        i, g[i].mode, g[i].len, r[i].len, double(r[i].len) / double(g[i].len));
        double q = double(r[i].len) / double(g[i].len);
        auto it = ratio.find(g[i].mode);
        if (it == ratio.end()) ratio[g[i].mode] = {q, q};
        else { it->second.first = std::min(it->second.first, q); it->second.second = std::max(it->second.second, q); }
    }
    for (auto &kv : ratio)
        std::printf("  mode %d の滞在 RTL/golden: %.3f 〜 %.3f\n", kv.first, kv.second.first, kv.second.second);

    // 先頭の 2 区間は ENTER の打鍵音とその後の間。打鍵音の長さはサブタイマ
    // （実時間）で決まるので比べない。BEEP 本体は命令の実行で時間を数えるので
    // ステート数が一致するはず（命令の切れ目の差として 4 ステートまで許す）。
    int lenBad = 0;
    for (size_t i = 2; i < n; i++)
        if (std::llabs(r[i].len - g[i].len) > 4) {
            if (lenBad < 8)
                std::printf("  #%zu mode %d の長さが違う: golden %lld / RTL %lld\n",
                            i, g[i].mode, g[i].len, r[i].len);
            lenBad++;
        }
    if (lenBad) bad++;
    if (n < 3) { std::puts("  BEEP の区間が記録されていない"); bad++; }

    for (auto &kv : halfStates) {
        std::printf("  mode %d の XOUT 半周期（ステート:回数）:", kv.first);
        int shown = 0;
        for (auto &h : kv.second) if (shown++ < 6) std::printf(" %lld:%d", h.first, h.second);
        std::printf("\n");
    }
    // モード 2 / 3 の内側の半周期は 256 / 128 ステートちょうど
    auto onlyPeriod = [&](int mode, long long want) {
        auto it = halfStates.find(mode);
        if (it == halfStates.end()) return;
        for (auto &h : it->second)
            if (h.first != want && h.first > want) {   // 区間の最後で切れたものは短い
                std::printf("  mode %d の半周期 %lld（期待 %lld）\n", mode, h.first, want); bad++;
            }
        if (!it->second.count(want)) { std::printf("  mode %d の半周期 %lld が一度も無い\n", mode, want); bad++; }
    };
    onlyPeriod(2, 256);
    onlyPeriod(3, 128);

    top->final();
    delete top;
    std::printf(bad ? "BEEP FAIL\n" : "BEEP PASS\n");
    return bad ? 1 : 0;
}
