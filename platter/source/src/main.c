// Platter: an on-console drive health checker for the PS4.
// Health / Surface / SMART / Storage, drawn by the CPU into a 1080p framebuffer.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <ctype.h>

#include "platform.h"
#include "gfx.h"
#include "drive.h"
#include "smart.h"
#include "scan.h"
#include "report.h"

#define VERSION "1.00"

/* ---------------- palette ---------------- */
#define BG      0xFF0E0E0Du
#define PANEL   0xFF181816u
#define LINE    0xFF2B2A27u
#define LINE2   0xFF3A3834u
#define INK     0xFFEDE8DEu
#define INK2    0xFFA19C92u
#define INK3    0xFF67635Bu
#define ACCENT  0xFFFF6B2Cu
#define AMBER   0xFFF2B33Du
#define RED     0xFFE8473Au
#define GREEN   0xFFA9D49Cu

#define MX 96                 // side margin
#define RIGHT (SCREEN_W - MX)

/* ---------------- fonts ---------------- */
static Font *f_mono14, *f_mono16, *f_mono20, *f_mono24, *f_mark, *f_num64;
static Font *f_cond26, *f_cond30, *f_cond44, *f_verdict;

/* ---------------- state ---------------- */
static uint32_t *C;
static Drive g_drv[MAX_DRIVES];
static int g_nd, g_sel;
static Mount g_mnt[MAX_MOUNTS];
static int g_nm;
enum { TAB_HEALTH, TAB_SURFACE, TAB_SMART, TAB_STORAGE, NTABS };
static const char *TAB_NAMES[NTABS] = { "HEALTH", "SURFACE", "SMART", "STORAGE" };
static int g_tab;
static int g_scroll[NTABS];
static char g_toast[200];
static double g_toast_until;
static double g_full_armed;   // time □ was first pressed

static void toast(const char *msg, double secs) {
    snprintf(g_toast, sizeof g_toast, "%s", msg);
    g_toast_until = plat_now() + secs;
}

/* ---------------- drawing helpers ---------------- */

static void text(Font *f, int x, int y, const char *s, uint32_t c) { draw_text(C, f, x, y, s, c); }
static void text_r(Font *f, int xr, int y, const char *s, uint32_t c) { draw_text(C, f, xr - text_width(f, s), y, s, c); }
// Draw so the baseline sits at by
static void text_b(Font *f, int x, int by, const char *s, uint32_t c) { draw_text(C, f, x, by - font_ascent(f), s, c); }
static void label(int x, int y, const char *s, uint32_t c) { draw_text_t(C, f_mono14, x, y, s, c, 2, 0); }
static int  label_w(const char *s) { return text_width_t(f_mono14, s, 2); }
static void hline(int x, int y, int w, uint32_t c) { fill_rect(C, x, y, w, 1, c); }
static void vline(int x, int y, int h, uint32_t c) { fill_rect(C, x, y, 1, h, c); }
static void frame(int x, int y, int w, int h, uint32_t c) { hline(x, y, w, c); hline(x, y + h - 1, w, c); vline(x, y, h, c); vline(x + w - 1, y, h, c); }

static uint32_t lerp_col(uint32_t a, uint32_t b, float t) {
    if (t < 0) t = 0; if (t > 1) t = 1;
    int r = (int)(((a >> 16) & 255) + ((int)((b >> 16) & 255) - (int)((a >> 16) & 255)) * t);
    int g = (int)(((a >> 8) & 255) + ((int)((b >> 8) & 255) - (int)((a >> 8) & 255)) * t);
    int bl = (int)((a & 255) + ((int)(b & 255) - (int)(a & 255)) * t);
    return 0xFF000000u | (r << 16) | (g << 8) | bl;
}
static uint32_t alpha(uint32_t c, int a) { return (c & 0xFFFFFF) | ((uint32_t)a << 24); }

static void fmt_int(char *out, size_t sz, long long v) {
    char tmp[32];
    snprintf(tmp, sizeof tmp, "%lld", v < 0 ? -v : v);
    int len = (int)strlen(tmp), o = 0;
    if (v < 0 && o < (int)sz - 1) out[o++] = '-';
    for (int i = 0; i < len && o < (int)sz - 2; i++) {
        out[o++] = tmp[i];
        if ((len - i - 1) % 3 == 0 && i != len - 1) out[o++] = ',';
    }
    out[o] = 0;
}

static void fmt_bytes(char *out, size_t sz, double b) {
    if (b >= 1e12) snprintf(out, sz, "%.2f TB", b / 1e12);
    else if (b >= 1e9) snprintf(out, sz, "%.1f GB", b / 1e9);
    else if (b >= 1e6) snprintf(out, sz, "%.0f MB", b / 1e6);
    else if (b >= 1e3) snprintf(out, sz, "%.0f KB", b / 1e3);
    else snprintf(out, sz, "0 MB");
}

static void fmt_dur(char *out, size_t sz, double s) {
    if (s < 0) s = 0;
    long t = (long)(s + 0.5);
    if (t >= 3600) snprintf(out, sz, "%ldh %02ldm", t / 3600, t / 60 % 60);
    else snprintf(out, sz, "%02ld:%02ld", t / 60, t % 60);
}

// Big monospaced numbers: a full-width comma looks gappy, so commas get a
// narrow slot. Returns the drawn width.
static int draw_num(Font *f, int x, int by, const char *s, uint32_t c) {
    for (const char *p = s; *p; p++)
        if ((unsigned char)*p >= 0x80) { text_b(f, x, by, s, c); return text_width(f, s); }
    int x0 = x;
    for (const char *p = s; *p; p++) {
        char ch[2] = { *p, 0 };
        int cw = text_width(f, ch);
        if (*p == ',') { text_b(f, x - cw * 3 / 10, by, ch, c); x += cw * 2 / 5; }
        else { text_b(f, x, by, ch, c); x += cw; }
    }
    return x - x0;
}

/* PlayStation face-button glyphs, drawn as outlines so they sit with the type */
enum { G_CROSS, G_CIRCLE, G_SQUARE, G_TRIANGLE };
static void glyph(int cx, int cy, int kind, uint32_t c) {
    draw_ring(C, cx, cy, 13, 1.6f, alpha(c, 150));
    switch (kind) {
    case G_CROSS: draw_line(C, cx - 5, cy - 5, cx + 5, cy + 5, 2, c); draw_line(C, cx - 5, cy + 5, cx + 5, cy - 5, 2, c); break;
    case G_CIRCLE: draw_ring(C, cx, cy, 5.5f, 2, c); break;
    case G_SQUARE: frame(cx - 5, cy - 5, 11, 11, c); frame(cx - 4, cy - 4, 9, 9, c); break;
    case G_TRIANGLE:
        draw_line(C, cx, cy - 6, cx + 6.5f, cy + 4.5f, 2, c);
        draw_line(C, cx + 6.5f, cy + 4.5f, cx - 6.5f, cy + 4.5f, 2, c);
        draw_line(C, cx - 6.5f, cy + 4.5f, cx, cy - 6, 2, c);
        break;
    }
}
static int keycap(int x, int cy, const char *s, uint32_t c) {
    int w = text_width(f_mono14, s) + 16;
    fill_round_rect(C, x, cy - 12, w, 24, 5, alpha(c, 40));
    text(f_mono14, x + 8, cy - 9, s, c);
    return w;
}

// Hint at the footer: returns the x where the next hint (to its left) ends.
static int hint(int xr, int kind, const char *what) {
    int w = text_width(f_mono16, what);
    text(f_mono16, xr - w, 1032, what, INK2);
    glyph(xr - w - 24, 1043, kind, INK2);
    return xr - w - 24 - 13 - 34;
}
static int hint_key(int xr, const char *key, const char *what) {
    int w = text_width(f_mono16, what);
    text(f_mono16, xr - w, 1032, what, INK2);
    int kw = text_width(f_mono14, key) + 16;
    keycap(xr - w - 10 - kw, 1043, key, INK2);
    return xr - w - 10 - kw - 34;
}

/* ---------------- header & footer ---------------- */

static void draw_mark(int cx, int cy) {
    // A platter seen from above, with a read arm. While scanning, the head
    // travels from the outer edge inwards with the scan.
    draw_ring(C, cx, cy, 21, 2, INK);
    draw_ring(C, cx, cy, 13, 1, INK3);
    fill_circle(C, cx, cy, 3.2f, INK);
    float px = cx + 27, py = cy - 20;          // arm pivot
    float r;
    if (g_scan.running) r = 20 - 12 * (float)g_scan.cur / SCAN_CELLS;
    else r = 26;                                // parked off the platter
    // head sits on a circle of radius r around the spindle, along the arc the arm sweeps
    float best = 0, bd = 1e9;
    for (float a = -3.14f; a < 3.14f; a += 0.02f) {
        float hx = cx + r * cosf(a), hy = cy + r * sinf(a);
        float d = fabsf(hypotf(hx - px, hy - py) - 30);
        if (d < bd && hy > py) { bd = d; best = a; }
    }
    float hx = cx + r * cosf(best), hy = cy + r * sinf(best);
    draw_line(C, px, py, hx, hy, 2.4f, INK2);
    fill_circle(C, px, py, 3.5f, INK2);
    fill_circle(C, hx, hy, 3.2f, g_scan.running ? ACCENT : INK2);
}

static void draw_header(void) {
    draw_mark(MX + 22, 74);
    draw_text_t(C, f_mark, MX + 70, 58, "PLATTER", INK, 6, 0);
    int wx = MX + 70 + text_width_t(f_mark, "PLATTER", 6) + 18;
    text(f_mono16, wx, 66, "drive health  v" VERSION, INK3);

    int x = RIGHT;
    x -= keycap(x - (text_width(f_mono14, "R1") + 16), 78, "R1", INK3) ;
    x -= 28;
    for (int i = NTABS - 1; i >= 0; i--) {
        int w = text_width_t(f_mono20, TAB_NAMES[i], 3);
        x -= w;
        draw_text_t(C, f_mono20, x, 64, TAB_NAMES[i], i == g_tab ? INK : INK3, 3, 0);
        if (i == g_tab) fill_rect(C, x, 104, w, 3, ACCENT);
        x -= 44;
    }
    x += 44 - 28;
    keycap(x - (text_width(f_mono14, "L1") + 16), 78, "L1", INK3);
    hline(MX, 120, SCREEN_W - 2 * MX, LINE);
}

static void draw_footer(void) {
    hline(MX, 1004, SCREEN_W - 2 * MX, LINE);
    char st[200];
    if (g_scan.running) {
        double p = (double)g_scan.n_done / SCAN_CELLS;
        snprintf(st, sizeof st, "%s scan of %s  %.0f%%", g_scan.mode == SCAN_FULL ? "Full" : "Quick",
                 g_scan.drive >= 0 && g_scan.drive < g_nd ? g_drv[g_scan.drive].dev : "?", p * 100);
        fill_circle(C, MX + 5, 1043, 4.5f, (int)(plat_now() * 2) % 2 ? ACCENT : alpha(ACCENT, 90));
        text(f_mono16, MX + 20, 1032, st, INK2);
    } else {
        snprintf(st, sizeof st, "%s", plat_jailbroken() ? "Read-only. Nothing on your drives is changed." : plat_jailbreak_note());
        text(f_mono16, MX, 1032, st, plat_jailbroken() ? INK3 : AMBER);
    }
    int x = RIGHT;
    x = hint(x, G_CROSS, "Save report");
    if (g_scan.running) x = hint(x, G_CIRCLE, "Stop scan");
    else { x = hint(x, G_SQUARE, "Full scan"); x = hint(x, G_TRIANGLE, "Quick scan"); }
    if (g_nd > 1 && !g_scan.running) x = hint_key(x, "\xE2\x86\x90 \xE2\x86\x92", "Drive");
    (void)x;
}

static void draw_toast(void) {
    if (plat_now() > g_toast_until) return;
    int w = text_width(f_mono20, g_toast) + 64;
    int x = (SCREEN_W - w) / 2, y = 924;
    fill_rect(C, x, y, w, 56, PANEL);
    frame(x, y, w, 56, LINE2);
    fill_rect(C, x, y, 4, 56, ACCENT);
    text(f_mono20, x + 34, y + 15, g_toast, INK);
}

/* ---------------- shared bits ---------------- */

static uint32_t level_col(int level) {
    return level == HEALTH_GOOD ? GREEN : level == HEALTH_WATCH ? AMBER : level == HEALTH_FAILING ? RED : INK2;
}

static int scan_for(int idx) { return g_scan.drive == idx && (g_scan.n_done > 0 || g_scan.running || g_scan.fatal); }

static void current_health(Health *h) {
    int s = scan_for(g_sel) && (g_scan.finished || g_scan.n_done > 0);
    health_eval(&g_drv[g_sel], s ? g_scan.n_bad : -1, s ? g_scan.n_slow + g_scan.n_vslow : -1, h);
}

static void spec_line(const Drive *d, char *out, size_t sz) {
    char size[32] = "size unknown";
    if (d->bytes) fmt_bytes(size, sizeof size, (double)d->bytes);
    char kind[32] = "";
    if (d->rpm == 1) snprintf(kind, sizeof kind, "SSD");
    else if (d->rpm > 1) snprintf(kind, sizeof kind, "HDD %d rpm", d->rpm);
    else snprintf(kind, sizeof kind, "%s", d->bus == BUS_SCSI_SAT ? "USB" : "Disk");
    snprintf(out, sz, "%s  \xC2\xB7  %s  \xC2\xB7  %s", size, kind, d->dev);
}

static uint32_t cell_col(int c, float lo, float hi) {
    switch (g_scan.state[c]) {
    case CELL_OK: {
        float t = hi > lo ? (g_scan.mbps[c] - lo) / (hi - lo) : 0.5f;
        return lerp_col(0xFF35332Fu, 0xFF9A958Bu, t);
    }
    case CELL_SLOW: return 0xFFC4602Fu;
    case CELL_VSLOW: return ACCENT;
    case CELL_BAD: return RED;
    }
    return 0;
}

// The surface map at any scale. pitch = cell + gap.
static void draw_map(int x0, int y0, int cell, int pitch, int show_head) {
    float lo = (float)g_scan.mbps_min, hi = (float)g_scan.mbps_max;
    int have = g_scan.drive == g_sel;
    for (int c = 0; c < SCAN_CELLS; c++) {
        int x = x0 + (c % SCAN_COLS) * pitch, y = y0 + (c / SCAN_COLS) * pitch;
        if (!have || g_scan.state[c] == CELL_EMPTY) {
            int d = cell >= 10 ? 2 : 1;
            fill_rect(C, x + cell / 2 - d / 2, y + cell / 2 - d / 2, d, d, alpha(INK3, 160));
            continue;
        }
        fill_rect(C, x, y, cell, cell, cell_col(c, lo, hi));
        if (g_scan.state[c] == CELL_BAD && cell >= 10) {
            draw_line(C, x + 3, y + 3, x + cell - 3, y + cell - 3, 1.5f, BG);
            draw_line(C, x + 3, y + cell - 3, x + cell - 3, y + 3, 1.5f, BG);
        }
    }
    if (show_head && have && g_scan.running) {
        int c = g_scan.cur;
        int x = x0 + (c % SCAN_COLS) * pitch, y = y0 + (c / SCAN_COLS) * pitch;
        int on = (int)(plat_now() * 6) % 2;
        fill_rect(C, x, y, cell, cell, on ? ACCENT : alpha(ACCENT, 120));
        frame(x - 3, y - 3, cell + 6, cell + 6, INK);
    }
}

/* ---------------- HEALTH ---------------- */

typedef struct { const char *label; long long v; const char *unit; const char *sub; uint32_t col; int is_temp; } Tile;

static void draw_tile(int x, int y, int w, int h, const Tile *t) {
    (void)h;
    label(x + 28, y + 26, t->label, INK3);
    char num[32];
    if (t->v < 0) snprintf(num, sizeof num, "\xE2\x80\x94");
    else fmt_int(num, sizeof num, t->v);
    int by = y + 120;
    int nw = draw_num(f_num64, x + 26, by, num, t->v < 0 ? INK3 : t->col);
    if (t->v >= 0 && t->unit) text_b(f_mono24, x + 26 + nw + 10, by, t->unit, INK2);
    if (t->is_temp) {
        // a 20..70 °C scale with ticks; the marker shows where the drive is
        int sx = x + 28, sw = w - 56, sy = y + 150;
        hline(sx, sy, sw, LINE2);
        for (int k = 0; k <= 10; k++) vline(sx + sw * k / 10, sy - (k % 5 ? 3 : 7), k % 5 ? 3 : 7, LINE2);
        fill_rect(C, sx + sw * 8 / 10, sy - 1, sw * 2 / 10, 3, alpha(RED, 120));
        if (t->v >= 0) {
            float p = (t->v - 20) / 50.0f; if (p < 0) p = 0; if (p > 1) p = 1;
            int mx = sx + (int)(sw * p);
            fill_rect(C, mx - 1, sy - 12, 3, 16, ACCENT);
        }
        text(f_mono14, sx, sy + 10, "20", INK3);
        text_r(f_mono14, sx + sw, sy + 10, "70\xC2\xB0", INK3);
    } else if (t->sub) text(f_mono16, x + 28, y + 146, t->sub, INK2);
}

static void draw_health(void) {
    if (g_nd == 0) {
        label(MX, 170, "NO DRIVES", INK3);
        text(f_cond44, MX, 196, "No drive could be found", INK);
        text(f_cond26, MX, 262, "Platter needs GoldHEN so it can read the disk devices.", INK2);
        text(f_mono16, MX, 312, plat_jailbreak_note(), AMBER);
        text(f_mono16, MX, 340, "Press \xE2\x9C\x95 to save a report with what was tried, and send it to the developer.", INK3);
        return;
    }
    Drive *d = &g_drv[g_sel];
    Health h;
    current_health(&h);

    // ---- left column: identity + verdict
    char buf[256];
    snprintf(buf, sizeof buf, "DRIVE %02d OF %02d   %s", g_sel + 1, g_nd, d->role);
    for (char *p = buf; *p; p++) *p = (char)toupper((unsigned char)*p);
    label(MX, 166, buf, INK3);
    char model[64];
    text_ellipsize(f_cond44, d->model[0] ? d->model : "Unknown drive", model, sizeof model, 720);
    text(f_cond44, MX - 2, 190, model, INK);
    spec_line(d, buf, sizeof buf);
    text(f_mono20, MX, 254, buf, INK2);
    snprintf(buf, sizeof buf, "S/N %s   FW %s", d->serial[0] ? d->serial : "\xE2\x80\x94", d->firmware[0] ? d->firmware : "\xE2\x80\x94");
    text(f_mono16, MX, 286, buf, INK3);

    label(MX, 350, "VERDICT", INK3);
    uint32_t vc = level_col(h.level);
    fill_rect(C, MX, 378, 6, 132, vc);
    text_b(f_verdict, MX + 26, 506, health_word(h.level), vc);

    int ry = 552;
    for (int i = 0; i < h.nreason && i < 4; i++) {
        fill_rect(C, MX + 2, ry + 15, 10, 2, INK3);
        char r[120];
        text_ellipsize(f_cond26, h.reason[i], r, sizeof r, 700);
        text(f_cond26, MX + 26, ry, r, i == 0 ? INK : INK2);
        ry += 40;
    }

    // plain advice for the verdict
    static const char *advice[4][2] = {
        { "Nothing to judge yet.", "Run a quick scan to check how the disk reads." },
        { "Nothing to do.", "Check again every few months, or after a crash or freeze." },
        { "Back up your saves now.", "Run a full scan, then check again in a few weeks." },
        { "Back up your saves today.", "Plan to replace this drive before it stops working." },
    };
    int ay = ry + 24;
    if (ay < 700) ay = 700;
    label(MX, ay, "WHAT TO DO", INK3);
    text(f_cond30, MX, ay + 26, advice[h.level][0], INK);
    text(f_cond26, MX, ay + 68, advice[h.level][1], INK2);

    // how the data was obtained, stated plainly
    int sy = 914;
    hline(MX, sy - 20, 720, LINE);
    label(MX, sy, "SMART", INK3);
    if (d->smart_read)
        snprintf(buf, sizeof buf, "%d attributes via %s%s", d->nattr, d->bus == BUS_ATA ? "ATA" : "USB bridge (SAT)",
                 d->smart_status == SMART_OK ? ", self-check passed" : d->smart_status == SMART_FAILING ? ", self-check FAILED" : "");
    else if (!d->pass[0]) snprintf(buf, sizeof buf, "not reachable on this console (no pass-through device)");
    else if (d->ident_ok && !d->smart_supported) snprintf(buf, sizeof buf, "the drive says it does not support SMART");
    else snprintf(buf, sizeof buf, "the drive did not answer the SMART request");
    text(f_mono16, MX + 100, sy - 1, buf, d->smart_read ? INK2 : AMBER);
    label(MX, sy + 34, "SURFACE", INK3);
    if (scan_for(g_sel) && g_scan.fatal) snprintf(buf, sizeof buf, "could not open %s for reading (error %d)", d->dev, -g_scan.fatal);
    else if (scan_for(g_sel)) snprintf(buf, sizeof buf, "%s scan, %d of %d areas checked%s", g_scan.mode == SCAN_FULL ? "full" : "quick",
                                       g_scan.n_done, SCAN_CELLS, g_scan.running ? " (running)" : "");
    else snprintf(buf, sizeof buf, "not scanned yet");
    text(f_mono16, MX + 100, sy + 33, buf, INK2);

    // ---- right column: vital signs grid
    int gx = 900, gy = 160, cw = (RIGHT - gx) / 3, ch = 196;
    int ssd = d->rpm == 1;
    char hours_sub[48] = "", cyc_sub[48] = "since new";
    if (h.hours >= 0) snprintf(hours_sub, sizeof hours_sub, "about %.1f years switched on", h.hours / 8766.0);
    Tile tiles[6] = {
        { "TEMPERATURE", h.temp_c, "\xC2\xB0""C", NULL, h.temp_c >= 60 ? AMBER : INK, 1 },
        { "POWER-ON TIME", h.hours, "h", hours_sub, INK, 0 },
        { "POWER CYCLES", h.cycles, NULL, cyc_sub, INK, 0 },
        { "REALLOCATED", h.realloc, "sectors", h.realloc == 0 ? "no spares used" : h.realloc > 0 ? "spares already used" : NULL,
          h.realloc > 100 ? RED : h.realloc > 0 ? AMBER : INK, 0 },
        { ssd ? "FLASH LIFE LEFT" : "PENDING", ssd ? h.life_pct : h.pending, ssd ? "%" : "sectors",
          ssd ? "reported by the drive" : (h.pending == 0 ? "nothing waiting" : h.pending > 0 ? "waiting to be remapped" : NULL),
          ssd ? (h.life_pct >= 0 && h.life_pct < 10 ? RED : h.life_pct >= 0 && h.life_pct < 30 ? AMBER : INK)
              : (h.pending > 8 ? RED : h.pending > 0 ? AMBER : INK), 0 },
        { "UNRECOVERABLE", h.uncorrect, "reads", h.uncorrect == 0 ? "none so far" : h.uncorrect > 0 ? "data could not be read" : NULL,
          h.uncorrect > 8 ? RED : h.uncorrect > 0 ? AMBER : INK, 0 },
    };
    label(gx, 140, "VITAL SIGNS", INK3);
    for (int i = 0; i < 6; i++) {
        int x = gx + (i % 3) * cw, y = gy + 16 + (i / 3) * ch;
        if (i % 3) vline(x, y + 18, ch - 36, LINE);
        if (i / 3) hline(x + (i % 3 ? 0 : 0), y, cw, LINE);
        draw_tile(x, y, cw, ch, &tiles[i]);
    }

    // ---- last scan mini-map
    int my = gy + 16 + 2 * ch + 40;
    hline(gx, my - 20, RIGHT - gx, LINE);
    label(gx, my, "SURFACE MAP", INK3);
    draw_map(gx, my + 30, 6, 7, 0);
    int sx = gx + SCAN_COLS * 7 + 48;
    if (!scan_for(g_sel)) {
        text(f_cond26, sx, my + 30, "Not scanned yet.", INK);
        glyph(sx + 13, my + 92, G_TRIANGLE, INK2);
        text(f_mono16, sx + 38, my + 81, "Quick scan, 1–2 min", INK2);
        glyph(sx + 13, my + 132, G_SQUARE, INK2);
        text(f_mono16, sx + 38, my + 121, "Full scan, reads it all", INK2);
    } else {
        struct { const char *n; int v; uint32_t c; } rows[4] = {
            { "Read fine", g_scan.n_ok, 0xFF7E796F }, { "Slow", g_scan.n_slow, 0xFFC4602F },
            { "Very slow", g_scan.n_vslow, ACCENT }, { "Unreadable", g_scan.n_bad, RED } };
        for (int i = 0; i < 4; i++) {
            int y = my + 32 + i * 40;
            fill_rect(C, sx, y + 3, 14, 14, rows[i].c);
            text(f_mono16, sx + 28, y, rows[i].n, INK2);
            char n[16]; fmt_int(n, sizeof n, rows[i].v);
            text_r(f_mono20, RIGHT, y - 2, n, rows[i].v && i ? rows[i].c : INK);
        }
    }
}

/* ---------------- SURFACE ---------------- */

static void draw_surface(void) {
    if (g_nd == 0) { draw_health(); return; }
    Drive *d = &g_drv[g_sel];
    const int X0 = MX + 84, Y0 = 200, CELL = 14, P = 17;
    char buf[200], a[32];
    double cell_b = d->bytes ? (double)d->bytes / SCAN_CELLS : 0;
    fmt_bytes(a, sizeof a, cell_b);
    snprintf(buf, sizeof buf, "%s   %d AREAS OF %s   READ ORDER \xE2\x86\x92 \xE2\x86\x93", d->model[0] ? d->model : d->dev, SCAN_CELLS, a);
    for (char *p = buf; *p; p++) *p = (char)toupper((unsigned char)*p);
    label(MX, 150, buf, INK3);

    // row offsets in the gutter
    for (int r = 0; r < SCAN_ROWS; r += 5) {
        char o[16];
        double gb = cell_b * SCAN_COLS * r / 1e9;
        if (gb >= 1000) snprintf(o, sizeof o, "%.2fT", gb / 1000); else snprintf(o, sizeof o, "%.0fG", gb);
        text_r(f_mono14, X0 - 18, Y0 + r * P - 1, o, INK3);
        hline(X0 - 12, Y0 + r * P + CELL / 2, 6, INK3);
    }
    draw_map(X0, Y0, CELL, P, 1);

    // speed trace under the map
    int gx = X0, gw = SCAN_COLS * P - 3, gy = 752, gh = 176;
    float top = g_scan.drive == g_sel && g_scan.mbps_max > 0 ? (float)g_scan.mbps_max * 1.15f : 150;
    float step = top > 400 ? 100 : top > 200 ? 50 : 25;
    label(MX, gy - 26, "READ SPEED", INK3);
    hline(gx, gy + gh, gw, LINE2);
    for (float v = step; v < top; v += step) {
        int y = gy + gh - (int)(gh * v / top);
        for (int x = gx; x < gx + gw; x += 6) fill_rect(C, x, y, 2, 1, LINE2);
        char s[16]; snprintf(s, sizeof s, "%.0f", v);
        text_r(f_mono14, X0 - 18, y - 9, s, INK3);
    }
    text_r(f_mono14, X0 - 18, gy + gh - 9, "MB/s", INK3);
    if (g_scan.drive == g_sel && g_scan.n_done > 1) {
        float prevx = -1, prevy = 0;
        for (int px = 0; px < gw; px += 2) {
            int c0 = px * SCAN_CELLS / gw, c1 = (px + 2) * SCAN_CELLS / gw;
            float m = 0; int any = 0, worst = 0;
            for (int c = c0; c < c1 && c < SCAN_CELLS; c++) {
                if (g_scan.state[c] == CELL_EMPTY) continue;
                if (g_scan.state[c] > worst) worst = g_scan.state[c];
                if (g_scan.mbps[c] > 0 && (!any || g_scan.mbps[c] < m)) m = g_scan.mbps[c];
                any = 1;
            }
            if (!any) { prevx = -1; continue; }
            float y = gy + gh - gh * (m / top);
            fill_rect(C, gx + px, (int)y, 2, gy + gh - (int)y, alpha(INK, 22));
            if (prevx >= 0) draw_line(C, prevx, prevy, gx + px, y, 1.6f, INK2);
            prevx = gx + px; prevy = y;
            if (worst >= CELL_SLOW) fill_rect(C, gx + px, gy + gh + 6, 2, 10, worst == CELL_BAD ? RED : ACCENT);
        }
    }

    // ---- right panel
    int rx = 1612;
    vline(rx - 36, 150, 820, LINE);
    int have = g_scan.drive == g_sel;
    label(rx, 150, "PROGRESS", INK3);
    double p = have ? (double)g_scan.n_done / SCAN_CELLS : 0;
    snprintf(buf, sizeof buf, "%.0f", p * 100);
    int pw = draw_num(f_num64, rx - 2, 242, buf, have ? INK : INK3);
    text_b(f_mono24, rx + pw + 6, 242, "%", INK2);
    snprintf(buf, sizeof buf, "%s", !have ? "NOT STARTED" : g_scan.fatal ? "FAILED" : g_scan.running ? (g_scan.mode ? "FULL SCAN" : "QUICK SCAN")
                                    : g_scan.finished ? "FINISHED" : "STOPPED");
    label(rx, 258, buf, have && g_scan.running ? ACCENT : INK2);
    fill_rect(C, rx, 286, RIGHT - rx, 3, LINE);
    fill_rect(C, rx, 286, (int)((RIGHT - rx) * p), 3, have && g_scan.running ? ACCENT : INK2);

    double el = have ? ((g_scan.running ? plat_now() : g_scan.t_end) - g_scan.t_start) : 0;
    double left = p > 0.002 && g_scan.running ? el * (1 - p) / p : 0;
    char e1[16], e2[16];
    fmt_dur(e1, sizeof e1, el); fmt_dur(e2, sizeof e2, left);
    label(rx, 320, "ELAPSED", INK3); text(f_mono24, rx, 342, have ? e1 : "\xE2\x80\x94", INK);
    label(rx + 110, 320, "LEFT", INK3); text(f_mono24, rx + 110, 342, have && g_scan.running ? e2 : "\xE2\x80\x94", INK);
    label(rx, 400, "SPEED NOW", INK3);
    snprintf(buf, sizeof buf, "%.0f MB/s", have && g_scan.running ? g_scan.mbps_now : 0.0);
    text(f_mono24, rx, 422, have && g_scan.running ? buf : "\xE2\x80\x94", INK);
    label(rx, 480, "DATA READ", INK3);
    fmt_bytes(buf, sizeof buf, have ? (double)g_scan.bytes_read : 0);
    text(f_mono24, rx, 502, have ? buf : "\xE2\x80\x94", INK);

    hline(rx, 566, RIGHT - rx, LINE);
    struct { const char *n; int v; uint32_t c; } rows[4] = {
        { "Read fine", have ? g_scan.n_ok : 0, 0xFF7E796F }, { "Slow", have ? g_scan.n_slow : 0, 0xFFC4602F },
        { "Very slow", have ? g_scan.n_vslow : 0, ACCENT }, { "Unreadable", have ? g_scan.n_bad : 0, RED } };
    for (int i = 0; i < 4; i++) {
        int y = 590 + i * 44;
        fill_rect(C, rx, y + 3, 14, 14, rows[i].c);
        text(f_mono16, rx + 26, y, rows[i].n, INK2);
        char n[16]; fmt_int(n, sizeof n, rows[i].v);
        text_r(f_mono20, RIGHT, y - 2, n, rows[i].v && i ? rows[i].c : INK);
    }
    text(f_mono14, rx, 774, "slow   over 150 ms per MB", INK3);
    text(f_mono14, rx, 796, "very slow   over 500 ms", INK3);

    if (have && g_scan.fatal) {
        text(f_mono16, rx, 846, "Could not open the disk", RED);
        snprintf(buf, sizeof buf, "%s  error %d", d->dev, -g_scan.fatal);
        text(f_mono16, rx, 870, buf, INK2);
    } else if (!have || (!g_scan.running && !g_scan.n_done)) {
        glyph(rx + 13, 862, G_TRIANGLE, INK2); text(f_mono16, rx + 36, 851, "Quick, 1–2 min", INK2);
        glyph(rx + 13, 902, G_SQUARE, INK2);
        double est = d->bytes / ((d->rpm == 1 ? 380.0 : 95.0) * 1e6);
        char e[16]; fmt_dur(e, sizeof e, est);
        snprintf(buf, sizeof buf, "Full, ~%s", e);
        text(f_mono16, rx + 36, 891, buf, INK2);
    }
}

/* ---------------- SMART ---------------- */

static int critical_id(uint8_t id) { return id == 5 || id == 10 || id == 187 || id == 196 || id == 197 || id == 198; }

static void draw_smart(void) {
    if (g_nd == 0) { draw_health(); return; }
    Drive *d = &g_drv[g_sel];
    char buf[200];
    snprintf(buf, sizeof buf, "%s   %s", d->model[0] ? d->model : d->dev, d->serial);
    for (char *p = buf; *p; p++) *p = (char)toupper((unsigned char)*p);
    label(MX, 150, buf, INK3);
    const char *st = d->smart_status == SMART_OK ? "SELF-CHECK PASSED" : d->smart_status == SMART_FAILING ? "SELF-CHECK FAILED" : "SELF-CHECK UNKNOWN";
    label(RIGHT - label_w(st), 150, st, d->smart_status == SMART_FAILING ? RED : d->smart_status == SMART_OK ? GREEN : INK3);

    if (!d->smart_read) {
        text(f_cond44, MX, 220, "No SMART data for this drive", INK);
        text(f_cond26, MX, 290, d->pass[0] ? "The drive did not answer the SMART request." : "The console does not expose a pass-through device for it.", INK2);
        text(f_cond26, MX, 330, "A surface scan still works and shows how well the disk reads.", INK2);
        return;
    }
    const int cID = MX, cName = MX + 76, cVal = 860, cWorst = 980, cTh = 1100, cBar = 1160, barW = 360;
    int y = 196;
    label(cID, y, "ID", INK3);
    label(cName, y, "ATTRIBUTE", INK3);
    label(cVal - label_w("VALUE"), y, "VALUE", INK3);
    label(cWorst - label_w("WORST"), y, "WORST", INK3);
    label(cTh - label_w("LIMIT"), y, "LIMIT", INK3);
    label(cBar, y, "HEADROOM", INK3);
    label(RIGHT - label_w("RAW"), y, "RAW", INK3);
    hline(MX, y + 30, RIGHT - MX, LINE2);
    const int pitch = 34, top = y + 40;
    int vis = (980 - top) / pitch;
    int maxs = d->nattr - vis; if (maxs < 0) maxs = 0;
    if (g_scroll[TAB_SMART] > maxs) g_scroll[TAB_SMART] = maxs;
    for (int k = 0; k < vis && g_scroll[TAB_SMART] + k < d->nattr; k++) {
        const SmartAttr *a = &d->attr[g_scroll[TAB_SMART] + k];
        int ry = top + k * pitch;
        int failing = a->thresh && a->value <= a->thresh;
        int warn = critical_id(a->id) && a->raw > 0;
        uint32_t nc = failing ? RED : warn ? AMBER : INK;
        if (failing || warn) fill_rect(C, MX - 24, ry + 6, 4, 20, nc);
        snprintf(buf, sizeof buf, "%3u", a->id); text(f_mono20, cID, ry + 2, buf, INK3);
        text(f_cond26, cName, ry, smart_attr_name(a->id), nc);
        if (a->flags & 1) label(cName + text_width(f_cond26, smart_attr_name(a->id)) + 12, ry + 8, "PRE-FAIL", INK3);
        snprintf(buf, sizeof buf, "%u", a->value); text_r(f_mono20, cVal, ry + 2, buf, INK);
        snprintf(buf, sizeof buf, "%u", a->worst); text_r(f_mono20, cWorst, ry + 2, buf, INK2);
        snprintf(buf, sizeof buf, "%u", a->thresh); text_r(f_mono20, cTh, ry + 2, buf, a->thresh ? INK2 : INK3);
        // headroom bar: value against the 1..max scale, with the limit marked
        float scale = a->value > 100 || a->worst > 100 ? 253.0f : 100.0f;
        int by = ry + 15;
        fill_rect(C, cBar, by, barW, 4, LINE);
        fill_rect(C, cBar, by, (int)(barW * a->value / scale), 4, failing ? RED : INK2);
        if (a->thresh) fill_rect(C, cBar + (int)(barW * a->thresh / scale) - 1, by - 6, 2, 16, ACCENT);
        // raw: temperatures are only the low byte, everything else as a number
        if (a->id == 194 || a->id == 190) snprintf(buf, sizeof buf, "%u\xC2\xB0""C", a->raw_bytes[0]);
        else fmt_int(buf, sizeof buf, (long long)a->raw);
        text_r(f_mono20, RIGHT, ry + 2, buf, warn || failing ? nc : INK);
        hline(MX, ry + pitch - 3, RIGHT - MX, alpha(LINE, 160));
    }
    if (d->nattr > vis) {
        snprintf(buf, sizeof buf, "%d\xE2\x80\x93%d OF %d   \xE2\x86\x91\xE2\x86\x93 SCROLL", g_scroll[TAB_SMART] + 1, g_scroll[TAB_SMART] + vis, d->nattr);
        label(MX, 976, buf, INK3);
    }
}

/* ---------------- STORAGE ---------------- */

static const char *mount_name(const char *on) {
    if (!strcmp(on, "/user")) return "Games, apps, saves and captures";
    if (!strcmp(on, "/system")) return "System software";
    if (!strcmp(on, "/system_ex")) return "System software (extra)";
    if (!strcmp(on, "/system_data")) return "System data and settings";
    if (!strcmp(on, "/preinst")) return "Preinstalled content";
    if (!strcmp(on, "/update")) return "System update staging";
    if (!strncmp(on, "/mnt/ext", 8)) return "Extended storage";
    if (!strncmp(on, "/mnt/usb", 8)) return "USB drive";
    if (!strcmp(on, "/data")) return "Homebrew data";
    return "";
}

static int g_order[MAX_MOUNTS], g_norder;

static void build_storage_order(void) {
    g_norder = 0;
    for (int i = 0; i < g_nm; i++) if (g_mnt[i].total >= (256ull << 20)) g_order[g_norder++] = i;
    for (int i = 0; i < g_norder; i++)       // /user first, then by size
        for (int j = i + 1; j < g_norder; j++) {
            Mount *a = &g_mnt[g_order[i]], *b = &g_mnt[g_order[j]];
            int ka = !strcmp(a->on, "/user"), kb = !strcmp(b->on, "/user");
            if (kb > ka || (kb == ka && b->total > a->total)) { int t = g_order[i]; g_order[i] = g_order[j]; g_order[j] = t; }
        }
}

static void draw_storage(void) {
    char buf[160], a[32], b[32];
    uint64_t tot = 0, avail = 0;
    for (int i = 0; i < g_norder; i++) { tot += g_mnt[g_order[i]].total; avail += g_mnt[g_order[i]].avail; }
    fmt_bytes(a, sizeof a, (double)(tot - avail)); fmt_bytes(b, sizeof b, (double)tot);
    snprintf(buf, sizeof buf, "%d VOLUMES   %s USED OF %s", g_norder, a, b);
    label(MX, 150, buf, INK3);
    if (!g_norder) { text(f_cond44, MX, 220, "No volumes could be listed", INK); return; }
    const int pitch = 92, top = 196;
    int vis = (990 - top) / pitch;
    int maxs = g_norder - vis; if (maxs < 0) maxs = 0;
    if (g_scroll[TAB_STORAGE] > maxs) g_scroll[TAB_STORAGE] = maxs;
    for (int k = 0; k < vis && g_scroll[TAB_STORAGE] + k < g_norder; k++) {
        const Mount *m = &g_mnt[g_order[g_scroll[TAB_STORAGE] + k]];
        int y = top + k * pitch;
        hline(MX, y, RIGHT - MX, LINE);
        text(f_cond30, MX, y + 14, m->on, INK);
        text(f_mono16, MX, y + 56, mount_name(m->on), INK2);
        snprintf(buf, sizeof buf, "%s  %s", m->from, m->type);
        text(f_mono14, 560, y + 58, buf, INK3);
        double used = m->total ? (double)(m->total - m->avail) / m->total : 0;
        int bx = 560, bw = 840, byy = y + 30;
        fill_rect(C, bx, byy, bw, 10, LINE);
        fill_rect(C, bx, byy, (int)(bw * used), 10, used > 0.9 ? ACCENT : INK2);
        for (int t = 1; t < 4; t++) vline(bx + bw * t / 4, byy - 4, 18, BG);
        fmt_bytes(a, sizeof a, (double)(m->total - m->avail));
        text_r(f_mono24, RIGHT, y + 14, a, INK);
        fmt_bytes(a, sizeof a, (double)m->avail); fmt_bytes(b, sizeof b, (double)m->total);
        snprintf(buf, sizeof buf, "%s free of %s", a, b);
        text_r(f_mono16, RIGHT, y + 56, buf, INK2);
        snprintf(buf, sizeof buf, "%.0f%%", used * 100);
        text(f_mono16, bx + bw + 16, y + 26, buf, used > 0.9 ? ACCENT : INK3);
    }
}

/* ---------------- app ---------------- */

static void probe(void) {
    g_nd = drives_probe(g_drv, MAX_DRIVES);
    g_nm = mounts_list(g_mnt, MAX_MOUNTS);
    build_storage_order();
    if (g_sel >= g_nd) g_sel = 0;
    plat_log("probe: %d drives, %d mounts", g_nd, g_nm);
}

static Font *load(const char *file, float px) {
    char path[256];
    snprintf(path, sizeof path, "%s/assets/fonts/%s", plat_app_dir(), file);
    Font *f = font_load(path, px);
    if (!f) plat_log("font %s failed", path);
    return f;
}

static void save_report(void) {
    char path[256];
    if (report_write(g_drv, g_nd, g_mnt, g_nm, path, sizeof path) == 0) {
        char msg[300];
        snprintf(msg, sizeof msg, "Report saved to %s", path);
        toast(msg, 5);
    } else toast("Could not write the report", 4);
}

static void start_scan(int mode) {
    if (g_nd == 0 || g_scan.running) return;
    if (scan_start(&g_drv[g_sel], g_sel, mode) == 0) {
        g_tab = TAB_SURFACE;
        toast(mode == SCAN_FULL ? "Full scan started. Press \xE2\x97\x8B to stop it at any time." : "Quick scan started", 3);
    } else toast("This drive cannot be scanned (size unknown)", 4);
}

int main(void) {
    if (plat_init() != 0) return 1;
    C = (uint32_t *)malloc((size_t)SCREEN_W * SCREEN_H * 4);
    f_mono14 = load("IBMPlexMono-Regular.ttf", 15);
    f_mono16 = load("IBMPlexMono-Regular.ttf", 18);
    f_mono20 = load("IBMPlexMono-Regular.ttf", 21);
    f_mono24 = load("IBMPlexMono-Medium.ttf", 26);
    f_mark   = load("IBMPlexMono-SemiBold.ttf", 28);
    f_num64  = load("IBMPlexMono-Medium.ttf", 68);
    f_cond26 = load("IBMPlexSansCondensed-Regular.ttf", 28);
    f_cond30 = load("IBMPlexSansCondensed-SemiBold.ttf", 32);
    f_cond44 = load("IBMPlexSansCondensed-SemiBold.ttf", 48);
    f_verdict = load("IBMPlexSansCondensed-Bold.ttf", 176);
    // Fonts come from /app0, which the sandbox escape hides; so escape only now.
    plat_jailbreak();
    scan_reset();
    probe();

    uint32_t prev = 0;
    double rep_t = 0;
    while (!plat_should_quit()) {
        double frame_t = plat_now();
        uint32_t b = plat_buttons();
        uint32_t pr = b & ~prev;
        if ((b & (BTN_UP | BTN_DOWN)) && frame_t > rep_t) { pr |= b & (BTN_UP | BTN_DOWN); rep_t = frame_t + 0.12; }
        if (!(b & (BTN_UP | BTN_DOWN))) rep_t = 0;
        if ((pr & (BTN_UP | BTN_DOWN)) && rep_t == 0) rep_t = frame_t + 0.35;
        prev = b;

        if (pr & BTN_R1) g_tab = (g_tab + 1) % NTABS;
        if (pr & BTN_L1) g_tab = (g_tab + NTABS - 1) % NTABS;
        if ((pr & BTN_RIGHT) && g_nd > 1) g_sel = (g_sel + 1) % g_nd;
        if ((pr & BTN_LEFT) && g_nd > 1) g_sel = (g_sel + g_nd - 1) % g_nd;
        if (pr & BTN_DOWN) g_scroll[g_tab]++;
        if ((pr & BTN_UP) && g_scroll[g_tab] > 0) g_scroll[g_tab]--;
        if (pr & BTN_TRIANGLE) start_scan(SCAN_QUICK);
        if ((pr & BTN_SQUARE) && !g_scan.running && g_nd) {
            if (frame_t - g_full_armed < 4) { g_full_armed = 0; start_scan(SCAN_FULL); }
            else {
                g_full_armed = frame_t;
                char e[16], sz[32], msg[160];
                Drive *d = &g_drv[g_sel];
                fmt_dur(e, sizeof e, d->bytes / ((d->rpm == 1 ? 380.0 : 95.0) * 1e6));
                fmt_bytes(sz, sizeof sz, (double)d->bytes);
                snprintf(msg, sizeof msg, "A full scan reads all %s (about %s). Press \xE2\x96\xA1 again to start.", sz, e);
                toast(msg, 4);
            }
        }
        if ((pr & BTN_CIRCLE) && g_scan.running) { scan_stop(); toast("Scan stopped", 2); }
        if (pr & BTN_CROSS) save_report();
        if ((pr & BTN_OPTIONS) && !g_scan.running) { probe(); toast("Drives checked again", 2); }

        fill_rect(C, 0, 0, SCREEN_W, SCREEN_H, BG);
        draw_header();
        switch (g_tab) {
        case TAB_HEALTH: draw_health(); break;
        case TAB_SURFACE: draw_surface(); break;
        case TAB_SMART: draw_smart(); break;
        case TAB_STORAGE: draw_storage(); break;
        }
        draw_footer();
        draw_toast();
        plat_present(C);
        if (g_scan.running) plat_keep_awake();
        double spent = plat_now() - frame_t;
        if (spent < 1.0 / 30) plat_sleep_ms((int)((1.0 / 30 - spent) * 1000));
    }
    return 0;
}
