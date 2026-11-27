// Drive discovery, SMART and raw reads. Two backends: drive_ps4.c (real,
// read-only) and drive_sim.c (desktop simulation for UI testing).
#pragma once
#include <stdint.h>
#include <stddef.h>

#define MAX_DRIVES  8
#define MAX_ATTRS   30
#define MAX_MOUNTS  48

typedef struct {
    uint8_t  id;
    uint16_t flags;
    uint8_t  value, worst, thresh;
    uint64_t raw;       // 48-bit raw value
    uint8_t  raw_bytes[6];
} SmartAttr;

enum { SMART_UNKNOWN = 0, SMART_OK, SMART_FAILING };
enum { BUS_UNKNOWN = 0, BUS_ATA, BUS_SCSI_SAT, BUS_SIM };

typedef struct {
    char     dev[32];        // whole-disk node, e.g. "/dev/da0"
    char     pass[32];       // CAM pass-through node, e.g. "/dev/pass0" ("" if none)
    char     role[32];       // "Internal drive", "USB drive", "Extended storage"
    int      internal;
    int      bus;            // BUS_*
    char     model[48], serial[32], firmware[16];
    uint64_t bytes;
    uint32_t sector;
    int      rpm;            // 0 unknown, 1 = SSD, else rpm
    int      ident_ok;       // model/serial known
    int      smart_supported, smart_enabled;
    int      smart_read;     // attribute table read successfully
    int      smart_status;   // SMART_*
    int      nattr;
    SmartAttr attr[MAX_ATTRS];
    char     probe_log[1536];  // what was tried, for the report
} Drive;

typedef struct {
    char on[88], from[88], type[16];
    uint64_t total, avail;
} Mount;

int  drives_probe(Drive *out, int max);           // returns count
int  drive_smart_refresh(Drive *d);               // re-read SMART; 0 on success
int  mounts_list(Mount *out, int max);            // returns count

// Raw read access (read-only). Returns a handle >= 0, or -errno.
int  drive_raw_open(const Drive *d);
// Read len bytes at off; *ms gets the time it took. Returns 0, or -errno.
int  drive_raw_read(int h, uint64_t off, void *buf, uint32_t len, double *ms);
void drive_raw_close(int h);

// Free-form lines describing the environment (devices found, etc.) for the report.
const char *drive_env_log(void);
