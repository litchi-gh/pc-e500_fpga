#include "golden_dut.h"
#include "machine.h"

extern "C" Machine *e500_create(const BYTE *rom, int size);
extern "C" void     e500_destroy(Machine *m);

GoldenDut::GoldenDut() {
    // ROM の中身はこのテストでは使わないが、Machine の構築には必要。
    // 全域 0xFF の 256KB を与える（未実装命令として確実に fault する値）。
    static std::vector<BYTE> blank(256 * 1024, 0xff);
    m_ = e500_create(blank.data(), int(blank.size()));
}

GoldenDut::~GoldenDut() { if (m_) e500_destroy(m_); }

void GoldenDut::load(const CpuState &st, const uint8_t *ram) {
    auto &cpu = m_->cpu;
    cpu.reg.x.ba = st.ba;
    cpu.reg.x.i  = st.i;
    cpu.reg.x.p  = st.p;
    cpu.reg.x.x  = st.x;
    cpu.reg.x.y  = st.y;
    cpu.reg.x.u  = st.u;
    cpu.reg.x.s  = st.s;
    cpu.reg.x.f  = st.f;
    std::copy_n(st.imem, 256, cpu.imem);

    cpu.pre_1 = cpu.pre_2 = 1;
    cpu.halt = cpu.off = cpu.fault = false;
    cpu.CallSubLevel = 0;
    cpu.cycles = cpu.ticks = cpu.ticks2 = 0;

    std::copy_n(ram, kRamSize, m_->mem.begin() + kRamBase);
}

StepResult GoldenDut::step() {
    auto &cpu = m_->cpu;
    uint64_t before = cpu.cycles;
    cpu.step();

    // ハードウェア割込みの受付。CPU 単体（Csc62015）は受け付けないので、
    // 参照実装の Machine::step と同じ手順をここで行う。RTL は CPU の中で
    // 同じことをするので、これを入れないと割込みのぶんだけ食い違う。
    // ステート数は増えない（参照実装も AddState を呼んでいない）。
    if (!cpu.off) {
        if (cpu.imem[IMEM_ISR]) cpu.halt = false;
        BYTE mask = cpu.imem[IMEM_IMR];
        if ((mask & 0x80) && (mask & cpu.imem[IMEM_ISR] & 0x7f)) {
            cpu.reg.x.s = (cpu.reg.x.s - 5) & 0xfffff;
            m_->Set_20(cpu.reg.x.s + 2, cpu.reg.x.p);
            m_->Set_8(cpu.reg.x.s + 1, cpu.reg.x.f);
            m_->Set_8(cpu.reg.x.s, mask);
            cpu.imem[IMEM_IMR] = mask & 0x7f;
            cpu.reg.x.p = m_->Get_20(VECT_IR);
        }
    }

    StepResult r;
    r.state.ba = cpu.reg.x.ba;
    r.state.i  = cpu.reg.x.i;
    r.state.p  = cpu.reg.x.p;
    r.state.x  = cpu.reg.x.x;
    r.state.y  = cpu.reg.x.y;
    r.state.u  = cpu.reg.x.u;
    r.state.s  = cpu.reg.x.s;
    r.state.f  = cpu.reg.x.f;
    std::copy_n(cpu.imem, 256, r.state.imem);
    r.cycles = cpu.cycles - before;
    r.fault  = cpu.fault;
    r.halt   = cpu.halt;
    r.off    = cpu.off;
    return r;
}

void GoldenDut::readRam(uint8_t *out) {
    std::copy_n(m_->mem.begin() + kRamBase, kRamSize, out);
}
