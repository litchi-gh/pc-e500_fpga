#include "link.h"

#include "board_pins.h"
#include "hardware/gpio.h"
#include "hardware/uart.h"

#define LINK_BAUD 1000000

void link_init(void) {
    uart_init(LINK_UART, LINK_BAUD);
    uart_set_format(LINK_UART, 8, 1, UART_PARITY_NONE);
    uart_set_fifo_enabled(LINK_UART, true);
    gpio_set_function(PIN_LINK_TX, GPIO_FUNC_UART);
    gpio_set_function(PIN_LINK_RX, GPIO_FUNC_UART);
    gpio_pull_up(PIN_LINK_RX);          // FPGA がまだ起きていないときに L に寄らないように
}

void link_send(uint8_t type, uint8_t data) {
    uint8_t b[2] = {(uint8_t)(0x80 | (type << 1) | (data >> 7)), (uint8_t)(data & 0x7f)};
    uart_write_blocking(LINK_UART, b, 2);   // 1Mbps なので 20µs で終わる
}

static bool    have_head;
static uint8_t head;

bool link_poll(uint8_t *type, uint8_t *data) {
    while (uart_is_readable(LINK_UART)) {
        uint8_t c = (uint8_t)uart_getc(LINK_UART);
        if (c & 0x80) {                      // 1 バイト目
            have_head = true;
            head = c;
            continue;
        }
        if (!have_head) continue;            // 途中から聞き始めた
        have_head = false;
        *type = (head >> 1) & 0x3f;
        *data = (uint8_t)(((head & 1) << 7) | c);
        return true;
    }
    return false;
}
