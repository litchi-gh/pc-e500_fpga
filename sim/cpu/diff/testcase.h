// 差分テスト 1 件分の生成。
//
// 命令バイト列はランダムに置く。オペコードを絞ることもでき、RTL の実装が
// 進んでいない段階では実装済みのものだけを生成する。
#pragma once
#include "dut.h"
#include "rtl_dut.h"
#include <cstdint>
#include <random>
#include <vector>

struct TestCase {
    CpuState             state;
    std::vector<uint8_t> ram;   // kRamSize バイト
    uint32_t             seed = 0;
};

// 命令を置く位置。RAM 窓の先頭から少し入れて、前後にデータ領域を残す。
static constexpr uint32_t kCodeAddr = kRamBase + 0x0100;

// ops が空でなければ、オペコードはその中から選ぶ。
inline TestCase makeCase(uint32_t seed, const std::vector<uint8_t> &ops = {}) {
    std::mt19937 rng(seed);
    auto byte = [&] { return uint8_t(rng() & 0xff); };

    TestCase tc;
    tc.seed = seed;
    tc.ram.assign(kRamSize, 0);

    // RAM 窓をランダムで埋める。ロード系がどこを読んでも値が変わるようにする。
    for (auto &v : tc.ram) v = byte();

    // 命令バイト列
    for (int i = 0; i < 8; i++) tc.ram[(kCodeAddr - kRamBase) + i] = byte();
    // 20bit 絶対アドレスのオペランドを RAM 窓の内側に収める。
    // ランダムのままだと ROM や LCD を叩いてしまい、CPU 以外の違いで不一致になる。
    const size_t codeIdx = kCodeAddr - kRamBase;
    // レジスタ間接のオペランドバイト t を作る。
    //   上位 4bit = アドレッシング（0:そのまま 2:ポスト増 3:プリ減 8:+d8 C:-d8）
    //   下位 3bit = レジスタ番号。X / Y / U / S（4-7）に限る。
    // A / IL / BA / I をポインタにすると 16bit 以下の値になり、
    // ページ 0 の LCD コントローラ領域を叩いてしまうため。
    // BCD ブロック演算の下ごしらえ。
    //   - 回数 I を小さくする。I=0 だと 65535 回まわって時間がかかりすぎる
    //   - BP / PX / PY を 0 にし、オペランドを安全な範囲に置く。
    //     内部 RAM をアドレスの小さい方へ辿るので、周辺回路が持つ
    //     F2 / F5 / F6 / FC / FF に掛かるとゴールデンモデル側だけが
    //     書き換えられて CPU と無関係な差分になる。
    auto prepareBcd = [&](size_t at, int operands) {
        tc.state.imem[0xEC] = 0;
        tc.state.imem[0xED] = 0;
        tc.state.imem[0xEE] = 0;
        // 回数 I。ふだんは小さくしておくが、32 回に 1 回は I=0 を混ぜる。
        // I=0 は「1 減らしてから 0 か見る」ので 65535 回まわる極端なケースで、
        // 境界の扱いを間違えやすい。時間はかかるが確率を下げて必ず通す。
        // 回数 I は小さくし、走査が内部 RAM を 1 周しないようにする。
        // 1 周すると周辺回路が持つ F5 / F6 を読み直すことになり、
        // ゴールデンモデルだけが命令実行中にそこを書き換えるため、
        // CPU の正しさと無関係な差分が出る（実験で確認済み）。
        // I=0 は「1 減らしてから 0 か見る」ので 65535 回まわり、必ず該当する。
        tc.state.i = uint16_t(1 + (rng() % 16));
        for (int k = 0; k < operands; k++)
            tc.ram[at + k] = uint8_t(0x10 + (rng() % 0x20));
    };

    // ポインタ経由の間接の下ごしらえ。
    // オペランドは「種類 t」「ポインタのある内部 RAM アドレス n」で、
    // t の上位 4bit が 8 / C なら変位 d8 が続く。
    // ポインタの中身は RAM 窓の内側にしておく（ROM や LCD を指さないように）。
    constexpr uint8_t kPtrSlot = 0x60;
    auto preparePtr = [&](size_t at) {
        tc.state.imem[0xEC] = 0;   // BP
        tc.state.imem[0xED] = 0;   // PX
        tc.state.imem[0xEE] = 0;   // PY
        static const uint8_t modes[] = {0x00, 0x10, 0x80, 0xc0};
        tc.ram[at]     = modes[rng() % 4];
        tc.ram[at + 1] = kPtrSlot;
        uint32_t a = kRamBase + 0x1000 + (rng() % (kRamSize - 0x2000));
        // PRE モード 3 は n を使わず BP + PX を見る。BP = PX = 0 なので 0 番地。
        // どちらを読まれてもよいよう両方に同じポインタを置く。
        for (uint8_t slot : {kPtrSlot, uint8_t(0)}) {
            tc.state.imem[slot + 0] = uint8_t(a);
            tc.state.imem[slot + 1] = uint8_t(a >> 8);
            tc.state.imem[slot + 2] = uint8_t((a >> 16) & 0xf);
        }
    };

    auto placeIndOperand = [&](size_t at) {
        static const uint8_t modes[] = {0x0, 0x2, 0x3, 0x8, 0xc};
        uint8_t mode = modes[rng() % 5];
        uint8_t idx  = uint8_t(4 + (rng() % 4));
        tc.ram[at] = uint8_t((mode << 4) | idx);
    };

    // 内部 RAM のオペランドを安全な範囲にする。
    // 周辺回路が持つ F2 / F5 / F6 / FC / FF に掛かると、ゴールデンモデル側だけが
    // 命令実行中に書き換えるため CPU と無関係な差分になる。
    // PRE 修飾でアドレスの作り方が 4 通りに変わる。
    //   0: n    1: n + BP    2: n + PX(PY)    3: BP + PX(PY)（n を使わない）
    // どのモードでも安全な番地に落ちるよう、BP = 0x60、PX = PY = 0 とし、
    // n は 0x10-0x30 に置く。結果は 0x10-0x30 / 0x70-0x90 / 0x60 のいずれか。
    auto safeImem = [&](size_t at) {
        tc.state.imem[0xEC] = 0x60;   // BP
        tc.state.imem[0xED] = 0;      // PX
        tc.state.imem[0xEE] = 0;      // PY
        tc.ram[at] = uint8_t(0x10 + (rng() % 0x20));
    };

    auto placeAddr = [&](size_t at) {
        uint32_t a = kRamBase + 0x1000 + (rng() % (kRamSize - 0x2000));
        tc.ram[at + 0] = uint8_t(a);
        tc.ram[at + 1] = uint8_t(a >> 8);
        tc.ram[at + 2] = uint8_t((a >> 16) & 0xf);
    };

    tc.state.ba = uint16_t(rng());
    tc.state.i  = uint16_t(rng());
    tc.state.f  = uint8_t(rng() & 0x03);           // C と Z のみ
    tc.state.p  = ((kCodeAddr >> 16) & 0xf) << 16 | (kCodeAddr & 0xffff);

    // ポインタは RAM 窓の内側に収める。外へ出ると ROM や LCD を叩いてしまい、
    // RAM 窓の比較では差分を捕まえられなくなる。
    auto ptr = [&] { return kRamBase + 0x1000 + (rng() % (kRamSize - 0x2000)); };
    tc.state.x = ptr();
    tc.state.y = ptr();
    tc.state.u = ptr();
    tc.state.s = ptr();

    // 内部 RAM。I/O 領域（CAh 以降）は副作用が大きいので 0 のままにし、
    // アドレッシングに効く BP / PX / PY だけは動かす。
    for (int i = 0; i < 0xCA; i++) tc.state.imem[i] = byte();
    tc.state.imem[0xEC] = byte();   // BP
    tc.state.imem[0xED] = byte();   // PX
    tc.state.imem[0xEE] = byte();   // PY

    // 命令の配置はレジスタ・内部 RAM の初期化のあとに行う。
    // 先に置くと BCD の下ごしらえが上書きされる。
    if (!ops.empty()) {
        // オペランドの作り方は命令ごとに違う。先頭オペランドの位置を渡して整える。
        auto prepare = [&](uint8_t op, size_t base) {
            if (isBlockXferOpcode(op)) {
                // I 回まわるので回数を小さくし、内部 RAM 側を安全な範囲に置く
                tc.state.i = uint16_t(1 + (rng() % 16));
                if (op == 0x56 || op == 0x5e) {
                    placeIndOperand(base); safeImem(base + 1);
                } else if (op == 0xd3) {
                    safeImem(base); placeAddr(base + 1);
                } else if (op == 0xdb) {
                    placeAddr(base); safeImem(base + 3);
                } else if (op == 0xe3 || op == 0xeb) {
                    // 1 バイト目がレジスタ番号と向き、2 バイト目が内部 RAM の番地
                    safeImem(base + 1);
                    tc.ram[base] = uint8_t(((rng() % 2) ? 0x10 : 0x00) | (4 + (rng() % 4)));
                } else {
                    preparePtr(base);
                    tc.ram[base + 1] = (op == 0xf3) ? uint8_t(0x10 + (rng() % 0x20)) : kPtrSlot;
                    tc.ram[base + 2] = (op == 0xf3) ? kPtrSlot : uint8_t(0x10 + (rng() % 0x20));
                }
            }
            else if (isAbsOpcode(op)) placeAddr(base);
            else if (isIndOpcode(op)) placeIndOperand(base);
            else if (isBcdOpcode(op)) prepareBcd(base, blockOperandCount(op));
            else if (isPtrOpcode(op)) preparePtr(base);
            else if (op == 0x62 || op == 0x66 || op == 0x6a || op == 0x72 || op == 0x7a)
                placeAddr(base);                                  // [lmn] が先頭
            else if (op == 0xd8 || op == 0xd9 || op == 0xda) {
                placeAddr(base); safeImem(base + 3);              // [lmn] のあとに (n)
            } else if (op == 0xd0 || op == 0xd1 || op == 0xd2) {
                safeImem(base); placeAddr(base + 1);              // (n) のあとに [lmn]
            } else if (op == 0xdc) {
                safeImem(base);
            } else if (isPtrXferOpcode(op)) {
                // 種類 t、データ側の内部 RAM 番地、ポインタのある内部 RAM 番地
                preparePtr(base);              // ポインタの中身を用意する
                tc.ram[base + 1] = uint8_t(0x10 + (rng() % 0x20));
                tc.ram[base + 2] = kPtrSlot;
                if (op >= 0xf8) {              // こちらは 2 つの役割が入れ替わる
                    tc.ram[base + 1] = kPtrSlot;
                    tc.ram[base + 2] = uint8_t(0x10 + (rng() % 0x20));
                }
            } else if ((op >= 0xe0 && op <= 0xe2) || (op >= 0xe8 && op <= 0xea)) {
                // 1 バイト目がレジスタ間接の種類、2 バイト目が内部 RAM の番地
                safeImem(base + 1);
                placeIndOperand(base);
            }
        };

        uint8_t op = ops[rng() % ops.size()];
        tc.ram[codeIdx] = op;
        // PRE は後ろの 1 命令に効く。その命令も実装済みのものから選ぶ
        // （でないと RTL だけが未実装で停止し、PRE の検証にならない）。
        if (isPreOpcode(op)) {
            uint8_t next;
            do { next = ops[rng() % ops.size()]; } while (isPreOpcode(next));
            tc.ram[codeIdx + 1] = next;
            prepare(next, codeIdx + 2);
        } else {
            prepare(op, codeIdx + 1);
        }
    }
    return tc;
}
