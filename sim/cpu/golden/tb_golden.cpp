// Phase 1 の土台: 既存 C++ コア（ゴールデンモデル）を WSL 側でビルドして走らせる。
// 実 ROM をリセットから一定サイクル動かし、LCD の内容と CPU の状態を出す。
// RTL との差分テストはこのバイナリを土台に組み立てる。
#include "machine.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

extern "C" Machine *e500_create(const BYTE *rom, int size);
extern "C" void     e500_reset(Machine *m, int clearInternal);
extern "C" int      e500_run(Machine *m, int cycles);
extern "C" void     e500_pixels(Machine *m, BYTE *out);
extern "C" uint64_t e500_cycles(Machine *m);
extern "C" int      e500_status(Machine *m);

static std::vector<BYTE> readFile(const char *path) {
    std::FILE *f = std::fopen(path, "rb");
    if (!f) { std::fprintf(stderr, "ROM を開けません: %s\n", path); std::exit(1); }
    std::fseek(f, 0, SEEK_END);
    long n = std::ftell(f);
    std::fseek(f, 0, SEEK_SET);
    std::vector<BYTE> v(size_t(n < 0 ? 0 : n));
    if (!v.empty() && std::fread(v.data(), 1, v.size(), f) != v.size()) {
        std::fprintf(stderr, "ROM を読めません: %s\n", path); std::exit(1);
    }
    std::fclose(f);
    // 実機の SAVEM で吸い出したものは先頭に 16 バイトのヘッダが付く
    if (v.size() % 1024 == 16) v.erase(v.begin(), v.begin() + 16);
    return v;
}

// 240x32 の LCD を 1 ドット 1 文字で端末に出す
static void printLcd(const BYTE *px) {
    for (int y = 0; y < 32; y++) {
        std::string line;
        for (int x = 0; x < 240; x++) line += px[y * 240 + x] ? '#' : ' ';
        while (!line.empty() && line.back() == ' ') line.pop_back();
        std::printf("|%s\n", line.c_str());
    }
}

static void writePgm(const char *path, const BYTE *px) {
    std::FILE *f = std::fopen(path, "wb");
    if (!f) return;
    std::fprintf(f, "P5\n240 32\n255\n");
    for (int i = 0; i < 240 * 32; i++) { BYTE v = px[i] ? 0 : 255; std::fwrite(&v, 1, 1, f); }
    std::fclose(f);
}

int main(int argc, char **argv) {
    const char *rom = argc > 1 ? argv[1] : std::getenv("PCE500_ROM");
    if (!rom) { std::fprintf(stderr, "usage: tb_golden <rom> [cycles]\n"); return 1; }
    long long cycles = argc > 2 ? std::atoll(argv[2]) : 4000000;

    std::vector<BYTE> image = readFile(rom);
    std::printf("ROM: %s (%zu バイト)\n", rom, image.size());

    Machine *m = e500_create(image.data(), int(image.size()));
    if (!m) { std::fprintf(stderr, "e500_create に失敗\n"); return 1; }
    e500_reset(m, 1);

    std::printf("リセット後 PC=%05X\n", m->cpu.reg.r.pc | (m->cpu.reg.r.ps << 16));

    // 実行。1 回の呼び出しが長すぎると追いつき制限に当たるので分割する
    const int chunk = 100000;
    for (long long done = 0; done < cycles; done += chunk) e500_run(m, chunk);

    int st = e500_status(m);
    std::printf("実行後 cycles=%llu PC=%05X A=%02X B=%02X X=%05X Y=%05X S=%05X U=%05X F=%02X\n",
                (unsigned long long)e500_cycles(m),
                m->cpu.reg.r.pc | (m->cpu.reg.r.ps << 16),
                m->cpu.reg.r.a, m->cpu.reg.r.b,
                m->cpu.reg.x.x, m->cpu.reg.x.y, m->cpu.reg.x.s, m->cpu.reg.x.u,
                m->cpu.reg.x.f);
    std::printf("status=%d (off=%d halt=%d fault=%d) LCD on=%d,%d\n",
                st, st & 1, (st >> 1) & 1, (st >> 2) & 1, m->lcd[0].on, m->lcd[1].on);

    std::vector<BYTE> px(240 * 32);
    e500_pixels(m, px.data());
    printLcd(px.data());
    writePgm("../../out/golden_lcd.pgm", px.data());

    int lit = 0;
    for (BYTE v : px) lit += v ? 1 : 0;
    std::printf("点灯ドット数: %d / %d\n", lit, 240 * 32);
    return (st & 4) ? 1 : 0;   // fault なら異常終了
}
