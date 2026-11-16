// Verilator でビルドした RTL を Dut として使えるようにする。
#pragma once
#include "dut.h"
#include <vector>

class Vsc62015_cpu;

// RTL に実装済みのオペコード。差分テストはこの範囲に絞って生成する。
// 命令を実装したらここへ足す。
extern const std::vector<uint8_t> kRtlOpcodes;

// PRE 命令かどうか（後ろに 1 命令を従えるもの）
bool isPreOpcode(uint8_t op);

// 20bit 絶対アドレスを 3 バイトのオペランドに取る命令か
bool isAbsOpcode(uint8_t op);

// レジスタ間接アドレッシングを取る命令か（オペランドバイトの作り方が特殊）
bool isIndOpcode(uint8_t op);

// BCD ブロック演算か（I 回まわる。オペランドの置き方に注意が要る）
bool isBcdOpcode(uint8_t op);

// 内部 RAM に置いたポインタ経由の間接か（ポインタの中身を仕込む必要がある）
bool isPtrOpcode(uint8_t op);

// ポインタ経由で外部メモリと内部 RAM を行き来するもの
bool isPtrXferOpcode(uint8_t op);

// 内部 RAM と外部メモリの間のブロック転送
bool isBlockXferOpcode(uint8_t op);

// ブロック系命令が取るオペランドの数
int blockOperandCount(uint8_t op);

class RtlDut : public Dut {
public:
    RtlDut();
    ~RtlDut() override;
    const char *name() const override { return "rtl"; }
    void load(const CpuState &st, const uint8_t *ram) override;
    StepResult step() override;
    void readRam(uint8_t *out) override;

private:
    void tick();
    void driveIo();
    uint8_t memRead(uint32_t addr) const;
    void    memWrite(uint32_t addr, uint8_t data);

    Vsc62015_cpu        *top_ = nullptr;
    std::vector<uint8_t> ram_;
    uint8_t              io_[7] = {};   // 周辺が持つ内部 RAM（F2/F5/F6/FC/FF/F8/F9）
};
