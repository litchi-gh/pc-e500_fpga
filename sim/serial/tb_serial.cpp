// FIFO wrap/full handling and key timing, without a ROM or long real-time simulation.
#include "Vserial_keys.h"
#include "verilated.h"
#include <algorithm>
#include <cstdio>
#include <stdexcept>
#include <string>
#include <vector>

static void check(bool ok, const char *msg) {
    if (!ok) throw std::runtime_error(msg);
}

class Dut {
public:
    Vserial_keys t;
    std::vector<int> pressed;
    std::vector<std::vector<int>> strokes;   // 1 回の押し下げで押されたキーの組
    std::vector<int> cur;
    bool timing = true;                       // 修飾キー付きは押す時間が長いので外す
    int hold = 0, release = 0;
    bool wasDown = false;
    void tick() {
        t.clk = 0; t.eval(); t.clk = 1; t.eval();
        bool down = t.keys[0] || t.keys[1] || t.keys[2];
        if (down)
            for (int i = 0; i < 96; i++)
                if (((t.keys[i / 32] >> (i % 32)) & 1) && std::find(cur.begin(), cur.end(), i) == cur.end())
                    cur.push_back(i);
        if (!down && wasDown) { std::sort(cur.begin(), cur.end()); strokes.push_back(cur); cur.clear(); }
        if (down && !wasDown && timing) {
            int key = -1;
            for (int i = 0; i < 96; i++)
                if (i != 6 && ((t.keys[i / 32] >> (i % 32)) & 1)) key = i;
            pressed.push_back(key);
            if (pressed.size() > 1) check(release >= 40, "release interval shortened");
            hold = 0;
        }
        if (!down && wasDown && timing) {
            check(hold >= 60 && hold <= 62, "wrong hold interval");
            release = 0;
        }
        if (down) hold++; else release++;
        wasDown = down;
    }
    void reset() {
        t.rst_n = 0; t.din_valid = 0;
        // A reset may intentionally cut a key short.
        wasDown = false; hold = release = 0;
        for (int i = 0; i < 4; i++) tick();
        t.rst_n = 1; tick();
        pressed.clear();
        strokes.clear(); cur.clear();
    }
    void send(unsigned char c) { t.din = c; t.din_valid = 1; tick(); t.din_valid = 0; }
    void wait(int n) { for (int i = 0; i < n; i++) tick(); }
};

int main(int argc, char **argv) {
    Verilated::commandArgs(argc, argv);
    try {
        Dut d;
        d.reset();
        static const int digits[] = {47, 46, 54, 62, 45, 53, 61, 44, 52, 60};
        std::vector<int> want;
        // More than the old 16-byte capacity, and pointer wrap after draining/refilling.
        for (int batch = 0; batch < 4; batch++) {
            for (int i = 0; i < 200; i++) {
                d.send('0' + i % 10);
                want.push_back(digits[i % 10]);
            }
            d.wait(22000);
            check(!d.t.overflow, "unexpected FIFO overflow");
            check(d.pressed == want, "FIFO dropped, reordered or duplicated characters");
        }
        std::printf("FIFO burst/wrap: 800 keys in order\n");

        d.reset();
        const std::string seq = "\x1b[A\x1b[B\x1b[C\x1b[D\x1bOP\r\n";
        for (unsigned char c : seq) d.send(c);
        d.wait(1000);
        check(d.pressed == std::vector<int>({30,23,38,31,86,39}), "escape or CRLF decoding");
        d.send(0x1b); d.wait(40); d.send('1'); d.wait(120);
        check(d.pressed.back() == 46, "bare ESC swallowed the next character");
        d.send(0x1b); d.send('1'); d.wait(120);
        check(d.pressed.back() == 46, "unassigned Alt+char swallowed the character");

        // 本体だけにあるキー（Alt + 文字、ESC [ n ~、^、ESC 単独）と、次のキーへの SHIFT / CTRL
        d.reset();
        d.timing = false;
        struct Case { const char *in; std::vector<std::vector<int>> want; const char *what; };
        const std::vector<Case> cases = {
            {"\x1b" "s", {{49}}, "Alt-S SIN"},
            {"\x1b" "C", {{57}}, "Alt-C COS"},
            {"\x1b" "t", {{65}}, "Alt-T TAN"},
            {"\x1b" "n", {{58}}, "Alt-N LN"},
            {"\x1b" "g", {{66}}, "Alt-G LOG"},
            {"\x1b" "q", {{59}}, "Alt-Q SQRT"},
            {"\x1b" "2", {{67}}, "Alt-2 x2"},
            {"\x1b" "i", {{74}}, "Alt-I 1/x"},
            {"\x1b" "e", {{43}}, "Alt-E EXP"},
            {"\x1b" "h", {{41}}, "Alt-H HYP"},
            {"\x1b" "d", {{50}}, "Alt-D DEG"},
            {"\x1b" "x", {{42}}, "Alt-X HEX"},
            {"\x1b" "f", {{73}}, "Alt-F FSE"},
            {"\x1b" "p", {{55}}, "Alt-P +/-"},
            {"\x1b" "r", {{40}}, "Alt-R RCL"},
            {"\x1b" "m", {{48}}, "Alt-M STO"},
            {"\x1b" "z", {{56}}, "Alt-Z C-CE"},
            {"\x1b" "a", {{64}}, "Alt-A STAT"},
            {"\x1b" "0", {{88}}, "Alt-0 OFF"},
            {"\x1b" "b", {{89}}, "Alt-B ON/BRK"},
            {"^", {{51}}, "^"},
            {"\x1b[2~", {{78}}, "Insert INS"},
            {"\x1b[1~", {{0}}, "Home TEXT"},
            {"\x1b[H", {{0}}, "Home TEXT (H)"},
            {"\x1b[3~", {{76}}, "Delete DEL"},
            {"\x1b[17~", {{2}}, "F6 MENU"},
            {"\x1b[18~", {{4}}, "F7 BASIC"},
            {"\x1b[19~", {{81}}, "F8 2ndF"},
            {"\x1b[20~", {{15}}, "F9 KANA"},
            {"\x1bOP", {{86}}, "F1 still F1"},
            {"\x1b[15~", {{82}}, "F5 (Tera Term / xterm) F5"},
            {"\x1b[11~", {{86}}, "F1 (VT220 style) F1"},
            {"\x1b[14~", {{83}}, "F4 (VT220 style) F4"},
            {"\x1bOA", {{30}}, "Up (application mode)"},
            {"\x1bOD", {{31}}, "Left (application mode)"},
            {"\x1b" "o", {{88}}, "Alt-o OFF"},
            {"\x0f", {{88}}, "Ctrl-O OFF"},
            {"\x1b" "j" "1", {{6, 46}}, "Alt-J SHIFT+1"},
            {"\x1b" "k" "a", {{3, 7}}, "Alt-K CTRL+A"},
            {"\x1b" "j" "\x1b" "s", {{6, 49}}, "Alt-J then Alt-S = SHIFT+SIN"},
            {"\"", {{6, 8}}, "dquote is SHIFT+W"},
        };
        for (const auto &c : cases) {
            d.strokes.clear();
            for (const char *q = c.in; *q; q++) d.send((unsigned char)*q);
            d.wait(400);
            if (d.strokes != c.want) {
                std::fprintf(stderr, "  %s: got", c.what);
                for (auto &k : d.strokes) { std::fprintf(stderr, " {"); for (int x : k) std::fprintf(stderr, " %d", x); std::fprintf(stderr, " }"); }
                std::fprintf(stderr, "\n");
                check(false, "special key mapping");
            }
        }
        // ESC 単独は ON/BRK（30ms 待っても続きが来ない）
        d.strokes.clear();
        d.send(0x1b); d.wait(400);
        check(d.strokes == std::vector<std::vector<int>>({{89}}), "bare ESC is not ON/BRK");
        // SHIFT が先に押され、40ms 後に文字キーが足される
        d.strokes.clear();
        d.send('"');
        int t0 = -1, t1 = -1;
        for (int i = 0; i < 200; i++) {
            d.tick();
            if (t0 < 0 && ((d.t.keys[0] >> 6) & 1)) t0 = i;
            if (t1 < 0 && ((d.t.keys[0] >> 8) & 1)) t1 = i;
        }
        check(t0 >= 0 && t1 - t0 >= 40, "SHIFT is not pressed ahead of the key");

        // RESET ボタン: Ctrl-R はキーを押さずに cpu_reset を 10ms 立てる。
        // ALL RESET（F12 / Alt+Ctrl-R）は ON/BRK を先に押し、リセットを離したあとも 2 秒押し続ける
        struct Rst { const char *in; bool on; const char *what; };
        const std::vector<Rst> resets = {
            {"\x12", false, "Ctrl-R RESET"},
            {"\x1b[24~", true, "F12 ALL RESET"},
            {"\x1b\x12", true, "Alt+Ctrl-R ALL RESET"},
        };
        for (const auto &r : resets) {
            d.strokes.clear();
            for (const char *q = r.in; *q; q++) d.send((unsigned char)*q);
            int rst_from = -1, rst_to = -1, on_from = -1, on_to = -1, others = 0;
            for (int i = 0; i < 2600; i++) {
                d.tick();
                bool rs = d.t.cpu_reset;
                bool on = (d.t.keys[89 / 32] >> (89 % 32)) & 1;
                for (int k = 0; k < 96; k++) if (k != 89 && ((d.t.keys[k / 32] >> (k % 32)) & 1)) others++;
                if (rs && rst_from < 0) rst_from = i;
                if (!rs && rst_from >= 0 && rst_to < 0) rst_to = i;
                if (on && on_from < 0) on_from = i;
                if (!on && on_from >= 0 && on_to < 0) on_to = i;
            }
            bool ok = rst_from >= 0 && rst_to - rst_from >= 9 && rst_to - rst_from <= 11 && others == 0;
            if (r.on) ok = ok && on_from >= 0 && on_from <= rst_from && on_to - rst_to >= 1990 && on_to - rst_to <= 2010;
            else      ok = ok && on_from < 0;
            if (!ok) {
                std::fprintf(stderr, "  %s: reset %d-%d, ON %d-%d, other keys %d\n", r.what, rst_from, rst_to, on_from, on_to, others);
                check(false, "reset button");
            }
        }
        // OLED の明るさ: PageUp / PageDown、Ctrl+↑ / Ctrl+↓（ESC [1;5A / B）。キーは押さず、パルスが 1 回だけ出る。
        // Shift+↑（ESC [1;2A）はただの ↑
        struct Br { const char *in; int up, dn, key; const char *what; };
        const std::vector<Br> brights = {
            {"\x1b[5~", 1, 0, -1, "PageUp brighter"},
            {"\x1b[6~", 0, 1, -1, "PageDown dimmer"},
            {"\x1b[1;5A", 1, 0, -1, "Ctrl+Up brighter"},
            {"\x1b[1;5B", 0, 1, -1, "Ctrl+Down dimmer"},
            {"\x1b[1;2A", 0, 0, 30, "Shift+Up is Up"},
        };
        for (const auto &b : brights) {
            d.strokes.clear();
            int up = 0, dn = 0;
            for (const char *q = b.in; *q; q++) { d.send((unsigned char)*q); up += d.t.bright_up; dn += d.t.bright_dn; }
            for (int i = 0; i < 400; i++) { d.tick(); up += d.t.bright_up; dn += d.t.bright_dn; }
            auto want = b.key < 0 ? std::vector<std::vector<int>>{} : std::vector<std::vector<int>>{{b.key}};
            if (up != b.up || dn != b.dn || d.strokes != want) {
                std::fprintf(stderr, "  %s: up %d dn %d keys %zu\n", b.what, up, dn, d.strokes.size());
                check(false, "OLED brightness keys");
            }
        }
        // メンテナンスメニュー: F10（ESC [21~）と F11（ESC [23~）。キーは押さず、合図が 1 回だけ出る
        for (const char *in : {"\x1b[21~", "\x1b[23~"}) {
            d.strokes.clear();
            int req = 0;
            for (const char *q = in; *q; q++) { d.send((unsigned char)*q); req += d.t.menu_req; }
            for (int i = 0; i < 400; i++) { d.tick(); req += d.t.menu_req; }
            if (req != 1 || !d.strokes.empty()) {
                std::fprintf(stderr, "  %s: menu_req %d keys %zu\n", in + 1, req, d.strokes.size());
                check(false, "menu key");
            }
        }
        d.timing = true;
        std::printf("special keys: %zu cases\n", cases.size() + 2 + resets.size() + brights.size() + 2);

        d.reset();
        for (int i = 0; i < 600; i++) d.send('1');
        check(d.t.overflow, "full FIFO not reported");
        d.wait(30000);
        check(d.pressed.size() >= 258 && d.pressed.size() <= 264, "full FIFO pointer corrupted");
        for (int k : d.pressed) check(k == 46, "full FIFO corrupted queued keys");
        size_t drained = d.pressed.size();
        d.wait(1000);
        check(d.pressed.size() == drained, "phantom keys after empty");
        d.send('2'); d.wait(120);
        check(d.pressed.size() == drained + 1 && d.pressed.back() == 54, "FIFO failed to recover");
        check(d.t.overflow, "overflow indication not sticky");
        d.reset();
        check(!d.t.overflow && !d.t.keys[0] && !d.t.keys[1] && !d.t.keys[2], "reset failed");
        std::puts("SERIAL PASS");
        return 0;
    } catch (const std::exception &e) {
        std::fprintf(stderr, "SERIAL FAIL: %s\n", e.what());
        return 1;
    }
}
