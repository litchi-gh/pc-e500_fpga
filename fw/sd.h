#pragma once
#include <stdint.h>

int sd_init(void);                                // 1: 成功
int sd_read(uint32_t lba, uint8_t *buf);          // 512 バイト
int sd_write(uint32_t lba, const uint8_t *buf);
int sd_sync(void);
