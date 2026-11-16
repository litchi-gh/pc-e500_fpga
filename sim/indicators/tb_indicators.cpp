#include "Vlcd_indicators.h"
#include "verilated.h"
#include "reference.h"
#include <cstdio>
#include <random>
#include <vector>

int main(int argc, char **argv) {
    Verilated::commandArgs(argc, argv);
    Vlcd_indicators t;
    std::vector<unsigned> states = {0, 0xffffff};
    for (int i = 0; i < 24; i++) states.push_back(1u << i);
    for (int i = 0; i < 8; i++) states.push_back(unsigned(i) << 18);
    std::mt19937 rng(41);
    for (int i = 0; i < 100; i++) states.push_back(rng() & 0xffffff);
    int bad = 0, checks = 0;
    for (unsigned s : states) {
        t.symbols = s;
        for (int y = 0; y < 64; y++) for (int x = 0; x < 16; x++) {
            t.x = x; t.y = y; t.eval();
            if (bool(t.dot) != indicatorPixel(s, x, y)) {
                if (bad < 5) std::printf("state=%06X (%d,%d) wrong\n", s, x, y);
                bad++;
            }
            checks++;
        }
    }
    std::printf("Indicators: %zu states, %d pixels, mismatches %d\n", states.size(), checks, bad);
    // Readable, code-native preview of the new strip with all flags active.
    std::puts("All-flags preview (nonstandard angle combination shown as DGR):");
    for (int y = 0; y < 64; y++) {
        for (int x = 0; x < 16; x++) std::putchar(indicatorPixel(0xffffff, x, y) ? '#' : ' ');
        std::putchar('\n');
    }
    std::puts(bad ? "INDICATORS FAIL" : "INDICATORS PASS");
    return bad ? 1 : 0;
}
