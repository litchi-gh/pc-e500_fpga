// CE-140F（microSD の CE140F フォルダ = X: ドライブ）を、実機と同じ道で確かめる。
//
// 実機の中身をまるごと動かし、UART から BASIC を打って
//   10 PRINT 123 / 20 END → SAVE "X:T.BAS" → NEW → LOAD "X:T.BAS" → LIST
// を行う。同じ手順を参照エミュレータ（CE-140F のモデル入り、フォルダに保存）にも与え、
//   - LIST 後の画面が一致すること
//   - SD イメージに保存された T.BAS と、参照側が保存した T.BAS が同じバイト列であること
// を見る。最後に FILES で一覧が出ることを見る（参照とは仕様が違うので比べない）。
//
// テンポは実機と同じ（-GTICK_INC=768 -GTICK_MOD=24000）。CE-140F の待ち時間は
// 実時間（µs）なので、機械時間で比べるとテンポの影響を受ける。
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
extern "C" int      e500_disk_trace(Machine *m, char *out, int length);

#define CARD root->hw_test_top__DOT__u_card__DOT__card

static const int kHoldMs = 60, kGapMs = 40;
static const int kClkHz  = 24000000;

static Vhw_test_top           *top;
static Vhw_test_top___024root *root;
static long long               cycles = 0;
static FwLog                   fwlog;

static void tick() {
    top->clk = 0; top->eval();
    top->clk = 1; top->eval();
    fwlog.step(top->fw_uart_tx);
    cycles++;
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
static Frame rtlStable() {
    Frame a = rtlFrame(); runMs(250); Frame b = rtlFrame();
    for (size_t i = 0; i < a.size(); i++) a[i] &= b[i];
    return a;
}
static Frame goldFrame(Machine *m) {
    Frame f(240 * 32);
    e500_pixels(m, f.data());
    for (auto &v : f) v = v ? 1 : 0;
    return f;
}
static Frame goldStable(Machine *m) {
    Frame a = goldFrame(m); e500_run(m, 1024 * 250); Frame b = goldFrame(m);
    for (size_t i = 0; i < a.size(); i++) a[i] &= b[i];
    return a;
}
static void print(const Frame &f) {
    for (int y = 0; y < 32; y++) {
        std::string line;
        for (int x = 0; x < 240; x++) line += f[y * 240 + x] ? '#' : ' ';
        while (!line.empty() && line.back() == ' ') line.pop_back();
        if (!line.empty()) std::printf("    |%s\n", line.c_str());
    }
}

// 文字 → {SHIFT, キー番号}（rtl/kbd/serial_keys.v と同じ表の一部）
static bool asciiKey(char ch, bool &shift, int &code) {
    shift = false;
    switch (ch) {
    case '1': code = 46; return true; case '2': code = 54; return true;
    case '3': code = 62; return true; case '4': code = 45; return true;
    case '5': code = 53; return true; case '6': code = 61; return true;
    case '7': code = 44; return true; case '8': code = 52; return true;
    case '9': code = 60; return true; case '0': code = 47; return true;
    case '.': code = 63; return true; case ' ': code = 22; return true;
    case '\r': code = 39; return true;
    case '"': shift = true; code = 8; return true;
    case ':': shift = true; code = 37; return true;
    }
    static const int az[26] = {3, 21, 13, 11, 9, 18, 19, 26, 32, 27, 34, 35, 29,
                               28, 33, 80, 1, 16, 10, 17, 25, 20, 8, 12, 24, 5};
    if (ch >= 'A' && ch <= 'Z') { code = az[ch - 'A']; return true; }
    return false;
}
// SHIFT が要る文字は SHIFT を先に 40ms 押す（rtl/kbd/serial_keys.v と同じ）
static void goldKey(Machine *m, int code, bool shift = false) {
    if (shift) { e500_key(m, 6 / 8, 6 % 8, 1); e500_run(m, 1024 * 40); }
    e500_key(m, code / 8, code % 8, 1);
    e500_run(m, 1024 * kHoldMs);
    e500_key(m, code / 8, code % 8, 0);
    if (shift) e500_key(m, 6 / 8, 6 % 8, 0);
    e500_run(m, 1024 * kGapMs);
}

// 両方に同じ文字列を打ち、waitMs だけ待つ
static Machine *gold;
static void type(const char *s, int waitMs) {
    std::printf("  打つ: \"");
    for (const char *p = s; *p; p++) std::printf(*p == '\r' ? "\\r" : "%c", *p);
    std::printf("\"\n");
    for (const char *p = s; *p; p++) {
        bool sh; int code;
        if (!asciiKey(*p, sh, code)) { std::printf("  打てない文字 %c\n", *p); std::exit(1); }
        goldKey(gold, code, sh);
        sendByte(uint8_t(*p));
    }
    // RTL 側は 1 文字 100ms で押されていく
    runMs(100 * int(std::strlen(s)) + waitMs);
    e500_run(gold, 1024 * waitMs);
}

static std::vector<uint8_t> readFile(const char *path) {
    std::vector<uint8_t> v;
    std::FILE *f = std::fopen(path, "rb");
    if (!f) return v;
    for (int c; (c = std::fgetc(f)) != EOF;) v.push_back(uint8_t(c));
    std::fclose(f);
    return v;
}

int main(int argc, char **argv) {
    Verilated::commandArgs(argc, argv);
    const char *romPath = (argc > 1) ? argv[1] : std::getenv("PCE500_ROM");
    const char *fatimg  = (argc > 2) ? argv[2] : "/tmp/pce500-fatimg/fatimg";
    if (!romPath) { std::fprintf(stderr, "usage: tb_ce140f <rom> [fatimg]\n"); return 1; }
    std::vector<uint8_t> rom = readFile(romPath);
    if (rom.size() % 1024 == 16) rom.erase(rom.begin(), rom.begin() + 16);

    // ---- 参照側（CE-140F をフォルダに）-------------------------------------
    std::system("rm -rf /tmp/pce500-ce140f && mkdir -p /tmp/pce500-ce140f/gold");
    gold = e500_create(rom.data(), int(rom.size()));
    e500_reset(gold, 1);
    if (!e500_disk_mount(gold, L"/tmp/pce500-ce140f/gold", 0)) { std::puts("  参照側のマウント失敗"); return 1; }

    // ---- RTL 側 ------------------------------------------------------------
    top  = new Vhw_test_top;
    root = top->rootp;
    top->clk = 0; top->rst_n = 0; top->uart_rx = 1; top->link_rx = 1; top->px_x = 0; top->px_y = 0;
    for (int i = 0; i < 8; i++) tick();
    if (!loadCard(&CARD[0])) return 1;
    top->rst_n = 1;
    while (!top->load_done && cycles < 200000000) tick();
    if (!top->load_done) { std::puts("  読み込みが終わらない"); return 1; }

    // 起動 → F1 → BASIC（RUN）→ BASIC（PRO）
    runMs(400);                      e500_run(gold, 1024 * 400);
    sendByte(0x1b); sendByte('O'); sendByte('P'); goldKey(gold, 86);
    runMs(1000);                     e500_run(gold, 1024 * 1000);
    sendByte(0x02); goldKey(gold, 4);
    runMs(1000);                     e500_run(gold, 1024 * 1000);
    sendByte(0x02); goldKey(gold, 4);
    runMs(1000);                     e500_run(gold, 1024 * 1000);

    type("10 PRINT 123\r", 500);
    type("20 END\r", 500);
    type("SAVE \"X:T.BAS\"\r", 6000);
    type("NEW\r", 500);
    type("LOAD \"X:T.BAS\"\r", 6000);
    type("LIST\r", 1000);

    int bad = 0;
    Frame r = rtlStable(), g = goldStable(gold);
    int diff = 0;
    for (size_t i = 0; i < r.size(); i++) diff += r[i] != g[i];
    std::printf("  LIST 後の画面: 不一致 %d 画素\n", diff);
    if (diff) { std::puts("  RTL:"); print(r); std::puts("  参照:"); print(g); bad++; }

    // 保存されたファイルを比べる
    std::FILE *f = std::fopen("/tmp/pce500-ce140f/card.img", "wb");
    std::fwrite(&CARD[0], 1, kCardBytes, f);
    std::fclose(f);
    std::string cmd = std::string(fatimg) + " get /tmp/pce500-ce140f/card.img CE140F/T.BAS /tmp/pce500-ce140f/rtl_T.BAS";
    int rc = std::system(cmd.c_str());
    std::vector<uint8_t> fr = readFile("/tmp/pce500-ce140f/rtl_T.BAS");
    std::vector<uint8_t> fg = readFile("/tmp/pce500-ce140f/gold/T.BAS");
    std::printf("  T.BAS: RTL %zu バイト / 参照 %zu バイト\n", fr.size(), fg.size());
    if (rc != 0 || fr.empty()) { std::puts("  RTL 側に T.BAS が無い"); bad++; }
    else if (fr != fg) {
        std::puts("  T.BAS の中身が違う");
        for (size_t i = 0; i < std::max(fr.size(), fg.size()) && i < 64; i++)
            std::printf("    %3zu: %02X %02X\n", i, i < fr.size() ? fr[i] : 0, i < fg.size() ? fg[i] : 0);
        bad++;
    }

    // FILES（一覧）
    // 参照エミュレータは検索パターン X:????????.??? を厳密に照合して（? は 1 文字だけ）
    // T.BAS を 0 件にする。移植元の v1.8 はパターンを見ずに全ファイルを数えるので、
    // ここは参照と比べず、一覧の要求（06）に答えて画面に一覧が出たことを見る。
    size_t logAt = fwlog.text.size();
    Frame before = rtlStable();
    type("FILES \"X:\"\r", 4000);
    r = rtlStable();
    std::string after = fwlog.text.substr(logAt);
    bool listed = after.find("cmd 05") != std::string::npos && after.find("cmd 06") != std::string::npos;
    std::printf("  FILES: 一覧の要求 %s、画面 %s\n", listed ? "あり" : "なし", r != before ? "変化あり" : "変化なし");
    print(r);
    if (!listed || r == before || after.find("ERR") != std::string::npos) { std::puts("  FILES が働いていない"); bad++; }

    char trace[4096];
    e500_disk_trace(gold, trace, sizeof trace);
    std::printf("  参照側 CE-140F の記録（末尾）:\n%s\n", trace + (std::strlen(trace) > 1500 ? std::strlen(trace) - 1500 : 0));

    if (top->fault) { std::puts("  RTL が fault"); bad++; }
    e500_destroy(gold);
    top->final();
    delete top;
    std::printf(bad ? "CE140F FAIL\n" : "CE140F PASS\n");
    return bad ? 1 : 0;
}
