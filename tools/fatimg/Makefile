# FAT イメージの道具（WSL で make）。本機と同じ fw/fatfs を使う。
OUT ?= /tmp/pce500-fatimg
FF  := ../../fw/fatfs

$(OUT)/fatimg: fatimg.c $(FF)/ff.c $(FF)/ffconf.h
	@mkdir -p $(OUT)
	$(CC) -O2 -DFATFS_HOST -I$(FF) fatimg.c $(FF)/ff.c -o $@

clean:
	rm -rf $(OUT)
