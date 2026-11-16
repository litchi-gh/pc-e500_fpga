// 既存 C++ コアを Dut として使えるようにする。
#pragma once
#include "dut.h"

class Machine;

class GoldenDut : public Dut {
public:
    GoldenDut();
    ~GoldenDut() override;
    const char *name() const override { return "golden"; }
    void load(const CpuState &st, const uint8_t *ram) override;
    StepResult step() override;
    void readRam(uint8_t *out) override;

private:
    Machine *m_ = nullptr;
};
