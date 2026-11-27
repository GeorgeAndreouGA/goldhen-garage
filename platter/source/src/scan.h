#pragma once
#include <stdint.h>
#include "drive.h"

#define SCAN_COLS  80
#define SCAN_ROWS  30
#define SCAN_CELLS (SCAN_COLS * SCAN_ROWS)
#define SCAN_CHUNK (1u << 20)        // 1 MiB per read

enum { CELL_EMPTY = 0, CELL_OK, CELL_SLOW, CELL_VSLOW, CELL_BAD };
enum { SCAN_QUICK = 0, SCAN_FULL = 1 };

// Latency limits for a single 1 MiB read
#define SLOW_MS   150.0f
#define VSLOW_MS  500.0f

typedef struct {
    volatile int running, finished, cancel;
    int mode, drive;
    uint64_t bytes;
    volatile int cur;                 // cell being read
    uint8_t state[SCAN_CELLS];
    float   worst_ms[SCAN_CELLS];
    float   mbps[SCAN_CELLS];         // average speed in the cell
    volatile int n_ok, n_slow, n_vslow, n_bad, n_done;
    volatile double mbps_now, mbps_min, mbps_max;
    volatile uint64_t bytes_read;
    double t_start, t_end;
    int fatal;                        // -errno if the disk could not be opened
} Scan;

extern Scan g_scan;
int  scan_start(const Drive *d, int drive_index, int mode);   // 0 = started
void scan_stop(void);
void scan_reset(void);
