// シリアル経由のキー入力を、実機と同じ道で確かめる。
//
// 実機の中身をまるごと動かし、UART のピンを実際にビット単位で振って文字を
// 送る。キー行列 → KI → ROM のキー処理 → 表示 RAM まで通る。
// 同じ手順をゴールデンモデルにも与えて、出てくる画面を突き合わせる。
//
// 手順（既存エミュレータのスモークテストと同じ並び）
//   起動 → F1メインメニュー → F3 MATRIX → BASIC → 文字入力 → PROへ切替
// 起動・メニュー・MATRIX・入力後の全画素と、RUN/PROの状態を参照実装と比較する。
// F1 や BASIC は画面の作り直しを伴うので、落ち着くまで待つ必要がある。
//
// カーソルは点滅する（メインタイマ 2Hz）ので、250ms 離して 2 回取り、
// 両方で光っていた画素だけを比べる。これで点滅に振られない。
//
// テンポは実機と同じ比（768kHz）にする（-GTICK_INC=768 -GTICK_MOD=24000）。
// 毎サイクル進める設定だと機械だけが 35 倍速になり、60ms の押し下げが
// 機械時間で 2 秒近くになってオートリピートが始まってしまう。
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
extern "C" int      e500_symbols(Machine *m, int index);

#define CARD root->hw_test_top__DOT__u_card__DOT__card

// RTL 側のキーの押し方（rtl/kbd/serial_keys.v と同じ値にしておく）
static const int kHoldMs = 60, kGapMs = 40;
static const int kClkHz  = 24000000;

static Vhw_test_top           *top;
static Vhw_test_top___024root *root;
static long long               cycles = 0;

static FwLog fwlog;
static void tick() {
    top->clk = 0; top->eval();
    top->clk = 1; top->eval();
    fwlog.step(top->fw_uart_tx);
    cycles++;
}
static void runMs(int ms) {
    for (long long i = 0; i < (long long)(kClkHz / 1000) * ms; i++) tick();
}

// 115200bps / 24MHz = 1 ビット 208 サイクル
static const int kBitCyc = 208;
static void sendByte(uint8_t b) {
    auto bit = [](int v) { top->uart_rx = v; for (int i = 0; i < kBitCyc; i++) tick(); };
    bit(0);
    for (int i = 0; i < 8; i++) bit((b >> i) & 1);
    bit(1);
    for (int i = 0; i < kBitCyc; i++) tick();
}
static void sendStr(const char *s) { for (; *s; s++) sendByte(uint8_t(*s)); }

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

// 点滅に振られないよう、少し間を空けて 2 回取り、両方光っていた画素だけ残す
static Frame rtlStable() {
    Frame a = rtlFrame();
    runMs(250);
    Frame b = rtlFrame();
    for (size_t i = 0; i < a.size(); i++) a[i] = a[i] & b[i];
    return a;
}

static Frame goldFrame(Machine *m) {
    Frame f(240 * 32);
    e500_pixels(m, f.data());
    for (size_t i = 0; i < f.size(); i++) f[i] = f[i] ? 1 : 0;
    return f;
}
static Frame goldStable(Machine *m) {
    Frame a = goldFrame(m);
    e500_run(m, 1024 * 250);
    Frame b = goldFrame(m);
    for (size_t i = 0; i < a.size(); i++) a[i] = a[i] & b[i];
    return a;
}

static int dots(const Frame &f) {
    int n = 0;
    for (size_t i = 0; i < f.size(); i++) if (f[i]) n++;
    return n;
}
static void print(const Frame &f) {
    for (int y = 0; y < 32; y++) {
        std::string line;
        for (int x = 0; x < 240; x++) line += f[y * 240 + x] ? '#' : ' ';
        while (!line.empty() && line.back() == ' ') line.pop_back();
        if (!line.empty()) std::printf("|%s\n", line.c_str());
    }
}

// ゴールデンモデル側のキー番号（Keyboard.cs の表）
static int keyOf(char ch) {
    switch (ch) {
    case '1': return 46; case '2': return 54; case '3': return 62;
    case '4': return 45; case '5': return 53; case '6': return 61;
    case '7': return 44; case '8': return 52; case '9': return 60;
    case '0': return 47; case '.': return 63;
    case '+': return 71; case '-': return 70; case '*': return 69; case '/': return 68;
    case '=': return 79; case '(': return 75; case ')': return 72;
    case ' ': return 22;
    case 'A': return 3;  case 'B': return 21; case 'C': return 13; case 'D': return 11;
    case 'E': return 9;  case 'F': return 18; case 'G': return 19; case 'H': return 26;
    case 'I': return 32; case 'J': return 27; case 'K': return 34; case 'L': return 35;
    case 'M': return 29; case 'N': return 28; case 'O': return 33; case 'P': return 80;
    case 'Q': return 1;  case 'R': return 16; case 'S': return 10; case 'T': return 17;
    case 'U': return 25; case 'V': return 20; case 'W': return 8;  case 'X': return 12;
    case 'Y': return 24; case 'Z': return 5;
    default:  return -1;
    }
}
static void goldKey(Machine *m, int code) {
    e500_key(m, code / 8, code % 8, 1);
    e500_run(m, 1024 * kHoldMs);
    e500_key(m, code / 8, code % 8, 0);
    e500_run(m, 1024 * kGapMs);
}

int main(int argc, char **argv) {
    Verilated::commandArgs(argc, argv);
    const char *romPath = (argc > 1) ? argv[1] : std::getenv("PCE500_ROM");
    const char *text    = (argc > 2) ? argv[2] : "111";
    if (!romPath) { std::fprintf(stderr, "usage: tb_key <rom> [text]\n"); return 1; }

    std::FILE *f = std::fopen(romPath, "rb");
    if (!f) { std::fprintf(stderr, "ROM を開けません: %s\n", romPath); return 1; }
    std::fseek(f, 0, SEEK_END);
    long n = std::ftell(f);
    std::fseek(f, 0, SEEK_SET);
    std::vector<uint8_t> rom;
    rom.resize(size_t(n));
    if (std::fread(rom.data(), 1, rom.size(), f) != rom.size()) return 1;
    std::fclose(f);
    if (rom.size() % 1024 == 16) rom.erase(rom.begin(), rom.begin() + 16);
    bool e650 = (rom.size() == 384 * 1024);

    std::printf("機種: %s / 打つ文字: \"%s\"（押し %dms / 離し %dms）\n",
                e650 ? "PC-E650" : "PC-E500", text, kHoldMs, kGapMs);

    // ---- RTL 側 ------------------------------------------------------------
    top  = new Vhw_test_top;
    root = top->rootp;
    top->clk = 0; top->rst_n = 0; top->uart_rx = 1; top->link_rx = 1; top->px_x = 0; top->px_y = 0;
    for (int i = 0; i < 8; i++) tick();

    if (!loadCard(&CARD[0])) return 1;

    top->rst_n = 1;
    while (!top->load_done && cycles < 200000000) tick();
    if (!top->load_done) { std::printf("  読み込みが終わらない\n"); return 1; }
    std::printf("  読み込み完了（%lld サイクル）\n", cycles);

    runMs(400);
    Frame rtlBoot = rtlStable();
    std::printf("  起動後（点灯 %d ドット）\n", dots(rtlBoot));

    sendStr("\x1bOP");      // F1
    runMs(1000);
    Frame rtlMenu = rtlStable();
    std::printf("  F1 のあと（点灯 %d ドット）\n", dots(rtlMenu));

    sendStr("\x1bOR");      // Main menu F3 = MATRIX.
    runMs(1000);
    Frame rtlMatrix = rtlStable();
    std::printf("  MATRIX F3（点灯 %d ドット）\n", dots(rtlMatrix));

    sendByte(0x02);         // Ctrl-B = BASIC
    runMs(1000);
    Frame beforeTyping = rtlFrame();
    long long sentAt = cycles;
    sendStr(text);
    long long waitUntil = cycles + (long long)(100 * int(std::strlen(text)) + 500) * (kClkHz / 1000);
    double firstChangeMs = -1;
    while (cycles < waitUntil) {
        runMs(1);
        if (firstChangeMs < 0 && rtlFrame() != beforeTyping)
            firstChangeMs = double(cycles - sentAt) / (kClkHz / 1000.0);
    }
    std::printf("  UART send -> first screen change: %.3fms\n", firstChangeMs);
    Frame rtlTyped = rtlStable();
    std::printf("  打ったあと（点灯 %d ドット）\n", dots(rtlTyped));
    print(rtlTyped);

    // ---- ゴールデンモデル側（同じ手順）------------------------------------
    Machine *m = e500_create(rom.data(), int(rom.size()));
    e500_reset(m, 1);
    e500_run(m, 1024 * 400);
    Frame goldBoot = goldStable(m);
    goldKey(m, 86);                 // F1
    e500_run(m, 1024 * 1000);
    Frame goldMenu = goldStable(m);
    goldKey(m, 84);                 // F3 = MATRIX.
    e500_run(m, 1024 * 1000);
    Frame goldMatrix = goldStable(m);
    goldKey(m, 4);                  // BASIC
    e500_run(m, 1024 * 1000);
    for (const char *p = text; *p; p++) {
        int code = keyOf(*p);
        if (code >= 0) goldKey(m, code);
    }
    e500_run(m, 1024 * 500);
    Frame goldTyped = goldStable(m);
    std::printf("  ゴールデンモデル（点灯 %d ドット）\n", dots(goldTyped));

    int bad = 0;
    auto compareFrame = [&](const char *name, const Frame &got, const Frame &want) {
        int count = 0;
        for (size_t i = 0; i < got.size(); i++) if (got[i] != want[i]) {
            if (count < 8) std::printf("  %s pixel (%zu,%zu): RTL=%d golden=%d\n", name, i%240, i/240, got[i], want[i]);
            count++;
        }
        std::printf("  %s mismatches: %d\n", name, count);
        if (count) bad++;
    };
    compareFrame("Boot", rtlBoot, goldBoot);
    compareFrame("Main menu", rtlMenu, goldMenu);
    compareFrame("MATRIX F3", rtlMatrix, goldMatrix);
    if (rtlMatrix == rtlMenu || goldMatrix == goldMenu) {
        std::puts("  MATRIX did not open"); bad++;
    }
    if (top->fault) { std::printf("  未実装の命令に当たった（fault）\n"); bad++; }
    if (rtlMenu == rtlBoot) { std::printf("  F1 で画面が変わらない。キーが届いていない\n"); bad++; }
    if (rtlTyped == rtlMenu) { std::printf("  文字を打っても画面が変わらない\n"); bad++; }
    if (rtlTyped != goldTyped) {
        int diff = 0;
        for (size_t i = 0; i < rtlTyped.size(); i++) if (rtlTyped[i] != goldTyped[i]) diff++;
        std::printf("  ゴールデンモデルと %d 画素違う。ゴールデン側の画面:\n", diff);
        print(goldTyped);
        bad++;
    } else {
        std::printf("  ゴールデンモデルと画素一致\n");
    }
    auto compareSymbols = [&](const char *mode, unsigned modeBit) {
        unsigned want = unsigned(e500_symbols(m,0)) | (unsigned(e500_symbols(m,4)) << 8) |
                        (unsigned(e500_symbols(m,5)) << 16);
        std::printf("  %s symbols: RTL=%06X golden=%06X\n", mode, top->lcd_symbols, want);
        if (top->lcd_symbols != want || !(want & modeBit)) {
            std::puts("  インジケーター状態が違う"); bad++;
        }
    };
    compareSymbols("RUN", 2);
    sendByte(0x02); runMs(1000);  // BASIC toggles RUN -> PRO.
    goldKey(m, 4); e500_run(m, 1024 * 1000);
    compareSymbols("PRO", 4);
    std::printf("  %lld サイクル（%.0fms 相当）\n", cycles, double(cycles) / (kClkHz / 1000.0));

    e500_destroy(m);
    top->final();
    delete top;
    std::printf(bad ? "KEY FAIL\n" : "KEY PASS\n");
    return bad ? 1 : 0;
}
