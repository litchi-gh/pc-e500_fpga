// OLED（SSD1322）へ送る内容の確認。
//
// ドライバが組み立てた絵が、元の 240x32 を「横は中央へ、縦は 2 倍」に
// 引き伸ばしたものと一致するかを見る。画素はテストベンチが決めるので、
// 市松模様や文字のような模様を与えて、崩れずに届くかを確かめられる。
//
// 見ること
//   1. 初期化のコマンドを送ってから RAM へ書いているか
//   2. 指定した範囲の外へ書いていないか
//   3. 1 枚ぶん（8192 バイト）送っているか
//   4. 絵が元の模様と一致するか（位置・引き伸ばし・左右の余白）
//   5. HDMI に読み出し口を取られても（許可を間引いても）崩れないか
#include "Voled_test_top.h"
#include "Voled_test_top___024root.h"
#include "verilated.h"

#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

#define FB root->oled_test_top__DOT__u_oled__DOT__fb

static Voled_test_top           *top;
static Voled_test_top___024root *root;
static long long                 cycles = 0;

// 画素の供給。テストベンチが持つ 240x32 の模様。
static uint8_t src[32][240];

// HDMI に取られる割合（0 なら常に空いている）
static int busy_every = 0;

static void tick() {
    // 要求された画素を返す。許可は busy_every に従って間引く。
    bool grant = true;
    if (busy_every > 0 && (cycles % busy_every) == 0) grant = false;
    top->px_grant = grant ? 1 : 0;

    int x = top->px_x, y = top->px_y;
    top->px_in = (y < 32 && x < 240) ? src[y][x] : 0;

    top->clk = 0; top->eval();
    top->clk = 1; top->eval();
    cycles++;
}

static void pattern_checker() {
    for (int y = 0; y < 32; y++)
        for (int x = 0; x < 240; x++)
            src[y][x] = ((x / 8) + (y / 8)) & 1;
}

static void pattern_frame() {
    // 外周 1 画素だけ点ける（位置ずれが分かりやすい）
    for (int y = 0; y < 32; y++)
        for (int x = 0; x < 240; x++)
            src[y][x] = (x == 0 || x == 239 || y == 0 || y == 31) ? 1 : 0;
}

// 期待する絵: 横は +8 して中央へ、縦は 2 倍
static uint8_t expected(int x, int y) {
    if (x < 8 || x >= 248) return 0;
    return src[y / 2][x - 8] ? 0xF : 0x0;
}

static int check_frame(const char *name) {
    int bad = 0, shown = 0;
    for (int y = 0; y < 64 && shown < 5; y++) {
        for (int x = 0; x < 256; x++) {
            uint8_t got = FB[y * 256 + x];
            uint8_t want = expected(x, y);
            if (got != want) {
                if (shown < 5) {
                    std::printf("  %s: (%d,%d) が違う: 期待 %X / 実際 %X\n",
                                name, x, y, want, got);
                    shown++;
                }
                bad++;
            }
        }
    }
    if (!bad) std::printf("  %s: 256x64 すべて一致\n", name);
    else      std::printf("  %s: %d 画素違う\n", name, bad);
    return bad;
}

// 1 枚ぶん送り終わるまで回す
static bool run_one_frame() {
    uint32_t start = root->oled_test_top__DOT__u_oled__DOT__n_data;
    long long guard = 0;
    while (guard++ < 200000000) {
        tick();
        if (root->oled_test_top__DOT__u_oled__DOT__n_data >= start + 8192) return true;
    }
    return false;
}

int main(int argc, char **argv) {
    Verilated::commandArgs(argc, argv);
    top  = new Voled_test_top;
    root = top->rootp;

    pattern_checker();

    top->clk = 0; top->rst_n = 0; top->px_grant = 0; top->px_in = 0;
    for (int i = 0; i < 8; i++) tick();
    top->rst_n = 1;

    // ---- 初期化が終わるまで ------------------------------------------------
    long long guard = 0;
    while (!top->ready && guard++ < 200000000) tick();
    if (!top->ready) { std::printf("  初期化が終わらない\n"); return 1; }
    std::printf("  初期化完了（%lld サイクル / コマンド %d 個）\n",
                cycles, top->n_cmd);

    int bad = 0;

    // ---- 1 枚目 -------------------------------------------------------------
    if (!run_one_frame()) { std::printf("  1 枚目が終わらない\n"); return 1; }
    std::printf("  1 枚目を送信（%d バイト）\n", top->n_data);
    // 表示オン（0xAF）は RAM を消したあとに来る。1 枚送り終えていれば必ず届いている。
    if (!top->display_on) { std::printf("  表示オンのコマンドが来ていない\n"); bad++; }
    bad += check_frame("市松模様");

    if (top->err_early) { std::printf("  表示オンの前に RAM へ書いている\n"); bad++; }
    if (top->err_range) { std::printf("  指定範囲の外へ書いている\n"); bad++; }

    // ---- 模様を変えて 2 枚目（更新が効くか）---------------------------------
    pattern_frame();
    run_one_frame();            // 切り替わりの途中の 1 枚を捨てる
    if (!run_one_frame()) { std::printf("  2 枚目が終わらない\n"); return 1; }
    bad += check_frame("外周の枠");

    // ---- HDMI に読み出し口を取られている状態 --------------------------------
    // 4 拍に 1 回は許可が出ない、という厳しい条件で同じ絵が出るか
    busy_every = 4;
    pattern_checker();
    run_one_frame();
    if (!run_one_frame()) { std::printf("  取り合いありで終わらない\n"); return 1; }
    bad += check_frame("取り合いあり");

    std::printf("  1 枚あたり %lld サイクル（%.1f ミリ秒 / 毎秒 %.0f 枚）\n",
                cycles / 4, (cycles / 4) / 25200.0, 25200000.0 / (cycles / 4));

    top->final();
    delete top;
    std::printf(bad ? "OLED FAIL\n" : "OLED PASS\n");
    return bad ? 1 : 0;
}
