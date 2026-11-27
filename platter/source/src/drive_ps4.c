// PS4 drive backend. Talks to the FreeBSD 9 based Orbis kernel directly.
//
// Safety: nothing in this file can write to a disk.
//  - Disk nodes are opened O_RDONLY for size/serial and the surface scan.
//  - CAM pass devices are opened O_RDWR because FreeBSD requires that for
//    CAMIOCOMMAND, but the only commands ever built here are ATA IDENTIFY
//    DEVICE (0xEC) and SMART READ DATA / READ THRESHOLDS / RETURN STATUS
//    (0xB0 with features 0xD0 / 0xD1 / 0xDA), either directly (XPT_ATA_IO)
//    or wrapped in SCSI ATA PASS-THROUGH(16) (XPT_SCSI_IO) for USB bridges.
//  - The CCB layout is FreeBSD 9.0's (amd64), checked below. If Sony's kernel
//    uses a different layout, the ioctl number (which encodes the size) will
//    not match and the kernel rejects it with ENOTTY before doing anything.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdarg.h>
#include <errno.h>
#include <fcntl.h>
#include <unistd.h>
#include <dirent.h>
#include <ctype.h>

#include "drive.h"
#include "smart.h"
#include "platform.h"

/* ------------------------------------------------------------------ */
/* raw syscalls (FreeBSD amd64 ABI: carry flag set on error)            */

static long sc6(long n, long a1, long a2, long a3, long a4, long a5, long a6) {
    long ret;
    unsigned char cf;
    register long r10 __asm__("r10") = a4;
    register long r8 __asm__("r8") = a5;
    register long r9 __asm__("r9") = a6;
    __asm__ volatile("syscall; setc %1"
                     : "=a"(ret), "=r"(cf), "+d"(a3), "+r"(r10), "+r"(r8), "+r"(r9)
                     : "a"(n), "D"(a1), "S"(a2)
                     : "rcx", "r11", "memory", "cc");
    return cf ? -ret : ret;
}
#define SYS_IOCTL     54
#define SYS_GETFSSTAT 395

static int k_ioctl(int fd, unsigned long req, void *arg) {
    long r = sc6(SYS_IOCTL, fd, (long)req, (long)arg, 0, 0, 0);
    return r < 0 ? (int)r : 0;
}

/* ------------------------------------------------------------------ */
/* FreeBSD 9.0 definitions                                              */

#define FB_IOR(g, n, len)  (0x40000000UL | (((unsigned long)(len) & 0x1fff) << 16) | ((g) << 8) | (n))
#define FB_IOWR(g, n, len) (0xC0000000UL | (((unsigned long)(len) & 0x1fff) << 16) | ((g) << 8) | (n))

#define DIOCGSECTORSIZE FB_IOR('d', 128, 4)
#define DIOCGMEDIASIZE  FB_IOR('d', 129, 8)
#define DIOCGIDENT      FB_IOR('d', 137, 256)

// union ccb is 1192 bytes on FreeBSD 9.0 amd64. Offsets measured from the
// 9.0 headers (sys/cam/cam_ccb.h) compiled for x86_64.
#define CCB_SIZE        1192
#define CAM_VERSION     0x16
#define CAMIOCOMMAND    FB_IOWR(CAM_VERSION, 2, CCB_SIZE)
#define CAMGETPASSTHRU  FB_IOWR(CAM_VERSION, 3, CCB_SIZE)

#define O_H_RETRY       64
#define O_H_FUNC        80
#define O_H_STATUS      84
#define O_H_FLAGS       108
#define O_H_TIMEOUT     144
// ccb_getdevlist
#define O_GDL_NAME      160   // char[16]
#define O_GDL_UNIT      176
#define O_GDL_STATUS    188
// ccb_getdev
#define O_GD_PROTOCOL   160
#define O_GD_INQ        164   // 256 bytes
#define O_GD_IDENT      420   // 512 bytes
// ccb_scsiio
#define O_CS_DATA       176
#define O_CS_DXFER      184
#define O_CS_SENSE_LEN  440
#define O_CS_CDB_LEN    441
#define O_CS_SCSI_STAT  444
#define O_CS_CDB        456
#define O_CS_TAG        482
// ccb_ataio
#define O_AT_CMD        168   // struct ata_cmd (14 bytes)
#define O_AT_RES        182   // struct ata_res (12 bytes)
#define O_AT_DATA       200
#define O_AT_DXFER      208
#define O_AT_TAG        216

#define XPT_GDEV_TYPE   0x02
#define XPT_GDEVLIST    0x03
#define XPT_SCSI_IO     0x901
#define XPT_ATA_IO      0x918
#define CAM_DIR_IN      0x40
#define CAM_DIR_NONE    0xC0
#define CAM_DEV_QFRZDIS 0x400
#define CAM_STATUS_MASK 0x3f
#define CAM_REQ_CMP     0x01
#define CAM_GDEVLIST_ERROR 3
#define PROTO_SCSI      2
#define PROTO_ATA       3
#define MSG_SIMPLE_Q_TAG 0x20
#define CAM_ATAIO_NEEDRESULT 0x08

typedef struct { _Alignas(8) uint8_t b[CCB_SIZE]; } Ccb;

static void put32(Ccb *c, int off, uint32_t v) { memcpy(c->b + off, &v, 4); }
static void put64(Ccb *c, int off, uint64_t v) { memcpy(c->b + off, &v, 8); }
static uint32_t get32(const Ccb *c, int off) { uint32_t v; memcpy(&v, c->b + off, 4); return v; }

// struct statfs, FreeBSD 9 (STATFS_VERSION 0x20030518), 472 bytes
typedef struct {
    uint32_t f_version, f_type;
    uint64_t f_flags, f_bsize, f_iosize, f_blocks, f_bfree;
    int64_t  f_bavail;
    uint64_t f_files;
    int64_t  f_ffree;
    uint64_t f_syncwrites, f_asyncwrites, f_syncreads, f_asyncreads, f_spare[10];
    uint32_t f_namemax, f_owner;
    int32_t  f_fsid[2];
    char     f_charspare[80];
    char     f_fstypename[16];
    char     f_mntfromname[88];
    char     f_mntonname[88];
} Statfs9;
_Static_assert(sizeof(Statfs9) == 472, "statfs layout");

/* ------------------------------------------------------------------ */
/* environment log                                                      */

static char g_env[6144];
static void envf(const char *fmt, ...) {
    size_t n = strlen(g_env);
    if (n + 2 >= sizeof g_env) return;
    va_list ap; va_start(ap, fmt);
    vsnprintf(g_env + n, sizeof g_env - n - 1, fmt, ap);
    va_end(ap);
    n = strlen(g_env);
    if (n + 1 < sizeof g_env) { g_env[n] = '\n'; g_env[n + 1] = 0; }
}
const char *drive_env_log(void) { return g_env; }

static void dlog(Drive *d, const char *fmt, ...) {
    size_t n = strlen(d->probe_log);
    if (n + 2 >= sizeof d->probe_log) return;
    va_list ap; va_start(ap, fmt);
    vsnprintf(d->probe_log + n, sizeof d->probe_log - n - 1, fmt, ap);
    va_end(ap);
    n = strlen(d->probe_log);
    if (n + 1 < sizeof d->probe_log) { d->probe_log[n] = '\n'; d->probe_log[n + 1] = 0; }
    plat_log("%s: %s", d->dev, d->probe_log + (n > 200 ? n - 200 : 0));
}

/* ------------------------------------------------------------------ */
/* mounts                                                               */

int mounts_list(Mount *out, int max) {
    static Statfs9 buf[MAX_MOUNTS];
    long n = sc6(SYS_GETFSSTAT, (long)buf, (long)sizeof buf, 2 /* MNT_NOWAIT */, 0, 0, 0);
    if (n < 0) { plat_log("getfsstat failed %ld", n); return 0; }
    int k = 0;
    for (long i = 0; i < n && k < max; i++) {
        Statfs9 *s = &buf[i];
        if (s->f_version != 0x20030518) continue;
        Mount *m = &out[k++];
        snprintf(m->on, sizeof m->on, "%.87s", s->f_mntonname);
        snprintf(m->from, sizeof m->from, "%.87s", s->f_mntfromname);
        snprintf(m->type, sizeof m->type, "%.15s", s->f_fstypename);
        m->total = s->f_blocks * s->f_bsize;
        m->avail = s->f_bavail > 0 ? (uint64_t)s->f_bavail * s->f_bsize : 0;
    }
    return k;
}

/* ------------------------------------------------------------------ */
/* CAM commands                                                         */

static int cam_send(int fd, Ccb *c) {
    int rc = k_ioctl(fd, CAMIOCOMMAND, c);
    if (rc < 0) return rc;
    return (get32(c, O_H_STATUS) & CAM_STATUS_MASK) == CAM_REQ_CMP ? 0 : -EIO;
}

// ATA command with 512 bytes of data in (or none when data == NULL).
static int ata_cmd(int fd, uint8_t cmd, uint8_t feat, uint8_t lba_low, uint8_t *data, uint8_t *res_mid, uint8_t *res_high) {
    Ccb c;
    memset(&c, 0, sizeof c);
    put32(&c, O_H_FUNC, XPT_ATA_IO);
    put32(&c, O_H_FLAGS, (data ? CAM_DIR_IN : CAM_DIR_NONE) | CAM_DEV_QFRZDIS);
    put32(&c, O_H_RETRY, 1);
    put32(&c, O_H_TIMEOUT, 15000);
    uint8_t *a = c.b + O_AT_CMD;
    a[0] = data ? 0 : CAM_ATAIO_NEEDRESULT;   // flags
    a[1] = cmd;
    a[2] = feat;
    a[3] = lba_low;
    a[4] = cmd == 0xB0 ? 0x4F : 0;            // lba_mid  (SMART signature)
    a[5] = cmd == 0xB0 ? 0xC2 : 0;            // lba_high
    a[6] = 0;                                  // device
    a[11] = data ? 1 : 0;                      // sector_count
    if (data) { put64(&c, O_AT_DATA, (uint64_t)(uintptr_t)data); put32(&c, O_AT_DXFER, 512); }
    int rc = cam_send(fd, &c);
    if (rc == 0 && res_mid) { *res_mid = c.b[O_AT_RES + 4]; *res_high = c.b[O_AT_RES + 5]; }
    return rc;
}

// The same command wrapped in SCSI ATA PASS-THROUGH(16), PIO data-in, 1 sector.
static int sat_cmd(int fd, uint8_t cmd, uint8_t feat, uint8_t lba_low, uint8_t *data) {
    Ccb c;
    memset(&c, 0, sizeof c);
    put32(&c, O_H_FUNC, XPT_SCSI_IO);
    put32(&c, O_H_FLAGS, CAM_DIR_IN | CAM_DEV_QFRZDIS);
    put32(&c, O_H_RETRY, 1);
    put32(&c, O_H_TIMEOUT, 15000);
    put64(&c, O_CS_DATA, (uint64_t)(uintptr_t)data);
    put32(&c, O_CS_DXFER, 512);
    c.b[O_CS_SENSE_LEN] = 32;
    c.b[O_CS_CDB_LEN] = 16;
    c.b[O_CS_TAG] = MSG_SIMPLE_Q_TAG;
    uint8_t *cdb = c.b + O_CS_CDB;
    cdb[0] = 0x85;               // ATA PASS-THROUGH(16)
    cdb[1] = 4 << 1;             // protocol: PIO data-in
    cdb[2] = 0x0E;               // T_DIR=in, BYT_BLOK=1, T_LENGTH=sector count
    cdb[4] = feat;
    cdb[6] = 1;                  // sector count
    cdb[8] = lba_low;
    cdb[10] = cmd == 0xB0 ? 0x4F : 0;
    cdb[12] = cmd == 0xB0 ? 0xC2 : 0;
    cdb[14] = cmd;
    int rc = cam_send(fd, &c);
    if (rc == 0 && c.b[O_CS_SCSI_STAT] != 0) rc = -EIO;
    return rc;
}

static int find_pass(Drive *d, const char *base) {
    char name[16]; int unit = -1;
    size_t i = 0;
    while (base[i] && isalpha((unsigned char)base[i]) && i < sizeof name - 1) { name[i] = base[i]; i++; }
    name[i] = 0;
    if (isdigit((unsigned char)base[i])) unit = atoi(base + i);
    if (unit < 0) return -1;

    const char *via[2] = { d->dev, "/dev/xpt0" };
    for (int v = 0; v < 2; v++) {
        int fd = open(via[v], v == 0 ? O_RDONLY : O_RDWR);
        if (fd < 0) { dlog(d, "open %s for pass lookup: errno %d", via[v], errno); continue; }
        Ccb c;
        memset(&c, 0, sizeof c);
        put32(&c, O_H_FUNC, XPT_GDEVLIST);
        snprintf((char *)c.b + O_GDL_NAME, 16, "%s", name);
        put32(&c, O_GDL_UNIT, (uint32_t)unit);
        int rc = k_ioctl(fd, CAMGETPASSTHRU, &c);
        close(fd);
        if (rc < 0) { dlog(d, "CAMGETPASSTHRU via %s: error %d", via[v], -rc); continue; }
        if (get32(&c, O_GDL_STATUS) == CAM_GDEVLIST_ERROR) { dlog(d, "CAMGETPASSTHRU via %s: no pass device", via[v]); continue; }
        char pn[17];
        memcpy(pn, c.b + O_GDL_NAME, 16); pn[16] = 0;
        snprintf(d->pass, sizeof d->pass, "/dev/%s%u", pn, get32(&c, O_GDL_UNIT));
        dlog(d, "pass device %s (via %s)", d->pass, via[v]);
        return 0;
    }
    return -1;
}

static void smart_read_all(Drive *d, int fd) {
    static uint8_t data[512] __attribute__((aligned(512))), th[512] __attribute__((aligned(512)));
    int rc;
    if (d->bus == BUS_ATA) {
        rc = ata_cmd(fd, 0xB0, 0xD0, 0, data, NULL, NULL);
        dlog(d, "ATA SMART READ DATA: %d", rc);
        if (rc != 0) return;
        int trc = ata_cmd(fd, 0xB0, 0xD1, 0, th, NULL, NULL);
        dlog(d, "ATA SMART READ THRESHOLDS: %d", trc);
        smart_parse(d, data, trc == 0 ? th : NULL);
        uint8_t mid = 0, high = 0;
        rc = ata_cmd(fd, 0xB0, 0xDA, 0, NULL, &mid, &high);
        dlog(d, "ATA SMART RETURN STATUS: %d (%02x %02x)", rc, mid, high);
        if (rc == 0) {
            if (mid == 0x4F && high == 0xC2) d->smart_status = SMART_OK;
            else if (mid == 0xF4 && high == 0x2C) d->smart_status = SMART_FAILING;
        }
    } else if (d->bus == BUS_SCSI_SAT) {
        rc = sat_cmd(fd, 0xB0, 0xD0, 0, data);
        dlog(d, "SAT SMART READ DATA: %d", rc);
        if (rc != 0) return;
        int trc = sat_cmd(fd, 0xB0, 0xD1, 0, th);
        dlog(d, "SAT SMART READ THRESHOLDS: %d", trc);
        smart_parse(d, data, trc == 0 ? th : NULL);
    }
    if (d->smart_read && d->smart_status == SMART_UNKNOWN) {
        // No status register: derive it from the thresholds of pre-fail attributes.
        d->smart_status = SMART_OK;
        for (int i = 0; i < d->nattr; i++)
            if (d->attr[i].thresh && d->attr[i].value <= d->attr[i].thresh && (d->attr[i].flags & 1)) d->smart_status = SMART_FAILING;
    }
    dlog(d, "SMART attributes: %d", d->nattr);
}

static void probe_cam(Drive *d) {
    if (!d->pass[0]) return;
    int fd = open(d->pass, O_RDWR);
    if (fd < 0) { dlog(d, "open %s: errno %d", d->pass, errno); return; }
    Ccb c;
    memset(&c, 0, sizeof c);
    put32(&c, O_H_FUNC, XPT_GDEV_TYPE);
    int rc = cam_send(fd, &c);
    dlog(d, "XPT_GDEV_TYPE: %d protocol %u", rc, rc == 0 ? get32(&c, O_GD_PROTOCOL) : 0);
    if (rc == 0) {
        uint32_t proto = get32(&c, O_GD_PROTOCOL);
        if (proto == PROTO_ATA) {
            d->bus = BUS_ATA;
            ata_ident_parse(d, c.b + O_GD_IDENT);
        } else if (proto == PROTO_SCSI) {
            d->bus = BUS_SCSI_SAT;
            const uint8_t *inq = c.b + O_GD_INQ;
            char vendor[9], product[17];
            memcpy(vendor, inq + 8, 8); vendor[8] = 0;
            memcpy(product, inq + 16, 16); product[16] = 0;
            for (int i = 7; i >= 0 && vendor[i] == ' '; i--) vendor[i] = 0;
            for (int i = 15; i >= 0 && product[i] == ' '; i--) product[i] = 0;
            snprintf(d->model, sizeof d->model, "%s %s", vendor, product);
            // Ask the disk behind the USB bridge who it is.
            static uint8_t id[512] __attribute__((aligned(512)));
            memset(id, 0, sizeof id);
            int irc = sat_cmd(fd, 0xEC, 0, 0, id);
            dlog(d, "SAT IDENTIFY DEVICE: %d", irc);
            if (irc == 0 && (id[54] | id[55])) ata_ident_parse(d, id);
            else d->smart_supported = -1;   // unknown: try anyway
        }
        d->ident_ok = d->model[0] != 0;
    }
    if (d->bus != BUS_UNKNOWN && d->smart_supported != 0) smart_read_all(d, fd);
    else dlog(d, "SMART skipped (supported=%d)", d->smart_supported);
    close(fd);
}

/* ------------------------------------------------------------------ */
/* discovery                                                            */

static int disk_base(const char *from, char *out, size_t out_sz) {
    if (strncmp(from, "/dev/", 5)) return -1;
    const char *p = from + 5;
    size_t i = 0;
    if (!strncmp(p, "ada", 3) || !strncmp(p, "da", 2)) {
        while (p[i] && isalpha((unsigned char)p[i]) && i + 1 < out_sz) { out[i] = p[i]; i++; }
        size_t j = i;
        while (p[j] && isdigit((unsigned char)p[j]) && j + 1 < out_sz) { out[j] = p[j]; j++; }
        if (j == i) return -1;
        out[j] = 0;
        return 0;
    }
    return -1;
}

static Drive *add_drive(Drive *out, int *n, int max, const char *base) {
    char dev[32];
    snprintf(dev, sizeof dev, "/dev/%s", base);
    for (int i = 0; i < *n; i++) if (!strcmp(out[i].dev, dev)) return &out[i];
    if (*n >= max) return NULL;
    Drive *d = &out[(*n)++];
    memset(d, 0, sizeof *d);
    snprintf(d->dev, sizeof d->dev, "%s", dev);
    snprintf(d->role, sizeof d->role, "Disk");
    return d;
}

int drives_probe(Drive *out, int max) {
    g_env[0] = 0;
    int n = 0;
    Mount m[MAX_MOUNTS];
    int nm = mounts_list(m, MAX_MOUNTS);
    envf("mounts: %d", nm);
    for (int i = 0; i < nm; i++) {
        envf("  %-28s %-34s %-8s %llu MB free of %llu MB", m[i].on, m[i].from, m[i].type,
             (unsigned long long)(m[i].avail >> 20), (unsigned long long)(m[i].total >> 20));
        char base[16];
        if (disk_base(m[i].from, base, sizeof base)) continue;
        Drive *d = add_drive(out, &n, max, base);
        if (!d) continue;
        if (!strcmp(m[i].on, "/user") || !strcmp(m[i].on, "/system") || !strcmp(m[i].on, "/system_data")) {
            d->internal = 1; snprintf(d->role, sizeof d->role, "Internal drive");
        } else if (!d->internal && !strncmp(m[i].on, "/mnt/usb", 8)) snprintf(d->role, sizeof d->role, "USB drive");
        else if (!d->internal && !strncmp(m[i].on, "/mnt/ext", 8)) snprintf(d->role, sizeof d->role, "Extended storage");
    }
    DIR *dir = opendir("/dev");
    if (dir) {
        struct dirent *e;
        char line[600] = "";
        int cnt = 0;
        while ((e = readdir(dir))) {
            if (e->d_name[0] == '.') continue;
            cnt++;
            if (strlen(line) + strlen(e->d_name) + 2 < sizeof line) { strcat(line, e->d_name); strcat(line, " "); }
            else { envf("dev: %s", line); snprintf(line, sizeof line, "%s ", e->d_name); }
            // whole-disk nodes not seen in the mount table (e.g. an unmounted USB disk)
            const char *s = e->d_name;
            size_t p = !strncmp(s, "ada", 3) ? 3 : !strncmp(s, "da", 2) ? 2 : 0;
            if (p && s[p] && strspn(s + p, "0123456789") == strlen(s + p)) add_drive(out, &n, max, s);
        }
        if (line[0]) envf("dev: %s", line);
        envf("/dev entries: %d", cnt);
        closedir(dir);
    } else envf("opendir /dev failed: errno %d", errno);

    // internal drive first
    for (int i = 1; i < n; i++) if (out[i].internal && !out[0].internal) { Drive t = out[0]; out[0] = out[i]; out[i] = t; }

    for (int i = 0; i < n; i++) {
        Drive *d = &out[i];
        int fd = open(d->dev, O_RDONLY);
        if (fd < 0) { dlog(d, "open %s: errno %d", d->dev, errno); }
        else {
            uint64_t sz = 0; uint32_t ss = 0; char ident[256] = "";
            int r1 = k_ioctl(fd, DIOCGMEDIASIZE, &sz);
            int r2 = k_ioctl(fd, DIOCGSECTORSIZE, &ss);
            int r3 = k_ioctl(fd, DIOCGIDENT, ident);
            ident[255] = 0;
            dlog(d, "DIOCGMEDIASIZE %d (%llu)  DIOCGSECTORSIZE %d (%u)  DIOCGIDENT %d (%s)", r1, (unsigned long long)sz, r2, ss, r3, ident);
            if (r1 == 0) d->bytes = sz;
            if (r2 == 0) d->sector = ss;
            if (r3 == 0 && ident[0]) snprintf(d->serial, sizeof d->serial, "%s", ident);
            close(fd);
        }
        if (!d->sector) d->sector = 512;
        find_pass(d, d->dev + 5);
        probe_cam(d);
        envf("drive %s (%s): %s / %s, %llu bytes, bus %d, smart %d attrs", d->dev, d->role, d->model, d->serial,
             (unsigned long long)d->bytes, d->bus, d->nattr);
    }
    return n;
}

int drive_smart_refresh(Drive *d) {
    if (!d->pass[0] || d->bus == BUS_UNKNOWN) return -1;
    int fd = open(d->pass, O_RDWR);
    if (fd < 0) return -errno;
    d->nattr = 0; d->smart_read = 0; d->smart_status = SMART_UNKNOWN;
    smart_read_all(d, fd);
    close(fd);
    return d->smart_read ? 0 : -1;
}

/* ------------------------------------------------------------------ */
/* raw reads                                                            */

int drive_raw_open(const Drive *d) {
    int fd = open(d->dev, O_RDONLY);
    return fd < 0 ? -errno : fd;
}

int drive_raw_read(int h, uint64_t off, void *buf, uint32_t len, double *ms) {
    double t0 = plat_now();
    ssize_t r = pread(h, buf, len, (off_t)off);
    *ms = (plat_now() - t0) * 1000.0;
    if (r < 0) return -errno;
    if ((uint32_t)r != len) return -EIO;
    return 0;
}

void drive_raw_close(int h) { if (h >= 0) close(h); }
