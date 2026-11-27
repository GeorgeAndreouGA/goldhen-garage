#include <stdio.h>
#include <string.h>
#include "smart.h"

static const struct { uint8_t id; const char *name; } names[] = {
    {1, "Read error rate"}, {2, "Throughput"}, {3, "Spin-up time"}, {4, "Start/stop count"},
    {5, "Reallocated sectors"}, {7, "Seek error rate"}, {8, "Seek time"}, {9, "Power-on hours"},
    {10, "Spin retries"}, {11, "Calibration retries"}, {12, "Power cycles"},
    {170, "Reserved blocks"}, {171, "Program fails"}, {172, "Erase fails"}, {173, "Wear leveling"},
    {174, "Unexpected power loss"}, {177, "Wear leveling count"}, {179, "Used reserved blocks"},
    {180, "Unused reserved blocks"}, {181, "Program fails"}, {182, "Erase fails"},
    {183, "SATA downshifts"}, {184, "End-to-end errors"}, {187, "Reported uncorrectable"},
    {188, "Command timeouts"}, {189, "High fly writes"}, {190, "Airflow temperature"},
    {191, "G-sense errors"}, {192, "Power-off retracts"}, {193, "Load cycles"},
    {194, "Temperature"}, {195, "ECC recovered"}, {196, "Reallocation events"},
    {197, "Pending sectors"}, {198, "Offline uncorrectable"}, {199, "Interface CRC errors"},
    {200, "Write error rate"}, {202, "Life used"}, {206, "Flying height"}, {220, "Disk shift"},
    {222, "Loaded hours"}, {223, "Load retries"}, {224, "Load friction"}, {226, "Load-in time"},
    {230, "Head amplitude"}, {231, "Life left"}, {232, "Spare available"}, {233, "Media wearout"},
    {234, "Average erase count"}, {235, "Good block count"}, {240, "Head flying hours"},
    {241, "Total LBAs written"}, {242, "Total LBAs read"}, {254, "Free fall events"},
};

const char *smart_attr_name(uint8_t id) {
    for (size_t i = 0; i < sizeof names / sizeof names[0]; i++) if (names[i].id == id) return names[i].name;
    return "Vendor specific";
}

const SmartAttr *smart_find(const Drive *d, uint8_t id) {
    for (int i = 0; i < d->nattr; i++) if (d->attr[i].id == id) return &d->attr[i];
    return NULL;
}

const char *health_word(int level) {
    switch (level) {
    case HEALTH_GOOD: return "HEALTHY";
    case HEALTH_WATCH: return "WATCH IT";
    case HEALTH_FAILING: return "FAILING";
    default: return "NO DATA";
    }
}

static long long raw_of(const Drive *d, uint8_t id) {
    const SmartAttr *a = smart_find(d, id);
    return a ? (long long)a->raw : -1;
}

static void add_s(Health *h, int level, const char *text) {
    if (level > h->level) h->level = level;
    if (h->nreason >= 6) return;
    snprintf(h->reason[h->nreason++], sizeof h->reason[0], "%s", text);
}

static void add(Health *h, int level, const char *fmt, long long v) {
    char buf[96];
    snprintf(buf, sizeof buf, fmt, v);
    add_s(h, level, buf);
}

void health_eval(const Drive *d, int scan_bad, int scan_slow, Health *h) {
    memset(h, 0, sizeof *h);
    h->temp_c = h->hours = h->cycles = h->realloc = h->pending = h->uncorrect = h->crc = h->life_pct = -1;
    if (d->smart_read) {
        h->level = HEALTH_GOOD;
        h->realloc = raw_of(d, 5);
        h->pending = raw_of(d, 197);
        long long u198 = raw_of(d, 198), u187 = raw_of(d, 187);
        h->uncorrect = u198 > u187 ? u198 : u187;
        h->crc = raw_of(d, 199);
        h->hours = raw_of(d, 9);
        if (h->hours >= 0) h->hours &= 0xFFFFFFFF;   // some drives pack extra data in the top bytes
        h->cycles = raw_of(d, 12);
        const SmartAttr *t = smart_find(d, 194);
        if (!t) t = smart_find(d, 190);
        if (t) h->temp_c = t->raw_bytes[0];
        const SmartAttr *life = smart_find(d, 231);
        if (!life) life = smart_find(d, 233);
        if (!life) life = smart_find(d, 177);
        if (life && d->rpm == 1) h->life_pct = life->value > 100 ? 100 : life->value;

        if (d->smart_status == SMART_FAILING) add_s(h, HEALTH_FAILING, "The drive's own self-check says it is failing");
        for (int i = 0; i < d->nattr; i++) {
            const SmartAttr *a = &d->attr[i];
            if (a->thresh && a->value <= a->thresh && (a->flags & 1)) {
                char buf[96];
                snprintf(buf, sizeof buf, "%s is past the maker's failure limit", smart_attr_name(a->id));
                add_s(h, HEALTH_FAILING, buf);
            }
        }
        if (h->pending > 0) add(h, h->pending > 8 ? HEALTH_FAILING : HEALTH_WATCH, "%lld sectors are waiting to be remapped", h->pending);
        if (h->uncorrect > 0) add(h, h->uncorrect > 8 ? HEALTH_FAILING : HEALTH_WATCH, "%lld reads could not be recovered", h->uncorrect);
        if (h->realloc > 0) add(h, h->realloc > 100 ? HEALTH_FAILING : HEALTH_WATCH, "%lld sectors have already been swapped for spares", h->realloc);
        long long spin = raw_of(d, 10);
        if (spin > 0) add(h, HEALTH_WATCH, "The motor needed %lld retries to spin up", spin);
        if (h->life_pct >= 0 && h->life_pct < 10) add(h, HEALTH_FAILING, "Only %lld%% of the flash life is left", h->life_pct);
        else if (h->life_pct >= 0 && h->life_pct < 30) add(h, HEALTH_WATCH, "%lld%% of the flash life is left", h->life_pct);
        if (h->temp_c >= 60) add(h, HEALTH_WATCH, "Running hot at %lld\xC2\xB0""C", h->temp_c);
        if (h->crc > 0) add(h, HEALTH_GOOD, "%lld cable/link errors (usually the cable or USB port, not the disk)", h->crc);
    }
    if (scan_bad > 0) add(h, HEALTH_FAILING, "The surface scan hit %lld unreadable areas", scan_bad);
    else if (scan_slow > 0) add(h, HEALTH_WATCH, "The surface scan found %lld slow areas", scan_slow);
    if (h->level == HEALTH_UNKNOWN && scan_bad == 0 && scan_slow == 0) {
        h->level = HEALTH_GOOD;
        add_s(h, HEALTH_GOOD, "No SMART data, but every area of the disk read cleanly");
    }
    if (h->level == HEALTH_GOOD && d->smart_read) {
        // lead with the all-clear; anything listed after it is informational
        if (h->nreason >= 6) h->nreason = 5;
        memmove(h->reason[1], h->reason[0], sizeof h->reason[0] * h->nreason);
        snprintf(h->reason[0], sizeof h->reason[0], "No warning signs in SMART");
        h->nreason++;
    } else if (h->level == HEALTH_GOOD && h->nreason == 0) add_s(h, HEALTH_GOOD, "No warning signs in SMART");
    if (h->level == HEALTH_UNKNOWN && h->nreason == 0) add_s(h, HEALTH_UNKNOWN, "SMART could not be read. Run a surface scan instead");
}

static void ata_string(char *out, size_t out_sz, const uint8_t *ident, int word0, int nwords) {
    size_t n = 0;
    for (int w = 0; w < nwords && n + 2 < out_sz; w++) {
        out[n++] = ident[(word0 + w) * 2 + 1];
        out[n++] = ident[(word0 + w) * 2];
    }
    out[n] = 0;
    while (n > 0 && (out[n - 1] == ' ' || out[n - 1] == 0)) out[--n] = 0;
    size_t s = 0;
    while (out[s] == ' ') s++;
    if (s) memmove(out, out + s, n - s + 1);
}

static uint16_t W(const uint8_t *id, int w) { return id[w * 2] | (id[w * 2 + 1] << 8); }

void ata_ident_parse(Drive *d, const uint8_t *id) {
    ata_string(d->serial, sizeof d->serial, id, 10, 10);
    ata_string(d->firmware, sizeof d->firmware, id, 23, 4);
    ata_string(d->model, sizeof d->model, id, 27, 20);
    uint16_t w82 = W(id, 82), w85 = W(id, 85), w83 = W(id, 83);
    if (w82 != 0xFFFF) d->smart_supported = w82 & 1;
    if (w85 != 0xFFFF) d->smart_enabled = w85 & 1;
    uint64_t sectors = (uint64_t)W(id, 60) | ((uint64_t)W(id, 61) << 16);
    if (w83 & (1 << 10)) {
        uint64_t s48 = (uint64_t)W(id, 100) | ((uint64_t)W(id, 101) << 16) | ((uint64_t)W(id, 102) << 32) | ((uint64_t)W(id, 103) << 48);
        if (s48) sectors = s48;
    }
    uint32_t lss = 512;
    uint16_t w106 = W(id, 106);
    if ((w106 & 0xC000) == 0x4000 && (w106 & (1 << 12))) lss = 2u * ((uint32_t)W(id, 117) | ((uint32_t)W(id, 118) << 16));
    if (!d->bytes && sectors) d->bytes = sectors * lss;
    uint16_t rot = W(id, 217);
    if (rot == 1) d->rpm = 1; else if (rot >= 0x401 && rot < 0xFFFF) d->rpm = rot;
    d->ident_ok = d->model[0] != 0;
}

void smart_parse(Drive *d, const uint8_t *data, const uint8_t *th) {
    d->nattr = 0;
    for (int i = 0; i < 30; i++) {
        const uint8_t *e = data + 2 + i * 12;
        if (!e[0]) continue;
        SmartAttr *a = &d->attr[d->nattr++];
        a->id = e[0];
        a->flags = e[1] | (e[2] << 8);
        a->value = e[3];
        a->worst = e[4];
        memcpy(a->raw_bytes, e + 5, 6);
        a->raw = 0;
        for (int k = 5; k >= 0; k--) a->raw = (a->raw << 8) | e[5 + k];
        a->thresh = 0;
        if (th) for (int j = 0; j < 30; j++) if (th[2 + j * 12] == a->id) { a->thresh = th[3 + j * 12]; break; }
        if (d->nattr >= MAX_ATTRS) break;
    }
    d->smart_read = d->nattr > 0;
}
