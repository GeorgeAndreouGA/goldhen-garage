#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include "report.h"
#include "smart.h"
#include "scan.h"
#include "platform.h"

static void write_drive(FILE *f, const Drive *d, int idx) {
    const Scan *s = &g_scan;
    int has_scan = s->drive == idx && (s->n_done > 0);
    Health h;
    health_eval(d, has_scan ? s->n_bad : -1, has_scan ? s->n_slow + s->n_vslow : -1, &h);
    fprintf(f, "\n== %s: %s ==\n", d->role, d->model[0] ? d->model : "(unknown model)");
    fprintf(f, "Device %s   pass %s   bus %s\n", d->dev, d->pass[0] ? d->pass : "-",
            d->bus == BUS_ATA ? "ATA" : d->bus == BUS_SCSI_SAT ? "SCSI/SAT" : d->bus == BUS_SIM ? "sim" : "unknown");
    fprintf(f, "Serial %s   Firmware %s   Size %.1f GB   Sector %u   %s\n", d->serial, d->firmware, d->bytes / 1e9, d->sector,
            d->rpm == 1 ? "SSD" : d->rpm ? "HDD" : "");
    fprintf(f, "Verdict: %s\n", health_word(h.level));
    for (int i = 0; i < h.nreason; i++) fprintf(f, "  - %s\n", h.reason[i]);
    if (d->smart_read) {
        fprintf(f, "\n  ID  Attribute                    Value Worst Thresh  Raw\n");
        for (int i = 0; i < d->nattr; i++) {
            const SmartAttr *a = &d->attr[i];
            fprintf(f, "  %3u %-28s %5u %5u %6u  %llu\n", a->id, smart_attr_name(a->id), a->value, a->worst, a->thresh, (unsigned long long)a->raw);
        }
    } else fprintf(f, "SMART: not available\n");
    if (has_scan) {
        fprintf(f, "\nSurface scan (%s, %s): %d of %d areas read. ok %d, slow %d, very slow %d, unreadable %d. %.1f GB read in %.0f s.\n",
                s->mode == SCAN_FULL ? "full" : "quick", s->running ? "in progress" : s->finished ? "finished" : "stopped",
                s->n_done, SCAN_CELLS, s->n_ok, s->n_slow, s->n_vslow, s->n_bad, s->bytes_read / 1e9,
                (s->running ? plat_now() : s->t_end) - s->t_start);
        for (int c = 0; c < SCAN_CELLS; c++)
            if (s->state[c] >= CELL_SLOW)
                fprintf(f, "  area %4d at %7.2f GB: %s, slowest read %.0f ms\n", c, (double)c * (d->bytes / SCAN_CELLS) / 1e9,
                        s->state[c] == CELL_BAD ? "UNREADABLE" : s->state[c] == CELL_VSLOW ? "very slow" : "slow", s->worst_ms[c]);
    }
    fprintf(f, "\nProbe log:\n%s", d->probe_log);
}

int report_write(const Drive *drives, int n, const Mount *m, int nm, char *out_path, int out_sz) {
    LocalTime t;
    plat_localtime(&t);
    char name[64];
    snprintf(name, sizeof name, "platter-report-%04d%02d%02d-%02d%02d.txt", t.year, t.month, t.day, t.hour, t.minute);
    // Prefer a USB stick so the report can be read on a PC.
    const char *dirs[] = { "/mnt/usb0", "/mnt/usb1", plat_data_dir() };
    for (int i = 0; i < 3; i++) {
        struct stat st;
        if (stat(dirs[i], &st) != 0) continue;
        char path[256];
        snprintf(path, sizeof path, "%s/%s", dirs[i], name);
        FILE *f = fopen(path, "w");
        if (!f) continue;
        fprintf(f, "Platter drive report  %04d-%02d-%02d %02d:%02d\n", t.year, t.month, t.day, t.hour, t.minute);
        fprintf(f, "Access: %s\n", plat_jailbreak_note());
        for (int k = 0; k < n; k++) write_drive(f, &drives[k], k);
        fprintf(f, "\n== Storage ==\n");
        for (int k = 0; k < nm; k++)
            fprintf(f, "  %-26s %-28s %-8s %8.2f GB free of %8.2f GB\n", m[k].on, m[k].from, m[k].type, m[k].avail / 1073741824.0, m[k].total / 1073741824.0);
        fprintf(f, "\n== Environment ==\n%s", drive_env_log());
        fclose(f);
        snprintf(out_path, out_sz, "%s", path);
        return 0;
    }
    return -1;
}
