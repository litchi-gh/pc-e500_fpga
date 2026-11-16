// SoC 全体（CPU・メモリバス・内蔵 RAM・LCD）で実 ROM をブートさせ、
// C++ ゴールデンモデルと命令単位で突き合わせる。
//
// sim/cpu/boot との違いは、メモリと LCD が RTL 側に入っていること。
// ROM だけはテストベンチが返す（実機では SDRAM コントローラが返す）。
// 内蔵 RAM の中身も比較対象に入るので、メモリバスの振り分けまで確かめられる。
#include "machine.h"

#include "Vpce500_soc.h"
#include "Vpce500_soc___024root.h"
#include "verilated.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

extern "C" Machine *e500_create(const BYTE *rom, int size);
extern "C" void     e500_reset(Machine *m, int clearInternal);
extern "C" void     e500_pixels(Machine *m, BYTE *out);

static const uint8_t kPeripheralImem[] = {0xF2, 0xF5, 0xF6, 0xFC, 0xFF};

#define CPU(x) root->pce500_soc__DOT__u_cpu__DOT__##x
#define IRAM   root->pce500_soc__DOT__u_bus__DOT__g_bsram__DOT__u_iram__DOT__mem

class Soc {
public:
    // romSpace は CPU のアドレス空間 1MB に ROM を配置したもの。
    // 機種による置き方の違いはここで吸収し、RTL 側は素直に読むだけにする。
    Soc(const std::vector<BYTE> &romSpace, bool ram64, bool romExt)
        : rom_(romSpace), ramSize_(ram64 ? 65536 : 32768) {
        top = new Vpce500_soc;
        root = top->rootp;
        top->clk = 0; top->pclk = 0; top->rst_n = 0;
        top->rom_ready = 1;
        top->cfg_ram64 = ram64;
        top->cfg_rom_ext = romExt;
        for (int i = 0; i < 8; i++) tick();
        top->rst_n = 1;
        // 検証ではクロックの速さそのままで走らせる（実機は 768kHz で刻む）
        top->state_tick = 1;
        top->off_wake = 0;   // ON/BRK は繋がない
        // 内蔵 RAM は実機のリセット時と同じく FF で埋める
        for (int i = 0; i < 65536; i++) IRAM[i] = 0xff;
    }
    ~Soc() { top->final(); delete top; }

    static int ioSlot(int a) {
        switch (a) {
        case IMEM_KI:  return 0;
        case IMEM_EIL: return 1;
        case IMEM_EIH: return 2;
        case 0xF8:     return 5;
        case 0xF9:     return 6;
        case IMEM_ISR: return 3;
        case IMEM_SSR: return 4;
        default:       return -1;
        }
    }
    uint8_t imem(int i) const {
        int k = ioSlot(i);
        return (k >= 0) ? io_[k] : root->pce500_soc__DOT__u_cpu__DOT__imem[i];
    }
    void setImem(int i, uint8_t v) {
        int k = ioSlot(i);
        if (k >= 0) io_[k] = v;
        else        root->pce500_soc__DOT__u_cpu__DOT__imem[i] = v;
    }

    uint32_t pc() const { return (uint32_t(CPU(r_ps)) << 16) | CPU(r_pc); }

    void loadState(const Csc62015 &cpu) {
        CPU(r_a)  = cpu.reg.r.a;
        CPU(r_b)  = cpu.reg.r.b;
        CPU(r_il) = cpu.reg.r.il;
        CPU(r_ih) = cpu.reg.r.ih;
        CPU(r_pc) = cpu.reg.r.pc;
        CPU(r_ps) = cpu.reg.r.ps & 0xf;
        CPU(r_x)  = cpu.reg.x.x & 0xfffff;
        CPU(r_y)  = cpu.reg.x.y & 0xfffff;
        CPU(r_u)  = cpu.reg.x.u & 0xfffff;
        CPU(r_s)  = cpu.reg.x.s & 0xfffff;
        CPU(r_f)  = cpu.reg.x.f;
        for (int i = 0; i < 256; i++) CPU(imem)[i] = cpu.imem[i];
        for (int i = 0; i < 256; i++) { int k = ioSlot(i); if (k >= 0) io_[k] = cpu.imem[i]; }
    }

    // 内蔵 RAM への書き込み（割込みでスタックへ積むときに使う）
    void ramWrite(uint32_t a, uint8_t d) {
        a &= 0xfffff;
        if (a >= 0x80000 && a < 0xc0000) IRAM[a & (ramSize_ - 1)] = d;
    }
    uint8_t ramRead(uint32_t a) const {
        a &= 0xfffff;
        if (a >= 0x80000 && a < 0xc0000) return IRAM[a & (ramSize_ - 1)];
        return rom_[a];
    }
    int ramSize() const { return ramSize_; }

    uint32_t step() {
        const int kLimit = 2000000;
        int guard = 0;
        while (!top->instr_done && guard++ < kLimit) tick();
        if (!top->instr_done) return 0;
        uint32_t c = top->instr_cycles;
        tick();
        return c;
    }

    bool pixel(int x, int y) {
        top->px_x = x; top->px_y = y;
        tick(); tick();
        return top->px_out != 0;
    }

    // 割込みを実際に何回受け付けたか数える。数えておかないと
    // 「一度も起きずに一致した」のを見逃す。
    long long irqCount = 0;
    bool      irqPrev  = false;

    void tick() {
        top->io_ki  = io_[0];
        top->io_eil = io_[1];
        top->io_eih = io_[2];
        top->io_isr = io_[3];
        top->io_ssr = io_[4];
        top->io_usr = io_[5];
        top->io_rxd = io_[6];
        // ROM は組合せで返す（実機では SDRAM が ready を落として待たせる）
        top->rom_rdata = rom_[top->rom_addr];
        top->clk = 0; top->pclk = 0; top->eval();
        top->clk = 1; top->pclk = 1; top->eval();
        bool irqNow = root->pce500_soc__DOT__u_cpu__DOT__irq_taken != 0;
        if (irqNow && !irqPrev) irqCount++;
        irqPrev = irqNow;
        if (top->io_we) { int k = ioSlot(top->io_addr); if (k >= 0) io_[k] = top->io_wdata; }
    }

    Vpce500_soc            *top = nullptr;
    Vpce500_soc___024root  *root = nullptr;
    uint8_t                 io_[7] = {};

private:
    const std::vector<BYTE> &rom_;
    int                      ramSize_;
};

static std::vector<BYTE> readRom(const char *path) {
    std::FILE *f = std::fopen(path, "rb");
    if (!f) { std::fprintf(stderr, "ROM を開けません: %s\n", path); std::exit(1); }
    std::fseek(f, 0, SEEK_END);
    long n = std::ftell(f);
    std::fseek(f, 0, SEEK_SET);
    std::vector<BYTE> v;
    v.resize(size_t(n));
    if (std::fread(v.data(), 1, v.size(), f) != v.size()) { std::fprintf(stderr, "読めません\n"); std::exit(1); }
    std::fclose(f);
    if (v.size() % 1024 == 16) v.erase(v.begin(), v.begin() + 16);
    return v;
}

static void printLcd(const BYTE *px) {
    for (int y = 0; y < 32; y++) {
        std::string line;
        for (int x = 0; x < 240; x++) line += px[y * 240 + x] ? '#' : ' ';
        while (!line.empty() && line.back() == ' ') line.pop_back();
        std::printf("|%s\n", line.c_str());
    }
}

int main(int argc, char **argv) {
    Verilated::commandArgs(argc, argv);
    const char *rom = (argc > 1) ? argv[1] : std::getenv("PCE500_ROM");
    long long maxSteps = (argc > 2) ? std::atoll(argv[2]) : 1000000;
    if (!rom) { std::fprintf(stderr, "usage: tb_soc <rom> [steps]\n"); return 1; }

    std::vector<BYTE> image = readRom(rom);
    Machine *g = e500_create(image.data(), int(image.size()));
    if (!g) { std::fprintf(stderr, "e500_create に失敗\n"); return 1; }
    e500_reset(g, 1);

    // CPU のアドレス空間に ROM を配置する。
    //   256KB（PC-E500）: ファイル全体 → C0000-FFFFF
    //   384KB（PC-E650）: 先頭 128KB → 20000-3FFFF、残り 256KB → C0000-FFFFF
    //                     さらに内蔵 RAM が 64KB になる
    bool isE650 = (image.size() == 384 * 1024);
    if (!isE650 && image.size() != 256 * 1024) {
        std::fprintf(stderr, "ROM の大きさが 256KB でも 384KB でもありません\n");
        return 1;
    }
    std::vector<BYTE> romSpace;
    romSpace.assign(0x100000, 0xff);
    if (isE650) {
        std::copy_n(image.begin(), 128 * 1024, romSpace.begin() + 0x20000);
        std::copy_n(image.begin() + 128 * 1024, 256 * 1024, romSpace.begin() + 0xc0000);
    } else {
        std::copy_n(image.begin(), 256 * 1024, romSpace.begin() + 0xc0000);
    }
    std::printf("機種: %s（内蔵 RAM %dKB）\n", isE650 ? "PC-E650" : "PC-E500", isE650 ? 64 : 32);

    Soc soc(romSpace, isE650, isE650);
    soc.loadState(g->cpu);
    std::printf("ROM: %s (%zu バイト)  リセット後 PC=%05X\n", rom, image.size(), g->cpu.reg.x.p);

    auto scanKeys = [&] {
        soc.setImem(IMEM_KI, 0);
        soc.setImem(IMEM_SSR, uint8_t(soc.imem(IMEM_SSR) & ~8));
    };

    // 割込みの受付は RTL（CPU）が自分で行う。ここでは ISR をゴールデン
    // モデルと揃えるだけにして、受付の正しさは命令ごとの突き合わせ
    // （PC / S / F / IMR / メモリ）で見る。
    long long ramCheck = std::getenv("RAM_CHECK") ? std::atoll(std::getenv("RAM_CHECK")) : 1;
    auto *root = soc.root;
    long long step = 0;
    int bad = 0;

    for (; step < maxSteps && !bad; step++) {
        uint32_t pcBefore = g->cpu.reg.x.p;
        uint64_t cycBefore = g->cpu.cycles;

        g->step();

        scanKeys();
        // CPU は命令の終わりに ISR を見る。ゴールデンモデルはこの命令の中で
        // タイマのビットを立てているので、走らせる前に渡しておく。
        soc.setImem(IMEM_ISR, g->cpu.imem[IMEM_ISR]);
        uint32_t cyc = soc.step();
        scanKeys();
        for (uint8_t a : kPeripheralImem) soc.setImem(a, g->cpu.imem[a]);

        auto chk = [&](const char *what, uint32_t a, uint32_t b) {
            if (a != b && !bad) {
                std::printf("MISMATCH step=%lld 命令の先頭 PC=%05X で %s が違う: %X / %X\n",
                            step, pcBefore, what, a, b);
                bad = 1;
            }
        };
        chk("PC", g->cpu.reg.x.p, soc.pc());
        chk("A",  g->cpu.reg.r.a, CPU(r_a));
        chk("B",  g->cpu.reg.r.b, CPU(r_b));
        chk("I",  g->cpu.reg.x.i, uint16_t(CPU(r_il) | (CPU(r_ih) << 8)));
        chk("X",  g->cpu.reg.x.x, CPU(r_x));
        chk("Y",  g->cpu.reg.x.y, CPU(r_y));
        chk("U",  g->cpu.reg.x.u, CPU(r_u));
        chk("S",  g->cpu.reg.x.s, CPU(r_s));
        chk("F",  g->cpu.reg.x.f, CPU(r_f));
        chk("IMR", g->cpu.imem[IMEM_IMR], soc.imem(IMEM_IMR));
        chk("cycles", uint32_t(g->cpu.cycles - cycBefore), cyc);
        for (int i = 0; i < 256 && !bad; i++) {
            bool skip = false;
            for (uint8_t a : kPeripheralImem) if (a == i) skip = true;
            if (!skip && g->cpu.imem[i] != soc.imem(i)) {
                std::printf("MISMATCH step=%lld PC=%05X で imem[%02X] が違う: %02X / %02X\n",
                            step, pcBefore, i, g->cpu.imem[i], soc.imem(i));
                bad = 1;
            }
        }
        // 内蔵 RAM の比較。memcmp は速いので既定で毎回行う。
        // RAM_CHECK で間隔を変えられる。
        if (!bad && (step % ramCheck) == 0 &&
            std::memcmp(&g->mem[0xc0000 - soc.ramSize()], &IRAM[0], soc.ramSize()) != 0) {
            for (int i = 0; i < 32768; i++)
                if (g->mem[0xb8000 + i] != IRAM[i]) {
                    std::printf("MISMATCH step=%lld 内蔵 RAM %05X が違う: %02X / %02X\n",
                                step, 0xb8000 + i, g->mem[0xb8000 + i], IRAM[i]);
                    bad = 1;
                    break;
                }
        }
    }

    if (bad) {
        std::printf("  golden: PC=%05X A=%02X B=%02X I=%04X X=%05X Y=%05X U=%05X S=%05X F=%02X\n",
                    g->cpu.reg.x.p, g->cpu.reg.r.a, g->cpu.reg.r.b, g->cpu.reg.x.i,
                    g->cpu.reg.x.x, g->cpu.reg.x.y, g->cpu.reg.x.u, g->cpu.reg.x.s, g->cpu.reg.x.f);
        std::printf("  rtl   : PC=%05X A=%02X B=%02X I=%04X X=%05X Y=%05X U=%05X S=%05X F=%02X\n",
                    soc.pc(), CPU(r_a), CPU(r_b),
                    uint16_t(CPU(r_il) | (CPU(r_ih) << 8)),
                    CPU(r_x), CPU(r_y), CPU(r_u), CPU(r_s), CPU(r_f));
        return 1;
    }

    std::printf("  割込みを %lld 回受け付けた\n", soc.irqCount);
    if (soc.irqCount == 0) {
        std::printf("  割込みが一度も起きていない。経路が確かめられていない\n");
        return 1;
    }
    std::printf("%lld 命令を実行して不一致なし。cycles=%llu PC=%05X\n",
                step, (unsigned long long)g->cpu.cycles, g->cpu.reg.x.p);

    // LCD も突き合わせる
    std::vector<BYTE> pg;
    pg.resize(240 * 32);
    e500_pixels(g, pg.data());
    int lit = 0, diff = 0;
    std::vector<BYTE> pr;
    pr.resize(240 * 32);
    for (int y = 0; y < 32; y++)
        for (int x = 0; x < 240; x++) {
            bool rp = soc.pixel(x, y);
            pr[y * 240 + x] = rp;
            if (rp) lit++;
            if ((pg[y * 240 + x] != 0) != rp) diff++;
        }
    std::printf("LCD: 点灯 %d ドット / ゴールデンとの差 %d ドット\n", lit, diff);
    printLcd(pr.data());
    bool ok = (diff == 0) && (lit > 0);
    std::printf(ok ? "SOC PASS\n"
                   : (diff ? "SOC FAIL（LCD が違う）\n" : "SOC FAIL（画面が真っ白）\n"));
    return ok ? 0 : 1;
}
