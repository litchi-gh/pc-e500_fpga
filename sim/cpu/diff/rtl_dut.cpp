#include "rtl_dut.h"

#include "Vsc62015_cpu.h"
#include "Vsc62015_cpu___024root.h"
#include "verilated.h"

#include <algorithm>
#include <cstdio>

const std::vector<uint8_t> kRtlOpcodes = {
    // 即値ロードと分岐
    0x00, 0x02, 0x03, 0x08, 0x09, 0x0a, 0x0b, 0x0c, 0x0d, 0x0e, 0x0f, 0x12, 0x13,
    // PRE（内部アドレッシングの修飾）
    0x20, 0x21, 0x22, 0x23, 0x24, 0x25, 0x26, 0x27,
    0x30, 0x31, 0x32, 0x33, 0x34, 0x35, 0x36, 0x37,
    // MV reg,(n)
    0x80, 0x81, 0x82, 0x83, 0x84, 0x85, 0x86, 0x87,
    // MV (n),reg
    0xa0, 0xa1, 0xa2, 0xa3, 0xa4, 0xa5, 0xa6, 0xa7,
    // MV reg,[lmn] / MV [lmn],reg （20bit 絶対アドレス）
    0x88, 0x89, 0x8a, 0x8b, 0x8c, 0x8d, 0x8e, 0x8f,
    0xa8, 0xa9, 0xaa, 0xab, 0xac, 0xad, 0xae, 0xaf,
    // MV reg,[r] / MV [r],reg （レジスタ間接）
    0x90, 0x91, 0x92, 0x93, 0x94, 0x95, 0x96,
    0xb0, 0xb1, 0xb2, 0xb3, 0xb4, 0xb5, 0xb6,
    // ADD / SUB（即値・レジスタ同士）とフラグ
    0x40, 0x48, 0x44, 0x45, 0x46, 0x4c, 0x4d, 0x4e,
    // AND / OR と内部 RAM を絡める演算、DEC (n)、MV A,B / MV B,A
    0x70, 0x78, 0x74, 0x75, 0x7d,
    0x41, 0x42, 0x43, 0x47, 0x49, 0x4a, 0x4b,
    0x71, 0x73, 0x76, 0x77, 0x79, 0x7b, 0x7e, 0x7f,
    // 分岐・サブルーチン
    0x10, 0x11, 0x14, 0x15, 0x16, 0x17,
    0x18, 0x19, 0x1a, 0x1b, 0x1c, 0x1d, 0x1e, 0x1f,
    0x04, 0x05, 0x06, 0x07,
    // スタック（U 経由の PUSH / POP）
    0x28, 0x29, 0x2a, 0x2b, 0x2c, 0x2d, 0x2e, 0x2f,
    0x38, 0x39, 0x3a, 0x3b, 0x3c, 0x3d, 0x3e, 0x3f,
    // 比較 / TEST / XOR / INC / DEC
    0x60, 0x61, 0x63, 0x64, 0x65, 0x67, 0x68, 0x69,
    0x6b, 0x6c, 0x6d, 0x6e, 0x6f, 0x7c,
    // 内部 RAM と外部メモリの間のブロック転送
    0x56, 0x5e, 0xd3, 0xdb, 0xf3, 0xfb, 0xe3, 0xeb,
    // IR（ソフトウェア割込み）
    0xfe,
    // ポインタ経由の外部メモリと内部 RAM の間の転送
    0xf0, 0xf1, 0xf2, 0xf8, 0xf9, 0xfa,
    // レジスタ間接と内部 RAM の間の転送
    0xe0, 0xe1, 0xe2, 0xe8, 0xe9, 0xea,
    // 内部 RAM 同士のブロック転送・交換
    0xc3, 0xcb, 0xcf,
    // ニブルシフト、MV r,r'、RESET、RETI
    0xec, 0xfc, 0xfd, 0xff, 0x01,
    // 外部メモリと即値の演算、外部メモリと内部 RAM の相互転送
    0x62, 0x66, 0x6a, 0x72, 0x7a,
    0xd0, 0xd1, 0xd2, 0xd8, 0xd9, 0xda, 0xdc,
    // 内部 RAM に置いたポインタ経由の間接
    0x98, 0x99, 0x9a, 0x9b, 0x9c, 0x9d, 0x9e,
    0xb8, 0xb9, 0xba, 0xbb, 0xbc, 0xbd, 0xbe, 0xbf,
    // ブロック加減算（2 進）、CMP (n),r、EX A,B、HALT / OFF
    0x54, 0x55, 0x5c, 0x5d, 0xd6, 0xd7, 0xdd, 0xde, 0xdf,
    // 内部 RAM の複数バイト転送・交換・比較
    0xb7, 0xc1, 0xc2, 0xc6, 0xc7, 0xc9, 0xca, 0xcd, 0xce,
    // ADC / SBC（キャリー込みの加減算）
    0x50, 0x51, 0x52, 0x53, 0x57, 0x58, 0x59, 0x5a, 0x5b,
    // キャリー経由のローテートと S 経由の PUSH / POP
    0xf4, 0xf5, 0xf6, 0xf7, 0x4f, 0x5f,
    // ローテート / SWAP / EX r,r / 時間稼ぎ
    0xe4, 0xe5, 0xe6, 0xe7, 0xed, 0xee, 0xef,
    // BCD ブロック演算（DADL / DSBL）
    0xc4, 0xc5, 0xd4, 0xd5,
    // SC / RC（キャリー操作）
    0x97, 0x9f,
    // EX (n),(m) / MV (n),(m) / MV (n),imm8
    0xc0, 0xc8, 0xcc,
};

bool isAbsOpcode(uint8_t op) {
    return (op >= 0x88 && op <= 0x8f) || (op >= 0xa8 && op <= 0xaf);
}

bool isPtrOpcode(uint8_t op) {
    return (op >= 0x98 && op <= 0x9e) || (op >= 0xb8 && op <= 0xbe);
}

// ポインタ経由で外部メモリと内部 RAM を行き来するもの（オペランドが 3 バイト）
bool isPtrXferOpcode(uint8_t op) {
    return (op >= 0xf0 && op <= 0xf2) || (op >= 0xf8 && op <= 0xfa);
}

// 内部 RAM と外部メモリの間のブロック転送（I 回まわる）
bool isBlockXferOpcode(uint8_t op) {
    return op == 0x56 || op == 0x5e || op == 0xd3 || op == 0xdb ||
           op == 0xf3 || op == 0xfb || op == 0xe3 || op == 0xeb;
}

bool isIndOpcode(uint8_t op) {
    return (op >= 0x90 && op <= 0x96) || (op >= 0xb0 && op <= 0xb6);
}

// ブロック演算（BCD と 2 進）。どちらも I 回ぶん内部 RAM を辿る。
bool isBcdOpcode(uint8_t op) {
    return op == 0xc4 || op == 0xc5 || op == 0xd4 || op == 0xd5 ||
           op == 0x54 || op == 0x55 || op == 0x5c || op == 0x5d ||
           op == 0xec || op == 0xfc ||   // ニブルシフトも I 回まわる
           op == 0xc3 || op == 0xcb || op == 0xcf;   // 内部 RAM 同士のブロック転送
}

// ブロック系命令が取るオペランドの数
int blockOperandCount(uint8_t op) {
    switch (op) {
    case 0xc4: case 0xd4: case 0x54: case 0x5c:
    case 0xc3: case 0xcb: case 0xcf:
        return 2;
    default:
        return 1;   // 0xc5 / 0xd5 / 0x55 / 0x5d / 0xec / 0xfc
    }
}

// PRE は後ろに 1 命令を従える。テスト生成でその命令も実装済みから選ぶ必要がある。
bool isPreOpcode(uint8_t op) {
    return (op >= 0x21 && op <= 0x27) || (op >= 0x30 && op <= 0x37);
}

// Machine::mirror() と同じ写像。0x80000-0xBFFFF は内蔵 RAM 32KB へ折り返す。
static bool toWindow(uint32_t addr, uint32_t &index) {
    addr &= 0xfffff;
    if (addr >= 0x80000 && addr < 0xc0000) {
        index = (addr & (kRamSize - 1));
        return true;
    }
    return false;
}

RtlDut::RtlDut() : ram_(kRamSize, 0) {
    top_ = new Vsc62015_cpu;
    top_->clk = 0;
    top_->rst_n = 0;
    top_->mem_ready = 1;
    top_->mem_rdata = 0xff;
    for (int i = 0; i < 8; i++) tick();
    top_->rst_n = 1;
    top_->state_tick = 1;   // 検証はクロックの速さそのまま
    top_->off_wake = 0;
}

RtlDut::~RtlDut() { if (top_) { top_->final(); delete top_; } }

uint8_t RtlDut::memRead(uint32_t addr) const {
    uint32_t idx;
    if (toWindow(addr, idx)) return ram_[idx];
    return 0xff;   // ROM 領域などはテストでは 0xFF
}

void RtlDut::memWrite(uint32_t addr, uint8_t data) {
    uint32_t idx;
    if (toWindow(addr, idx)) ram_[idx] = data;
}

// 周辺が持つ内部 RAM の番地。CPU から見た値はここから来る。
// このテストでは周辺モジュールがまだ無いので、ただの記憶として振る舞わせる
// （従来と同じ＝普通のメモリ扱い）。フックの配線自体はこれで通る。
void RtlDut::driveIo() {
    top_->io_ki  = io_[0];
    top_->io_eil = io_[1];
    top_->io_eih = io_[2];
    top_->io_isr = io_[3];
    top_->io_ssr = io_[4];
    top_->io_usr = io_[5];
    top_->io_rxd = io_[6];
}

static int ioSlot(uint8_t addr) {
    switch (addr) {
    case 0xf2: return 0;
    case 0xf5: return 1;
    case 0xf6: return 2;
    case 0xf8: return 5;
    case 0xf9: return 6;
    case 0xfc: return 3;
    case 0xff: return 4;
    default:   return -1;
    }
}

void RtlDut::tick() {
    driveIo();
    // 読み出し要求が出ているときだけ読む（実機の LCD は読み出しに副作用がある）
    top_->mem_rdata = top_->mem_re ? memRead(top_->mem_addr) : 0xff;
    top_->clk = 0;
    top_->eval();
    top_->clk = 1;
    top_->eval();
    if (top_->mem_we) memWrite(top_->mem_addr, top_->mem_wdata);
    if (top_->io_we) {
        int k = ioSlot(top_->io_addr);
        if (k >= 0) io_[k] = top_->io_wdata;
    }
}

void RtlDut::load(const CpuState &st, const uint8_t *ram) {
    auto *r = top_->rootp;

    // リセットを掛けてから状態を流し込む
    top_->rst_n = 0;
    for (int i = 0; i < 4; i++) tick();
    top_->rst_n = 1;
    top_->state_tick = 1;   // 検証はクロックの速さそのまま
    top_->off_wake = 0;

    std::copy_n(ram, kRamSize, ram_.begin());

    r->sc62015_cpu__DOT__r_a  = uint8_t(st.ba);
    r->sc62015_cpu__DOT__r_b  = uint8_t(st.ba >> 8);
    r->sc62015_cpu__DOT__r_il = uint8_t(st.i);
    r->sc62015_cpu__DOT__r_ih = uint8_t(st.i >> 8);
    r->sc62015_cpu__DOT__r_pc = uint16_t(st.p & 0xffff);
    r->sc62015_cpu__DOT__r_ps = uint8_t((st.p >> 16) & 0xf);
    r->sc62015_cpu__DOT__r_x  = st.x & 0xfffff;
    r->sc62015_cpu__DOT__r_y  = st.y & 0xfffff;
    r->sc62015_cpu__DOT__r_u  = st.u & 0xfffff;
    r->sc62015_cpu__DOT__r_s  = st.s & 0xfffff;
    r->sc62015_cpu__DOT__r_f  = st.f & 0x3;
    for (int i = 0; i < 256; i++) r->sc62015_cpu__DOT__imem[i] = st.imem[i];
    io_[0] = st.imem[0xf2];
    io_[1] = st.imem[0xf5];
    io_[2] = st.imem[0xf6];
    io_[3] = st.imem[0xfc];
    io_[4] = st.imem[0xff];
    io_[5] = st.imem[0xf8];
    io_[6] = st.imem[0xf9];
    driveIo();
}

StepResult RtlDut::step() {
    StepResult res;
    // BCD ブロック演算は I 回まわるので上限は大きく取る。
    // I=0 のときゴールデンモデルは 65535 回まわる。
    const int kLimit = 1000000;
    int guard = 0;
    while (!top_->instr_done && guard++ < kLimit) tick();

    if (!top_->instr_done) {
        std::fprintf(stderr, "RTL が %d サイクル以内に命令を終えませんでした\n", kLimit);
        res.fault = true;
        return res;
    }

    auto *r = top_->rootp;
    res.state.ba = uint16_t(r->sc62015_cpu__DOT__r_a) |
                   uint16_t(uint16_t(r->sc62015_cpu__DOT__r_b) << 8);
    res.state.i  = uint16_t(r->sc62015_cpu__DOT__r_il) |
                   uint16_t(uint16_t(r->sc62015_cpu__DOT__r_ih) << 8);
    res.state.p  = uint32_t(r->sc62015_cpu__DOT__r_pc) |
                   (uint32_t(r->sc62015_cpu__DOT__r_ps) << 16);
    res.state.x  = r->sc62015_cpu__DOT__r_x;
    res.state.y  = r->sc62015_cpu__DOT__r_y;
    res.state.u  = r->sc62015_cpu__DOT__r_u;
    res.state.s  = r->sc62015_cpu__DOT__r_s;
    res.state.f  = r->sc62015_cpu__DOT__r_f;
    for (int i = 0; i < 256; i++) res.state.imem[i] = r->sc62015_cpu__DOT__imem[i];

    res.cycles = top_->instr_cycles;
    res.fault  = top_->fault;
    res.halt   = top_->halt;
    res.off    = top_->cpu_off;

    tick();   // instr_done を落とす
    return res;
}

void RtlDut::readRam(uint8_t *out) { std::copy(ram_.begin(), ram_.end(), out); }
