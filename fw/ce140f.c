// SPDX-License-Identifier: GPL-2.0-or-later
//
// CE-140F（ポケコン用ディスクドライブ）を演じる。
//
// 移植元: ffxx68/Sharp_ce140f_emul の v1.8（main.cpp と commands.cpp）
//   Reverse engineering by contact@pockemul.com
//   v1.0 1/6/2022 - adaptation to MBed NUCLEO L053R8
//   v1.1 21/11/2022 - adaptation to MBed NUCLEO L432KC
// 最新版ではなく v1.8 を使う（利用者の指定。最新版には不具合があった）。
//
// v1.8 は割込みとタイマで動いていたが、ここでは 1 本の流れで線を見張る
// （ポーリング）。待ち時間とハンドシェイクの順序は v1.8 と同じにしてある。
//
// v1.8 から変えたところ
//   - LOAD / INPUT# の応答を溜めずに、ファイルから読みながら送る。
//     v1.8 は送信バッファを 40KB 持っていたが、ここの RAM は全部で 16KB しかない。
//     送る中身と順序は同じ
//   - ファイルは SD のルートではなく CE140F フォルダに置く（ROM ファイルと分ける）
//   - v1.8 が止まってしまう場面（ファイル一覧の範囲外、OPEN の番号・モードの不正）
//     では 0xFF（エラー）を返す
//   - 一覧からフォルダを除く
//   - C の char は ARM（v1.8 が動いていた）と同じく符号なしとして扱う
//   - 受信の始まりで BUSY の立ち上がりを取りこぼさない（v1.8 は 1ms 待ってから
//     割込みをつなぐので、その間に PC が送り始めると取りこぼしていた）
//   - ASCII の LOAD で、ファイル中の 0x1A をファイルの終わりとして扱う（パソコンや
//     実物のフロッピーから持ってきたテキストは末尾に 0x1A が付いていることがある）
//   - ASCII の LOAD の見張りは、1 行を送り終えてから数え始め、3 秒から 10 秒に延ばす
//   - ASCII の LOAD で、ファイルの終わりを 0xFF の 1 バイトとして送らない（最後の行に 0xFF が入っていた）
//   - LOAD（0E）でファイルを開けないとき、1 バイトの FF ではなく 6 バイトの応答を返す
//     （ROM は 6 バイト読むので、1 バイトだと固まって BUSY のままになる）。ログにファイル名を出す
//
// 線の対応（参照エミュレータ machine.cpp / ce140f.cpp と同じ）
//   PC → CE-140F   BUSY = EOL bit6、X_OUT = ブザーの XOUT、
//                  SEL1 / SEL2 / D_OUT / D_IN = EOH bit0 / 1 / 2 / 3
//   CE-140F → PC   ACK = EIL bit7、SEL1 / SEL2 / D_OUT / D_IN = EIH bit4 / 5 / 6 / 7
#include <stdint.h>
#include <string.h>
#include "hw.h"
#include "ce140f.h"
#include "ramsave.h"
#include "menu.h"
#include "fatfs/ff.h"

#define EPORT IO(0x1c)

// v1.8 の待ち時間（µs）
#define NIBBLE_DELAY_1        1000
#define NIBBLE_DELAY_2        1000
#define NIBBLE_ACK_DELAY       100
#define BIT_DELAY_1           1000
#define BIT_DELAY_2           2000
#define ACK_DELAY            20000
#define ACK_TIMEOUT_US     1000000   // ACK を上げたまま 1 秒たったら下げる
#define DATA_WAIT             9000
#define IN_DATAREADY_TIMEOUT 50000
#define OUT_NIBBLE_DELAY       500
#define LOAD_WD_TIMEOUT_US 10000000  // ASCII LOAD の途中で止まったらファイルを閉じる（v1.8 は 3 秒。こちらの CPU は遅いので延ばした）

#define IN_BUF_SIZE 2000
#define MAX_N_FILES 6
#define HOME "CE140F/"

// ---- 線 --------------------------------------------------------------------
static uint8_t out_ack, out_lines;

static inline uint32_t ep(void) { return EPORT; }
static inline int in_BUSY(void)  { return (ep() >> 6) & 1; }
static inline int in_D_OUT(void) { return (ep() >> 10) & 1; }
static inline int in_X_OUT(void) { return (ep() >> 16) & 1; }
static inline uint8_t in_nibble(void) { return (ep() >> 8) & 15; }
static void drive(void) { EPORT = ((uint32_t)out_lines << 4) | out_ack; }

// ---- 時間 --------------------------------------------------------------------
#define US (CLK_HZ / 1000000u)
static uint32_t ack_since;      // ACK を上げた時刻
static uint32_t load_wd_at;     // ASCII LOAD の見張り（0 で止まっている）
static void load_watchdog(void);

// 待っている間も、ACK とファイルの見張りは続ける（v1.8 ではタイマ割込みだった）
static void service(void) {
    if (out_ack && now() - ack_since >= ACK_TIMEOUT_US * US) { out_ack = 0; drive(); }
    if (load_wd_at && now() - load_wd_at >= LOAD_WD_TIMEOUT_US * US) { load_wd_at = 0; load_watchdog(); }
}
static void wait_us(uint32_t us) {
    uint32_t t0 = now(), n = us * US;
    while (now() - t0 < n) service();
}
static void ResetACK(void) { out_ack = 0; drive(); }
static void SetACK(void)   { out_ack = 1; ack_since = now(); drive(); }

// ---- ログ --------------------------------------------------------------------
#define ERR_PRINTOUT(s) log_puts("CE140F ERR " s)

// ---- 送受信バッファ（commands.cpp）-------------------------------------------
static uint8_t  inDataBuf[IN_BUF_SIZE];
static uint16_t inBufPosition;
static uint8_t  skipDeviceCode;
static uint8_t  out_checksum;
static uint32_t out_count;      // この応答で送ったバイト数
static int      out_failed;     // 送信が途中で失敗した

// ---- 送信（main.cpp の SendOutputData を 1 バイトずつに）-------------------
static int wait_busy(int level) {
    uint32_t t0 = now();
    while (in_BUSY() != level) {
        service();
        if (now() - t0 >= 5000000u * US) return 0;   // 5 秒
    }
    return 1;
}
static void send_nibble(uint8_t t) {
    wait_us(OUT_NIBBLE_DELAY);
    if (!wait_busy(0)) { ERR_PRINTOUT("Send error 1\n"); ResetACK(); out_failed = 1; return; }
    out_lines = t & 15; drive();
    wait_us(OUT_NIBBLE_DELAY);
    SetACK();
    if (!wait_busy(1)) { ERR_PRINTOUT("Send error 1\n"); ResetACK(); out_failed = 1; return; }
    ResetACK();
}
static void outDataAppend(uint8_t b) {
    out_count++;
    if (out_failed) return;
    send_nibble(b & 15);
    if (!out_failed) send_nibble(b >> 4);
}
// 送り終わり。データ線を 0 に戻し、PC が BUSY を下げるのを見届ける
// （次の受信で、すでに上がっている BUSY を新しい立ち上がりとして扱えるように）。
static void out_end(void) {
    out_lines = 0; drive();
    if (!out_failed) wait_busy(0);
}
static uint8_t CheckSum(uint8_t b) { out_checksum = (uint8_t)(out_checksum + b); return b; }
static void sendString(const char *s) { while (*s) outDataAppend(CheckSum((uint8_t)*s++)); }

// ---- ファイル（commands.cpp）------------------------------------------------
typedef struct { uint8_t mode; uint8_t open; FIL fp; uint16_t pos; } finfo_t;
static finfo_t open_files[MAX_N_FILES];
static FIL     fp;              // LOAD / SAVE 用（v1.8 の大域 fp）
static int     fp_open;
static int     load_done;      // ASCII LOAD でファイルの終わりまで送った（もう一度の要求は正常）
static int     fileCount;
static char    FileName[24];    // "CE140F/NAME.EXT" または一覧用 "X:NAME    .EXT "
static int     file_size, file_pos;
static uint8_t cur_fn;

#define EOF (-1)
static int f_getc(FIL *f) {
    uint8_t c; UINT n;
    if (f_read(f, &c, 1, &n) != FR_OK || n != 1) return EOF;
    return c;
}
static void f_putc_(FIL *f, uint8_t c) { UINT n; f_write(f, &c, 1, &n); }
static void fp_close(void) { if (fp_open) { f_close(&fp); fp_open = 0; } }

static int file_exists(const char *name) { FILINFO fi; return f_stat(name, &fi) == FR_OK; }

// in-place whitespace removal
static void trim(char *s) {
    char *d = s;
    do { while (*d == ' ') ++d; } while ((*s++ = *d++));
}

static void getFileName(void) {
    char tmp[16];
    memcpy(tmp, inDataBuf + 3, 12);
    tmp[12] = 0;
    trim(tmp);
    strcpy(FileName, HOME);
    strcat(FileName, tmp);
}

static void load_watchdog(void) {
    log_puts("CE140F loadWatchdog\n");
    fp_close();
}

// "X:%-8s%4s "
static void format_list_name(const char *name) {
    const char *p = strchr(name, '.');
    char *d = FileName;
    *d++ = 'X'; *d++ = ':';
    int n = 0;
    for (const char *s = name; s < p; s++, n++) *d++ = *s;
    for (; n < 8; n++) *d++ = ' ';
    int el = (int)strlen(p);
    for (; el < 4; el++) *d++ = ' ';
    strcpy(d, p);
    strcat(d, " ");
}

static int list_entry(DIR *dir, FILINFO *fi) {
    while (f_readdir(dir, fi) == FR_OK && fi->fname[0]) {
        if (fi->fattrib & AM_DIR) continue;
        return 1;
    }
    return 0;
}

static void process_FILES_LIST(uint8_t cmd) {
    DIR dir; FILINFO fi;
    int n_files = -1, found = 0;
    outDataAppend(0x00);
    out_checksum = 0;
    if (cmd == 0) fileCount++; else fileCount--;
    if (f_opendir(&dir, "CE140F") == FR_OK) {
        while (n_files < 0xff && list_entry(&dir, &fi)) {
            if (strchr(fi.fname, '.')) n_files++;
            if (n_files == fileCount) { found = 1; break; }
        }
        f_closedir(&dir);
    }
    if (found && strchr(fi.fname, '.')) {
        format_list_name(fi.fname);
        sendString(FileName);
    } else {
        outDataAppend(0xff);           // v1.8 はここで止まっていた
        ERR_PRINTOUT("FILES_LIST out of range\n");
    }
    outDataAppend(out_checksum);
}

static void process_FILES(void) {
    DIR dir; FILINFO fi;
    int n_files = 0;
    outDataAppend(CheckSum(0x00));
    if (f_opendir(&dir, "CE140F") == FR_OK) {
        while (n_files < 0xff && list_entry(&dir, &fi))
            if (strchr(fi.fname, '.')) n_files++;
        f_closedir(&dir);
        fileCount = -1;
        outDataAppend(CheckSum((uint8_t)n_files));
    } else {
        ERR_PRINTOUT("Could not open SD home directory!\n");
        outDataAppend(0x00);
    }
    outDataAppend(out_checksum);
}

// LOAD（0E）が失敗したときの応答。状態 FF のあとに 00 を 5 つ（空白の代わり・大きさ 3 バイト・
// チェックサム）。チェックサムが合わないと ROM は固まる
static void load_error(void) {
    outDataAppend(0xff);
    for (int i = 0; i < 5; i++) outDataAppend(0x00);
}

static void process_LOAD(uint8_t cmd) {
    int c = 0;
    out_checksum = 0;
    switch (cmd) {
    case 0x0E: {                       // ファイルを開いて大きさを返す
        getFileName();
        fp_close();
        load_done = 0;
        // 開けないときは、成功のときと同じ 6 バイト（状態 FF・00・大きさ 0・チェックサム 0）を返す。
        // ROM は 0E の応答を必ず 6 バイト読むので、v1.8 の 1 バイト（FF）だけだと残りを待って
        // 固まる（参照エミュレータでも同じ。6 バイトなら I/O error を出してプロンプトに戻る）
        if (f_open(&fp, FileName, FA_READ) != FR_OK) {
            log_puts("CE140F ERR fopen error "); log_puts(FileName); log_puts("\n");
            load_error();
            break;
        }
        fp_open = 1;
        file_size = (int)f_size(&fp);
        if (file_size <= 0) { ERR_PRINTOUT("getFileSize error\n"); fp_close(); load_error(); break; }
        file_pos = 0;
        outDataAppend(0x00);
        sendString(" ");
        outDataAppend(CheckSum(file_size & 0xff));
        outDataAppend(CheckSum((file_size >> 8) & 0xff));
        outDataAppend(CheckSum((file_size >> 16) & 0xff));
        outDataAppend(out_checksum);
        break;
    }
    case 0x17: {                       // ヘッダを 1 バイトずつ
        c = fp_open ? f_getc(&fp) : EOF;
        file_pos++;
        if (c != EOF) {
            outDataAppend(0x00);
            outDataAppend(CheckSum((uint8_t)c));
            outDataAppend(out_checksum);
        } else {
            ERR_PRINTOUT("fgetc EOF\n");
            outDataAppend(0xff);
            fp_close();
        }
        break;
    }
    case 0x12: {                       // ASCII を 1 行
        outDataAppend(0x00);
        if (!fp_open) {
            // ROM は終わり（0x1A）を受け取ったあと、もう一度だけ行を求めてくる（参照でも同じ）。
            // そのときは正常なのでエラーにしない。見張りが閉じたときだけエラーを出す
            if (!load_done) ERR_PRINTOUT("File is not open. Watchdog triggered?\n");
            outDataAppend(CheckSum(0x1A));
            outDataAppend(out_checksum);
            outDataAppend(0x00);
            break;
        }
        load_wd_at = 0;                // 送っている間は見張らない（読みながら送るため）
        do {
            c = f_getc(&fp);
            // ファイル中の 0x1A（昔のテキストの終端の印）はファイルの終わりとして扱う。
            // そのまま送ると ROM はそこで受け取りを打ち切り、残りが宙に浮いて
            // I/O エラーになる（参照エミュレータでも同じ）。v1.8 で SAVE したファイルには入らない
            if (c == 0x1A) c = EOF;
            file_pos++;
            // ファイルの終わり（C の EOF = -1）を 0xFF の 1 バイトとして送らない。
            // v1.8 はそのまま送っていて、最後の行の末尾に 0xFF が入ってしまう
            // （シミュレーションで内蔵 RAM を参照と比べて確かめた）
            if (c == EOF) break;
            outDataAppend(CheckSum((uint8_t)c));
        } while (c != 0x0d);
        if (c != 0x0d && c == EOF) {
            outDataAppend(CheckSum(0x1A));
            fp_close();
            load_done = 1;
        }
        outDataAppend(out_checksum);
        outDataAppend(0x00);
        if (fp_open) load_wd_at = now();   // 次の 1 行の要求が 3 秒来なければ閉じる
        break;
    }
    case 0x0F: {                       // バイナリをまとめて（256 バイトごとにチェックサム）
        outDataAppend(0x00);
        int data_start = file_pos;
        do {
            c = fp_open ? f_getc(&fp) : EOF;
            file_pos++;
            outDataAppend(CheckSum((uint8_t)c));
            if (((file_pos - data_start) % 0x100) == 0) {
                outDataAppend(out_checksum);
                out_checksum = 0;
            }
        } while (c != EOF && file_pos < file_size);
        outDataAppend(out_checksum);
        outDataAppend(0x00);
        if (c == EOF && file_pos != file_size) { ERR_PRINTOUT("fgetc error during LOAD\n"); fp_close(); }
        if (file_pos == file_size) fp_close();
        break;
    }
    default:
        ERR_PRINTOUT("unknown LOAD sub-command\n");
        fp_close();
        break;
    }
}

static int openWriteFile(void) {
    if (file_exists(FileName)) f_unlink(FileName);
    fp_close();
    if (f_open(&fp, FileName, FA_WRITE | FA_CREATE_ALWAYS) != FR_OK) return 0;
    fp_open = 1;
    return 1;
}

static void process_SAVE(int cmd) {
    out_checksum = 0;
    switch (cmd) {
    case 0x10:                         // ファイル名（作る・置き換える）
        getFileName();
        if (!openWriteFile()) { ERR_PRINTOUT("openWriteFile error\n"); outDataAppend(0xff); break; }
        file_pos = 0;
        outDataAppend(0x00);
        break;
    case 0x11:                         // 大きさ（バイナリ）
        if (file_pos != 0) { ERR_PRINTOUT("unexpected 0x11\n"); fp_close(); outDataAppend(0xff); break; }
        file_size = (int)inDataBuf[2] + ((int)inDataBuf[3] << 8) + ((int)inDataBuf[4] << 16);
        outDataAppend(0x00);
        skipDeviceCode = 0xff;
        break;
    case 0x16:                         // ASCII
        outDataAppend(0x00);
        file_pos = 0;
        skipDeviceCode = 0xfe;
        break;
    case 0xff: {                       // バイナリのデータ
        int buf_pos = 0;
        skipDeviceCode = 0xff;
        if (!fp_open) { ERR_PRINTOUT("file not open\n"); outDataAppend(0xff); break; }
        UINT n;
        if (inBufPosition > 1) f_write(&fp, inDataBuf, inBufPosition - 1, &n);   // 最後はチェックサム
        buf_pos = inBufPosition - 1; file_pos += buf_pos;
        if (file_pos == file_size) { fp_close(); skipDeviceCode = 0x00; }
        outDataAppend(0x00);
        break;
    }
    case 0xfe:                         // ASCII を 1 行
        if (!fp_open) { ERR_PRINTOUT("file not open\n"); outDataAppend(0xff); break; }
        if (inDataBuf[0] == 0x1a) fp_close();
        else {
            UINT n;
            if (inBufPosition > 1) f_write(&fp, inDataBuf, inBufPosition - 1, &n);
            file_pos += inBufPosition - 1;
        }
        outDataAppend(0x00);
        break;
    default:
        ERR_PRINTOUT("unknown SAVE sub-command\n");
        fp_close();
        break;
    }
}

static void process_DSKF(void) {
    uint8_t dn = inDataBuf[1];
    uint32_t diskspace = 65535;
    if (dn != 2) {
        FATFS *fs; DWORD fre;
        if (f_getfree("", &fre, &fs) == FR_OK)
            diskspace = (uint32_t)(((uint64_t)fs->csize * fre * 512) >> 20);   // MB
    }
    outDataAppend(CheckSum(0x00));
    outDataAppend(CheckSum(diskspace & 0xff));
    outDataAppend(CheckSum((diskspace >> 8) & 0xff));
    outDataAppend(CheckSum((diskspace >> 16) & 0xff));
    outDataAppend(out_checksum);
}

static void close_slot(int i) {
    if (open_files[i].open) f_close(&open_files[i].fp);
    open_files[i].open = 0; open_files[i].mode = 0; open_files[i].pos = 0;
}

static void process_CLOSE(void) {
    uint8_t fn = inDataBuf[1];
    out_checksum = 0;
    if (fn == 0xff) {
        for (int i = 0; i < MAX_N_FILES; i++) close_slot(i);
    } else {
        fn = fn - 2;
        if (fn < MAX_N_FILES && open_files[fn].open) close_slot(fn);
        else ERR_PRINTOUT("file not open\n");
    }
    outDataAppend(CheckSum(0x00));
}

static void process_OPEN(void) {
    uint8_t mode = inDataBuf[15];      // 1: input, 2: output, 3: append
    uint8_t fn = inDataBuf[16] - 2;
    getFileName();
    if (fn >= MAX_N_FILES) { ERR_PRINTOUT("Invalid file #\n"); outDataAppend(0xff); return; }
    close_slot(fn);
    BYTE fa;
    switch (mode) {
    case 1: fa = FA_READ; break;
    case 2: fa = FA_WRITE | FA_CREATE_ALWAYS; break;
    case 3:
        if (!file_exists(FileName)) { ERR_PRINTOUT("append no file\n"); outDataAppend(0xff); return; }
        fa = FA_WRITE | FA_OPEN_APPEND;
        break;
    default:
        ERR_PRINTOUT("Invalid OPEN mode\n"); outDataAppend(0xff); return;
    }
    if (f_open(&open_files[fn].fp, FileName, fa) != FR_OK) {
        ERR_PRINTOUT("fopen error\n");
        outDataAppend(0xff);
    } else {
        open_files[fn].open = 1;
        open_files[fn].mode = mode;
        open_files[fn].pos = 0;
        outDataAppend(CheckSum(0x00));
    }
}

static void process_PRINT(int cmd) {
    switch (cmd) {
    case 0x15:
        cur_fn = inDataBuf[1] - 2;
        skipDeviceCode = 0xfd;
        outDataAppend(0x00);
        break;
    case 0xfd: {
        int buf_pos = 0;
        if (cur_fn < MAX_N_FILES && open_files[cur_fn].open) {
            FIL *f = &open_files[cur_fn].fp;
            while (buf_pos < inBufPosition - 2) {           // 0x00 とチェックサムを除く
                f_putc_(f, inDataBuf[buf_pos]);
                buf_pos++;
                open_files[cur_fn].pos++;
            }
            if (inBufPosition >= 3 && inDataBuf[inBufPosition - 3] != 0x0a) {
                f_putc_(f, 0x0d);
                f_putc_(f, 0x0a);
            }
        }
        outDataAppend(CheckSum(0x00));
        break;
    }
    default:
        ERR_PRINTOUT("openWriteFile error\n");
        outDataAppend(0xff);
    }
}

static void process_INPUT(int cmd) {
    cur_fn = inDataBuf[1] - 2;
    FIL *f = (cur_fn < MAX_N_FILES && open_files[cur_fn].open) ? &open_files[cur_fn].fp : 0;
    switch (cmd) {
    case 0x13:
    case 0x14: {
        outDataAppend(0x00);
        uint8_t c;                     // ARM の char（符号なし）
        char line[82];
        int len = 0;
        line[0] = 0;
        do {
            int v = f ? f_getc(f) : EOF;
            c = (uint8_t)v;
            if (c == 0xff) { ERR_PRINTOUT(">>fgetc 0xFF\n"); outDataAppend(0xff); break; }
            if (len < 81) { line[len++] = (char)c; line[len] = 0; }
            if (f) open_files[cur_fn].pos++;
        } while (c != 0x0a);
        sendString(line);
        outDataAppend(0x00);
        outDataAppend(out_checksum);
        outDataAppend(0x00);
        break;
    }
    case 0x20: {                       // 数値の配列（ファイルの最後まで）
        outDataAppend(0x00);
        if (!f) { ERR_PRINTOUT("File is NOT open!\n"); outDataAppend(0xff); break; }
        int v;
        do {
            v = f_getc(f);
            if (v != EOF) outDataAppend(CheckSum((uint8_t)v));
            open_files[cur_fn].pos++;
        } while (v != EOF);
        outDataAppend(0x00);
        outDataAppend(out_checksum);
        outDataAppend(0x00);
        break;
    }
    default:
        ERR_PRINTOUT("unknown INPUT sub-command\n");
        outDataAppend(0xff);
    }
}

static void process_KILL(void) {
    getFileName();
    if (file_exists(FileName)) {
        f_unlink(FileName);
        outDataAppend(CheckSum(0x00));
    } else {
        ERR_PRINTOUT("file not present\n");
        outDataAppend(0xff);
    }
}

static void ProcessCommand(void) {
    out_checksum = 0;
    uint8_t commandCode = inDataBuf[0];
    if (skipDeviceCode != 0) commandCode = skipDeviceCode;
    skipDeviceCode = 0;
    log_puts("CE140F cmd "); log_hex(commandCode, 2); log_puts(" len "); log_dec(inBufPosition); log_puts("\n");

    switch (commandCode) {
    case 0x03: process_OPEN(); break;
    case 0x04: process_CLOSE(); break;
    case 0x05: process_FILES(); break;
    case 0x06: process_FILES_LIST(0); break;
    case 0x07: process_FILES_LIST(1); break;
    case 0x0A: process_KILL(); break;
    case 0x0E: process_LOAD(0x0E); break;
    case 0x0F: process_LOAD(0x0F); break;
    case 0x10: process_SAVE(0x10); break;
    case 0x11: process_SAVE(0x11); break;
    case 0x16: process_SAVE(0x16); break;
    case 0xFE: process_SAVE(0xfe); break;
    case 0xFF: process_SAVE(0xff); break;
    case 0x12: process_LOAD(0x12); break;
    case 0x13: process_INPUT(0x13); break;
    case 0x14: process_INPUT(0x14); break;
    case 0x15: process_PRINT(0x15); break;
    case 0xFD: process_PRINT(0xfd); break;
    case 0x17: process_LOAD(0x17); break;
    case 0x1D: process_DSKF(); break;
    case 0x20: process_INPUT(0x20); break;
    default:
        ERR_PRINTOUT("Unsupported (yet...)\n");
        outDataAppend(CheckSum(0x00));
        break;
    }
}

// ---- 受信（main.cpp）--------------------------------------------------------
// 受け取って 50ms 何も来なければ、ひとまとまりとして処理する。
// 戻り値: 0 = 終わり（待機に戻る）、1 = 続けて受信（skipDeviceCode）、2 = X_OUT が来た
static int receive_and_process(void) {
    int highNibbleIn = 0;
    uint8_t checksum = 0;
    int got_byte = 0;
    uint32_t last = now();
    // BUSY が下がっていたのは確かめてある（装置番号の後・応答の送り終わり）。
    // v1.8 は待ち時間の後に割込みをつなぐので、その間に PC が BUSY を上げると
    // 取りこぼしていた。ここでは上がっていれば立ち上がりとして扱う。
    int busy = 0, xo = in_X_OUT();
    inBufPosition = 0;

    for (;;) {
        service();
        int b = in_BUSY(), x = in_X_OUT();
        if (x && !xo) return 2;
        xo = x;
        if (b && !busy) {                              // inNibbleReady
            uint8_t inNibble = in_nibble();
            if (out_ack == 0) {
                wait_us(NIBBLE_DELAY_1);
                SetACK();
                if (highNibbleIn) {
                    highNibbleIn = 0;
                    if (inBufPosition < IN_BUF_SIZE) {
                        inDataBuf[inBufPosition] = (uint8_t)((inNibble << 4) + inDataBuf[inBufPosition]);
                        checksum = (uint8_t)(inDataBuf[inBufPosition] + checksum);
                        inBufPosition++;
                    } else ERR_PRINTOUT("input buffer full\n");
                    got_byte = 1;
                    last = now();
                } else {
                    highNibbleIn = 1;
                    if (inBufPosition < IN_BUF_SIZE) inDataBuf[inBufPosition] = inNibble;
                }
            } else ERR_PRINTOUT("inNibbleReady out_ACK!=0\n");
        } else if (!b && busy) {                       // inNibbleAck
            if (out_ack == 1) { wait_us(NIBBLE_ACK_DELAY); ResetACK(); }
            else ERR_PRINTOUT("inNibbleAck out_ACK!=1\n");
        }
        busy = b;
        if (got_byte && now() - last >= IN_DATAREADY_TIMEOUT * US) break;
    }

    // inDataReady
    if (inBufPosition == 0) return 0;
    checksum = 0;
    for (int i = 0; i < inBufPosition - 1; i++) checksum = (uint8_t)(inDataBuf[i] + checksum);
    out_count = 0; out_failed = 0;
    if (checksum == inDataBuf[inBufPosition - 1]) {
        ProcessCommand();
        if (out_count == 0) { ERR_PRINTOUT("Command processing error\n"); outDataAppend(0xff); }
        out_end();
        if (skipDeviceCode != 0) { wait_us(NIBBLE_DELAY_2); return 1; }
    } else {
        ERR_PRINTOUT("checksum error\n");
        outDataAppend(0xff);
        out_end();
    }
    return 0;
}

// X_OUT が上がったら: 装置番号を 1 ビットずつ受け取る（main.cpp の startDeviceCodeSeq / bitReady）
static int device_code(void) {
    uint32_t n = 100;
    while (in_D_OUT() == 0 && n--) wait_us(BIT_DELAY_1);
    wait_us(BIT_DELAY_1);
    if (in_D_OUT() != 1) return 0;       // X_OUT だけ（カセットへの書き込みなど）

    SetACK();
    inBufPosition = 0;
    wait_us(ACK_DELAY);
    // ここから BUSY の立ち上がりで 1 ビットずつ
    int busy = in_BUSY();
    uint32_t t0 = now();
    while (now() - t0 < ACK_DELAY * US) { service(); busy = in_BUSY() ? busy : 0; }

    uint8_t deviceCode = 0;
    int bitCount = 0;
    uint32_t idle = now();
    for (;;) {
        service();
        int b = in_BUSY();
        if (b && !busy && out_ack == 1) {               // bitReady
            wait_us(BIT_DELAY_1);
            int bit = in_D_OUT();
            ResetACK();
            deviceCode >>= 1;
            if (bit) deviceCode |= 0x80;
            if (++bitCount == 8) {
                log_puts("CE140F device "); log_hex(deviceCode, 2); log_puts("\n");
                if (deviceCode != 0x41) return 0;
                skipDeviceCode = 0;
                uint32_t to = now();
                while ((in_X_OUT() || in_BUSY()) && now() - to < 1000000u * US) service();
                if (in_X_OUT() || in_BUSY()) { ERR_PRINTOUT("bitReady Timeout!\n"); return 0; }
                SetACK();
                wait_us(DATA_WAIT);
                ResetACK();
                return 1;
            }
            wait_us(BIT_DELAY_2);
            SetACK();
            idle = now();
        }
        busy = b;
        if (now() - idle >= 5000000u * US) return 0;   // 来なくなったら待機に戻る
    }
}

void ce140f_run(void) {
    f_mkdir("CE140F");
    out_ack = 0; out_lines = 0; drive();
    log_puts("CE140F ready\n");
    int xo = in_X_OUT();
    for (;;) {
        service();
        ram_service();                   // OFF になったら内蔵 RAM を保存する
        menu_service();                  // F10 / メニューボタンでメンテナンスメニュー
        int x = in_X_OUT();
        if (x && !xo) {
            speed_hold(1);               // 転送中は CPU を x1 に（ROM のタイムアウトを実機どおりに）
            int r = device_code();
            while (r == 1) {
                r = receive_and_process();
                if (r == 2) r = device_code();
            }
            speed_hold(0);
            x = in_X_OUT();
        }
        xo = x;
    }
}
