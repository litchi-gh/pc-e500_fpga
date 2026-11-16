// PC-E500 on Tang Nano 20K の RP2040 側。docs/SERIAL.md
//
// RP2040-Zero の USB-C 1 つを、挿された相手で使い分ける（同時には使わない）:
//   PC を挿した          → デバイス（USB シリアル = ポケコンの COM:）
//   USB キーボードを挿した → ホスト（キーの報告を FPGA へ）
//   どちらも ──UART 1Mbps── FPGA（rp_link.v）
//
// 見分け方: 起動したらまずデバイスとして D+ を引き上げて待つ。PC ならすぐバスリセットが来る。
// 1.5 秒来なければホストに切り替えて待つ。キーボードなら自分で線を引き上げているので見つかる。
// 3 秒見つからなければまたデバイスで試す。相手が抜けたら最初から。
// 役割の切り替えは、ウォッチドッグで再起動して行う（USB の止め直しより確実）。
// 次にどちらで始めるかは、再起動しても消えないウォッチドッグのスクラッチに書いておく。
//
// COM: の速さ・パリティなどはポケコン側（OPEN "COM:..."）が決め、FPGA がその速さで受け渡す。
// PC 側の USB シリアルの設定（ボーレートなど）は何でもよい。
//
// 基板の RGB LED（GP16）で様子を出す。緑と赤が入れ替わっている基板があるので、青・白・黄だけを使う。
//   青の点滅 = PC を待っている        青 = PC とつながった
//   白の点滅 = 機器を待っている       白 = 機器はつながったが、キーボードが見つからない
//   黄       = キーボード（キーの報告を受けるたびに一瞬消える）
#include <stdbool.h>
#include <stdint.h>
#include <string.h>

#include "board_pins.h"
#include "hardware/pio.h"
#include "hardware/watchdog.h"
#include "link.h"
#include "pico/stdlib.h"
#include "tusb.h"
#include "ws2812.pio.h"

// ---- 様子を出す LED ----------------------------------------------------------------
static void led_init(void) {
    uint offset = pio_add_program(pio0, &ws2812_program);
    ws2812_program_init(pio0, 0, offset, PIN_STATUS_LED, 800000);
}
static void led_set(uint8_t r, uint8_t g, uint8_t b) {
    pio_sm_put_blocking(pio0, 0, ((uint32_t)g << 24) | ((uint32_t)r << 16) | ((uint32_t)b << 8));
}

// ---- 役割 -------------------------------------------------------------------------
enum { ROLE_DEVICE = 0, ROLE_HOST = 1 };
#define ROLE_MAGIC       0x50453530u   // "PE50"
#define T_PROBE_DEV_MS   1500          // デバイスで PC を待つ時間
#define T_PROBE_HOST_MS  3000          // ホストで機器を待つ時間
#define T_GONE_MS        3000          // PC が離れた（中断・抜去）とみなすまで

static int  role;
static void reboot_as(int next) {
    watchdog_hw->scratch[0] = ROLE_MAGIC;
    watchdog_hw->scratch[1] = (uint32_t)next;
    watchdog_reboot(0, 0, 1);
    for (;;) tight_loop_contents();
}
static int role_at_boot(void) {
    int r = (watchdog_hw->scratch[0] == ROLE_MAGIC && watchdog_hw->scratch[1] == ROLE_HOST)
                ? ROLE_HOST : ROLE_DEVICE;
    watchdog_hw->scratch[0] = 0;     // 電源の入れ直しや BOOT ボタンのあとはデバイスから
    return r;
}

// ---- FPGA から聞いた状態 ---------------------------------------------------------
static bool    fpga_ready;          // COM: へ送ってよい（FPGA の受信の溜めに余裕がある）
static uint8_t fpga_ucr;            // UART の設定。bit6-4 = 0 なら閉じている
static uint8_t fpga_lines;          // RS / RR / ER（いまは使わない）

static bool com_open(void) { return (fpga_ucr & 0x70) != 0; }
static bool pc_ready(void) { return role == ROLE_DEVICE && tud_cdc_connected(); }

static void from_fpga(void) {
    uint8_t type, d;
    bool wrote = false;
    while (link_poll(&type, &d)) {
        switch (type) {
        case LINK_FROM_COM_DATA:
            // 止めてもらっているので、ここに来るときは PC が開いていて空きがある
            if (pc_ready()) { tud_cdc_write_char((char)d); wrote = true; }
            break;
        case LINK_FROM_UCR:   fpga_ucr = d; break;
        case LINK_FROM_LINES: fpga_lines = d; break;
        case LINK_FROM_READY: fpga_ready = d & 1; break;
        default: break;
        }
    }
    if (wrote) tud_cdc_write_flush();
}

// ポケコンからの送り出しを止めるか。PC が開いていない（キーボードを挿しているときも）、
// または USB の送り溜めが残り少ない
static bool hold_cur = true;
static void update_hold(bool periodic) {
    bool hold = !pc_ready() || tud_cdc_write_available() < 16;
    if (hold != hold_cur || periodic) {
        hold_cur = hold;
        link_send(LINK_TO_HOLD, hold ? 1 : 0);
    }
}

// PC から来たバイトを COM: へ。ポケコンが開いていて、FPGA が受け取れるときだけ。
// 開く前に PC が送ったものは USB の受け溜めに残り、LOAD "COM:" で開いたときに流れる。
// FPGA の受け取り可の知らせは少し遅れて届くので、1 バイトごとに 200µs あける
// （9600bps でもポケコンが 1 バイト受けるのに約 1ms かかるので、溜めは溢れない）。
static absolute_time_t next_com_byte;
static void to_fpga(void) {
    if (!pc_ready() || !com_open() || !fpga_ready || !tud_cdc_available()) return;
    if (!time_reached(next_com_byte)) return;
    link_send(LINK_TO_COM_DATA, (uint8_t)tud_cdc_read_char());
    next_com_byte = make_timeout_time_us(200);
}

// ---- USB キーボード（ホスト）------------------------------------------------------
// ブート形式（8 バイト: 修飾キー、予約、キー 6 個）をそのまま FPGA へ送る
static uint8_t  last_report[8];
static int      mounted;            // つながっている機器の数（ハブも数える）
static int      keyboards;          // キーボードとして受けているインターフェースの数
static uint32_t last_key_ms;        // 最後にキーの報告を受けた時刻（LED を一瞬消す）
static void send_report(const uint8_t *r) {
    for (int i = 0; i < 8; i++) link_send((uint8_t)(LINK_TO_KB0 + i), r[i]);
    memcpy(last_report, r, 8);
}

void tuh_mount_cb(uint8_t dev)  { (void)dev; mounted++; }
void tuh_umount_cb(uint8_t dev) { (void)dev; if (mounted) mounted--; }

// キーボードとして受けるインターフェース。ブートキーボードを名乗るものはブート形式で受ける。
// 名乗らないもの（NKRO のキーボードなど）は、レポート記述子にキーボードがあれば受けてみる。
// その報告は、報告 ID を除くとブート形式と同じ並びのことが多い（ビットマップ形式のものは読めない）
#define MAX_DEV 8
static struct { bool kb; uint8_t report_id; } itf[MAX_DEV][CFG_TUH_HID];

void tuh_hid_mount_cb(uint8_t dev, uint8_t idx, const uint8_t *desc, uint16_t len) {
    if (dev >= MAX_DEV || idx >= CFG_TUH_HID) return;
    uint8_t proto = tuh_hid_interface_protocol(dev, idx);
    bool    kb = proto == HID_ITF_PROTOCOL_KEYBOARD;
    uint8_t rid = 0;
    if (!kb && proto == HID_ITF_PROTOCOL_NONE) {
        tuh_hid_report_info_t info[4];
        uint8_t n = tuh_hid_parse_report_descriptor(info, 4, desc, len);
        for (uint8_t i = 0; i < n; i++)
            if (info[i].usage_page == HID_USAGE_PAGE_DESKTOP && info[i].usage == HID_USAGE_DESKTOP_KEYBOARD) {
                kb = true;
                rid = info[i].report_id;
                break;
            }
    }
    itf[dev][idx].kb = kb;
    itf[dev][idx].report_id = rid;
    if (kb) {
        keyboards++;
        tuh_hid_receive_report(dev, idx);
    }
}

void tuh_hid_umount_cb(uint8_t dev, uint8_t idx) {
    if (dev < MAX_DEV && idx < CFG_TUH_HID && itf[dev][idx].kb) {
        itf[dev][idx].kb = false;
        if (keyboards) keyboards--;
    }
    // 押したまま抜かれたときに押しっぱなしにならないように
    static const uint8_t none[8] = {0};
    if (memcmp(last_report, none, 8) != 0) send_report(none);
}

void tuh_hid_report_received_cb(uint8_t dev, uint8_t idx, const uint8_t *report, uint16_t len) {
    if (dev < MAX_DEV && idx < CFG_TUH_HID && itf[dev][idx].kb) {
        uint8_t rid = itf[dev][idx].report_id;
        if (rid && len && report[0] == rid) { report++; len--; }
        else if (rid) len = 0;              // ほかの報告（音量キーなど）は捨てる
        if (len >= 8) {
            last_key_ms = to_ms_since_boot(get_absolute_time());
            if (memcmp(report, last_report, 8) != 0) send_report(report);
        }
    }
    tuh_hid_receive_report(dev, idx);
}

// LED の色を決める（50ms ごと）
static void show_status(uint32_t now, bool found) {
    const uint8_t L = 0x18;               // 明るさ
    bool blink = (now / 500) & 1;
    if (role == ROLE_DEVICE) {
        if (found) led_set(0, 0, L);
        else       led_set(0, 0, blink ? L : 0);
    } else if (keyboards) {
        if (now - last_key_ms < 60) led_set(0, 0, 0);
        else                        led_set(L, L, 0);
    } else if (mounted) {
        led_set(L, L, L);
    } else {
        led_set(blink ? L / 2 : 0, blink ? L / 2 : 0, blink ? L / 2 : 0);
    }
}

int main(void) {
    link_init();
    led_init();
    role = role_at_boot();
    // 再起動の前に押していたキーが残らないように
    static const uint8_t none[8] = {0};
    send_report(none);

    if (role == ROLE_DEVICE) tud_init(0);
    else                     tuh_init(0);

    uint32_t start = to_ms_since_boot(get_absolute_time());
    uint32_t last_ok = start;            // 相手がちゃんといた最後の時刻
    bool     found = false;              // この役割で相手を見つけた
    absolute_time_t next_tick = make_timeout_time_ms(50);
    for (;;) {
        uint32_t now = to_ms_since_boot(get_absolute_time());
        if (role == ROLE_DEVICE) {
            tud_task();
            if (tud_connected() && !tud_suspended()) { found = true; last_ok = now; }
            if (!found && now - start > T_PROBE_DEV_MS) reboot_as(ROLE_HOST);   // PC ではない
            if (found && now - last_ok > T_GONE_MS)     reboot_as(ROLE_DEVICE); // PC が離れた
        } else {
            tuh_task();
            if (mounted) { found = true; last_ok = now; }
            if (!found && now - start > T_PROBE_HOST_MS) reboot_as(ROLE_DEVICE); // 何もない
            if (found && !mounted)                       reboot_as(ROLE_DEVICE); // 抜かれた
        }
        from_fpga();
        to_fpga();
        bool periodic = time_reached(next_tick);
        if (periodic) {
            // 50ms ごとに言い直す（FPGA があとから起きても分かるように）
            next_tick = make_timeout_time_ms(50);
            link_send(LINK_TO_LINES, 0x03);      // CS = CD = 1（相手はいつでも受けられる）
            show_status(now, found);
        }
        update_hold(periodic);
    }
}
