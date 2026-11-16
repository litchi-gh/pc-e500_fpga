// 比較器の検出力を確かめるための「わざと壊した DUT」。
//
// 差分テストで「不一致 0 件」と出たとき、本当に一致しているのか、
// それとも比較器が何も見ていないのかを区別できないと意味がない。
// 既知の誤りを注入して必ず検出されることを確認する（negative control）。
#pragma once
#include "golden_dut.h"

enum class Mutation { None, Reg, Imem, Mem, Cycles, Fault };

inline const char *mutationName(Mutation m) {
    switch (m) {
    case Mutation::None:   return "なし";
    case Mutation::Reg:    return "レジスタ A の 1 ビット反転";
    case Mutation::Imem:   return "内部 RAM 0x40 の 1 ビット反転";
    case Mutation::Mem:    return "RAM 窓 1 バイトの書き換え";
    case Mutation::Cycles: return "サイクル数 +1";
    case Mutation::Fault:  return "fault フラグ強制";
    }
    return "?";
}

class MutantDut : public Dut {
public:
    explicit MutantDut(Mutation m) : mut_(m) {}
    const char *name() const override { return "mutant"; }

    void load(const CpuState &st, const uint8_t *ram) override { inner_.load(st, ram); }

    StepResult step() override {
        StepResult r = inner_.step();
        switch (mut_) {
        case Mutation::Reg:    r.state.ba ^= 0x01; break;
        case Mutation::Imem:   r.state.imem[0x40] ^= 0x80; break;
        case Mutation::Cycles: r.cycles += 1; break;
        case Mutation::Fault:  r.fault = !r.fault; break;
        default: break;
        }
        return r;
    }

    void readRam(uint8_t *out) override {
        inner_.readRam(out);
        if (mut_ == Mutation::Mem) out[0x20] ^= 0xff;
    }

private:
    GoldenDut inner_;
    Mutation  mut_;
};
