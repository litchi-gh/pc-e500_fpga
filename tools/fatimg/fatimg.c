// FAT のディスクイメージを作る・読む道具（シミュレーション用）。
// 本機のファームウェアと同じ FatFs を、パソコン上のファイルに対して動かす。
//
//   fatimg mk  <img> <MB> fat12|fat16|fat32   空のイメージを作る（MBR なし）
//   fatimg put <img> <file> <名前>            ファイルを入れる（例: CE140F/TEST.BAS）
//   fatimg get <img> <名前> <file>            ファイルを取り出す
//   fatimg mkdir <img> <名前>
//   fatimg ls  <img> [<ディレクトリ>]
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "ff.h"
#include "diskio.h"

static FILE *img;
static unsigned long img_sectors;

DSTATUS disk_status(BYTE pdrv) { return (pdrv || !img) ? STA_NOINIT : 0; }
DSTATUS disk_initialize(BYTE pdrv) { return disk_status(pdrv); }
DRESULT disk_read(BYTE pdrv, BYTE *buff, LBA_t sector, UINT count) {
    if (fseek(img, (long)sector * 512, SEEK_SET) || fread(buff, 512, count, img) != count) return RES_ERROR;
    return RES_OK;
}
DRESULT disk_write(BYTE pdrv, const BYTE *buff, LBA_t sector, UINT count) {
    if (fseek(img, (long)sector * 512, SEEK_SET) || fwrite(buff, 512, count, img) != count) return RES_ERROR;
    return RES_OK;
}
DRESULT disk_ioctl(BYTE pdrv, BYTE cmd, void *buff) {
    switch (cmd) {
    case CTRL_SYNC: fflush(img); return RES_OK;
    case GET_SECTOR_COUNT: *(LBA_t *)buff = img_sectors; return RES_OK;
    case GET_SECTOR_SIZE: *(WORD *)buff = 512; return RES_OK;
    case GET_BLOCK_SIZE: *(DWORD *)buff = 1; return RES_OK;
    }
    return RES_PARERR;
}

static void die(const char *what, FRESULT r) { fprintf(stderr, "fatimg: %s (FRESULT %d)\n", what, r); exit(1); }

static FATFS fs;

static void open_img(const char *path, const char *mode) {
    img = fopen(path, mode);
    if (!img) { perror(path); exit(1); }
    fseek(img, 0, SEEK_END);
    img_sectors = (unsigned long)(ftell(img) / 512);
}

int main(int argc, char **argv) {
    if (argc < 3) {
        fprintf(stderr, "usage: fatimg mk|put|get|mkdir|ls <img> ...\n");
        return 1;
    }
    const char *op = argv[1], *path = argv[2];
    FRESULT r;

    if (!strcmp(op, "mk") && argc == 5) {
        unsigned long mb = strtoul(argv[3], 0, 10);
        img = fopen(path, "wb+");
        if (!img) { perror(path); return 1; }
        img_sectors = mb * 2048;
        fseek(img, (long)img_sectors * 512 - 1, SEEK_SET); fputc(0, img); fflush(img);
        BYTE fmt = !strcmp(argv[4], "fat32") ? FM_FAT32 : FM_FAT;
        MKFS_PARM opt = { (BYTE)(fmt | FM_SFD), 0, 0, 0, 0 };
        static BYTE work[4096];
        if ((r = f_mkfs("", &opt, work, sizeof work)) != FR_OK) die("mkfs", r);
        if ((r = f_mount(&fs, "", 1)) != FR_OK) die("mount", r);
        printf("%s: %lu MB, FAT type %d\n", path, mb, fs.fs_type);
        fclose(img);
        return 0;
    }

    open_img(path, "rb+");
    if ((r = f_mount(&fs, "", 1)) != FR_OK) die("mount", r);

    if (!strcmp(op, "put") && argc == 5) {
        FILE *in = fopen(argv[3], "rb");
        if (!in) { perror(argv[3]); return 1; }
        FIL f; UINT n; char b[4096]; size_t got;
        if ((r = f_open(&f, argv[4], FA_WRITE | FA_CREATE_ALWAYS)) != FR_OK) die(argv[4], r);
        while ((got = fread(b, 1, sizeof b, in)) > 0)
            if ((r = f_write(&f, b, (UINT)got, &n)) != FR_OK || n != got) die("write", r);
        f_close(&f); fclose(in);
    } else if (!strcmp(op, "get") && argc == 5) {
        FIL f; UINT n; char b[4096];
        if ((r = f_open(&f, argv[3], FA_READ)) != FR_OK) die(argv[3], r);
        FILE *out = fopen(argv[4], "wb");
        if (!out) { perror(argv[4]); return 1; }
        while ((r = f_read(&f, b, sizeof b, &n)) == FR_OK && n) fwrite(b, 1, n, out);
        f_close(&f); fclose(out);
    } else if (!strcmp(op, "mkdir") && argc == 4) {
        if ((r = f_mkdir(argv[3])) != FR_OK && r != FR_EXIST) die(argv[3], r);
    } else if (!strcmp(op, "ls")) {
        DIR d; FILINFO fi;
        if ((r = f_opendir(&d, argc > 3 ? argv[3] : "")) != FR_OK) die("opendir", r);
        while (f_readdir(&d, &fi) == FR_OK && fi.fname[0])
            printf("%-12s %8lu%s%s\n", fi.fname, (unsigned long)fi.fsize,
                   (fi.fattrib & AM_DIR) ? " <DIR>" : "", (fi.fattrib & AM_RDO) ? " RO" : "");
        f_closedir(&d);
    } else {
        fprintf(stderr, "fatimg: 引数が違う\n");
        return 1;
    }
    f_unmount("");
    fclose(img);
    return 0;
}
