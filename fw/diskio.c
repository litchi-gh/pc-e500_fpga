// FatFs と microSD のつなぎ。ドライブは 1 つ（0 番）だけ。
#include "fatfs/ff.h"
#include "fatfs/diskio.h"
#include "sd.h"

static DSTATUS stat = STA_NOINIT;

DSTATUS disk_status(BYTE pdrv) { return pdrv ? STA_NOINIT : stat; }

DSTATUS disk_initialize(BYTE pdrv) {
    if (pdrv) return STA_NOINIT;
    stat = sd_init() ? 0 : STA_NOINIT;
    return stat;
}

DRESULT disk_read(BYTE pdrv, BYTE *buff, LBA_t sector, UINT count) {
    if (pdrv || (stat & STA_NOINIT)) return RES_NOTRDY;
    for (; count; count--, sector++, buff += 512)
        if (!sd_read(sector, buff)) return RES_ERROR;
    return RES_OK;
}

DRESULT disk_write(BYTE pdrv, const BYTE *buff, LBA_t sector, UINT count) {
    if (pdrv || (stat & STA_NOINIT)) return RES_NOTRDY;
    for (; count; count--, sector++, buff += 512)
        if (!sd_write(sector, buff)) return RES_ERROR;
    return RES_OK;
}

DRESULT disk_ioctl(BYTE pdrv, BYTE cmd, void *buff) {
    (void)buff;
    if (pdrv || (stat & STA_NOINIT)) return RES_NOTRDY;
    if (cmd == CTRL_SYNC) return sd_sync() ? RES_OK : RES_ERROR;
    return RES_PARERR;
}
