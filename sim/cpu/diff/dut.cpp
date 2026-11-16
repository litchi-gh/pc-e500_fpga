#include "dut.h"
#include <cstdio>

static std::string hex(uint32_t v, int digits) {
    char buf[16];
    std::snprintf(buf, sizeof buf, "%0*X", digits, v);
    return buf;
}

std::string formatState(const CpuState &st) {
    return "PC=" + hex(st.pc(), 5) + " A=" + hex(st.a(), 2) + " B=" + hex(st.b(), 2) +
           " I=" + hex(st.i, 4) + " X=" + hex(st.x, 5) + " Y=" + hex(st.y, 5) +
           " U=" + hex(st.u, 5) + " S=" + hex(st.s, 5) + " F=" + hex(st.f, 2);
}

Diff compareStep(const StepResult &a, const StepResult &b,
                 const uint8_t *ramA, const uint8_t *ramB,
                 bool compareCycles) {
    Diff d;
    auto cmp = [&](const char *what, uint32_t va, uint32_t vb, int digits) {
        if (va != vb) d.lines.push_back(std::string(what) + ": " + hex(va, digits) +
                                        " / " + hex(vb, digits));
    };
    cmp("A",  a.state.a(), b.state.a(), 2);
    cmp("B",  a.state.b(), b.state.b(), 2);
    cmp("I",  a.state.i,   b.state.i,   4);
    cmp("PC", a.state.pc(), b.state.pc(), 5);
    cmp("X",  a.state.x,   b.state.x,   5);
    cmp("Y",  a.state.y,   b.state.y,   5);
    cmp("U",  a.state.u,   b.state.u,   5);
    cmp("S",  a.state.s,   b.state.s,   5);
    cmp("F",  a.state.f,   b.state.f,   2);

    // 周辺回路が持つレジスタは CPU 単体の比較から外す。
    // ゴールデンモデルは 1 命令ごとに周辺回路も進めるため、CPU が書いた値を
    // そのあとマスクしたり上書きしたりする。CPU コアの正しさとは無関係。
    //   F2 KI  : キー入力。scanKeys が書く
    //   F5 EIL : E-port 入力下位。bit7 を CE-140F の ACK で上書き
    //   F6 EIH : E-port 入力上位。上位 4bit を CE-140F の信号線で上書き
    //   FC ISR : 割込み要因。タイマが立てる
    //   FF SSR : システム状態。scanKeys が bit3 を操作
    // これらは周辺回路のモジュールを作るときに個別に検証する。
    auto peripheralOwned = [](int i) {
        return i == 0xF2 || i == 0xF5 || i == 0xF6 || i == 0xFC || i == 0xFF;
    };
    for (int i = 0; i < 256; i++)
        if (!peripheralOwned(i) && a.state.imem[i] != b.state.imem[i])
            cmp(("imem[" + hex(i, 2) + "]").c_str(), a.state.imem[i], b.state.imem[i], 2);

    if (a.fault != b.fault) cmp("fault", a.fault, b.fault, 1);
    if (a.halt  != b.halt)  cmp("halt",  a.halt,  b.halt,  1);
    if (a.off   != b.off)   cmp("off",   a.off,   b.off,   1);
    if (compareCycles) cmp("cycles", uint32_t(a.cycles), uint32_t(b.cycles), 1);

    // メモリ差分は memcmp で当たりを付けてから場所を特定する
    if (__builtin_memcmp(ramA, ramB, kRamSize) != 0) {
        int shown = 0;
        for (uint32_t i = 0; i < kRamSize && shown < 8; i++)
            if (ramA[i] != ramB[i]) {
                cmp(("mem[" + hex(kRamBase + i, 5) + "]").c_str(), ramA[i], ramB[i], 2);
                shown++;
            }
        if (shown == 8) d.lines.push_back("mem: 他にも差分あり（先頭 8 件のみ表示）");
    }
    return d;
}
