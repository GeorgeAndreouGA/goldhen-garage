// Desktop simulation backend: fake drives with realistic SMART tables and a
// simulated surface, so the UI can be designed and tested without a PS4.
//   PLT_SIM=good|watch|bad|nosmart   (default watch)
//   PLT_SIMFAST=n   simulated reads run n times faster than real time (default 40)
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include <math.h>
#include <unistd.h>
#include "drive.h"
#include "smart.h"
#include "platform.h"

static const char *mode(void) { const char *m = getenv("PLT_SIM"); return m ? m : "watch"; }

static void attr(Drive *d, uint8_t id, uint16_t flags, int val, int worst, int th, uint64_t raw) {
    SmartAttr *a = &d->attr[d->nattr++];
    a->id = id; a->flags = flags; a->value = val; a->worst = worst; a->thresh = th; a->raw = raw;
    for (int i = 0; i < 6; i++) a->raw_bytes[i] = (raw >> (8 * i)) & 0xFF;
}

static void fill_internal(Drive *d) {
    const char *m = mode();
    int watch = !strcmp(m, "watch"), bad = !strcmp(m, "bad");
    snprintf(d->dev, sizeof d->dev, "/dev/ada0");
    snprintf(d->pass, sizeof d->pass, "/dev/pass0");
    snprintf(d->role, sizeof d->role, "Internal drive");
    d->internal = 1; d->bus = BUS_ATA;
    snprintf(d->model, sizeof d->model, "ST500LM021-1KJ152");
    snprintf(d->serial, sizeof d->serial, "W62GK4QX");
    snprintf(d->firmware, sizeof d->firmware, "0002LIM1");
    d->bytes = 500107862016ULL; d->sector = 512; d->rpm = 7200;
    d->ident_ok = 1; d->smart_supported = d->smart_enabled = 1;
    if (!strcmp(m, "nosmart")) { d->smart_supported = 0; return; }
    attr(d, 1, 0x0F, 117, 99, 6, 148253200);
    attr(d, 3, 0x03, 99, 99, 0, 0);
    attr(d, 4, 0x32, 97, 97, 20, 3611);
    attr(d, 5, 0x33, bad ? 62 : watch ? 99 : 100, bad ? 62 : watch ? 99 : 100, 10, bad ? 1848 : watch ? 24 : 0);
    attr(d, 7, 0x0F, 85, 60, 30, 341562811);
    attr(d, 9, 0x32, 79, 79, 0, 18204);
    attr(d, 10, 0x13, 100, 100, 97, 0);
    attr(d, 12, 0x32, 97, 97, 20, 3598);
    attr(d, 184, 0x32, 100, 100, 99, 0);
    attr(d, 187, 0x32, bad ? 69 : 100, bad ? 69 : 100, 0, bad ? 31 : 0);
    attr(d, 188, 0x32, 100, 99, 0, 2);
    attr(d, 189, 0x3A, 100, 100, 0, 0);
    attr(d, 190, 0x22, 54, 41, 40, 0x2B1E002E);
    attr(d, 191, 0x32, 100, 100, 0, 18);
    attr(d, 192, 0x32, 100, 100, 0, 211);
    attr(d, 193, 0x32, 81, 81, 0, 39522);
    attr(d, 194, 0x22, 46, 59, 0, watch ? 0x0011000000000030ULL : 0x001100000000002EULL);
    attr(d, 197, 0x12, 100, 100, 0, bad ? 120 : watch ? 2 : 0);
    attr(d, 198, 0x10, 100, 100, 0, bad ? 96 : 0);
    attr(d, 199, 0x3E, 200, 200, 0, 0);
    attr(d, 240, 0x00, 100, 253, 0, 17861);
    attr(d, 241, 0x00, 100, 253, 0, 21896234819ULL);
    attr(d, 242, 0x00, 100, 253, 0, 46731902117ULL);
    d->smart_read = 1;
    d->smart_status = bad ? SMART_FAILING : SMART_OK;
}

static void fill_usb(Drive *d) {
    snprintf(d->dev, sizeof d->dev, "/dev/da0");
    snprintf(d->pass, sizeof d->pass, "/dev/pass1");
    snprintf(d->role, sizeof d->role, "Extended storage");
    d->bus = BUS_SCSI_SAT;
    snprintf(d->model, sizeof d->model, "Samsung SSD 870 EVO 1TB");
    snprintf(d->serial, sizeof d->serial, "S6PUNX0T418336K");
    snprintf(d->firmware, sizeof d->firmware, "SVT02B6Q");
    d->bytes = 1000204886016ULL; d->sector = 512; d->rpm = 1;
    d->ident_ok = 1; d->smart_supported = d->smart_enabled = 1;
    attr(d, 5, 0x33, 100, 100, 10, 0);
    attr(d, 9, 0x32, 99, 99, 0, 2311);
    attr(d, 12, 0x32, 99, 99, 0, 418);
    attr(d, 177, 0x13, 97, 97, 0, 31);
    attr(d, 179, 0x13, 100, 100, 10, 0);
    attr(d, 181, 0x32, 100, 100, 10, 0);
    attr(d, 182, 0x32, 100, 100, 10, 0);
    attr(d, 183, 0x13, 100, 100, 10, 0);
    attr(d, 187, 0x32, 100, 100, 0, 0);
    attr(d, 190, 0x32, 66, 52, 0, 34);
    attr(d, 195, 0x1A, 200, 200, 0, 0);
    attr(d, 199, 0x3E, 100, 100, 0, 3);
    attr(d, 235, 0x12, 99, 99, 0, 77);
    attr(d, 241, 0x32, 99, 99, 0, 18342277106ULL);
    d->smart_read = 1;
    d->smart_status = SMART_OK;
}

int drives_probe(Drive *out, int max) {
    int n = 0;
    if (n < max) { memset(&out[n], 0, sizeof out[n]); fill_internal(&out[n]); snprintf(out[n].probe_log, sizeof out[n].probe_log, "simulated\n"); n++; }
    if (n < max) { memset(&out[n], 0, sizeof out[n]); fill_usb(&out[n]); snprintf(out[n].probe_log, sizeof out[n].probe_log, "simulated\n"); n++; }
    return n;
}

int drive_smart_refresh(Drive *d) { (void)d; return 0; }

int mounts_list(Mount *out, int max) {
    static const struct { const char *on, *from, *type; double tot_gb, free_gb; } m[] = {
        {"/user", "/dev/ada0x13.crypt", "ufs", 408.5, 96.2},
        {"/system", "/dev/ada0x4.crypt", "exfatfs", 1.0, 0.31},
        {"/system_ex", "/dev/ada0x5.crypt", "exfatfs", 1.0, 0.62},
        {"/system_data", "/dev/ada0x12.crypt", "ufs", 8.0, 6.9},
        {"/preinst", "/dev/ada0x11.crypt", "exfatfs", 0.5, 0.2},
        {"/update", "/dev/ada0x7.crypt", "ufs", 2.0, 2.0},
        {"/mnt/ext0", "/dev/da0x1.crypt", "ufs", 931.5, 212.4},
        {"/mnt/usb0", "/dev/da1s1", "exfatfs", 58.6, 51.0},
    };
    int k = 0;
    for (size_t i = 0; i < sizeof m / sizeof m[0] && k < max; i++, k++) {
        snprintf(out[k].on, sizeof out[k].on, "%s", m[i].on);
        snprintf(out[k].from, sizeof out[k].from, "%s", m[i].from);
        snprintf(out[k].type, sizeof out[k].type, "%s", m[i].type);
        out[k].total = (uint64_t)(m[i].tot_gb * 1073741824.0);
        out[k].avail = (uint64_t)(m[i].free_gb * 1073741824.0);
    }
    return k;
}

static int g_open_internal;
int drive_raw_open(const Drive *d) { g_open_internal = d->internal; return 3; }
void drive_raw_close(int h) { (void)h; }

static uint32_t rng(void) { static uint32_t s = 0x9E3779B9; s ^= s << 13; s ^= s >> 17; s ^= s << 5; return s; }

int drive_raw_read(int h, uint64_t off, void *buf, uint32_t len, double *ms) {
    (void)h; (void)buf;
    const char *m = mode();
    double size = g_open_internal ? 500107862016.0 : 1000204886016.0;
    double pos = off / size;
    double mbps = g_open_internal ? 138.0 - 72.0 * pos : 520.0 - 10.0 * pos;
    double t = len / (mbps * 1048576.0) * 1000.0;
    t *= 0.9 + (rng() % 1000) / 5000.0;
    if ((rng() % 400) == 0) t += 6 + rng() % 14;           // seeks / housekeeping
    int err = 0;
    if (g_open_internal && strcmp(m, "good")) {
        if (fabs(pos - 0.312) < 0.0016 || fabs(pos - 0.318) < 0.0008) t += 160 + rng() % 120;   // a couple of weak areas
        if (fabs(pos - 0.7405) < 0.0006) t += 600 + rng() % 400;
        if (!strcmp(m, "bad") && fabs(pos - 0.585) < 0.002) { t += 2500; err = -EIO; }
    }
    double fast = 40;
    const char *f = getenv("PLT_SIMFAST");
    if (f) fast = atof(f);
    usleep((useconds_t)(t * 1000.0 / fast));
    *ms = t;
    return err;
}

const char *drive_env_log(void) { return "simulated environment\n"; }
