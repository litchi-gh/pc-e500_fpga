#include "Vfwmenu_test_top.h"
#include "Vfwmenu_test_top___024root.h"
#include "verilated.h"
#include "../hw/card.h"
#include <array>
#include <stdexcept>
#include <vector>

static Vfwmenu_test_top *top;
static FwLog fwlog;
static std::array<uint8_t, 2048> pixels;
#define CARD top->rootp->fwmenu_test_top__DOT__u_card__DOT__card

static void check(bool ok, const char *why) { if (!ok) throw std::runtime_error(why); }
static void tick() {
    top->clk = 0; top->eval(); top->clk = 1; top->eval();
    fwlog.step(top->uart_tx);
    if (top->ovl_we) pixels[top->ovl_waddr] = top->ovl_wdata;
}
static void run(int n) { while (n--) tick(); }
static void byte(uint8_t b) {
    top->link_rx = 0; run(24);
    for (int i = 0; i < 8; ++i) { top->link_rx = (b >> i) & 1; run(24); }
    top->link_rx = 1; run(24);
}
static void report(uint8_t usage) {
    for (int i = 0; i < 8; ++i) {
        byte(0x80 | ((8 + i) << 1));
        byte(i == 2 ? usage : 0);
    }
}
static void until_text(const char *s, size_t after) {
    for (int n = 0; n < 24000000 && fwlog.text.find(s, after) == std::string::npos; ++n) tick();
    check(fwlog.text.find(s, after) != std::string::npos, s);
}
static const char *footer = "Esc/F11/q: exit\n";
static void key(uint8_t usage, bool closes = false) {
    size_t after = fwlog.text.size();
    report(usage);
    until_text(closes ? "menu: closed\n" : footer, after);
    report(0); run(20000);
}
static void snapshot(const char *name) {
    std::string path = std::string(std::getenv("OUT")) + "/" + name + ".pgm";
    FILE *f = std::fopen(path.c_str(), "wb"); check(f, "snapshot open");
    std::fprintf(f, "P5\n256 64\n255\n");
    for (int y = 0; y < 64; ++y) for (int x = 0; x < 256; ++x)
        std::fputc((pixels[y * 32 + x / 8] & (0x80 >> (x & 7))) ? 255 : 0, f);
    std::fclose(f);
}
static void boot(const std::vector<uint8_t> *saved = nullptr) {
    delete top; top = new Vfwmenu_test_top;
    fwlog = FwLog{}; fwlog.quiet = true; pixels.fill(0);
    top->rst_n = 0; top->link_rx = 1; run(8);
    if (saved) std::memcpy(&CARD[0], saved->data(), kCardBytes);
    else check(loadCard(&CARD[0]), "load card");
    top->rst_n = 1;
    for (int n = 0; n < 100000000 && !top->ready; ++n) tick();
    check(top->ready, "firmware boot");
    run(20000);
}
static void open_keyboard() {
    key(0x44); // F11 via RP2040 UART packets, not a forced menu signal.
    check(top->ui_menu, "USB F11 did not open menu");
    key(0x51); key(0x51); // brightness -> speed -> keyboard
}
int main(int argc, char **argv) {
    Verilated::commandArgs(argc, argv);
    try {
        check(std::getenv("OUT"), "OUT missing");
        boot(); check(top->keyboard_jp, "default must be JP");
        open_keyboard(); snapshot("keyboard-jp");
        key(0x50); check(!top->keyboard_jp, "left must select US");
        snapshot("keyboard-us");
        key(0x29, true); check(top->keyboard_jp, "cancel must restore JP");
        std::puts("PASS: USB F11, JP/US preview and cancel"); std::fflush(stdout);

        open_keyboard(); key(0x50);
        key(0x51); key(0x51); key(0x51); // RAM, card, Save and exit
        key(0x28, true);
        check(!top->keyboard_jp && !top->ui_menu, "save US exit");
        check(fwlog.text.find("CONFIG.TXT saved") != std::string::npos, "US not saved");
        std::vector<uint8_t> saved(&CARD[0], &CARD[0] + kCardBytes);
        boot(&saved); check(!top->keyboard_jp, "US not restored after cold boot");
        std::puts("PASS: save KEYBOARD=US and restore after cold boot"); std::fflush(stdout);

        open_keyboard(); key(0x4f); check(top->keyboard_jp, "right must select JP");
        key(0x51); key(0x51); key(0x51); key(0x51); // last item scrolls into view
        snapshot("keyboard-cancel-scroll");
        key(0x28, true); check(!top->keyboard_jp, "last-item cancel must restore US");
        open_keyboard(); key(0x4f);
        key(0x51); key(0x51); key(0x51); key(0x28, true);
        saved.assign(&CARD[0], &CARD[0] + kCardBytes);
        boot(&saved); check(top->keyboard_jp, "JP not restored after cold boot");
        std::puts("PASS: last-item scroll/cancel, save KEYBOARD=JP and cold boot");
        delete top; top = nullptr;
        std::puts("FWMENU PASS");
        return 0;
    } catch (const std::exception &e) {
        std::fprintf(stderr, "FWMENU FAIL: %s\n%s\n", e.what(), fwlog.text.c_str());
        delete top;
        return 1;
    }
}
