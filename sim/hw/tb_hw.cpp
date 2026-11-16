// 実機の中身をまるごと動かす確認。
//
// 見たいのは「繋ぎ目」。CPU とメモリの突き合わせは sim/cpu と sim/soc で
// 済んでいるので、ここでは実機と同じ経路（カード → SD → SDRAM → CPU）で
// ROM が届き、そのまま起動して画面が描かれることを見る。
//
//   1. カードの中身が SDRAM の正しい番地へ入ったか（全バイト比較）
//   2. そこから命令を取って走り続けられるか（fault なし、進んでいる）
//   3. SDRAM の作法を破っていないか（起動手順前のアクセス、ACTIVE 漏れ）
//   4. 画面にドットが出るか（中身の一致は sim/soc が担保）
#include "Vhw_test_top.h"
#include "Vhw_test_top___024root.h"
#include "verilated.h"
#include "card.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

#define CARD root->hw_test_top__DOT__u_card__DOT__card
#define SMEM root->hw_test_top__DOT__u_mem__DOT__mem
#define CPU(f) root->hw_test_top__DOT__u_core__DOT__u_soc__DOT__u_cpu__DOT__##f

static Vhw_test_top       *top;
static Vhw_test_top___024root *root;

static FwLog fwlog;
static void tick() {
    top->clk = 0; top->eval();
    top->clk = 1; top->eval();
    fwlog.step(top->fw_uart_tx);
}

static uint8_t sdramByte(uint32_t a) {
    return uint8_t(SMEM[a >> 2] >> ((a & 3) * 8));
}

static bool pixel(int x, int y) {
    top->px_x = uint8_t(x); top->px_y = uint8_t(y);
    tick(); tick();
    return top->px_out != 0;
}

int main(int argc, char **argv) {
    Verilated::commandArgs(argc, argv);
    const char *romPath = (argc > 1) ? argv[1] : std::getenv("PCE500_ROM");
    long long instrGoal = (argc > 2) ? std::atoll(argv[2]) : 400000;
    if (!romPath) { std::fprintf(stderr, "usage: tb_hw <rom> [instructions]\n"); return 1; }

    // ---- ROM を読む（吸い出しに 16 バイトのヘッダが付く場合がある）--------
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

    bool e650;
    if (rom.size() == 256 * 1024)      e650 = false;
    else if (rom.size() == 384 * 1024) e650 = true;
    else { std::fprintf(stderr, "ROM の大きさが 256KB でも 384KB でもありません\n"); return 1; }

    top  = new Vhw_test_top;
    root = top->rootp;
    top->clk = 0; top->rst_n = 0; top->px_x = 0; top->px_y = 0;
    top->uart_rx = 1;   // 何も来ていない状態
    top->link_rx = 1;
    for (int i = 0; i < 8; i++) tick();

    // ---- カードを用意する（mkcard.sh で作った FAT32 イメージ）---------------
    if (!loadCard(&CARD[0])) return 1;

    top->rst_n = 1;
    std::printf("機種: %s（ROM %zu バイト）\n", e650 ? "PC-E650" : "PC-E500", rom.size());

    // ---- 1. 読み込みが終わるまで -------------------------------------------
    long long cyc = 0;
    const long long loadLimit = 200'000'000;   // ファームウェアが FAT から読む（PC-E650 で約 2.5 秒）
    while (!top->load_done && cyc < loadLimit) { tick(); cyc++; }
    if (!top->load_done) {
        std::printf("  読み込みが終わりません: sd_init=%d mem_init=%d (%lld サイクル)\n",
                    top->sd_init_done, top->mem_init_done, cyc);
        return 1;
    }
    std::printf("  読み込み完了（%lld サイクル）\n", cyc);

    // 切り分け用: PCTRACE=n で、走り出してから PC が変わるたびに n 個まで表示する
    if (const char *pt = std::getenv("PCTRACE")) {
        int want = std::atoi(pt), got = 0;
        uint32_t last = 0xffffffff;
        for (long long k = 0; k < 2000000 && got < want; k++) {
            tick();
            uint32_t p = (uint32_t(CPU(r_ps)) << 16) | CPU(r_pc);
            if (p != last) { std::printf("    PC %05X  state=%d\n", p, int(CPU(state))); last = p; got++; }
        }
    }

    int bad = 0;
    if (top->bad_header) { std::printf("  ヘッダを読めていない\n"); bad++; }
    if (top->sd_error)   { std::printf("  SD でエラー\n"); bad++; }
    if (top->cfg_ram64 != (e650 ? 1 : 0) || top->cfg_rom_ext != (e650 ? 1 : 0)) {
        std::printf("  機種の判定が違う: ram64=%d rom_ext=%d\n",
                    top->cfg_ram64, top->cfg_rom_ext);
        bad++;
    }

    // ---- 2. SDRAM の中身が ROM と一致するか --------------------------------
    int diff = 0;
    auto cmp = [&](uint32_t dst, size_t off, size_t len) {
        for (size_t i = 0; i < len; i++) {
            uint8_t got = sdramByte(uint32_t(dst + i));
            if (got != rom[off + i]) {
                if (diff < 5)
                    std::printf("  %05X が違う: %02X / %02X\n",
                                unsigned(dst + i), rom[off + i], got);
                diff++;
            }
        }
    };
    if (e650) {
        cmp(0x20000, 0, 128 * 1024);
        cmp(0xc0000, 128 * 1024, 256 * 1024);
    } else {
        cmp(0xc0000, 0, 256 * 1024);
    }
    if (diff) { std::printf("  SDRAM の中身が %d バイト違う\n", diff); bad++; }
    else      std::printf("  SDRAM の中身は ROM と完全一致\n");

    // ---- 3. SDRAM から命令を取って走れるか ---------------------------------
    long long instr = 0;
    long long runCyc = 0;
    long long irqCount = 0;      // 割込みを受け付けた回数
    bool      irqPrev = false;
    long long haltCyc = 0;       // HALT で止まっていたサイクル数
    const long long runLimit = 400'000'000;
    uint32_t pcStart = uint32_t(CPU(r_pc)) | (uint32_t(CPU(r_ps)) << 16);
    while (instr < instrGoal && runCyc < runLimit) {
        tick();
        runCyc++;
        if (CPU(instr_done)) instr++;
        bool irqNow = CPU(irq_taken) != 0;
        if (irqNow && !irqPrev) irqCount++;
        irqPrev = irqNow;
        if (CPU(halt)) haltCyc++;
        if (top->fault) break;
    }
    uint32_t pcNow = uint32_t(CPU(r_pc)) | (uint32_t(CPU(r_ps)) << 16);
    std::printf("  %lld 命令を実行（%lld サイクル / 1 命令あたり %.1f）\n",
                instr, runCyc, instr ? double(runCyc) / double(instr) : 0.0);
    std::printf("  リセット後 PC=%05X → いま PC=%05X\n", pcStart, pcNow);
    std::printf("  割込みを %lld 回受け付けた / HALT で待っていたのは %lld サイクル\n",
                irqCount, haltCyc);
    if (irqCount == 0) {
        std::printf("  割込みが一度も起きていない。タイマが働いていない\n");
        bad++;
    }

    if (top->fault) { std::printf("  未実装の命令に当たった（fault）\n"); bad++; }
    if (instr < instrGoal) { std::printf("  命令が進まない\n"); bad++; }
    if (top->err_no_init)   { std::printf("  起動手順の前に SDRAM を触った\n"); bad++; }
    if (top->err_no_active) { std::printf("  ACTIVE していない行を触った\n"); bad++; }

    // ---- 4. 画面 -----------------------------------------------------------
    int dots = 0;
    std::vector<std::string> screen;
    for (int y = 0; y < 32; y++) {
        std::string line;
        for (int x = 0; x < 240; x++) {
            bool p = pixel(x, y);
            if (p) dots++;
            line += p ? '#' : ' ';
        }
        while (!line.empty() && line.back() == ' ') line.pop_back();
        screen.push_back(line);
    }
    for (const auto &l : screen) std::printf("|%s\n", l.c_str());
    std::printf("  点灯 %d ドット\n", dots);
    if (dots < 100) { std::printf("  画面がほとんど描かれていない\n"); bad++; }

    top->final();
    delete top;
    std::printf(bad ? "HW FAIL\n" : "HW PASS\n");
    return bad ? 1 : 0;
}
