// 内蔵 RAM の保存と復元（fw/ramsave.c）を、実機と同じ道で確かめる。
//
//   1. 起動（SD に RAM ファイルは無い）→ PRO モードで 10 PRINT 123 を入れる
//   2. Ctrl-O（OFF）→ ファームウェアが PC-E500.RAM を書くのを待つ
//   3. 電源断をまねる: リセットし、SDRAM 上の内蔵 RAM を消す（SD の中身は残す）
//   4. 起動し直す → ファームウェアが PC-E500.RAM を読み戻す
//   5. BASIC を 2 回（PRO）→ LIST → 10 PRINT 123 が出ること
// 参照エミュレータにも同じことをさせる（OFF の時点の RAM だけを新しい機械に移して起動）。
// 5 の画面を参照と比べる。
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
extern "C" int      e500_status(Machine *m);
extern "C" void     e500_ram(Machine *m, BYTE *out);
extern "C" int      e500_load_ram(Machine *m, const BYTE *data, int size);
extern "C" unsigned e500_reg(Machine *m, int id);

#define CARD   root->hw_test_top__DOT__u_card__DOT__card
#define SMEM   root->hw_test_top__DOT__u_mem__DOT__mem
#define CPUOFF root->hw_test_top__DOT__u_core__DOT__u_soc__DOT__u_cpu__DOT__cpu_off

static const int kClkHz = 24000000;
static Vhw_test_top           *top;
static Vhw_test_top___024root *root;
static FwLog                   fwlog;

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
static void sendStr(const char *s) { for (; *s; s++) sendByte(uint8_t(*s)); runMs(100 * int(std::strlen(s)) + 100); }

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
static Frame rtlStable() { Frame a = rtlFrame(); runMs(250); Frame b = rtlFrame(); for (size_t i = 0; i < a.size(); i++) a[i] &= b[i]; return a; }
static void goldWait(Machine *m, int ms) { while (ms > 0) { int d = ms > 5000 ? 5000 : ms; e500_run(m, 1024 * d); ms -= d; } }
static Frame goldStable(Machine *m) {
    Frame a(240 * 32), b(240 * 32);
    e500_pixels(m, a.data()); goldWait(m, 250); e500_pixels(m, b.data());
    for (size_t i = 0; i < a.size(); i++) a[i] = (a[i] && b[i]) ? 1 : 0;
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
static void goldKey(Machine *m, int code) {
    e500_key(m, code / 8, code % 8, 1); goldWait(m, 60);
    e500_key(m, code / 8, code % 8, 0); goldWait(m, 40);
}
static void goldText(Machine *m, const char *s) {
    static const int az[26] = {3, 21, 13, 11, 9, 18, 19, 26, 32, 27, 34, 35, 29, 28, 33, 80, 1, 16, 10, 17, 25, 20, 8, 12, 24, 5};
    for (; *s; s++) {
        int c = *s == '\r' ? 39 : *s == ' ' ? 22 : *s == '1' ? 46 : *s == '2' ? 54 : *s == '3' ? 62 : *s == '0' ? 47 : az[*s - 'A'];
        goldKey(m, c);
    }
    goldWait(m, 100);
}
static bool waitLog(const char *what, int maxMs) {
    for (int t = 0; t < maxMs; t += 10) {
        if (fwlog.text.find(what) != std::string::npos) return true;
        runMs(10);
    }
    return false;
}
static void boot(int settleMs = 400) {
    top->rst_n = 0;
    for (int i = 0; i < 8; i++) tick();
    top->rst_n = 1;
    long long n = 0;
    while (!top->load_done && n++ < 200000000) tick();
    runMs(settleMs);
}

int main(int argc, char **argv) {
    Verilated::commandArgs(argc, argv);
    if (argc < 2) { std::fprintf(stderr, "usage: tb_ramsave <rom>\n"); return 1; }
    std::vector<uint8_t> rom;
    { std::FILE *f = std::fopen(argv[1], "rb"); for (int c; (c = std::fgetc(f)) != EOF;) rom.push_back(uint8_t(c)); std::fclose(f); }
    if (rom.size() % 1024 == 16) rom.erase(rom.begin(), rom.begin() + 16);
    int bad = 0;

    top  = new Vhw_test_top;
    root = top->rootp;
    top->clk = 0; top->rst_n = 0; top->uart_rx = 1; top->link_rx = 1; top->px_x = 0; top->px_y = 0;
    for (int i = 0; i < 8; i++) tick();
    if (!loadCard(&CARD[0])) return 1;

    // ---- 1. 起動してプログラムを入れる ----
    boot();
    std::printf("  1 回目の起動: %s\n", fwlog.text.find(".RAM none") != std::string::npos ? "RAM ファイル無し → 0 で埋めた" : "?");
    sendStr("\x1bOP"); runMs(1000);
    sendStr("\x02"); runMs(1000);
    sendStr("\x02"); runMs(1000);
    sendStr("10 PRINT 123\r"); runMs(500);

    // ---- 2. OFF → 保存を待つ ----
    sendStr("\x0f");
    for (int t = 0; t < 3000 && !CPUOFF; t += 10) runMs(10);   // ROM が OFF に入るまで少しかかる
    std::printf("  Ctrl-O で OFF: %s\n", CPUOFF ? "OFF になった" : "OFF にならない");
    if (!CPUOFF) bad++;
    if (!waitLog(".RAM saved", 5000)) { std::puts("  保存されない"); bad++; }
    else {
        size_t p = fwlog.text.find(".RAM saved");
        std::printf("  [fw] %s\n", fwlog.text.substr(p, fwlog.text.find('\n', p) - p).c_str());
    }
    // ON → OFF をもう一度。ROM は動いている間ずっと時計（BF9C2）を進めるので
    // 中身はたいてい変わり、もう一度書く（同じなら書かない作りだが、ここでは合否にしない）
    sendStr("\x03"); runMs(1500);
    size_t before = fwlog.text.size();
    sendStr("\x0f");
    // OFF に入るまで待ってから、保存（0.2 秒後に始まり約 0.4 秒）が終わる分を待つ。
    // 書き込みの途中で下の電源断をまねると、SD モデルがバイトの途中で止まり、次の起動で読めなくなる
    // （本物は USB を抜けば SD の電源も切れる。モデルはコマンドの開始ビットで区切りを取り直さない）
    for (int t = 0; t < 3000 && !CPUOFF; t += 10) runMs(10);
    runMs(1500);
    std::string again = fwlog.text.substr(before);
    std::printf("  2 回目の OFF: %s\n", again.find(".RAM saved") != std::string::npos ? "書いた" : "書かなかった（中身が同じ）");

    // ---- 3. 電源断をまねる ----
    // USB を抜くと FPGA は設定し直しになり、SC62015 の内部 RAM（256 バイト）も 0 から始まる。
    // 環境変数 KEEP_IMEM があれば消さない（リセットボタンの場面）。
    for (uint32_t a = 0x0B8000 >> 2; a < (0x0C0000 >> 2); a++) SMEM[a] = 0xdeadbeef;
    bool keepImem = std::getenv("KEEP_IMEM") != nullptr;
    if (!keepImem)
        for (int i = 0; i < 256; i++) root->hw_test_top__DOT__u_core__DOT__u_soc__DOT__u_cpu__DOT__imem[i] = 0;
    std::printf("  電源断: 内蔵 RAM を消した、CPU 内部 RAM は%s\n", keepImem ? "残した（リセットボタン）" : "0 にした（USB の抜き差し）");
    fwlog.text.clear();

    // ---- 4. 起動し直す ----
    std::printf("  リセット前の SD モデル: bitcnt=%d in_cmd=%d resp=%d wst=%d cs_n=%d\n",
                int(root->hw_test_top__DOT__u_card__DOT__bitcnt), int(root->hw_test_top__DOT__u_card__DOT__in_cmd),
                int(root->hw_test_top__DOT__u_card__DOT__resp), int(root->hw_test_top__DOT__u_card__DOT__wst),
                int(root->hw_test_top__DOT__sd_cs_n));
    boot(400);
    runMs(1100);
    // ファームウェアのログは UART で遅れて届くので、少し進んでから確かめる
    bool restored = fwlog.text.find(".RAM restored") != std::string::npos;
    std::printf("  2 回目の起動: %s\n", restored ? "PC-E500.RAM を読み戻した" : "読み戻していない");
    if (!restored) bad++;
    auto dots = [](const Frame &f) { int n = 0; for (auto v : f) n += v; return n; };
    std::printf("  起動 1.5 秒後: off=%d 点灯 %d ドット\n", int(CPUOFF), dots(rtlStable()));
    sendStr("\x02"); runMs(1000);
    std::printf("  BASIC 1 回: off=%d 点灯 %d ドット\n", int(CPUOFF), dots(rtlStable()));
    sendStr("\x02"); runMs(1000);
    sendStr("LIST\r"); runMs(1000);
    Frame r = rtlStable();

    // ---- 参照側: OFF の時点の RAM だけを新しい機械に移して起動 ----
    Machine *a = e500_create(rom.data(), int(rom.size()));
    e500_reset(a, 1);
    goldWait(a, 400); goldKey(a, 86); goldWait(a, 1000); goldKey(a, 4); goldWait(a, 1000); goldKey(a, 4); goldWait(a, 1000);
    goldText(a, "10 PRINT 123\r"); goldWait(a, 500);
    goldKey(a, 88); goldWait(a, 500);
    std::vector<BYTE> ram(32768);
    e500_ram(a, ram.data());
    Machine *b = e500_create(rom.data(), int(rom.size()));
    e500_reset(b, 1);
    e500_load_ram(b, ram.data(), int(ram.size()));
    goldWait(b, 1500);
    goldKey(b, 4); goldWait(b, 1000); goldKey(b, 4); goldWait(b, 1000);
    goldText(b, "LIST\r"); goldWait(b, 1000);
    Frame g = goldStable(b);

    // 切り分け: RTL が保存した PC-E500.RAM を参照の新しい機械に入れて起動するとどうなるか
    {
        std::FILE *f = std::fopen("/tmp/pce500-ramsave-card.img", "wb");
        std::fwrite(&CARD[0], 1, kCardBytes, f);
        std::fclose(f);
        std::system("/tmp/pce500-fatimg/fatimg get /tmp/pce500-ramsave-card.img PC-E500.RAM /tmp/pce500-rtl.ram");
        std::vector<BYTE> rr(32768);
        std::FILE *g2 = std::fopen("/tmp/pce500-rtl.ram", "rb");
        size_t n = g2 ? std::fread(rr.data(), 1, rr.size(), g2) : 0;
        if (g2) std::fclose(g2);
        int dif = 0, first = -1;
        for (size_t i = 0; i < 32768; i++) if (rr[i] != ram[i]) { dif++; if (first < 0) first = int(i); }
        std::printf("  RTL の PC-E500.RAM（%zu バイト）と参照の OFF 時の RAM: %d バイト違う（最初 %05X）\n",
                    n, dif, first < 0 ? 0 : 0xB8000 + first);
        Machine *c = e500_create(rom.data(), int(rom.size()));
        e500_reset(c, 1);
        e500_load_ram(c, rr.data(), int(rr.size()));
        goldWait(c, 1500);
        std::printf("  参照の機械に RTL の RAM を入れて起動: status %d（1 = OFF）\n", e500_status(c));
        e500_destroy(c);
    }

    int diff = 0;
    for (size_t i = 0; i < r.size(); i++) diff += r[i] != g[i];
    std::printf("  復元後の LIST: 参照と不一致 %d 画素\n", diff);
    print(r);
    if (diff) { std::puts("   参照:"); print(g); bad++; }

    e500_destroy(a); e500_destroy(b);
    top->final();
    delete top;
    std::printf(bad ? "RAMSAVE FAIL\n" : "RAMSAVE PASS\n");
    return bad ? 1 : 0;
}
