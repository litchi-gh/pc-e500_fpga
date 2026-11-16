// Receive independent, back-to-back UART frames with clock phase and baud error.
// The old DIV reload waited DIV+1 clocks and failed at +0.84% baud (1Mbps).
#include "Vuart_rx.h"
#include "verilated.h"
#include <cmath>
#include <cstdio>
#include <vector>

#ifndef TEST_BAUD
#define TEST_BAUD 1000000
#endif

static void tick(Vuart_rx &d) {
    d.clk = 0; d.eval(); d.clk = 1; d.eval();
}

int main(int argc, char **argv) {
    Verilated::commandArgs(argc, argv);
    std::vector<unsigned> bytes;
    for (unsigned i = 0; i < 256; ++i) bytes.push_back(i);

    for (double ratio : {1.0, 1.0084033613, 1.02, 0.98}) {
        const double period = 24000000.0 / (TEST_BAUD * ratio);
        for (unsigned phase = 0; phase < 20; ++phase) {
            Vuart_rx d;
            d.rst_n = 0; d.rx = 1;
            for (int i = 0; i < 4; ++i) tick(d);
            d.rst_n = 1;
            const double start = 4.0 + phase / 20.0;
            const int end = static_cast<int>(std::ceil(start + period * bytes.size() * 10)) + 100;
            std::vector<unsigned> received;
            for (int cycle = 0; cycle < end; ++cycle) {
                int bit = static_cast<int>(std::floor((cycle - start) / period));
                if (bit < 0 || bit >= static_cast<int>(bytes.size() * 10)) d.rx = 1;
                else if (bit % 10 == 0) d.rx = 0;
                else if (bit % 10 == 9) d.rx = 1;
                else d.rx = (bytes[bit / 10] >> (bit % 10 - 1)) & 1;
                tick(d);
                if (d.dout_valid) received.push_back(d.dout);
            }
            if (received != bytes) {
                std::fprintf(stderr, "FAIL: baud=%d ratio=%.6f phase=%u, got %zu/%zu bytes\n",
                             TEST_BAUD, ratio, phase, received.size(), bytes.size());
                return 1;
            }
        }
        std::printf("PASS: baud=%d TX ratio=%.6f, all 256 byte values, 20 phases\n",
                    TEST_BAUD, ratio);
    }
}
