// Ambient Frame: clock + photo frame + ambient music for PS4 (GoldHEN homebrew).
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include "platform.h"
#include "config.h"
#include "gfx.h"
#include "photos.h"
#include "weather.h"
#include "music.h"
#include "util.h"

#define APP_VERSION "1.02"

static uint32_t *canvas;
static Font *f_time, *f_time_big, *f_date, *f_date_big, *f_label, *f_body, *f_value, *f_title, *f_credit;
static char cfg_path[512];

static const char *k_wday[7] = { "Sunday", "Monday", "Tuesday", "Wednesday", "Thursday", "Friday", "Saturday" };
static const char *k_month[12] = { "January", "February", "March", "April", "May", "June", "July",
                                   "August", "September", "October", "November", "December" };
static const int k_intervals[] = { 10, 20, 30, 60, 120, 300, 600, 1800, 3600 };
#define N_INTERVALS ((int)(sizeof k_intervals / sizeof k_intervals[0]))
static const char *k_clock_names[CLOCK_STYLE_COUNT] = { "Corner", "Centre", "Clock only", "Photos only" };

typedef struct { Image *img; char credit[256]; } Slide;
static Slide cur, incoming, prev;
static double trans_start = -1;
static const double TRANS_LEN = 2.0;
static double next_change;
static int paused;

static char toast[160];
static double toast_until;

static int menu_open, menu_sel;
static double menu_t0;
enum { MI_SOURCE, MI_OFFLINE, MI_INTERVAL, MI_CLOCK, MI_FORMAT, MI_MUSIC, MI_VOLUME, MI_WEATHER, MI_CREDIT, MI_NIGHT, MI_COUNT };

static void show_toast(const char *fmt, const char *arg) {
    snprintf(toast, sizeof toast, fmt, arg);
    toast_until = plat_now() + 2.8;
}

static int is_night(const LocalTime *t) {
    if (!g_cfg.night_mode || g_cfg.night_start == g_cfg.night_end) return 0;
    int h = t->hour, s = g_cfg.night_start, e = g_cfg.night_end;
    return s < e ? (h >= s && h < e) : (h >= s || h < e);
}

static void format_time(const LocalTime *t, char *hm, char *ampm) {
    if (g_cfg.use_24h) { sprintf(hm, "%02d:%02d", t->hour, t->minute); ampm[0] = 0; }
    else {
        int h = t->hour % 12; if (!h) h = 12;
        sprintf(hm, "%d:%02d", h, t->minute);
        strcpy(ampm, t->hour < 12 ? "AM" : "PM");
    }
}

static void slide_free(Slide *s) { image_free(s->img); s->img = NULL; s->credit[0] = 0; }

static void start_transition(Image *img, const char *credit) {
    if (incoming.img) {  // finish the running one instantly
        slide_free(&prev); prev = cur; cur = incoming; incoming.img = NULL;
    }
    incoming.img = img;
    snprintf(incoming.credit, sizeof incoming.credit, "%s", credit);
    trans_start = plat_now();
}

static void finish_transition(void) {
    slide_free(&prev);
    prev = cur;
    cur = incoming;
    incoming.img = NULL; incoming.credit[0] = 0;
    trans_start = -1;
    next_change = plat_now() + g_cfg.interval_sec;
}

/* ---------------- drawing ---------------- */

static uint16_t shade_rows[SCREEN_H];
static float ui_alpha = 1;   // fade multiplier for whatever is being drawn

static uint32_t A(uint32_t argb) {
    uint32_t a = (uint32_t)((argb >> 24) * ui_alpha);
    return (a << 24) | (argb & 0xFFFFFF);
}

static void upper(const char *in, char *out, int sz) {
    int i = 0;
    for (; in[i] && i < sz - 1; i++) out[i] = (in[i] >= 'a' && in[i] <= 'z') ? in[i] - 32 : in[i];
    out[i] = 0;
}

// small caps style label: uppercase, letter-spaced
static int draw_label(Font *f, int x, int y, const char *s, uint32_t c, int shadow) {
    char u[200];
    upper(s, u, sizeof u);
    draw_text_t(canvas, f, x, y, u, A(c), 4, shadow);
    return text_width_t(f, u, 4);
}

static void make_shade(int style) {
    for (int y = 0; y < SCREEN_H; y++) {
        float v = 1.0f, yy = (float)y / SCREEN_H;
        if (style == CLOCK_CORNER) {
            if (yy > 0.45f) { float x = (yy - 0.45f) / 0.55f; v = 1.0f - 0.5f * x * x * (3 - 2 * x); }
        } else if (style == CLOCK_HIDDEN) {
            if (yy > 0.8f) { float x = (yy - 0.8f) / 0.2f; v = 1.0f - 0.25f * x * x; }
        } else if (style == CLOCK_CENTER) {
            float d = fabsf(yy - 0.47f);
            v = 0.58f + 0.2f * d;
        }
        if (yy < 0.1f) v *= 0.82f + 0.18f * (yy / 0.1f);   // room for status text
        shade_rows[y] = (uint16_t)(v * 256);
    }
}

static void fill_black(void) {
    for (int i = 0; i < SCREEN_W * SCREEN_H; i++) canvas[i] = 0xFF000000u;
}

/* weather glyphs, drawn rather than taken from a font */
static void cloud(float x, float y, float s, uint32_t c) {
    fill_circle(canvas, x + s * 0.30f, y + s * 0.62f, s * 0.22f, c);
    fill_circle(canvas, x + s * 0.52f, y + s * 0.48f, s * 0.28f, c);
    fill_circle(canvas, x + s * 0.76f, y + s * 0.64f, s * 0.20f, c);
    fill_round_rect(canvas, (int)(x + s * 0.28f), (int)(y + s * 0.6f), (int)(s * 0.5f), (int)(s * 0.24f), 2, c);
}

static void weather_icon(int code, int night, float x, float y, float s, uint32_t c) {
    float cx = x + s / 2, cy = y + s / 2;
    int clear = code == 0, partly = code == 1 || code == 2;
    if (clear || partly) {
        float sx = partly ? x + s * 0.36f : cx, sy = partly ? y + s * 0.36f : cy, r = s * (partly ? 0.2f : 0.24f);
        if (night) {
            fill_circle(canvas, sx, sy, r * 1.15f, c);
            fill_circle(canvas, sx + r * 0.55f, sy - r * 0.45f, r * 1.0f, 0xFF000000);  // bite = crescent
        } else {
            fill_circle(canvas, sx, sy, r, c);
            for (int i = 0; i < 8; i++) {
                float a = i * 0.785398f;
                draw_line(canvas, sx + cosf(a) * r * 1.45f, sy + sinf(a) * r * 1.45f,
                          sx + cosf(a) * r * 1.9f, sy + sinf(a) * r * 1.9f, s * 0.055f, c);
            }
        }
        if (partly) cloud(x + s * 0.12f, y + s * 0.12f, s * 0.9f, c);
        return;
    }
    if (code == 45 || code == 48) {
        for (int i = 0; i < 3; i++) draw_line(canvas, x + s * (0.1f + 0.08f * (i & 1)), y + s * (0.35f + 0.17f * i),
                                              x + s * (0.9f - 0.08f * (i & 1)), y + s * (0.35f + 0.17f * i), s * 0.07f, c);
        return;
    }
    cloud(x, y - s * 0.15f, s, c);
    if (code >= 71 && code <= 86 && !(code >= 80 && code <= 82)) {
        for (int i = 0; i < 3; i++) fill_circle(canvas, x + s * (0.3f + 0.2f * i), y + s * (0.88f + 0.06f * (i & 1)), s * 0.05f, c);
    } else if (code >= 95) {
        draw_line(canvas, x + s * 0.55f, y + s * 0.72f, x + s * 0.42f, y + s * 0.9f, s * 0.07f, c);
        draw_line(canvas, x + s * 0.42f, y + s * 0.9f, x + s * 0.56f, y + s * 0.9f, s * 0.07f, c);
        draw_line(canvas, x + s * 0.56f, y + s * 0.9f, x + s * 0.44f, y + s * 1.08f, s * 0.07f, c);
    } else if (code >= 51) {
        for (int i = 0; i < 3; i++)
            draw_line(canvas, x + s * (0.36f + 0.16f * i), y + s * 0.8f, x + s * (0.3f + 0.16f * i), y + s * 0.98f, s * 0.06f, c);
    }
}

// one line: icon, temperature, condition, high/low. Returns its width.
static int weather_line(const WeatherInfo *w, int night_icon, int x, int y, uint32_t c, int measure_only) {
    char tmp[32], hl[48];
    snprintf(tmp, sizeof tmp, "%.0f\xC2\xB0", w->temp);
    hl[0] = 0;
    if (w->has_range) snprintf(hl, sizeof hl, "%.0f\xC2\xB0 / %.0f\xC2\xB0", w->hi, w->lo);
    const char *lab = weather_label(w->code);
    char ul[64]; upper(lab, ul, sizeof ul);
    int ic = 44, gap = 18;
    int tw = text_width(f_body, tmp), lw = text_width_t(f_label, ul, 4), hw = text_width(f_body, hl);
    int total = ic + gap + tw + 22 + lw + (hl[0] ? 22 + hw : 0);
    if (measure_only) return total;
    int base = y + font_ascent(f_body);
    weather_icon(w->code, night_icon, (float)x, (float)(base - ic + 4), (float)ic, A(c));
    int px = x + ic + gap;
    draw_text_t(canvas, f_body, px, y, tmp, A(c), 0, 1);
    px += tw + 22;
    draw_text_t(canvas, f_label, px, base - font_ascent(f_label) - 2, ul, A(c & 0xC8FFFFFF), 4, 1);
    px += lw + 22;
    if (hl[0]) draw_text_t(canvas, f_body, px, y, hl, A((((c >> 24) * 150 / 255) << 24) | (c & 0xFFFFFF)), 0, 1);
    return total;
}

// "18:42" with a quieter colon. Returns width.
static int draw_time(Font *f, int x, int y, const char *hm, uint32_t c, int shadow, int measure_only) {
    const char *colon = strchr(hm, ':');
    char h[8], m[8];
    int hl = (int)(colon - hm);
    memcpy(h, hm, hl); h[hl] = 0;
    snprintf(m, sizeof m, "%s", colon + 1);
    int wh = text_width(f, h), wc = text_width(f, ":"), wm = text_width(f, m);
    int pad = -(int)(font_cap_height(f) * 0.03f);
    if (measure_only) return wh + wc + wm + pad * 2;
    draw_text_t(canvas, f, x, y, h, A(c), 0, shadow);
    uint32_t cc = ((uint32_t)((c >> 24) * 0.5f) << 24) | (c & 0xFFFFFF);
    draw_text_t(canvas, f, x + wh + pad, y, ":", A(cc), 0, shadow);
    draw_text_t(canvas, f, x + wh + wc + pad * 2, y, m, A(c), 0, shadow);
    return wh + wc + wm + pad * 2;
}

static void draw_clock(const LocalTime *t, int style, int night, const WeatherInfo *w) {
    char hm[16], ampm[4], date[64];
    format_time(t, hm, ampm);
    snprintf(date, sizeof date, "%s %d %s", k_wday[t->wday % 7], t->day, k_month[(t->month + 11) % 12]);
    // slow drift to protect TVs from burn-in
    int slot = (t->hour * 60 + t->minute) / 3;
    int dx = (int)(14 * sinf(slot * 1.7f)), dy = (int)(10 * cosf(slot * 1.3f));
    int night_icon = t->hour < 6 || t->hour >= 19;

    if (style == CLOCK_CORNER && !night) {
        // everything is placed by baseline so the gaps stay even
        int x = 112 + dx;
        int b_date = SCREEN_H - 112 + dy;
        int b_time = b_date - font_cap_height(f_date) - 46;
        int b_weather = b_time - font_cap_height(f_time) - 44;
        int tw = draw_time(f_time, x - 8, b_time - font_ascent(f_time), hm, 0xFAFFFFFF, 1, 0);
        if (ampm[0]) draw_label(f_label, x + tw + 16, b_time - font_ascent(f_label), ampm, 0xD0FFFFFF, 1);
        draw_text_t(canvas, f_date, x, b_date - font_ascent(f_date), date, A(0xF0FFFFFF), 0, 1);
        if (w->valid) weather_line(w, night_icon, x, b_weather - font_ascent(f_body), 0xF0FFFFFF, 0);
        return;
    }
    // centred layouts (centre, clock only, night)
    Font *big = f_time_big;
    uint32_t col = night ? 0x70B8B0A8 : 0xFAFFFFFF, col2 = night ? 0x60B8B0A8 : 0xE8FFFFFF;
    int sh = style == CLOCK_CENTER && !night;
    int tw = draw_time(big, 0, 0, hm, col, 0, 1);
    int cap = font_cap_height(big);
    int b_time = SCREEN_H / 2 + cap / 2 - 60 + dy * 2;
    int x = (SCREEN_W - tw) / 2 + dx * 3;
    draw_time(big, x, b_time - font_ascent(big), hm, col, sh, 0);
    if (ampm[0]) draw_label(f_label, x + tw + 20, b_time - font_ascent(f_label), ampm, col2, sh);
    int b_date = b_time + font_cap_height(f_date_big) + 56;
    int dw = text_width(f_date_big, date);
    draw_text_t(canvas, f_date_big, (SCREEN_W - dw) / 2 + dx * 3, b_date - font_ascent(f_date_big), date, A(col2), 0, sh);
    if (w->valid && !night) {
        int b_w = b_date + font_cap_height(f_body) + 50;
        int ww = weather_line(w, night_icon, 0, 0, col2, 1);
        weather_line(w, night_icon, (SCREEN_W - ww) / 2 + dx * 3, b_w - font_ascent(f_body), col2, 0);
    }
}

static void menu_value(int item, char *out, int sz) {
    switch (item) {
    case MI_SOURCE:   snprintf(out, sz, "%s", source_name(g_cfg.source)); break;
    case MI_OFFLINE:  snprintf(out, sz, "%s", g_cfg.offline_ps4 ? "Pictures on this PS4" : "Photos saved earlier"); break;
    case MI_INTERVAL:
        if (g_cfg.interval_sec < 60) snprintf(out, sz, "%d seconds", g_cfg.interval_sec);
        else if (g_cfg.interval_sec < 3600) snprintf(out, sz, "%d minute%s", g_cfg.interval_sec / 60, g_cfg.interval_sec >= 120 ? "s" : "");
        else snprintf(out, sz, "1 hour");
        break;
    case MI_CLOCK:    snprintf(out, sz, "%s", k_clock_names[g_cfg.clock_style]); break;
    case MI_FORMAT:   snprintf(out, sz, "%s", g_cfg.use_24h ? "24-hour" : "12-hour"); break;
    case MI_MUSIC:    snprintf(out, sz, "%s", music_style_name(g_cfg.music)); break;
    case MI_VOLUME:   snprintf(out, sz, "%d", g_cfg.volume); break;
    case MI_WEATHER:
        if (!g_cfg.show_weather) snprintf(out, sz, "Off");
        else if (g_cfg.weather_city[0]) snprintf(out, sz, "%s", g_cfg.weather_city);
        else if (g_cfg.weather_lat[0]) snprintf(out, sz, "On");
        else snprintf(out, sz, "Add your city in config.ini");
        break;
    case MI_CREDIT:   snprintf(out, sz, "%s", g_cfg.show_credit ? "Shown" : "Hidden"); break;
    case MI_NIGHT:
        if (g_cfg.night_mode) snprintf(out, sz, "%02d:00 \xE2\x80\x93 %02d:00", g_cfg.night_start, g_cfg.night_end);
        else snprintf(out, sz, "Off");
        break;
    }
}

static const char *k_menu_labels[MI_COUNT] = {
    "Photos", "When offline", "New photo every", "Clock", "Time", "Sound", "Volume", "Weather", "Photo credits", "Night mode"
};

// PlayStation-style button marks, drawn with lines
static void btn_cross(float x, float y, float r, uint32_t c) {
    draw_ring(canvas, x, y, r, 2, c);
    float k = r * 0.42f;
    draw_line(canvas, x - k, y - k, x + k, y + k, 2.4f, c);
    draw_line(canvas, x - k, y + k, x + k, y - k, 2.4f, c);
}
static void btn_circle(float x, float y, float r, uint32_t c) {
    draw_ring(canvas, x, y, r, 2, c);
    draw_ring(canvas, x, y, r * 0.45f, 2.4f, c);
}
static void btn_updown(float x, float y, float r, uint32_t c) {
    draw_ring(canvas, x, y, r, 2, c);
    float k = r * 0.38f;
    draw_line(canvas, x - k, y - k * 0.3f, x, y - k * 1.2f, 2.2f, c);
    draw_line(canvas, x + k, y - k * 0.3f, x, y - k * 1.2f, 2.2f, c);
    draw_line(canvas, x - k, y + k * 0.3f, x, y + k * 1.2f, 2.2f, c);
    draw_line(canvas, x + k, y + k * 0.3f, x, y + k * 1.2f, 2.2f, c);
}

static void draw_menu(double now) {
    float t = (float)((now - menu_t0) / 0.22);
    if (t > 1) t = 1;
    ui_alpha = t * t * (3 - 2 * t);
    int slide = (int)((1 - ui_alpha) * -40);

    fill_hgrad(canvas, 0, 0, 1250, SCREEN_H, 0x0B0D10, (int)(238 * ui_alpha), 0);
    int x = 120 + slide;
    draw_text_t(canvas, f_title, x - 4, 64, "Settings", A(0xFFFFFFFF), 0, 0);

    int y = 214, rh = 76;
    for (int i = 0; i < MI_COUNT; i++) {
        int sel = i == menu_sel;
        if (sel) fill_round_rect(canvas, x - 34, y + 6, 4, rh - 18, 2, A(0xFFE9C89B));   // warm accent bar
        draw_label(f_label, x, y, k_menu_labels[i], sel ? 0xD0FFFFFF : 0x80FFFFFF, 0);
        char v[128];
        menu_value(i, v, sizeof v);
        int vy = y + 24;
        draw_text_t(canvas, f_value, x, vy, v, A(sel ? 0xFFFFFFFF : 0x9AFFFFFF), 0, 0);
        if (i == MI_VOLUME) {   // a little meter instead of just a number
            int mx = x + text_width(f_value, v) + 26, my = vy + font_ascent(f_value) - 14;
            fill_round_rect(canvas, mx, my, 240, 4, 2, A(sel ? 0x50FFFFFF : 0x30FFFFFF));
            fill_round_rect(canvas, mx, my, 240 * g_cfg.volume / 100, 4, 2, A(sel ? 0xFFE9C89B : 0x90FFFFFF));
        }
        if (sel) {
            int vw = text_width(f_value, v) + (i == MI_VOLUME ? 290 : 0);
            float cy = vy + font_ascent(f_value) * 0.62f, cx = x + vw + 30;
            draw_line(canvas, cx, cy - 9, cx + 8, cy, 2.4f, A(0xB0FFFFFF));
            draw_line(canvas, cx + 8, cy, cx, cy + 9, 2.4f, A(0xB0FFFFFF));
        }
        y += rh;
    }
    // footer hints
    int fy = SCREEN_H - 78, fx = x;
    uint32_t hc = A(0xA0FFFFFF);
    btn_updown(fx + 16, fy + 12, 16, hc);   fx += 44; fx += draw_label(f_label, fx, fy, "Choose", 0xA0FFFFFF, 0) + 44;
    btn_cross(fx + 16, fy + 12, 16, hc);    fx += 44; fx += draw_label(f_label, fx, fy, "Change", 0xA0FFFFFF, 0) + 44;
    btn_circle(fx + 16, fy + 12, 16, hc);   fx += 44; draw_label(f_label, fx, fy, "Done", 0xA0FFFFFF, 0);
    ui_alpha = 1;
}

static void menu_change(int dir) {
    switch (menu_sel) {
    case MI_SOURCE:
        g_cfg.source = (g_cfg.source + dir + SRC_COUNT) % SRC_COUNT;
        photos_reset();
        next_change = plat_now();   // switch as soon as the first photo is in
        break;
    case MI_OFFLINE: g_cfg.offline_ps4 = !g_cfg.offline_ps4; break;
    case MI_INTERVAL: {
        int k = 0;
        for (int i = 0; i < N_INTERVALS; i++) if (k_intervals[i] <= g_cfg.interval_sec) k = i;
        k = (k + dir + N_INTERVALS) % N_INTERVALS;
        g_cfg.interval_sec = k_intervals[k];
        next_change = plat_now() + g_cfg.interval_sec;
        break;
    }
    case MI_CLOCK:   g_cfg.clock_style = (g_cfg.clock_style + dir + CLOCK_STYLE_COUNT) % CLOCK_STYLE_COUNT; break;
    case MI_FORMAT:  g_cfg.use_24h = !g_cfg.use_24h; break;
    case MI_MUSIC:   g_cfg.music = (g_cfg.music + dir + music_style_count()) % music_style_count(); music_set_style(g_cfg.music); break;
    case MI_VOLUME:  g_cfg.volume += dir * 5; if (g_cfg.volume < 0) g_cfg.volume = 0; if (g_cfg.volume > 100) g_cfg.volume = 100; music_set_volume(g_cfg.volume); break;
    case MI_WEATHER: g_cfg.show_weather = !g_cfg.show_weather; break;
    case MI_CREDIT:  g_cfg.show_credit = !g_cfg.show_credit; break;
    case MI_NIGHT:   g_cfg.night_mode = !g_cfg.night_mode; break;
    }
}

static void render(const LocalTime *t, double now) {
    int night = is_night(t);
    int style = g_cfg.clock_style;
    WeatherInfo w;
    weather_get(&w);

    if (night || style == CLOCK_ONLY || !cur.img) {
        if (!night && style != CLOCK_ONLY && !cur.img) {
            Image tmp = { SCREEN_W, SCREEN_H, canvas };
            slide_gradient(&tmp, t->hour);
        } else fill_black();
    } else {
        make_shade(style);
        int tt = 0;
        if (incoming.img && trans_start >= 0) {
            double x = (now - trans_start) / TRANS_LEN;
            if (x > 1) x = 1;
            x = x * x * (3 - 2 * x);
            tt = (int)(x * 256);
        }
        compose(canvas, cur.img, incoming.img, tt, shade_rows);
    }
    int s = night ? CLOCK_ONLY : style;
    if (!cur.img && s == CLOCK_HIDDEN) s = CLOCK_CORNER;
    if (s != CLOCK_HIDDEN && !menu_open) draw_clock(t, s, night, &w);

    if (!night && !menu_open && style != CLOCK_ONLY && g_cfg.show_credit) {
        const char *cr = (incoming.img && trans_start >= 0 && now - trans_start > TRANS_LEN / 2) ? incoming.credit : cur.credit;
        if (cr[0]) {
            char fit[256];
            text_ellipsize(f_credit, cr, fit, sizeof fit, 760);
            int cw = text_width(f_credit, fit);
            draw_text_t(canvas, f_credit, SCREEN_W - 96 - cw, SCREEN_H - 96 - font_line_height(f_credit) + 14, fit, 0xB8FFFFFF, 0, 1);
        }
    }
    // top-left line: a fading notice, otherwise photo status / now playing
    if (!night && !menu_open) {
        char st[160], np[140], line[200] = "";
        photos_status(st, sizeof st);
        music_now_playing(np, sizeof np);
        float a = 1;
        if (now < toast_until && toast[0]) {
            snprintf(line, sizeof line, "%s", toast);
            double left = toast_until - now;
            if (left < 0.5) a = (float)(left / 0.5);
        } else if (paused) snprintf(line, sizeof line, "Paused");
        else if (st[0] && style != CLOCK_ONLY) snprintf(line, sizeof line, "%s", st);
        if (line[0]) {
            ui_alpha = a;
            fill_circle(canvas, 118, 86, 5, A(0xFFE9C89B));
            draw_label(f_label, 138, 86 - font_cap_height(f_label) / 2 - (font_ascent(f_label) - font_cap_height(f_label)), line, 0xE0FFFFFF, 1);
            ui_alpha = 1;
        }
        (void)np;
    }
    if (menu_open) draw_menu(now);
}

/* ---------------- main loop ---------------- */

static Font *load_font(const char *name, float px) {
    char p[512];
    snprintf(p, sizeof p, "%s/assets/fonts/%s", plat_app_dir(), name);
    Font *f = font_load(p, px);
    if (!f) plat_log("missing font %s", p);
    return f;
}

int main(void) {
    if (plat_init() != 0) return 1;
    canvas = (uint32_t *)malloc(SCREEN_W * SCREEN_H * 4);

    make_dirs(plat_data_dir());
    snprintf(cfg_path, sizeof cfg_path, "%s/config.ini", plat_data_dir());
    config_defaults(&g_cfg);
    config_load(&g_cfg, cfg_path);
    if (g_cfg.music >= music_style_count()) g_cfg.music = 0;
    config_save(&g_cfg, cfg_path);   // writes a commented file on first run

    f_time      = load_font("Jost-300-Light.ttf", 250);
    f_time_big  = load_font("Jost-200-Thin.ttf", 370);
    f_date      = load_font("InstrumentSerif-Italic.ttf", 68);
    f_date_big  = load_font("InstrumentSerif-Italic.ttf", 82);
    f_label     = load_font("Jost-500-Medium.ttf", 26);
    f_body      = load_font("Jost-400-Book.ttf", 36);
    f_value     = load_font("Jost-300-Light.ttf", 40);
    f_title     = load_font("InstrumentSerif-Regular.ttf", 96);
    f_credit    = load_font("InstrumentSerif-Italic.ttf", 34);

    photos_start();
    weather_start();
    music_set_volume(g_cfg.volume);
    music_set_style(g_cfg.music);
    music_start();

    uint32_t held_prev = 0;
    double repeat_at = 0, last_awake = 0;
    int last_minute = -1, dirty = 1;
    char last_status[160] = "";
    WeatherInfo last_w = {0};
    int toast_visible = 0;
    next_change = 0;

    while (!plat_should_quit()) {
        double now = plat_now();
        LocalTime t;
        plat_localtime(&t);

        /* input */
        uint32_t held = plat_buttons();
        uint32_t pressed = held & ~held_prev;
        uint32_t arrows = held & (BTN_UP | BTN_DOWN | BTN_LEFT | BTN_RIGHT);
        if (pressed & arrows) repeat_at = now + 0.45;
        else if (arrows && menu_open && now >= repeat_at) { pressed |= arrows; repeat_at = now + 0.12; }
        held_prev = held;

        if (pressed) dirty = 1;
        if (menu_open) {
            if (pressed & BTN_UP) menu_sel = (menu_sel + MI_COUNT - 1) % MI_COUNT;
            if (pressed & BTN_DOWN) menu_sel = (menu_sel + 1) % MI_COUNT;
            if (pressed & BTN_LEFT) menu_change(-1);
            if (pressed & (BTN_RIGHT | BTN_CROSS)) menu_change(+1);
            if (pressed & (BTN_CIRCLE | BTN_OPTIONS | BTN_TOUCHPAD)) { menu_open = 0; config_save(&g_cfg, cfg_path); }
        } else {
            if (pressed & (BTN_OPTIONS | BTN_TOUCHPAD)) { menu_open = 1; menu_t0 = now; }
            if (pressed & (BTN_CROSS | BTN_RIGHT)) {
                Image *im; char cr[256];
                if (photos_take(&im, cr, sizeof cr)) start_transition(im, cr);
                else { next_change = now; show_toast("%s", "Next photo on its way"); }
            }
            if ((pressed & BTN_LEFT) && prev.img) {
                Slide p = prev; prev.img = NULL;
                start_transition(p.img, p.credit);
            }
            if (pressed & BTN_SQUARE) {
                g_cfg.clock_style = (g_cfg.clock_style + 1) % CLOCK_STYLE_COUNT;
                show_toast("Clock \xC2\xB7 %s", k_clock_names[g_cfg.clock_style]);
                config_save(&g_cfg, cfg_path);
            }
            if (pressed & BTN_TRIANGLE) {
                g_cfg.music = (g_cfg.music + 1) % music_style_count();
                music_set_style(g_cfg.music);
                show_toast("Sound \xC2\xB7 %s", music_style_name(g_cfg.music));
                config_save(&g_cfg, cfg_path);
            }
            if (pressed & (BTN_L1 | BTN_R1)) {
                g_cfg.volume += (pressed & BTN_R1) ? 5 : -5;
                if (g_cfg.volume < 0) g_cfg.volume = 0;
                if (g_cfg.volume > 100) g_cfg.volume = 100;
                music_set_volume(g_cfg.volume);
                char v[16]; snprintf(v, sizeof v, "%d%%", g_cfg.volume);
                show_toast("Volume \xC2\xB7 %s", v);
            }
            if (pressed & BTN_R2) {
                paused = !paused;
                show_toast("%s", paused ? "Paused" : "Playing");
                if (!paused) next_change = now + g_cfg.interval_sec;
            }
        }

        /* slideshow */
        if (!incoming.img && !paused && !is_night(&t) && g_cfg.clock_style != CLOCK_ONLY && now >= next_change) {
            Image *im; char cr[256];
            if (photos_take(&im, cr, sizeof cr)) {
                if (!cur.img) { cur.img = im; snprintf(cur.credit, sizeof cur.credit, "%s", cr); next_change = now + g_cfg.interval_sec; }
                else start_transition(im, cr);
                dirty = 1;
            }
        }
        int animating = incoming.img && trans_start >= 0;
        if (animating && now - trans_start >= TRANS_LEN) { finish_transition(); animating = 0; dirty = 1; }

        /* redraw only when something changed */
        char st[160];
        WeatherInfo wnow;
        photos_status(st, sizeof st);
        weather_get(&wnow);
        if (strcmp(st, last_status)) { strcpy(last_status, st); dirty = 1; }
        if (memcmp(&wnow, &last_w, sizeof wnow)) { last_w = wnow; dirty = 1; }
        if (t.minute != last_minute) { last_minute = t.minute; dirty = 1; }
        int tv = now < toast_until;
        if (tv != toast_visible) { toast_visible = tv; dirty = 1; }
        if (tv && toast_until - now < 0.6) animating = 1;               // fade out
        if (menu_open && now - menu_t0 < 0.3) animating = 1;            // fade in

        if (dirty || animating) {
            render(&t, now);
            plat_present(canvas);
            dirty = 0;
        } else {
            plat_sleep_ms(33);
        }

        if (g_cfg.keep_awake && now - last_awake > 20) { plat_keep_awake(); last_awake = now; }
    }
    config_save(&g_cfg, cfg_path);
    return 0;
}
