// Compare actual HID output against deliberately sequenced PC-E500 keys.
// Each DUT tick is 1ms (hid_test_top uses 1kHz). A real ROM checks that
// automatically generated SHIFT produces symbols, not the underlying letters.
#include "Vhid_test_top.h"
#include "verilated.h"
#include <array>
#include <cstdio>
#include <vector>
typedef unsigned char BYTE;
struct Machine;
extern "C" Machine *e500_create(const BYTE *, int);
extern "C" void e500_destroy(Machine *);
extern "C" void e500_reset(Machine *, int);
extern "C" int e500_run(Machine *, int);
extern "C" void e500_key(Machine *, int, int, int);
extern "C" void e500_pixels(Machine *, BYTE *);
static void wait(Machine *m, int ms) { e500_run(m, 1024 * ms); }
static void key(Machine *m, int k, int down) { e500_key(m,k/8,k%8,down); }
static void tap(Machine *m, int k) { key(m,k,1); wait(m,60); key(m,k,0); wait(m,1040); }
static Machine *boot(const std::vector<BYTE> &rom) {
    auto *m=e500_create(rom.data(),rom.size()); e500_reset(m,1); wait(m,400);
    tap(m,86); tap(m,4); tap(m,4); return m;
}
int main(int argc, char **argv) {
    Verilated::commandArgs(argc,argv);
    if(argc!=2) return 1;
    FILE *f=std::fopen(argv[1],"rb"); if(!f) return 1;
    std::vector<BYTE> rom; for(int c;(c=std::fgetc(f))!=EOF;)rom.push_back(c); std::fclose(f);
    if(rom.size()%1024==16)rom.erase(rom.begin(),rom.begin()+16);
    struct Case { const char *name; bool jp; uint8_t usage, mod; int code; bool shift; };
    const Case cases[] = {
        {"JP double quote",1,0x1f,2,8,1}, {"JP at",1,0x2f,0,80,1},
        {"JP colon",1,0x34,0,37,1}, {"JP open parenthesis",1,0x25,2,75,0},
        {"JP close parenthesis",1,0x26,2,72,0}, {"JP equal",1,0x2d,2,79,0},
        {"JP plus",1,0x33,2,71,0}, {"JP asterisk",1,0x34,2,69,0},
        {"JP underscore",1,0x87,2,34,1}, {"JP yen/backslash",1,0x89,0,19,1},
        {"US double quote",0,0x34,2,8,1}, {"US at",0,0x1f,2,80,1},
        {"US open parenthesis",0,0x26,2,75,0}, {"US close parenthesis",0,0x27,2,72,0}
    };
    int bad=0;
    for(const auto &c:cases) {
        auto *actual=boot(rom), *expected=boot(rom);
        Vhid_test_top d; d.rst_n=0; d.keyboard_jp=c.jp; d.typ=1; d.report=0;
        d.key_modifiers=d.key1=d.key2=d.key3=d.key4=d.kol=d.koh=0;
        d.clk=0;d.eval();d.clk=1;d.eval();d.rst_n=1;
        std::array<bool,96> prev{};
        auto tick=[&]() {
            d.clk=0;d.eval();d.clk=1;d.eval();
            for(int col=0;col<12;++col) {
                d.kol=col<8 ? 1<<col:0; d.koh=col>=8 ? 1<<(col-8):0; d.eval();
                for(int bit=0;bit<8;++bit) {
                    int k=col*8+bit; bool on=(d.ki>>bit)&1;
                    if(on!=prev[k]) { key(actual,k,on);prev[k]=on; }
                }
            }
            wait(actual,1);
        };
        auto report=[&](uint8_t u,uint8_t mod,int ms) {
            d.key1=u;d.key_modifiers=mod;d.report=1;tick();d.report=0;tick();
            for(int i=0;i<ms;++i)tick();
        };
        // Real keyboards report the modifier before the character, and often
        // release the character before releasing Shift. Include both reports.
        report(0,c.mod,20);report(c.usage,c.mod,80);
        report(0,c.mod,20);report(0,0,80); // 208ms including report cycles
        if(c.shift) { key(expected,6,1);wait(expected,40); }
        key(expected,c.code,1);wait(expected,60);key(expected,c.code,0);
        if(c.shift)key(expected,6,0);
        wait(expected,c.shift?108:148);
        BYTE a[7680],b[7680];e500_pixels(actual,a);e500_pixels(expected,b);
        int diff=0;for(int i=0;i<7680;++i)diff+=a[i]!=b[i];
        if(diff) { std::printf("FAIL: %s: %d different pixels\n",c.name,diff);++bad; }
        else std::printf("PASS: %s\n",c.name);
        e500_destroy(actual);e500_destroy(expected);
    }
    std::puts(bad?"HID ROM FAIL":"HID ROM PASS");return bad?1:0;
}
