// HID の用途コード → キー行列の対応を確かめる。
//
// 期待値は既存エミュレータの表（Emulator/src/desktop/Keyboard.cs）から取った
// キー番号。列 * 8 + 行 で、ストローブに列を立てて KI に行が出れば正しい。
//
// USB の受信そのもの（外部 IP）はここでは扱わない。報告を直接入れて、
// 自分で書いた対応表と行列だけを見る。
#include "Vhid_test_top.h"
#include "verilated.h"

#include <cstdio>
#include <cstdlib>
#include <vector>

static Vhid_test_top *top;

static void tick() {
    top->clk = 0; top->eval();
    top->clk = 1; top->eval();
}

// 報告を 1 回入れる
static void report(uint8_t k1, uint8_t mod = 0, uint8_t k2 = 0, int typ = 1) {
    top->typ = uint8_t(typ);
    top->key_modifiers = mod;
    top->key1 = k1; top->key2 = k2; top->key3 = 0; top->key4 = 0;
    top->report = 1;
    tick();
    top->report = 0;
    tick();
    for (int i = 0; i < 250; ++i) tick(); // 1kHz DUT: modifier lead and minimum hold
}

// 列を選んで KI を読む
static uint8_t sense(int col) {
    top->kol = (col < 8) ? uint8_t(1 << col) : 0;
    top->koh = (col >= 8) ? uint8_t(1 << (col - 8)) : 0;
    top->eval();
    return top->ki;
}

struct Case { const char *name; uint8_t usage; uint8_t mod; int code; };

static int matrix(const char *what, const std::vector<int> &want) {
    int bad = 0;
    for (int col = 0; col < 12; ++col) {
        unsigned expected = 0;
        for (int k : want) if (k / 8 == col) expected |= 1u << (k % 8);
        if (sense(col) != expected) {
            std::printf("  %s: column %d got %02x expected %02x\n", what, col, sense(col), expected);
            ++bad;
        }
    }
    return bad;
}

// Expected characters, independently expressed through PC-E500's printed keys.
static std::vector<int> character(char c) {
    const int digits[] = {47,46,54,62,45,53,61,44,52,60};
    if (c >= '0' && c <= '9') return {digits[c - '0']};
    switch (c) {
    case 0: return {};
    case '-': return {70}; case '=': return {79}; case '+': return {71};
    case '*': return {69}; case '/': return {68}; case '^': return {51};
    case '(': return {75}; case ')': return {72}; case ',': return {36};
    case '.': return {63}; case ';': return {37};
    case '!': return {6,1}; case '"': return {6,8}; case '#': return {6,9};
    case '$': return {6,16}; case '%': return {6,17}; case '&': return {6,24};
    case '\'': return {6,25}; case '<': return {6,32}; case '>': return {6,33};
    case '@': return {6,80}; case '[': return {6,3}; case ']': return {6,10};
    case '{': return {6,11}; case '}': return {6,18}; case '\\': return {6,19};
    case '|': return {6,26}; case '~': return {6,27}; case '_': return {6,34};
    case '`': return {6,29}; case '?': return {6,36}; case ':': return {6,37};
    default: std::fprintf(stderr, "missing expected character %d\n", c); std::abort();
    }
}

int main(int argc, char **argv) {
    Verilated::commandArgs(argc, argv);
    top = new Vhid_test_top;
    top->keyboard_jp = 0;
    top->clk = 0; top->rst_n = 0; top->typ = 0; top->report = 0;
    top->key_modifiers = 0; top->key1 = top->key2 = top->key3 = top->key4 = 0;
    top->kol = top->koh = 0;
    for (int i = 0; i < 4; i++) tick();
    top->rst_n = 1;

    // 期待値（キー番号 = 列 * 8 + 行）
    const int K_SHIFT = 6, K_CTRL = 7;
    std::vector<Case> cases = {
        {"A",        0x04, 0x00, 3},
        {"Z",        0x1d, 0x00, 5},
        {"1",        0x1e, 0x00, 46},
        {"0",        0x27, 0x00, 47},
        {"Enter",    0x28, 0x00, 39},
        {"Esc→ON/BRK", 0x29, 0x00, 89},
        {"Backspace",0x2a, 0x00, 77},
        {"Space",    0x2c, 0x00, 22},
        {"-",        0x2d, 0x00, 70},
        {"=",        0x2e, 0x00, 79},
        {";",        0x33, 0x00, 37},
        {",",        0x36, 0x00, 36},
        {".",        0x37, 0x00, 63},
        {"/",        0x38, 0x00, 68},
        {"CapsLock", 0x39, 0x00, 14},
        {"F1",       0x3a, 0x00, 86},
        {"F5",       0x3e, 0x00, 82},
        {"F6→MENU",  0x3f, 0x00, 2},
        {"F7→BASIC", 0x40, 0x00, 4},
        {"F8→2ndF",  0x41, 0x00, 81},
        {"Insert",   0x49, 0x00, 78},
        {"Delete",   0x4c, 0x00, 76},
        {"右",        0x4f, 0x00, 38},
        {"左",        0x50, 0x00, 31},
        {"下",        0x51, 0x00, 23},
        {"上",        0x52, 0x00, 30},
        {"テンキー*",  0x55, 0x00, 69},
        {"テンキー+",  0x57, 0x00, 71},
        {"テンキー5",  0x5d, 0x00, 53},
    };

    int bad = 0;
    for (const auto &c : cases) {
        report(c.usage, c.mod);
        int col = c.code / 8, row = c.code % 8;
        uint8_t got = sense(col);
        if (got != (1u << row)) {
            std::printf("  %s (usage %02X): 列 %d で %02X を期待したが %02X\n",
                        c.name, c.usage, col, 1 << row, got);
            bad++;
        }
        // ほかの列に漏れていないか
        for (int o = 0; o < 12; o++) {
            if (o == col) continue;
            if (sense(o) != 0) {
                std::printf("  %s: 列 %d にも漏れている（%02X）\n", c.name, o, sense(o));
                bad++;
                break;
            }
        }
    }
    std::printf("  単独キー %zu 件を確認\n", cases.size());

    // SHIFT が要る記号: [ は SHIFT + A
    report(0x2f, 0x00);
    if (sense(0) != (1 << 3) + (1 << K_SHIFT)) {
        std::printf("  [ で SHIFT + A にならない: %02X\n", sense(0));
        bad++;
    }

    // 修飾キー: Shift + A
    report(0x04, 0x02);
    if (sense(0) != (1 << 3) + (1 << K_SHIFT)) {
        std::printf("  Shift+A にならない: %02X\n", sense(0));
        bad++;
    }
    // Ctrl + A
    report(0x04, 0x01);
    if (sense(0) != (1 << 3) + (1 << K_CTRL)) {
        std::printf("  Ctrl+A にならない: %02X\n", sense(0));
        bad++;
    }

    // 同時押し: A と Z は同じ列 0 の別の行
    report(0x04, 0x00, 0x1d);
    if (sense(0) != (1 << 3) + (1 << 5)) {
        std::printf("  A と Z の同時押しにならない: %02X\n", sense(0));
        bad++;
    }

    // 離したら消える
    report(0x00, 0x00);
    for (int o = 0; o < 12; o++) if (sense(o) != 0) {
        std::printf("  離したのに列 %d が残っている\n", o);
        bad++;
        break;
    }

    // キーボード以外の機器（typ != 1）は無視する
    report(0x04, 0x00, 0, 2);
    if (sense(0) != 0) { std::printf("  キーボード以外の報告を拾っている\n"); bad++; }

    // 表に無いコードは捨てる（Tab）
    report(0x2b, 0x00);
    for (int o = 0; o < 12; o++) if (sense(o) != 0) {
        std::printf("  表に無いコードで列 %d が立った\n", o);
        bad++;
        break;
    }

    struct Symbol { uint8_t usage; char plain, shifted; };
    const std::vector<Symbol> us = {
        {0x1e,'1','!'},{0x1f,'2','@'},{0x20,'3','#'},{0x21,'4','$'},
        {0x22,'5','%'},{0x23,'6','^'},{0x24,'7','&'},{0x25,'8','*'},
        {0x26,'9','('},{0x27,'0',')'},{0x2d,'-','_'},{0x2e,'=','+'},
        {0x2f,'[','{'},{0x30,']','}'},{0x31,'\\','|'},{0x33,';',':'},
        {0x34,'\'','"'},{0x35,'`','~'},{0x36,',','<'},{0x37,'.','>'},{0x38,'/','?'}
    };
    const std::vector<Symbol> jp = {
        {0x1e,'1','!'},{0x1f,'2','"'},{0x20,'3','#'},{0x21,'4','$'},
        {0x22,'5','%'},{0x23,'6','&'},{0x24,'7','\''},{0x25,'8','('},
        {0x26,'9',')'},{0x27,'0',0},{0x2d,'-','='},{0x2e,'^','~'},
        {0x2f,'@','`'},{0x30,'[','{'},{0x32,']','}'},{0x31,']','}'},
        {0x33,';','+'},{0x34,':','*'},{0x36,',','<'},{0x37,'.','>'},
        {0x38,'/','?'},{0x87,'\\','_'},{0x89,'\\','|'}
    };
    int symbol_cases = 0;
    for (int layout = 0; layout < 2; ++layout) {
        top->keyboard_jp = layout; tick(); report(0);
        for (const auto &s : layout ? jp : us) {
            for (uint8_t mod : {0x00, 0x02, 0x20}) {
                char expected = mod ? s.shifted : s.plain;
                report(s.usage, mod);
                char label[80];
                std::snprintf(label, sizeof label, "%s usage %02x mod %02x char %02x",
                              layout ? "JP" : "US", s.usage, mod, (unsigned char)expected);
                bad += matrix(label, character(expected));
                ++symbol_cases;
                report(0);
            }
        }
        report(0x44); bad += matrix("F11 maintenance", {90});
        report(0x43); bad += matrix("F10 maintenance", {90});
        report(0x16, 0x04); bad += matrix("Alt-S SIN", {49});
        report(0x1f, 0x40); bad += matrix("RightAlt-2 square", {67});
        report(0x16, 0x06); bad += matrix("Shift-Alt-S", {6,49});
        report(0x23, 0x04); bad += matrix("Alt-6 power", {51});
        report(0x40, 0x02); bad += matrix("Shift-F7", {6,4});
        report(0x04, 0x02); bad += matrix("native Shift-A", {6,3});
        report(0x04, 0x01); bad += matrix("native Ctrl-A", {7,3});
        report(0x04, 0, 0x1d); bad += matrix("two letters", {3,5});
        report(0);
    }
    std::printf("  US / JP symbol cases: %d (including left/right Shift)\n", symbol_cases);
    for (uint8_t k : {0x35, 0x88, 0x90, 0x94}) {
        report(k); bad += matrix("JP Kana", {15}); report(0);
    }
    report(0x1f, 0x02);
    top->keyboard_jp = 0; tick();
    bad += matrix("layout change releases old keys", {});
    report(0);

    // A short press/release must survive modifier lead time; consecutive taps
    // must include a visible release rather than collapsing into one press.
    int taps = 0, held = 0, released = 1000, mod_lead = 0;
    bool was = false;
    auto observe = [&]() {
        tick();
        bool down = (sense(10) & 1) != 0; // US Shift+2 = SHIFT+P = @
        bool shift = (sense(0) & (1 << 6)) != 0;
        if (down && !was) {
            if (mod_lead < 40 || (taps && released < 40)) {
                std::printf("  short-tap timing: modifier lead %d release gap %d\n", mod_lead, released); bad++;
            }
            ++taps; held = 0;
        }
        if (!down && was) { if (held < 40) { std::printf("  short tap held %d\n", held); bad++; } released = 0; }
        if (shift) ++mod_lead; else mod_lead = 0;
        if (down) ++held; else ++released;
        was = down;
    };
    auto fast = [&](uint8_t k, uint8_t mod) {
        top->key1 = k; top->key2 = top->key3 = top->key4 = 0;
        top->key_modifiers = mod; top->report = 1; observe(); top->report = 0; observe();
    };
    fast(0x1f, 0x02); fast(0,0); fast(0x1f,0x02); fast(0,0);
    for (int i = 0; i < 400; ++i) observe();
    if (taps != 2) { std::printf("  queued short taps: got %d expected 2\n", taps); bad++; }
    bad += matrix("queued releases", {});

    top->final();
    delete top;
    std::printf(bad ? "HID FAIL\n" : "HID PASS\n");
    return bad ? 1 : 0;
}
