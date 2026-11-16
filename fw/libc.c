// FatFs が使う最小限の C ライブラリ関数とログ出力
#include <stddef.h>
#include <stdint.h>
#include "hw.h"

void *memset(void *d, int c, size_t n) {
    uint8_t *p = d;
    while (n--) *p++ = (uint8_t)c;
    return d;
}
void *memcpy(void *d, const void *s, size_t n) {
    uint8_t *p = d; const uint8_t *q = s;
    while (n--) *p++ = *q++;
    return d;
}
void *memmove(void *d, const void *s, size_t n) {
    uint8_t *p = d; const uint8_t *q = s;
    if (p < q) while (n--) *p++ = *q++;
    else { p += n; q += n; while (n--) *--p = *--q; }
    return d;
}
int memcmp(const void *a, const void *b, size_t n) {
    const uint8_t *p = a, *q = b;
    for (; n; n--, p++, q++) if (*p != *q) return *p - *q;
    return 0;
}
char *strchr(const char *s, int c) {
    for (;; s++) { if (*s == (char)c) return (char *)s; if (!*s) return 0; }
}
size_t strlen(const char *s) { size_t n = 0; while (s[n]) n++; return n; }

static void putc_(char c) {
    while (UART_TX & 0x80000000u) ;
    UART_TX = (uint8_t)c;
}
void log_puts(const char *s) {
    for (; *s; s++) { if (*s == '\n') putc_('\r'); putc_(*s); }
}
void log_hex(uint32_t v, int digits) {
    while (digits--) putc_("0123456789ABCDEF"[(v >> (digits * 4)) & 15]);
}
void log_dec(uint32_t v) {
    char b[11]; int i = 10; b[i] = 0;
    do { b[--i] = (char)('0' + v % 10); v /= 10; } while (v);
    log_puts(b + i);
}
char *strcpy(char *d, const char *s) { char *r = d; while ((*d++ = *s++)) ; return r; }
char *strcat(char *d, const char *s) { strcpy(d + strlen(d), s); return d; }
