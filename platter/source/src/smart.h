#pragma once
#include "drive.h"

enum { HEALTH_UNKNOWN = 0, HEALTH_GOOD, HEALTH_WATCH, HEALTH_FAILING };

typedef struct {
    int level;                 // HEALTH_*
    int nreason;
    char reason[6][96];        // short plain-language findings, worst first
    // Headline numbers (-1 = not reported)
    long long temp_c, hours, cycles, realloc, pending, uncorrect, crc, life_pct;
} Health;

const char *smart_attr_name(uint8_t id);
const SmartAttr *smart_find(const Drive *d, uint8_t id);
// scan_bad / scan_slow: results of a surface scan (or -1 if not run)
void health_eval(const Drive *d, int scan_bad, int scan_slow, Health *h);
const char *health_word(int level);

// Parse 512-byte SMART READ DATA + READ THRESHOLDS sectors into d->attr.
void smart_parse(Drive *d, const uint8_t *data, const uint8_t *thresh);
// Fill model/serial/firmware/size/rpm/smart flags from a 512-byte ATA IDENTIFY block.
void ata_ident_parse(Drive *d, const uint8_t *ident);
