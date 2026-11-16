# 周辺用 RISC-V のファームウェア（WSL で make）
#   出力: fw_ram_b0.hex 〜 fw_ram_b3.hex（RAM 32KB の初期値。1 バイト幅ずつ 4 つ）
#   これはリポジトリに入れておく（Windows 側の合成だけなら WSL は要らない）。
CROSS  ?= riscv64-unknown-elf-
CC     := $(CROSS)gcc
OBJCOPY:= $(CROSS)objcopy
SIZE   := $(CROSS)size
OUT    ?= /tmp/pce500-fw

ARCH   := -march=rv32ic -mabi=ilp32
CFLAGS := $(ARCH) -Os -ffreestanding -fno-builtin -ffunction-sections -fdata-sections \
          -Wall -Wextra -Wno-unused-parameter -I. -Ifatfs -Iinclude
LDFLAGS:= $(ARCH) -nostdlib -nostartfiles -T link.ld -Wl,--gc-sections -Wl,-Map=$(OUT)/fw.map -Wl,--no-warn-rwx-segments
SRC    := start.S main.c ce140f.c ramsave.c menu.c sd.c diskio.c libc.c fatfs/ff.c

.PHONY: all clean size
all: fw_ram_b0.hex

$(OUT)/fw.elf: $(SRC) hw.h sd.h ce140f.h ramsave.h menu.h link.ld fatfs/ffconf.h
	@mkdir -p $(OUT)
	$(CC) $(CFLAGS) $(LDFLAGS) $(SRC) -lgcc -o $@
	$(SIZE) $@

$(OUT)/fw.bin: $(OUT)/fw.elf
	$(OBJCOPY) -O binary $< $@

fw_ram_b0.hex: $(OUT)/fw.bin bin2hex.py
	python3 bin2hex.py $< 32768 fw_ram

size: $(OUT)/fw.elf
	$(SIZE) -A $<

clean:
	rm -rf $(OUT)
