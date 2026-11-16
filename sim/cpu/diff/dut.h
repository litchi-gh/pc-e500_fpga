// RTL と C++ ゴールデンモデルを同じ形で叩くための共通インターフェース。
//
// 1 命令だけ実行させ、終了後の全状態を取り出して突き合わせる。
// SC62015 のアーキテクチャ状態は「レジスタ 8 本 + 内部 RAM 256 バイト」で尽きる。
// 外部メモリは全域を比較すると遅いので、テスト用の 32KB 窓だけを比べる。
#pragma once
#include <cstdint>
#include <string>
#include <vector>

// 内蔵 RAM 32KB の窓。Machine::mirror() により 0x80000-0xBFFFF は
// すべてこの範囲へ写るので、テストコードもデータもここに置く。
static constexpr uint32_t kRamBase = 0xB8000;
static constexpr uint32_t kRamSize = 32 * 1024;

struct CpuState {
    uint16_t ba = 0;    // A(下位) と B(上位)
    uint16_t i  = 0;    // I レジスタ
    uint32_t p  = 0;    // PC（下位 16bit）と PS（上位 4bit）
    uint32_t x  = 0;    // X（20bit）
    uint32_t y  = 0;    // Y（20bit）
    uint32_t u  = 0;    // U（20bit）
    uint32_t s  = 0;    // S（20bit）
    uint8_t  f  = 0;    // フラグ（C, Z）
    uint8_t  imem[256] = {};

    uint8_t a()  const { return uint8_t(ba); }
    uint8_t b()  const { return uint8_t(ba >> 8); }
    uint32_t pc() const { return ((p >> 16) & 0xf) << 16 | (p & 0xffff); }
};

// 1 命令実行の結果
struct StepResult {
    CpuState state;
    uint64_t cycles = 0;   // この命令で消費したサイクル数
    bool     fault  = false;
    bool     halt   = false;
    bool     off    = false;
};

// RTL でも C++ でも同じように叩けるようにする
class Dut {
public:
    virtual ~Dut() = default;
    virtual const char *name() const = 0;

    // 32KB の RAM 窓とレジスタ・内部 RAM を与えて初期化する
    virtual void load(const CpuState &st, const uint8_t *ram) = 0;

    // 1 命令だけ実行する
    virtual StepResult step() = 0;

    // 実行後の RAM 窓を取り出す（32KB）
    virtual void readRam(uint8_t *out) = 0;
};

// 差分の内容。空なら一致。
struct Diff {
    std::vector<std::string> lines;
    bool ok() const { return lines.empty(); }
};

Diff compareStep(const StepResult &a, const StepResult &b,
                 const uint8_t *ramA, const uint8_t *ramB,
                 bool compareCycles);

std::string formatState(const CpuState &st);
