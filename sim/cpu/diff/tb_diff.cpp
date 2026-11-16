// 差分テストの本体。
//
//   （引数なし）  golden 対 golden。枠組み自体の検証
//   --rtl         golden 対 RTL。RTL に実装済みのオペコードだけを流す
//   --selftest    比較器の検出力の確認。既知の誤りを注入して全部捕まるか見る
//   --negative    RTL とわざと壊したゴールデンモデルを突き合わせ、必ず不一致になるか見る
//
// --selftest と --negative が通らないうちは「不一致 0 件」に意味がない。
#include "golden_dut.h"
#include "mutant_dut.h"
#include "rtl_dut.h"
#include "testcase.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <set>
#include <vector>

static int selfTest(uint32_t seed) {
    const Mutation muts[] = {Mutation::Reg, Mutation::Imem, Mutation::Mem,
                             Mutation::Cycles, Mutation::Fault};
    const int kCases = 200;
    int failed = 0;

    auto sweep = [&](Mutation mu, const char *label) {
        GoldenDut ref;
        MutantDut other(mu);
        std::vector<uint8_t> ramA(kRamSize), ramB(kRamSize);
        int hits = 0;
        for (int n = 0; n < kCases; n++) {
            TestCase tc = makeCase(seed + uint32_t(n));
            ref.load(tc.state, tc.ram.data());
            other.load(tc.state, tc.ram.data());
            StepResult ra = ref.step();
            StepResult rb = other.step();
            ref.readRam(ramA.data());
            other.readRam(ramB.data());
            if (!compareStep(ra, rb, ramA.data(), ramB.data(), true).ok()) hits++;
        }
        bool ok = (mu == Mutation::None) ? (hits == 0) : (hits == kCases);
        std::printf("  %-34s %3d/%d %s %s\n", label, hits, kCases,
                    mu == Mutation::None ? "誤検出" : "検出", ok ? "OK" : "<= 問題あり");
        if (!ok) failed++;
    };

    for (Mutation mu : muts) sweep(mu, mutationName(mu));
    sweep(Mutation::None, "誤りなし（偽陽性の確認）");

    std::printf(failed ? "SELFTEST FAIL\n" : "SELFTEST PASS\n");
    return failed ? 1 : 0;
}

int main(int argc, char **argv) {
    uint32_t seed = 1;
    int count = 20000;
    bool trace = false, selftest = false, useRtl = false, negative = false;
    for (int i = 1; i < argc; i++) {
        if (!std::strcmp(argv[i], "--seed") && i + 1 < argc) seed = uint32_t(std::atoll(argv[++i]));
        else if (!std::strcmp(argv[i], "--count") && i + 1 < argc) count = std::atoi(argv[++i]);
        else if (!std::strcmp(argv[i], "--trace")) trace = true;
        else if (!std::strcmp(argv[i], "--selftest")) selftest = true;
        else if (!std::strcmp(argv[i], "--rtl")) useRtl = true;
        else if (!std::strcmp(argv[i], "--negative")) { useRtl = true; negative = true; }
        else {
            std::fprintf(stderr,
                "usage: tb_diff [--seed N] [--count N] [--trace] [--selftest] [--rtl] [--negative]\n");
            return 2;
        }
    }

    if (selftest) return selfTest(seed);

    std::unique_ptr<Dut> a(negative ? static_cast<Dut *>(new MutantDut(Mutation::Reg))
                                    : static_cast<Dut *>(new GoldenDut));
    std::unique_ptr<Dut> b(useRtl ? static_cast<Dut *>(new RtlDut) : static_cast<Dut *>(new GoldenDut));

    std::vector<uint8_t> ops = useRtl ? kRtlOpcodes : std::vector<uint8_t>{};
    // RTL が未実装のオペコードだけを流す。必ず不一致になるのが正しい。
    // 全 256 命令を実装したので「未実装だから止まる」形の negative control は
    // もう使えない。代わりに RTL とわざと壊したゴールデンモデルを突き合わせ、
    // RTL 側の比較経路が差分を見逃さないことを確かめる。

    std::vector<uint8_t> ramA(kRamSize), ramB(kRamSize);
    int faults = 0, mismatches = 0;
    std::set<uint8_t> opcodes;

    for (int n = 0; n < count; n++) {
        TestCase tc = makeCase(seed + uint32_t(n), ops);
        uint8_t op = tc.ram[kCodeAddr - kRamBase];
        opcodes.insert(op);

        a->load(tc.state, tc.ram.data());
        b->load(tc.state, tc.ram.data());
        StepResult ra = a->step();
        StepResult rb = b->step();
        a->readRam(ramA.data());
        b->readRam(ramB.data());

        if (ra.fault) faults++;
        if (trace)
            std::printf("seed=%u opcode=%02X -> %s\n", tc.seed, op, formatState(ra.state).c_str());

        Diff d = compareStep(ra, rb, ramA.data(), ramB.data(), true);
        if (!d.ok()) {
            mismatches++;
            if (!negative && mismatches <= 10) {
                std::printf("MISMATCH seed=%u opcode=%02X %02X %02X\n", tc.seed, op,
                            tc.ram[kCodeAddr - kRamBase + 1], tc.ram[kCodeAddr - kRamBase + 2]);
                std::printf("  初期: %s\n", formatState(tc.state).c_str());
                std::printf("  %s: %s\n", a->name(), formatState(ra.state).c_str());
                std::printf("  %s: %s\n", b->name(), formatState(rb.state).c_str());
                for (auto &l : d.lines) std::printf("    %s\n", l.c_str());
                if (mismatches == 10) std::printf("不一致が多いので以降は件数だけ数える\n");
            }
        }
    }

    std::printf("%s 対 %s: %d 件 / 不一致 %d 件 / 停止 %d 件 / 異なるオペコード %zu 種\n",
                a->name(), b->name(), count, mismatches, faults, opcodes.size());

    if (negative) {
        bool ok = (mismatches == count);
        std::printf(ok ? "NEGATIVE PASS（わざと壊した相手との差分をすべて検出）\n"
                       : "NEGATIVE FAIL（壊してあるのに一致してしまった）\n");
        return ok ? 0 : 1;
    }
    if (mismatches) { std::printf("DIFF FAIL\n"); return 1; }
    std::printf("DIFF PASS\n");
    return 0;
}
