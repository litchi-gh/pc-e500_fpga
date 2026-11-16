// SDRAM コントローラの確認。振る舞いモデルを相手に読み書きする。
//
// 見ているのは
//   - 起動手順を踏んでから読み書きしているか（モデルが印を立てる）
//   - ACTIVE した行だけを読み書きしているか
//   - 書いた値がそのまま読めるか（バイト単位のマスクが効いているか）
//   - 連続したアドレスの読み出しで、覚えている 1 ワードが効いているか
#include "Vsdram_test_top.h"
#include "verilated.h"

#include <cstdio>
#include <cstdlib>
#include <map>
#include <random>

class Dut {
public:
    Dut() {
        top = new Vsdram_test_top;
        top->clk = 0; top->rst_n = 0; top->req = 0; top->we = 0;
        for (int i = 0; i < 8; i++) tick();
        top->rst_n = 1;
    }
    ~Dut() { top->final(); delete top; }

    void tick() { top->clk = 0; top->eval(); top->clk = 1; top->eval(); cycles++; }

    void waitInit() { int g = 0; while (!top->init_done && g++ < 200000) tick(); }

    // 1 バイトの読み書き。かかったサイクル数を返す。
    int access(uint32_t addr, bool write, uint8_t d, uint8_t *out) {
        long long start = cycles;
        top->addr = addr; top->we = write; top->din = d; top->req = 1;
        int g = 0;
        while (!top->ack && g++ < 10000) tick();
        if (out) *out = top->dout;
        top->req = 0;
        tick();
        return int(cycles - start);
    }

    Vsdram_test_top *top;
    long long cycles = 0;
};

int main(int argc, char **argv) {
    Verilated::commandArgs(argc, argv);
    int count = (argc > 1) ? std::atoi(argv[1]) : 2000;

    Dut dut;
    dut.waitInit();
    if (!dut.top->init_done) { std::printf("起動手順が終わりません\n"); return 1; }
    std::printf("起動手順 完了（%lld サイクル）\n", dut.cycles);

    std::mt19937 rng(12345);
    std::map<uint32_t, uint8_t> shadow;
    int bad = 0;

    // ばらばらの番地へ書いて読み返す
    for (int n = 0; n < count && bad < 5; n++) {
        uint32_t a = rng() % 0x80000;        // 512KB の範囲で試す
        uint8_t  d = uint8_t(rng());
        dut.access(a, true, d, nullptr);
        shadow[a] = d;
        uint8_t got = 0;
        dut.access(a, false, 0, &got);
        if (got != d) {
            std::printf("MISMATCH 書いた直後 addr=%06X: %02X / %02X\n", a, d, got);
            bad++;
        }
    }

    // あとからまとめて読み返す
    for (auto &kv : shadow) {
        if (bad >= 5) break;
        uint8_t got = 0;
        dut.access(kv.first, false, 0, &got);
        if (got != kv.second) {
            std::printf("MISMATCH 読み返し addr=%06X: %02X / %02X\n",
                        kv.first, kv.second, got);
            bad++;
        }
    }

    // 連続したアドレスの読み出し。覚えている 1 ワードが効けば速くなるはず。
    for (uint32_t i = 0; i < 64; i++) dut.access(0x1000 + i, true, uint8_t(i), nullptr);
    long long t0 = dut.cycles;
    for (uint32_t i = 0; i < 64; i++) {
        uint8_t got = 0;
        dut.access(0x1000 + i, false, 0, &got);
        if (got != uint8_t(i) && bad < 5) {
            std::printf("MISMATCH 連続読み addr=%06X: %02X / %02X\n", 0x1000 + i, uint8_t(i), got);
            bad++;
        }
    }
    double perByte = double(dut.cycles - t0) / 64.0;

    std::printf("書き込み/読み出し %d 組 + 読み返し %zu 件\n", count, shadow.size());
    std::printf("連続読み出し 1 バイトあたり %.2f サイクル（覚えた 1 ワードが効けば短くなる）\n", perByte);
    std::printf("起動前アクセス: %s / ACTIVE 漏れ: %s\n",
                dut.top->err_no_init ? "あり" : "なし",
                dut.top->err_no_active ? "あり" : "なし");

    if (dut.top->err_no_init || dut.top->err_no_active) bad++;
    std::printf(bad == 0 ? "SDRAM PASS\n" : "SDRAM FAIL\n");
    return bad == 0 ? 0 : 1;
}
