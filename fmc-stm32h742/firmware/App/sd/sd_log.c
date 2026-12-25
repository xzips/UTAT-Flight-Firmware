#include "sd_log.h"
#include "sd_spi.h"
#include "ff.h"
#include "rt_proto.h"
#include <string.h>

#define RING_SZ        4096u      /* RAM staging for CSV rows */
#define SYNC_PERIOD_MS 1000u      /* f_sync cadence; bounds power-loss to ~1 s */
#define FREE_PERIOD_MS 5000u      /* refresh free-space figure */
#define RETRY_PERIOD_MS 3000u     /* re-attempt mount when no card / after error */
#define HEADER "t_ms,kind,bid,msg,seq,len,payload_hex\n"

static FATFS  s_fs;
static FIL    s_fil;
static uint8_t s_state = RT_SD_STATE_ABSENT;   /* RT_SD_STATE_* */
static uint8_t s_err;                          /* last FRESULT */
static uint8_t s_file_open;
static uint16_t s_free_mb;
static uint32_t s_written;                     /* bytes written this session */
static uint32_t s_dropped;                     /* rows dropped on ring overflow */

static char s_ring[RING_SZ];
static volatile uint32_t s_head, s_tail;       /* byte indices, mod RING_SZ */

static uint32_t s_last_sync, s_last_free, s_last_retry;
static uint8_t  s_dirty;                       /* unsynced writes pending */

/* tiny formatters (avoid pulling in printf on the hot path) */
static const char HEX[] = "0123456789ABCDEF";

static uint16_t put_u32(char *p, uint32_t v)
{
    char tmp[10];
    int n = 0;
    if (v == 0) { p[0] = '0'; return 1; }
    while (v) { tmp[n++] = (char)('0' + (v % 10)); v /= 10; }
    for (int i = 0; i < n; i++) p[i] = tmp[n - 1 - i];
    return (uint16_t)n;
}

static uint32_t ring_used(void)
{
    return (s_head - s_tail) & (RING_SZ - 1);
}

static void ring_push(const char *s, uint32_t n)
{
    if (n > RING_SZ - 1 - ring_used()) { s_dropped++; return; }  /* keep it lossless-or-counted */
    for (uint32_t i = 0; i < n; i++) {
        s_ring[s_head] = s[i];
        s_head = (s_head + 1) & (RING_SZ - 1);
    }
}

static void open_session_file(void)
{
    char name[16];
    FILINFO fno;
    uint32_t idx = 0;
    for (; idx < 10000; idx++) {
        uint16_t k = 0;
        memcpy(name, "LOG", 3); k = 3;
        /* zero-padded 4-digit index */
        name[k++] = (char)('0' + (idx / 1000) % 10);
        name[k++] = (char)('0' + (idx / 100) % 10);
        name[k++] = (char)('0' + (idx / 10) % 10);
        name[k++] = (char)('0' + idx % 10);
        memcpy(name + k, ".CSV", 5);            /* includes NUL */
        if (f_stat(name, &fno) == FR_NO_FILE) break;
    }
    FRESULT r = f_open(&s_fil, name, FA_WRITE | FA_CREATE_ALWAYS);
    if (r != FR_OK) { s_err = (uint8_t)r; s_state = RT_SD_STATE_ERROR; return; }
    UINT bw = 0;
    f_write(&s_fil, HEADER, sizeof(HEADER) - 1, &bw);
    f_sync(&s_fil);
    s_file_open = 1;
    s_written = bw;
    s_state = RT_SD_STATE_LOGGING;
}

static void try_mount(void)
{
    sd_spi_init();
    FRESULT r = f_mount(&s_fs, "", 1);          /* opt=1: mount now */
    if (r == FR_NO_FILESYSTEM) {
        s_state = RT_SD_STATE_NO_FS;
        static BYTE work[FF_MAX_SS];
        /* Partitioned FAT/FAT32 (no FM_SFD) so PC card readers mount it cleanly. */
        MKFS_PARM opt = { FM_FAT | FM_FAT32, 0, 0, 0, 0 };
        r = f_mkfs("", &opt, work, sizeof(work));
        if (r == FR_OK) r = f_mount(&s_fs, "", 1);
    }
    if (r != FR_OK) {
        s_err = (uint8_t)r;
        /* RES_NOTRDY / no card to ABSENT; otherwise a real error. */
        s_state = (r == FR_NOT_READY || r == FR_DISK_ERR) ? RT_SD_STATE_ABSENT
                                                          : RT_SD_STATE_ERROR;
        return;
    }
    s_state = RT_SD_STATE_MOUNTED;
    s_err = 0;
    open_session_file();
}

void sd_log_init(void)
{
    s_head = s_tail = 0;
    s_written = s_dropped = 0;
    s_file_open = 0;
    try_mount();
    s_last_retry = s_last_sync = s_last_free = 0;
}

void sd_log_frame(uint32_t can_id, const uint8_t *data, uint8_t len)
{
    if (s_state == RT_SD_STATE_ABSENT || s_state == RT_SD_STATE_ERROR) return;
    rt_can_id_t f = rt_can_id_unpack(can_id);
    char line[80];
    uint16_t p = 0;
    /* t_ms */ p += put_u32(line + p, HAL_GetTick());          line[p++] = ',';
    /* kind */ p += put_u32(line + p, f.kind);                 line[p++] = ',';
    /* bid  */ p += put_u32(line + p, f.board_id);             line[p++] = ',';
    /* msg  */ p += put_u32(line + p, f.msg);                  line[p++] = ',';
    /* seq  */ p += put_u32(line + p, f.seq);                  line[p++] = ',';
    /* len  */ p += put_u32(line + p, len);                    line[p++] = ',';
    if (len > 8) len = 8;
    for (uint8_t i = 0; i < len; i++) {
        line[p++] = HEX[data[i] >> 4];
        line[p++] = HEX[data[i] & 0x0F];
    }
    line[p++] = '\n';
    ring_push(line, p);
}

static void drain_ring(void)
{
    if (!s_file_open) return;
    uint32_t used = ring_used();
    while (used) {
        uint32_t run = RING_SZ - s_tail;            /* contiguous run to end of buffer */
        if (run > used) run = used;
        UINT bw = 0;
        FRESULT r = f_write(&s_fil, &s_ring[s_tail], run, &bw);
        if (r != FR_OK) { s_err = (uint8_t)r; s_state = RT_SD_STATE_ERROR; s_file_open = 0; return; }
        s_tail = (s_tail + bw) & (RING_SZ - 1);
        s_written += bw;
        s_dirty = 1;
        if (bw < run) break;                        /* short write: try again next tick */
        used = ring_used();
    }
}

void sd_log_task(uint32_t now_ms)
{
    if (s_state == RT_SD_STATE_ABSENT || s_state == RT_SD_STATE_ERROR) {
        if ((now_ms - s_last_retry) >= RETRY_PERIOD_MS) {
            s_last_retry = now_ms;
            try_mount();                            /* card may have been (re)inserted */
        }
        return;
    }

    drain_ring();

    if (s_file_open && s_dirty && (now_ms - s_last_sync) >= SYNC_PERIOD_MS) {
        s_last_sync = now_ms;
        FRESULT r = f_sync(&s_fil);
        if (r != FR_OK) { s_err = (uint8_t)r; s_state = RT_SD_STATE_ERROR; s_file_open = 0; return; }
        s_dirty = 0;
    }

    if ((now_ms - s_last_free) >= FREE_PERIOD_MS) {
        s_last_free = now_ms;
        FATFS *fs; DWORD fre_clust;
        if (f_getfree("", &fre_clust, &fs) == FR_OK) {
            uint64_t free_kb = (uint64_t)fre_clust * fs->csize / 2;   /* 512 B sectors */
            uint64_t free_mb = free_kb / 1024;
            s_free_mb = (free_mb > 0xFFFFu) ? 0xFFFFu : (uint16_t)free_mb;
        }
    }
}

void sd_log_get_status(uint8_t *state, uint8_t *err,
                       uint16_t *free_mb, uint32_t *written_kb)
{
    *state      = s_state;
    *err        = s_err;
    *free_mb    = s_free_mb;
    *written_kb = s_written / 1024u;
}
