// rtl/snd/beep.v の単体試験。
//
// - モード 0-7 の XOUT が参照実装（machine.h の toneLevel）どおりか
// - モード 2 / 3 の半周期が 256 / 128 ステートで、前半が High か
// - モードが変わると位相が 0 に戻るか
// - beep_p / beep_n が逆相で、同時に High にならないか
// - XOUT が IDLE_MS 動かないと両方 Low に落ちるか、動けば戻るか
// - CPU が OFF のとき鳴らないか
#include "Vbeep.h"
#include "verilated.h"
#include <cstdio>

static Vbeep *t;
static long long cyc = 0;
static int bad = 0, both = 0;
static const int kTick = 4;          // 4 クロックに 1 ステート（短く回すため）

static void clk() {
    t->state_tick = (cyc % kTick) == 0;
    t->clk = 0; t->eval();
    t->clk = 1; t->eval();
    if (t->beep_p && t->beep_n) both++;
    cyc++;
}
static void states(int n) { for (int i = 0; i < n * kTick; i++) clk(); }
static void setMode(int m) { t->scr = (t->scr & 0x8f) | (m << 4); }
static void expect(const char *what, bool ok) {
    if (!ok) { std::printf("  NG: %s\n", what); bad++; }
}

// モード m の間 XOUT が half ステートごとに反転し、最初が High であること
static void checkSquare(int m, int half) {
    setMode(0); states(10);
    setMode(m); clk(); clk();
    expect("方形波は High から始まる", t->xout == 1);
    // 次の立ち下がりまでの長さを測る（モード切替直後から）
    long long start = cyc; int last = t->xout, edges = 0; long long prev = start;
    bool okLen = true;
    while (edges < 6) {
        clk();
        if (t->xout != last) {
            long long len = (cyc - prev) / kTick;
            if (edges > 0 && len != half) okLen = false;
            prev = cyc; last = t->xout; edges++;
        }
    }
    char msg[64]; std::snprintf(msg, sizeof msg, "モード %d の半周期 %d ステート", m, half);
    expect(msg, okLen);
    expect("鳴っている間 beep_p と beep_n は逆相", t->beep_p != t->beep_n);
}

int main(int argc, char **argv) {
    Verilated::commandArgs(argc, argv);
    t = new Vbeep;
    t->rst_n = 0; t->scr = 0; t->cpu_off = 0;
    for (int i = 0; i < 8; i++) clk();
    t->rst_n = 1;

    expect("リセット直後は無音", !t->beep_p && !t->beep_n);

    const int level[8] = {0, 1, -1, -1, 0, 1, 0, 0};   // -1 は方形波
    for (int m = 0; m < 8; m++) {
        if (level[m] < 0) continue;
        setMode(m); states(3);
        char msg[48]; std::snprintf(msg, sizeof msg, "モード %d の XOUT = %d", m, level[m]);
        expect(msg, t->xout == level[m]);
    }
    checkSquare(2, 256);
    checkSquare(3, 128);

    // 途中でモードを変えると位相が戻る: 3 → 2 で 256 ステート High が続く
    setMode(3); states(100);
    setMode(2); clk(); clk();
    long long s = cyc;
    while (t->xout == 1 && cyc - s < 1000 * kTick) clk();
    expect("モード変更で位相が 0 に戻る", (cyc - s) / kTick >= 254 && (cyc - s) / kTick <= 257);

    // 無音判定: High 固定のまま IDLE_MS（試験では 2ms = 2000 クロック）を過ぎると両方 Low
    setMode(0); states(10);
    setMode(1); for (int i = 0; i < 10; i++) clk();
    expect("High にした直後は beep_p", t->beep_p && !t->beep_n);
    for (int i = 0; i < 2100; i++) clk();
    expect("動かなければ両方 Low", !t->beep_p && !t->beep_n);
    setMode(0); clk(); clk(); clk();
    expect("動けば戻る（Low 側は beep_n）", !t->beep_p && t->beep_n);

    // CPU が OFF なら鳴らない
    setMode(3); states(10);
    t->cpu_off = 1; states(300);
    expect("OFF 中は無音", !t->beep_p && !t->beep_n);
    t->cpu_off = 0; states(10);
    expect("OFF が解ければ鳴る", t->beep_p != t->beep_n);

    expect("beep_p と beep_n が同時に High にならない", both == 0);
    t->final();
    delete t;
    std::printf(bad ? "BEEP UNIT FAIL\n" : "BEEP UNIT PASS\n");
    return bad ? 1 : 0;
}
