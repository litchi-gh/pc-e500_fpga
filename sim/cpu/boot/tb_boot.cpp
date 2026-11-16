// 実 ROM をリセットから走らせ、RTL と C++ ゴールデンモデルを命令単位で突き合わせる。
//
// 単体命令の差分テスト（sim/cpu/diff）は、与えた状態から 1 命令を実行して比べる。
// こちらは実際のブート経路をなぞるので、命令をまたぐ状態（アドレスの連なり、
// 周辺回路との境界、割込み）まで含めて確かめられる。
//
// メモリと LCD の模型はゴールデンモデルの Machine をそのまま使う。
// RTL 側にも別インスタンスを 1 つ持たせ、CPU だけを差し替えた形にしている。
// いま検証したいのは CPU であって、メモリ配線や LCD は Phase 2 で別途作る。
#include "machine.h"

#include "Vsc62015_cpu.h"
#include "Vsc62015_cpu___024root.h"
#include "verilated.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

extern "C" Machine *e500_create(const BYTE *rom, int size);
extern "C" void     e500_reset(Machine *m, int clearInternal);
extern "C" void     e500_pixels(Machine *m, BYTE *out);

// 周辺回路が持つ内部 RAM。CPU の責任範囲ではないので比較から外し、
// 実行に影響するぶんはゴールデンモデル側の値を RTL へ写して揃える。
static const uint8_t kPeripheralImem[] = {0xF2, 0xF5, 0xF6, 0xFC, 0xFF};

class RtlCpu {
public:
    explicit RtlCpu(Machine *mem) : mem_(mem) {
        top_ = new Vsc62015_cpu;
        top_->clk = 0;
        top_->rst_n = 0;
        top_->mem_ready = 1;
        top_->mem_rdata = 0xff;
        for (int i = 0; i < 8; i++) tick();
        top_->rst_n = 1;
        // 検証ではクロックの速さそのままで走らせる（実機は 768kHz で刻む）
        top_->state_tick = 1;
        top_->off_wake = 0;
    }
    ~RtlCpu() { top_->final(); delete top_; }

    Vsc62015_cpu___024root *r() { return top_->rootp; }

    void loadState(const Csc62015 &cpu) {
        auto *p = r();
        p->sc62015_cpu__DOT__r_a  = cpu.reg.r.a;
        p->sc62015_cpu__DOT__r_b  = cpu.reg.r.b;
        p->sc62015_cpu__DOT__r_il = cpu.reg.r.il;
        p->sc62015_cpu__DOT__r_ih = cpu.reg.r.ih;
        p->sc62015_cpu__DOT__r_pc = cpu.reg.r.pc;
        p->sc62015_cpu__DOT__r_ps = cpu.reg.r.ps & 0xf;
        p->sc62015_cpu__DOT__r_x  = cpu.reg.x.x & 0xfffff;
        p->sc62015_cpu__DOT__r_y  = cpu.reg.x.y & 0xfffff;
        p->sc62015_cpu__DOT__r_u  = cpu.reg.x.u & 0xfffff;
        p->sc62015_cpu__DOT__r_s  = cpu.reg.x.s & 0xfffff;
        p->sc62015_cpu__DOT__r_f  = cpu.reg.x.f;
        for (int i = 0; i < 256; i++) p->sc62015_cpu__DOT__imem[i] = cpu.imem[i];
        for (int i = 0; i < 256; i++) { int k = ioSlot(i); if (k >= 0) io_[k] = cpu.imem[i]; }
    }

    uint32_t pc() const { return (uint32_t(top_->rootp->sc62015_cpu__DOT__r_ps) << 16) |
                                  top_->rootp->sc62015_cpu__DOT__r_pc; }

    // 周辺が持つ番地は CPU の内部 RAM ではなくフックの入力側にある。
    // 周辺モジュールはまだ無いので、ここで記憶として持つ。
    static int ioSlot(int a) {
        switch (a) {
        case IMEM_KI:  return 0;   // F2
        case IMEM_EIL: return 1;   // F5
        case IMEM_EIH: return 2;   // F6
        case 0xF8:     return 5;   // F8（UART 状態）
        case 0xF9:     return 6;   // F9（UART 受信データ）
        case IMEM_ISR: return 3;   // FC
        case IMEM_SSR: return 4;   // FF
        default:       return -1;
        }
    }
    uint8_t imem(int i) const {
        int k = ioSlot(i);
        return (k >= 0) ? io_[k] : top_->rootp->sc62015_cpu__DOT__imem[i];
    }
    void setImem(int i, uint8_t v) {
        int k = ioSlot(i);
        if (k >= 0) io_[k] = v;
        else        top_->rootp->sc62015_cpu__DOT__imem[i] = v;
    }

    // 1 命令実行する。消費ステート数を返す。
    bool trace = false;
    uint32_t step() {
        const int kLimit = 2000000;
        int guard = 0;
        while (!top_->instr_done && guard++ < kLimit) {
            tick();
            if (trace)
                std::printf("    tick state=%2u mem_re=%u mem_we=%u addr=%05X rdata=%02X "
                            "pc=%04X op=%02X imm_len=%u done=%u\n",
                            r()->sc62015_cpu__DOT__state, top_->mem_re, top_->mem_we,
                            top_->mem_addr, top_->mem_rdata, r()->sc62015_cpu__DOT__r_pc,
                            r()->sc62015_cpu__DOT__opcode, r()->sc62015_cpu__DOT__imm_len,
                            top_->instr_done);
        }
        if (!top_->instr_done) return 0;
        uint32_t c = top_->instr_cycles;
        tick();
        return c;
    }

    Vsc62015_cpu *top_ = nullptr;

private:
    void tick() {
        top_->io_ki  = io_[0];
        top_->io_eil = io_[1];
        top_->io_eih = io_[2];
        top_->io_isr = io_[3];
        top_->io_ssr = io_[4];
        top_->io_usr = io_[5];
        top_->io_rxd = io_[6];
        // 読み出し要求が出ているときだけメモリを読む。
        // LCD コントローラは読み出しに副作用（列カウンタの進行）があるので、
        // 要求が無いのに読むと表示が壊れる。
        top_->mem_rdata = top_->mem_re ? mem_->Get_8(top_->mem_addr) : 0xff;
        top_->clk = 0;
        top_->eval();
        top_->clk = 1;
        top_->eval();
        if (top_->mem_we) mem_->Set_8(top_->mem_addr, top_->mem_wdata);
        if (top_->io_we) { int k = ioSlot(top_->io_addr); if (k >= 0) io_[k] = top_->io_wdata; }
    }
    Machine *mem_;
    uint8_t  io_[7] = {};
};

static std::vector<BYTE> readRom(const char *path) {
    std::FILE *f = std::fopen(path, "rb");
    if (!f) { std::fprintf(stderr, "ROM を開けません: %s\n", path); std::exit(1); }
    std::fseek(f, 0, SEEK_END);
    long n = std::ftell(f);
    std::fseek(f, 0, SEEK_SET);
    std::vector<BYTE> v;
    v.resize(size_t(n));   // 丸括弧だと関数宣言と解釈される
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
    long long maxSteps = (argc > 2) ? std::atoll(argv[2]) : 2000000;
    if (!rom) { std::fprintf(stderr, "usage: tb_boot <rom> [steps]\n"); return 1; }

    std::vector<BYTE> image = readRom(rom);
    Machine *g = e500_create(image.data(), int(image.size()));   // ゴールデン
    Machine *r = e500_create(image.data(), int(image.size()));   // RTL 用のメモリ・LCD
    if (!g || !r) { std::fprintf(stderr, "e500_create に失敗\n"); return 1; }
    e500_reset(g, 1);
    e500_reset(r, 1);

    RtlCpu rtl(r);
    rtl.loadState(g->cpu);
    std::printf("ROM: %s (%zu バイト)  リセット後 PC=%05X\n", rom, image.size(), g->cpu.reg.x.p);

    // キー入力の走査。キーは押していないので KI は 0、SSR の bit3 は落ちる。
    auto rtlScanKeys = [&] {
        rtl.setImem(IMEM_KI, 0);
        rtl.setImem(IMEM_SSR, uint8_t(rtl.imem(IMEM_SSR) & ~8));
    };

    // 割込みの受付。CPU の外側（Machine::step）の処理なので手で合わせる。
    auto rtlInterrupt = [&] {
        auto *p = rtl.r();
        if (rtl.top_->cpu_off) return;
        // Verilator はポートに内部レジスタと出力用コピーの 2 つを持つ。
        // 外から書き換えるときは内部側（__DOT__ 付き）を指定しないと効かない。
        if (rtl.imem(IMEM_ISR)) p->sc62015_cpu__DOT__halt = 0;
        uint8_t mask = rtl.imem(IMEM_IMR);
        if ((mask & 0x80) && (mask & rtl.imem(IMEM_ISR) & 0x7f)) {
            uint32_t s = (p->sc62015_cpu__DOT__r_s - 5) & 0xfffff;
            p->sc62015_cpu__DOT__r_s = s;
            uint32_t pc = rtl.pc();
            r->Set_20(s + 2, pc);
            r->Set_8(s + 1, p->sc62015_cpu__DOT__r_f);
            r->Set_8(s, mask);
            rtl.setImem(IMEM_IMR, uint8_t(mask & 0x7f));
            uint32_t vec = r->Get_20(VECT_IR);
            p->sc62015_cpu__DOT__r_pc = uint16_t(vec);
            p->sc62015_cpu__DOT__r_ps = (vec >> 16) & 0xf;
            // 外から PC を書き換えるので、走りかけのフェッチを捨てて
            // 新しい PC から取り直させる（state を ST_FETCH に戻す）。
            p->sc62015_cpu__DOT__state = 0;
            p->sc62015_cpu__DOT__mem_re = 0;
        }
    };

    auto dump = [&](const char *who) {
        auto *p = rtl.r();
        std::printf("  golden: PC=%05X A=%02X B=%02X I=%04X X=%05X Y=%05X U=%05X S=%05X F=%02X\n",
                    g->cpu.reg.x.p, g->cpu.reg.r.a, g->cpu.reg.r.b, g->cpu.reg.x.i,
                    g->cpu.reg.x.x, g->cpu.reg.x.y, g->cpu.reg.x.u, g->cpu.reg.x.s, g->cpu.reg.x.f);
        std::printf("  rtl   : PC=%05X A=%02X B=%02X I=%04X X=%05X Y=%05X U=%05X S=%05X F=%02X  (%s)\n",
                    rtl.pc(), p->sc62015_cpu__DOT__r_a, p->sc62015_cpu__DOT__r_b,
                    uint16_t(p->sc62015_cpu__DOT__r_il | (p->sc62015_cpu__DOT__r_ih << 8)),
                    p->sc62015_cpu__DOT__r_x, p->sc62015_cpu__DOT__r_y,
                    p->sc62015_cpu__DOT__r_u, p->sc62015_cpu__DOT__r_s,
                    p->sc62015_cpu__DOT__r_f, who);
    };

    // 直前の数命令を控えておく。不一致のときに経緯が分かるように。
    struct Hist { uint32_t pc; uint8_t op, b1, b2; uint32_t cyc; };
    Hist hist[12] = {};
    int histPos = 0;

    long long dbgStep = std::getenv("DBG_STEP") ? std::atoll(std::getenv("DBG_STEP")) : -1;
    long long step = 0;
    for (; step < maxSteps; step++) {
        uint32_t pcBefore = g->cpu.reg.x.p;
        hist[histPos] = {pcBefore, g->Get_8(pcBefore), g->Get_8(pcBefore + 1),
                         g->Get_8(pcBefore + 2), 0};
        uint64_t cycBefore = g->cpu.cycles;

        g->step();

        if (step == dbgStep) {
            auto *q = rtl.r();
            std::printf("DEBUG step=%lld 直前: rtl state=%u mem_re=%u mem_addr=%05X "
                        "r_pc=%04X r_ps=%X halt=%u instr_done=%u\n",
                        step, q->sc62015_cpu__DOT__state, rtl.top_->mem_re,
                        rtl.top_->mem_addr, q->sc62015_cpu__DOT__r_pc,
                        q->sc62015_cpu__DOT__r_ps, rtl.top_->halt, rtl.top_->instr_done);
        }
        rtl.trace = (step == dbgStep);
        rtlScanKeys();
        uint32_t rtlCycles = rtl.step();
        rtl.trace = false;
        rtlScanKeys();
        // 周辺回路が持つ内部 RAM はゴールデン側の値へ揃える（タイマや E-port）
        for (uint8_t a : kPeripheralImem) rtl.setImem(a, g->cpu.imem[a]);
        rtlInterrupt();

        auto *p = rtl.r();
        bool bad = false;
        auto chk = [&](const char *what, uint32_t a, uint32_t b) {
            if (a != b && !bad) {
                std::printf("MISMATCH step=%lld 命令の先頭 PC=%05X で %s が違う: %X / %X\n",
                            step, pcBefore, what, a, b);
                bad = true;
            }
        };
        chk("PC", g->cpu.reg.x.p, rtl.pc());
        chk("A",  g->cpu.reg.r.a, p->sc62015_cpu__DOT__r_a);
        chk("B",  g->cpu.reg.r.b, p->sc62015_cpu__DOT__r_b);
        chk("I",  g->cpu.reg.x.i, uint16_t(p->sc62015_cpu__DOT__r_il | (p->sc62015_cpu__DOT__r_ih << 8)));
        chk("X",  g->cpu.reg.x.x, p->sc62015_cpu__DOT__r_x);
        chk("Y",  g->cpu.reg.x.y, p->sc62015_cpu__DOT__r_y);
        chk("U",  g->cpu.reg.x.u, p->sc62015_cpu__DOT__r_u);
        chk("S",  g->cpu.reg.x.s, p->sc62015_cpu__DOT__r_s);
        chk("F",  g->cpu.reg.x.f, p->sc62015_cpu__DOT__r_f);
        chk("cycles", uint32_t(g->cpu.cycles - cycBefore), rtlCycles);
        for (int i = 0; i < 256 && !bad; i++) {
            bool skip = false;
            for (uint8_t a : kPeripheralImem) if (a == i) skip = true;
            if (!skip && g->cpu.imem[i] != rtl.imem(i)) {
                std::printf("MISMATCH step=%lld 命令の先頭 PC=%05X で imem[%02X] が違う: %02X / %02X\n",
                            step, pcBefore, i, g->cpu.imem[i], rtl.imem(i));
                bad = true;
            }
        }
        if (!bad && (step % 20000) == 0 && std::memcmp(g->mem.data(), r->mem.data(), 0x100000) != 0) {
            for (uint32_t i = 0; i < 0x100000; i++)
                if (g->mem[i] != r->mem[i]) {
                    std::printf("MISMATCH step=%lld メモリ %05X が違う: %02X / %02X\n",
                                step, i, g->mem[i], r->mem[i]);
                    break;
                }
            bad = true;
        }

        hist[histPos].cyc = uint32_t(g->cpu.cycles - cycBefore);
        histPos = (histPos + 1) % 12;

        if (bad) {
            std::printf("直前の命令（古い順）:\n");
            for (int k = 0; k < 12; k++) {
                const Hist &h = hist[(histPos + k) % 12];
                if (!h.pc) continue;
                std::printf("    PC=%05X  %02X %02X %02X  %u ステート\n",
                            h.pc, h.op, h.b1, h.b2, h.cyc);
            }
            dump("不一致");
            return 1;
        }
    }

    std::printf("%lld 命令を実行して不一致なし。cycles=%llu PC=%05X\n",
                step, (unsigned long long)g->cpu.cycles, g->cpu.reg.x.p);

    // LCD の内容も突き合わせる。画素はメモリ配列の外にあるので別途比べる。
    std::vector<BYTE> pg, pr;
    pg.resize(240 * 32);
    pr.resize(240 * 32);
    e500_pixels(g, pg.data());
    e500_pixels(r, pr.data());
    int lit = 0, diff = 0;
    for (size_t i = 0; i < pg.size(); i++) {
        if (pr[i]) lit++;
        if (pg[i] != pr[i]) diff++;
    }
    std::printf("LCD: 点灯 %d ドット / ゴールデンとの差 %d ドット\n", lit, diff);
    printLcd(pr.data());
    bool ok = (diff == 0) && (lit > 0);
    std::printf(ok ? "BOOT PASS\n"
                   : diff ? "BOOT FAIL（LCD がゴールデンと違う）\n"
                          : "BOOT FAIL（画面が真っ白）\n");
    return ok ? 0 : 1;
}
