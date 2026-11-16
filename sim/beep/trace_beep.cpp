// BASIC の BEEP を実行したとき、ROM がブザー（SCR = FDh の bit6-4）を
// どう動かすかをゴールデンモデルで記録する。
//
// 起動 → F1 → BASIC → 文を打って ENTER、の後の SCR の変化を
// 1 命令ごとに見て、モードの切り替わりと XOUT の半周期を集計する。
//
//   trace_beep <rom> "BEEP 1" [記録する秒数]
#include <cstdio>
#include <cstdlib>
#include <cstdint>
#include <map>
#include <vector>

typedef unsigned char BYTE;
struct Machine;
extern "C" Machine *e500_create(const BYTE *rom, int size);
extern "C" void     e500_destroy(Machine *m);
extern "C" void     e500_reset(Machine *m, int cold);
extern "C" int      e500_run(Machine *m, int cycles);
extern "C" void     e500_key(Machine *m, int row, int bit, int down);
extern "C" int      e500_imem(Machine *m, BYTE *out);
extern "C" uint64_t e500_cycles(Machine *m);

// ゴールデンモデルは 1,024,000 ステート/秒
static const int kStatesPerMs = 1024;

static int keyOf(char ch) {
    switch (ch) {
    case '1': return 46; case '2': return 54; case '3': return 62;
    case '4': return 45; case '5': return 53; case '6': return 61;
    case '7': return 44; case '8': return 52; case '9': return 60;
    case '0': return 47; case ',': return 36; case ' ': return 22;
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

static void key(Machine *m, int code) {
    e500_key(m, code / 8, code % 8, 1);
    e500_run(m, kStatesPerMs * 60);
    e500_key(m, code / 8, code % 8, 0);
    e500_run(m, kStatesPerMs * 40);
}

static int scrMode(Machine *m) {
    BYTE imem[256];
    e500_imem(m, imem);
    return (imem[0xfd] >> 4) & 7;
}

int main(int argc, char **argv) {
    if (argc < 3) { std::fprintf(stderr, "usage: trace_beep <rom> <text> [sec]\n"); return 1; }
    const char *text = argv[2];
    double sec = argc > 3 ? std::atof(argv[3]) : 2.0;

    FILE *fp = std::fopen(argv[1], "rb");
    if (!fp) { std::perror(argv[1]); return 1; }
    std::vector<BYTE> rom;
    for (int c; (c = std::fgetc(fp)) != EOF;) rom.push_back(BYTE(c));
    std::fclose(fp);

    Machine *m = e500_create(rom.data(), int(rom.size()));
    e500_reset(m, 1);
    e500_run(m, kStatesPerMs * 400);
    key(m, 86); e500_run(m, kStatesPerMs * 1000);   // F1
    key(m, 4);  e500_run(m, kStatesPerMs * 1000);   // BASIC（RUN モード）
    for (const char *p = text; *p; p++) {
        int c = keyOf(*p);
        if (c < 0) { std::fprintf(stderr, "no key for '%c'\n", *p); return 1; }
        key(m, c);
    }
    e500_run(m, kStatesPerMs * 300);                // 打鍵音が収まるのを待つ

    // ENTER を押した瞬間から記録する
    e500_key(m, 39 / 8, 39 % 8, 1);
    uint64_t t0 = e500_cycles(m), end = t0 + uint64_t(sec * 1024000);
    uint64_t release = t0 + kStatesPerMs * 60;
    bool released = false;

    struct Ev { uint64_t t; int mode; };
    std::vector<Ev> ev;
    int mode = scrMode(m);
    ev.push_back({0, mode});
    while (e500_cycles(m) < end) {
        if (!released && e500_cycles(m) >= release) { e500_key(m, 39 / 8, 39 % 8, 0); released = true; }
        if (e500_run(m, 1)) { std::puts("fault"); break; }
        int now = scrMode(m);
        if (now != mode) { mode = now; ev.push_back({e500_cycles(m) - t0, mode}); }
    }

    std::printf("text=\"%s\"  mode changes=%zu\n", text, ev.size() - 1);
    // 最初の 40 件をそのまま出す
    for (size_t i = 0; i < ev.size() && i < 40; i++)
        std::printf("  %10.3f ms  mode %d\n", ev[i].t / 1024.0, ev[i].mode);

    // 各モードの滞在時間の分布（ステート数）
    std::map<int, std::map<uint64_t, int>> hist;
    for (size_t i = 0; i + 1 < ev.size(); i++)
        hist[ev[i].mode][ev[i + 1].t - ev[i].t]++;
    for (auto &h : hist) {
        std::printf("mode %d dwell (states:count):", h.first);
        int shown = 0;
        for (auto &kv : h.second) if (shown++ < 12) std::printf(" %llu:%d", (unsigned long long)kv.first, kv.second);
        if (h.second.size() > 12) std::printf(" ... (%zu kinds)", h.second.size());
        std::printf("\n");
    }
    e500_destroy(m);
    return 0;
}
