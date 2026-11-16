// sim/hw のテストベンチ共通: SD カードの中身（FAT イメージ）を入れる、
// 周辺用 RISC-V のログ（UART）を読む。
#pragma once
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <cstdint>
#include <string>

// SD モデルの容量（hw_test_top の CARD_BYTES と同じ）
static const size_t kCardBytes = 64u << 20;

// イメージは Makefile が作り、環境変数 CARD_IMG で渡す（mkcard.sh）
static bool loadCard(uint8_t *card) {
    const char *path = std::getenv("CARD_IMG");
    if (!path) { std::fprintf(stderr, "CARD_IMG が無い（make から走らせる）\n"); return false; }
    std::FILE *f = std::fopen(path, "rb");
    if (!f) { std::fprintf(stderr, "カードイメージを開けません: %s\n", path); return false; }
    std::memset(card, 0, kCardBytes);
    size_t n = std::fread(card, 1, kCardBytes, f);
    std::fclose(f);
    std::printf("  カードイメージ %s（%zu バイト）\n", path, n);
    return n > 0;
}

// UART（115200bps、24MHz で 1 ビット 208 サイクル）を 1 サイクルずつ見て行に組む
struct FwLog {
    int    state = 0, cnt = 0, bit = 0;
    uint8_t ch = 0;
    char   line[256]; int len = 0;
    bool   quiet = false;
    std::string text;               // これまでの全行（試験で探す）
    void step(int tx) {
        const int B = 208;
        if (state == 0) { if (!tx) { state = 1; cnt = B + B / 2; bit = 0; ch = 0; } return; }
        if (--cnt) return;
        if (bit < 8) { ch |= (tx & 1) << bit; bit++; cnt = B; return; }
        state = 0;
        if (ch == '\r') return;
        if (ch == '\n' || len == (int)sizeof line - 1) {
            line[len] = 0;
            if (!quiet) std::printf("  [fw] %s\n", line);
            text += line; text += '\n';
            len = 0;
        } else line[len++] = (char)ch;
    }
};
