// Read-only surface scan. The disk is split into SCAN_CELLS equal areas.
//  Quick: two 1 MiB reads at the start of every area (about 4.7 GB in total).
//  Full:  every byte of every area, 1 MiB at a time.
// Each area records its slowest read; an area with a failed read is marked bad.
#include <stdlib.h>
#include <string.h>
#include <pthread.h>
#include "scan.h"
#include "platform.h"

Scan g_scan;
static pthread_t g_thr;
static Drive g_drive;

static void *scan_thread(void *arg) {
    (void)arg;
    Scan *s = &g_scan;
    int h = drive_raw_open(&g_drive);
    if (h < 0) { s->fatal = h; s->running = 0; s->finished = 1; s->t_end = plat_now(); plat_log("scan: open failed %d", h); return NULL; }
    uint8_t *raw = (uint8_t *)malloc(SCAN_CHUNK + 4096);
    uint8_t *buf = (uint8_t *)(((uintptr_t)raw + 4095) & ~(uintptr_t)4095);
    uint64_t sec = g_drive.sector ? g_drive.sector : 512;
    uint64_t cell_bytes = s->bytes / SCAN_CELLS / SCAN_CHUNK * SCAN_CHUNK;
    if (cell_bytes < SCAN_CHUNK) cell_bytes = SCAN_CHUNK;
    double win_t = 0; uint64_t win_b = 0;
    for (int c = 0; c < SCAN_CELLS && !s->cancel; c++) {
        s->cur = c;
        uint64_t start = (uint64_t)c * cell_bytes;
        uint64_t len = s->mode == SCAN_FULL ? cell_bytes : 2ull * SCAN_CHUNK;
        if (c == SCAN_CELLS - 1 && s->mode == SCAN_FULL) len = s->bytes - start;  // tail of the disk
        float worst = 0; double t_sum = 0; uint64_t b_sum = 0; int errs = 0;
        for (uint64_t off = 0; off < len && !s->cancel; off += SCAN_CHUNK) {
            uint32_t n = (uint32_t)(len - off < SCAN_CHUNK ? len - off : SCAN_CHUNK);
            n = (uint32_t)(n / sec * sec);
            if (!n || start + off + n > s->bytes) break;
            double ms = 0;
            int rc = drive_raw_read(h, start + off, buf, n, &ms);
            if (ms > worst) worst = (float)ms;
            if (rc < 0) {
                errs++;
                plat_log("scan: read error %d at %llu", rc, (unsigned long long)(start + off));
                if (errs >= 4) break;           // don't grind a dying area; move on
                continue;
            }
            t_sum += ms; b_sum += n;
            s->bytes_read += n;
            win_t += ms; win_b += n;
            if (win_t > 250) { s->mbps_now = win_b / 1048576.0 / (win_t / 1000.0); win_t = 0; win_b = 0; }
            if (s->mode == SCAN_QUICK && off == 0) { t_sum = 0; b_sum = 0; }   // first read includes the seek
        }
        s->worst_ms[c] = worst;
        s->mbps[c] = t_sum > 0 ? (float)(b_sum / 1048576.0 / (t_sum / 1000.0)) : 0;
        if (s->mbps[c] > 0) {
            if (s->mbps_min == 0 || s->mbps[c] < s->mbps_min) s->mbps_min = s->mbps[c];
            if (s->mbps[c] > s->mbps_max) s->mbps_max = s->mbps[c];
        }
        uint8_t st = errs ? CELL_BAD : worst >= VSLOW_MS ? CELL_VSLOW : worst >= SLOW_MS ? CELL_SLOW : CELL_OK;
        if (s->cancel && st == CELL_OK && b_sum == 0) break;
        s->state[c] = st;
        if (st == CELL_OK) s->n_ok++; else if (st == CELL_SLOW) s->n_slow++; else if (st == CELL_VSLOW) s->n_vslow++; else s->n_bad++;
        s->n_done++;
        if ((c & 15) == 0) plat_keep_awake();
    }
    free(raw);
    drive_raw_close(h);
    s->t_end = plat_now();
    s->running = 0;
    s->finished = !s->cancel;
    plat_log("scan done: ok %d slow %d vslow %d bad %d", s->n_ok, s->n_slow, s->n_vslow, s->n_bad);
    return NULL;
}

void scan_reset(void) {
    if (g_scan.running) return;
    memset(&g_scan, 0, sizeof g_scan);
    g_scan.drive = -1;
}

int scan_start(const Drive *d, int idx, int mode) {
    if (g_scan.running) return -1;
    if (g_scan.t_start > 0) pthread_join(g_thr, NULL);
    memset(&g_scan, 0, sizeof g_scan);
    g_drive = *d;
    g_scan.drive = idx;
    g_scan.mode = mode;
    g_scan.bytes = d->bytes;
    if (!d->bytes) { g_scan.fatal = -22; g_scan.finished = 1; g_scan.drive = idx; return -1; }
    g_scan.running = 1;
    g_scan.t_start = plat_now();
    if (pthread_create(&g_thr, NULL, scan_thread, NULL) != 0) { g_scan.running = 0; return -1; }
    return 0;
}

void scan_stop(void) { g_scan.cancel = 1; }
