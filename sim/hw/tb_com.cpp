// SIO（COM:）と RP2040 とのつなぎ（rp_link.v）を、実機と同じ道で確かめる。
// テストベンチが RP2040 の代わりをする（1Mbps の UART で 2 バイトの知らせをやり取り）。
//
//   1. 10 PRINT 123 / 20 END を打ち、SAVE "COM:" で出てくるバイト列を見る
//      （既定の 1200bps・CR 区切り・終わりは 1A。1 バイトに 1 フレーム分の時間がかかること）
//   2. NEW → LOAD "COM:" で別のプログラムを送り込み、もう一度 SAVE "COM:" して同じものが出ること
//   3. USB キーボードの報告（ブート形式）で LIST を打ち、画面を参照と比べる。
//      参照は同じプログラムをキーで打ち込んで LIST したもの
//
// 参照エミュレータは SIO を持たないので、COM: のバイト列は期待値と比べる。
// テンポは実機と同じ（-GTICK_INC=768 -GTICK_MOD=24000）。
#include "Vhw_test_top.h"
#include "Vhw_test_top___024root.h"
#include "verilated.h"
#include "card.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <deque>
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

#define CARD root->hw_test_top__DOT__u_card__DOT__card

static const int kHoldMs = 60, kGapMs = 40;
static const int kClkHz  = 24000000;
static const int kLinkBit = 24;   // 1Mbps

static Vhw_test_top           *top;
static Vhw_test_top___024root *root;
static long long               cycles = 0;
static FwLog                   fwlog;

// ---- RP2040 の代わり ----------------------------------------------------------
struct Rp {
    // 送る側（FPGA の link_rx へ）
    std::deque<uint8_t> out;
    int  ostate = 0, ocnt = 0, obit = 0; uint8_t ocur = 0;
    // 受ける側（FPGA の link_tx から）
    int  istate = 0, icnt = 0, ibit = 0; uint8_t ich = 0;
    bool haveHead = false; uint8_t head = 0;
    // 受け取ったもの
    std::vector<uint8_t>   com;          // COM: から出たバイト
    std::vector<long long> comAt;        // そのときのサイクル
    int  ucr = -1, lines = -1;
    bool ready = false;

    void send(int type, uint8_t d) {
        out.push_back(uint8_t(0x80 | (type << 1) | (d >> 7)));
        out.push_back(uint8_t(d & 0x7f));
    }
    void step(int tx) {
        // 送る: 1 ビット 24 サイクル
        if (ostate == 0) {
            if (!out.empty()) { ocur = out.front(); out.pop_front(); ostate = 1; obit = -1; ocnt = kLinkBit; top->link_rx = 0; }
        } else if (--ocnt == 0) {
            ocnt = kLinkBit;
            obit++;
            if (obit < 8)       top->link_rx = (ocur >> obit) & 1;
            else if (obit == 8) top->link_rx = 1;
            else                ostate = 0;
        }
        // 受ける
        if (istate == 0) { if (!tx) { istate = 1; icnt = kLinkBit + kLinkBit / 2; ibit = 0; ich = 0; } return; }
        if (--icnt) return;
        if (ibit < 8) { ich |= (tx & 1) << ibit; ibit++; icnt = kLinkBit; return; }
        istate = 0;
        if (ich & 0x80) { haveHead = true; head = ich; return; }
        if (!haveHead) return;
        haveHead = false;
        uint8_t d = uint8_t(((head & 1) << 7) | ich);
        switch ((head >> 1) & 0x3f) {
        case 1: com.push_back(d); comAt.push_back(cycles); break;
        case 2: ucr = d; break;
        case 3: lines = d; break;
        case 4: ready = d & 1; break;
        }
    }
} rp;

static void tick() {
    top->clk = 0; top->eval();
    top->clk = 1; top->eval();
    fwlog.step(top->fw_uart_tx);
    rp.step(top->link_tx);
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
static void goldKey(Machine *m, int code, bool shift = false) {
    if (shift) { e500_key(m, 6 / 8, 6 % 8, 1); e500_run(m, 1024 * 40); }
    e500_key(m, code / 8, code % 8, 1);
    e500_run(m, 1024 * kHoldMs);
    e500_key(m, code / 8, code % 8, 0);
    if (shift) e500_key(m, 6 / 8, 6 % 8, 0);
    e500_run(m, 1024 * kGapMs);
}

static Machine *gold;
static void show(const char *what, const char *s) {
    std::printf("  %s: \"", what);
    for (const char *p = s; *p; p++) std::printf(*p == '\r' ? "\\r" : "%c", *p);
    std::printf("\"\n");
}
// RTL にだけ打つ（シリアルのキー入力）
static void typeRtl(const char *s, int waitMs) {
    show("RTL に打つ", s);
    for (const char *p = s; *p; p++) sendByte(uint8_t(*p));
    runMs(100 * int(std::strlen(s)) + waitMs);
}
// 参照にだけ打つ
static void typeGold(const char *s, int waitMs) {
    show("参照に打つ", s);
    for (const char *p = s; *p; p++) {
        bool sh; int code;
        if (!asciiKey(*p, sh, code)) { std::printf("  打てない文字 %c\n", *p); std::exit(1); }
        goldKey(gold, code, sh);
    }
    e500_run(gold, 1024 * waitMs);
}
static void typeBoth(const char *s, int waitMs) {
    typeGold(s, 0);
    typeRtl(s, waitMs);
    e500_run(gold, 1024 * waitMs);
}

// USB キーボードの報告（ブート形式 8 バイト）を RP2040 として送る
static void hidReport(uint8_t mod, uint8_t key) {
    uint8_t r[8] = {mod, 0, key, 0, 0, 0, 0, 0};
    for (int i = 0; i < 8; i++) rp.send(8 + i, r[i]);
}
static uint8_t hidUsage(char ch) {
    if (ch >= 'A' && ch <= 'Z') return uint8_t(0x04 + ch - 'A');
    if (ch == '\r') return 0x28;
    return 0;
}
static void typeHid(const char *s, int waitMs) {
    show("USB キーボードで打つ", s);
    for (const char *p = s; *p; p++) {
        hidReport(0, hidUsage(*p)); runMs(kHoldMs);
        hidReport(0, 0);            runMs(kGapMs);
    }
    runMs(waitMs);
}

static std::string visible(const std::vector<uint8_t> &v) {
    std::string s;
    for (uint8_t c : v) {
        char t[8];
        if (c >= 0x20 && c < 0x7f) { s += char(c); continue; }
        std::snprintf(t, sizeof t, "<%02X>", c);
        s += t;
    }
    return s;
}

int main(int argc, char **argv) {
    Verilated::commandArgs(argc, argv);
    const char *romPath = (argc > 1) ? argv[1] : std::getenv("PCE500_ROM");
    if (!romPath) { std::fprintf(stderr, "usage: tb_com <rom>\n"); return 1; }
    std::vector<uint8_t> rom;
    { std::FILE *f = std::fopen(romPath, "rb"); for (int c; (c = std::fgetc(f)) != EOF;) rom.push_back(uint8_t(c)); std::fclose(f); }
    if (rom.size() % 1024 == 16) rom.erase(rom.begin(), rom.begin() + 16);

    gold = e500_create(rom.data(), int(rom.size()));
    e500_reset(gold, 1);

    top  = new Vhw_test_top;
    root = top->rootp;
    fwlog.quiet = true;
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

    int bad = 0;
    std::printf("  つなぎ: UCR %02X、出力線 %d、受け取り %s\n", rp.ucr, rp.lines, rp.ready ? "可" : "不可");
    if (rp.ucr != 0 || !rp.ready) { std::puts("  閉じている状態の知らせがおかしい"); bad++; }

    // ---- 1. SAVE "COM:" ------------------------------------------------------
    typeRtl("10 PRINT 123\r", 500);
    typeRtl("20 END\r", 500);
    typeRtl("SAVE \"COM:\"\r", 3000);
    std::string got = visible(rp.com);
    std::printf("  SAVE \"COM:\" で出たもの（%zu バイト）: %s\n", rp.com.size(), got.c_str());
    const std::string want1 = "10 PRINT 123<0D>20 END<0D><1A>";
    if (got != want1) { std::printf("  期待: %s\n", want1.c_str()); bad++; }
    if (rp.comAt.size() >= 2) {
        double ms = double(rp.comAt.back() - rp.comAt.front()) / (rp.comAt.size() - 1) / (kClkHz / 1000.0);
        std::printf("  1 バイトの間隔 %.2f ms（1200bps・8N1 なら 8.33ms 以上）\n", ms);
        if (ms < 8.3) bad++;
    }
    std::printf("  閉じたあと: UCR %02X\n", rp.ucr);
    if (rp.ucr & 0x70) { std::puts("  SAVE のあと閉じていない"); bad++; }

    // ---- 2. LOAD "COM:" → もう一度 SAVE -------------------------------------
    typeRtl("NEW\r", 500);
    typeRtl("LOAD \"COM:\"\r", 300);
    std::printf("  LOAD 中: UCR %02X、受け取り %s\n", rp.ucr, rp.ready ? "可" : "不可");
    if (!(rp.ucr & 0x70)) { std::puts("  LOAD で開いていない"); bad++; }
    const char *prog = "10 PRINT 456\r20 GOTO 10\r\x1a";
    for (const char *p = prog; *p; p++) {
        // RP2040 と同じく、受け取れると言われている間だけ送る
        int guard = 0;
        while (!rp.ready && guard++ < 2000) runMs(1);
        rp.send(1, uint8_t(*p));
        runMs(1);
    }
    runMs(2000);
    rp.com.clear(); rp.comAt.clear();
    typeRtl("SAVE \"COM:\"\r", 3000);
    got = visible(rp.com);
    std::printf("  読み込んだものを SAVE \"COM:\"（%zu バイト）: %s\n", rp.com.size(), got.c_str());
    const std::string want2 = "10 PRINT 456<0D>20 GOTO 10<0D><1A>";
    if (got != want2) { std::printf("  期待: %s\n", want2.c_str()); bad++; }

    // ---- 3. USB キーボードで LIST ------------------------------------------
    typeGold("NEW\r", 500);
    typeGold("10 PRINT 456\r", 500);
    typeGold("20 GOTO 10\r", 500);
    typeGold("LIST\r", 1000);
    typeHid("LIST\r", 1000);
    Frame r = rtlStable(), g = goldStable(gold);
    int diff = 0;
    for (size_t i = 0; i < r.size(); i++) diff += r[i] != g[i];
    std::printf("  LIST 後の画面: 不一致 %d 画素\n", diff);
    if (diff) { std::puts("  RTL:"); print(r); std::puts("  参照:"); print(g); bad++; }

    if (top->fault) { std::puts("  RTL が fault"); bad++; }
    e500_destroy(gold);
    top->final();
    delete top;
    std::printf(bad ? "COM FAIL\n" : "COM PASS\n");
    return bad ? 1 : 0;
}
