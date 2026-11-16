// LCD コントローラの RTL を、C++ ゴールデンモデルと突き合わせる。
//
// ランダムなコマンド・データ列を両方に流し、
//   - 読み出しの戻り値
//   - 最後に 240x32 の全ドット
// を比べる。左右で接続の向きが違う配線や、読み出しが 1 つ前の列を返す癖まで含めて
// 一致するかを見る。
#include "machine.h"

#include "Vlcd_top.h"
#include "verilated.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <random>
#include <string>
#include <vector>

extern "C" Machine *e500_create(const BYTE *rom, int size);
extern "C" void     e500_pixels(Machine *m, BYTE *out);
extern "C" int      e500_symbols(Machine *m, int index);

class Dut {
public:
    Dut() {
        top = new Vlcd_top;
        top->clk = 0;
        top->rst_n = 0;
        for (int i = 0; i < 4; i++) tick();
        top->rst_n = 1;
        tick();
    }
    ~Dut() { top->final(); delete top; }

    // 表示側は別クロック（実機では HDMI の画素クロック）。ここでは
    // 同じ拍で動かす。繋ぎ忘れると表示 RAM のポート B が一度も読まれず、
    // 画素が全部消えたまま通ってしまう。
    void tick() {
        top->clk = 0; top->pclk = 0; top->eval();
        top->clk = 1; top->pclk = 1; top->eval();
    }

    uint8_t access(int cmd, bool write, uint8_t d, bool idle = true) {
        top->sel = 1; top->cmd = cmd; top->we = write; top->re = !write; top->wdata = d;
        // CPU samples rdata on the accepting edge, BEFORE the device's nonblocking
        // assignments update it. Sampling after tick() masks an early-ready bug.
        uint8_t result = 0;
        bool accepted = false;
        for (int cycle = 0; cycle < 8; cycle++) {
            top->clk = 0; top->pclk = 0; top->eval();
            accepted = top->ready;
            result = top->rdata;
            top->clk = 1; top->pclk = 1; top->eval();
            if (accepted) break;
        }
        if (!accepted) { std::fprintf(stderr, "LCD bus timeout\n"); std::exit(1); }
        if (idle) {
            top->sel = 0; top->we = 0; top->re = 0;
            tick();
        }
        return result;
    }

    bool pixel(int x, int y) {
        top->px_x = x; top->px_y = y;
        tick();        // 表示 RAM の読み出しに 1 サイクル
        tick();
        return top->px_out != 0;
    }

    Vlcd_top *top;
};

int main(int argc, char **argv) {
    Verilated::commandArgs(argc, argv);
    uint32_t seed = (argc > 1) ? uint32_t(std::atoll(argv[1])) : 1;
    int count = (argc > 2) ? std::atoi(argv[2]) : 20000;

    std::vector<BYTE> blank;
    blank.assign(256 * 1024, 0xff);
    Machine *g = e500_create(blank.data(), int(blank.size()));
    Dut dut;

    std::mt19937 rng(seed);
    static const int kCmds[] = {0, 2, 4, 5, 6, 7, 8, 9, 10, 11};
    int mismatch = 0;
    int symbolbad = 0;
    auto checkSymbols = [&] {
        unsigned want = unsigned(e500_symbols(g,0)) | (unsigned(e500_symbols(g,4)) << 8) |
                        (unsigned(e500_symbols(g,5)) << 16);
        if (dut.top->symbols != want) {
            if (symbolbad < 5) std::printf("MISMATCH symbols: %06X / %06X\n", want, dut.top->symbols);
            symbolbad++;
        }
    };

    for (int n = 0; n < count && mismatch < 5; n++) {
        int cmd = kCmds[rng() % 10];
        bool write = (cmd == 0 || cmd == 2 || cmd == 4 || cmd == 6 || cmd == 8 || cmd == 10);
        uint8_t d = uint8_t(rng());
        // コマンド書き込みのときは意味のある値になりやすいよう整える
        if (cmd == 0 || cmd == 4 || cmd == 8) {
            switch (rng() % 4) {
            case 0: d = uint8_t(0xc0 | (rng() % 64)); break;   // 表示開始ライン
            case 1: d = uint8_t(0xb8 | (rng() % 8));  break;   // ページ
            case 2: d = uint8_t(0x40 | (rng() % 64)); break;   // 列
            default: d = uint8_t(0x3e | (rng() % 2)); break;   // 表示 ON/OFF
            }
        }

        uint8_t gv = g->display(cmd, d);
        uint8_t rv = dut.access(cmd, write, d);
        checkSymbols();

        if (!write && gv != rv) {
            std::printf("MISMATCH n=%d cmd=%d data=%02X 戻り値: %02X / %02X\n",
                        n, cmd, d, gv, rv);
            mismatch++;
        }
    }

    // Back-to-back CPU transactions without an idle edge, including page/column
    // wrap and the read/modify/write sequence used by partial graphics updates.
    int busChecks = 0;
    auto bus = [&](int cmd, bool write, unsigned data, bool idle = false) -> uint8_t {
        uint8_t want = g->display(cmd, uint8_t(data));
        uint8_t got = dut.access(cmd, write, uint8_t(data), idle);
        if (!write) {
            busChecks++;
            if (want != got) {
                if (mismatch < 5) std::printf("MISMATCH back-to-back cmd=%d: %02X / %02X\n", cmd, want, got);
                mismatch++;
            }
        }
        checkSymbols();
        return got;
    };
    for (int c = 0; c < 2; c++) for (int page = 0; page < 8; page++) {
        int command = c ? 4 : 8, data = c ? 6 : 10, read = c ? 7 : 11;
        bus(command, true, 0xb8 | page); bus(command, true, 0x40);
        for (int col = 0; col < 64; col++) bus(data, true, (col * 37) ^ (page * 61) ^ (c * 173));
        bus(command, true, 0x40);
        for (int i = 0; i < 65; i++) bus(read, false, 0);
        for (int col : {0, 3, 31, 63}) {
            bus(command, true, 0x40 | ((col + 1) & 63));
            unsigned value = bus(read, false, 0);
            bus(command, true, 0x40 | col);
            bus(data, true, value ^ (1u << (col & 7)));
        }
        bus(c ? 5 : 9, false, 0, true);
    }
    std::printf("Back-to-back / read-modify-write: %d reads\n", busChecks);

    // 両方を表示 ON にする。ランダム試験の最後が OFF だと画素の検査が空振りする。
    g->display(0, 0x3f);
    dut.access(0, true, 0x3f);

    // 全ドットを比べる
    std::vector<BYTE> px;
    px.resize(240 * 32);
    e500_pixels(g, px.data());
    int dots = 0, pxbad = 0;
    for (int y = 0; y < 32; y++)
        for (int x = 0; x < 240; x++) {
            bool gp = px[y * 240 + x] != 0;
            bool rp = dut.pixel(x, y);
            if (gp) dots++;
            if (gp != rp && pxbad < 5) {
                std::printf("MISMATCH 画素 (%d,%d): %d / %d\n", x, y, gp, rp);
                pxbad++;
            } else if (gp != rp) {
                pxbad++;
            }
        }

    // 実際の受け手は次の座標が既に出ているクロック端で、前の座標の画素を読む。
    // 同じ座標を 2 拍保持するだけでは、RAM 選択信号の遅延漏れを見つけられない。
    int streambad = 0;
    for (int pass = 0; pass < 2; pass++) {
        int prev = 0;
        dut.top->px_x = 0; dut.top->px_y = 0;
        dut.tick();
        for (int i = 1; i <= 240 * 32; i++) {
            int next = (pass == 0) ? (i % (240 * 32)) : int(rng() % (240 * 32));
            dut.top->px_x = next % 240;
            dut.top->px_y = next / 240;
            dut.top->eval();
            bool got = dut.top->px_out != 0;
            bool want = px[prev] != 0;
            if (got != want) {
                if (streambad < 5)
                    std::printf("MISMATCH stream (%d,%d) -> (%d,%d): %d / %d\n",
                                prev % 240, prev / 240, next % 240, next / 240, want, got);
                streambad++;
            }
            dut.tick();
            prev = next;
        }
    }

    std::printf("LCD: %d accesses / read mismatches %d / pixel mismatches %d / "
                "stream mismatches %d (lit %d)\n", count, mismatch, pxbad, streambad, dots);
    // Explicitly cover every start-line value, both ON bits, page wrap and independent controllers.
    auto writeBoth = [&](int cmd, unsigned d) {
        g->display(cmd, BYTE(d)); dut.access(cmd, true, BYTE(d)); checkSymbols();
    };
    for (int c = 0; c < 2; c++) for (int page = 0; page < 8; page++) {
        int command = c ? 4 : 8;
        writeBoth(command, 0xb8 | page); writeBoth(command, 0x7f);
        writeBoth(c ? 6 : 10, (0xa5 ^ (page * 0x27) ^ (c * 0xff)) & 255);
    }
    for (int on0 = 0; on0 < 2; on0++) for (int on1 = 0; on1 < 2; on1++) {
        writeBoth(8, 0x3e | on0); writeBoth(4, 0x3e | on1);
        for (int start = 0; start < 64; start++) {
            writeBoth(4, 0xc0 | start); writeBoth(8, 0xc0 | (63 - start));
        }
    }
    std::printf("Symbols: random accesses and 256 ON/start combinations, mismatches %d\n", symbolbad);
    bool ok = (mismatch == 0) && (pxbad == 0) && (streambad == 0) && (dots != 0) && (symbolbad == 0);
    std::printf(ok ? "LCD PASS\n" : "LCD FAIL\n");
    return ok ? 0 : 1;
}
