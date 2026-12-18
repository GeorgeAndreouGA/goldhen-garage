// Loupe - the darkroom: what you see while files are being proved. The room goes red, a timer counts down.
#include "app.h"
#include "platform.h"
#include "timeutil.h"

#include <math.h>

namespace {

const uint32_t kPale = 0xFFFFD2B6;      // text under the safelight
const uint32_t kAmber = 0xFFFFA070;
const uint32_t kDim = 0xFFB8603F;
const uint32_t kLedOff = 0x2CFF3B20;

// Seven-segment digits: bit 0 = top, 1 = upper right, 2 = lower right, 3 = bottom, 4 = lower left, 5 = upper left, 6 = middle
const uint8_t kSeg[10] = {0x3F, 0x06, 0x5B, 0x4F, 0x66, 0x6D, 0x7D, 0x07, 0x7F, 0x6F};

void seg_poly(float ox, float oy, float x0, float y0, float x1, float y1, float t, float slant, float h, uint32_t col)
{
    // x0..x1 / y0..y1 is the segment's centre line; horizontal when y0 == y1
    auto P = [&](float x, float y, float& px, float& py) { px = ox + x + (h - y) * slant; py = oy + y; };
    float pts[12];
    if (y0 == y1) {
        P(x0, y0, pts[0], pts[1]);
        P(x0 + t * 0.5f, y0 - t * 0.5f, pts[2], pts[3]);
        P(x1 - t * 0.5f, y1 - t * 0.5f, pts[4], pts[5]);
        P(x1, y1, pts[6], pts[7]);
        P(x1 - t * 0.5f, y1 + t * 0.5f, pts[8], pts[9]);
        P(x0 + t * 0.5f, y0 + t * 0.5f, pts[10], pts[11]);
    } else {
        P(x0, y0, pts[0], pts[1]);
        P(x0 + t * 0.5f, y0 + t * 0.5f, pts[2], pts[3]);
        P(x1 + t * 0.5f, y1 - t * 0.5f, pts[4], pts[5]);
        P(x1, y1, pts[6], pts[7]);
        P(x1 - t * 0.5f, y1 - t * 0.5f, pts[8], pts[9]);
        P(x0 - t * 0.5f, y0 + t * 0.5f, pts[10], pts[11]);
    }
    ui_poly(pts, 6, col);
}

void led_digit(float x, float y, float w, float h, int d, uint32_t on, uint32_t off)
{
    float t = h * 0.10f, g = t * 0.75f, slant = 0.10f;
    uint8_t m = d >= 0 && d <= 9 ? kSeg[d] : (d == -2 ? 0x40 : 0);   // -2: a dash
    float hm = h / 2;
    for (int pass = 0; pass < 2; pass++) {
        for (int s = 0; s < 7; s++) {
            bool lit = (m >> s) & 1;
            if ((pass == 0) == lit) continue;
            uint32_t col = lit ? on : off;
            switch (s) {
            case 0: seg_poly(x, y, g + t * 0.5f, 0, w - g - t * 0.5f, 0, t, slant, h, col); break;
            case 1: seg_poly(x, y, w, g + t * 0.5f, w, hm - g, t, slant, h, col); break;
            case 2: seg_poly(x, y, w, hm + g, w, h - g - t * 0.5f, t, slant, h, col); break;
            case 3: seg_poly(x, y, g + t * 0.5f, h, w - g - t * 0.5f, h, t, slant, h, col); break;
            case 4: seg_poly(x, y, 0, hm + g, 0, h - g - t * 0.5f, t, slant, h, col); break;
            case 5: seg_poly(x, y, 0, g + t * 0.5f, 0, hm - g, t, slant, h, col); break;
            default: seg_poly(x, y, g + t * 0.5f, hm, w - g - t * 0.5f, hm, t, slant, h, col); break;
            }
        }
    }
}

// "MM:SS" or "H:MM:SS". secs < 0 shows dashes.
void led_time(float x, float y, float h, double secs)
{
    float w = h * 0.50f, gap = h * 0.32f, colon = h * 0.20f;
    char buf[16];
    if (secs < 0) snprintf(buf, sizeof(buf), "--:--");
    else {
        long s = (long)(secs + 0.5);
        if (s >= 3600) snprintf(buf, sizeof(buf), "%ld:%02ld:%02ld", s / 3600, (s / 60) % 60, s % 60);
        else snprintf(buf, sizeof(buf), "%02ld:%02ld", s / 60, s % 60);
    }
    for (const char* p = buf; *p; p++) {
        if (*p == ':') {
            ui_circle(x + colon / 2 + h * 0.05f, y + h * 0.32f, h * 0.045f, C_LED);
            ui_circle(x + colon / 2 - h * 0.03f, y + h * 0.70f, h * 0.045f, C_LED);
            x += colon + gap * 0.4f;
        } else {
            led_digit(x, y, w, h, *p == '-' ? -2 : *p - '0', C_LED, kLedOff);
            x += w + gap;
        }
    }
}

const Pic* current_pic(int size, bool& found)
{
    found = false;
    const JobItem& c = g_jv.current;
    if (c.kind == JOB_LOOSE) {
        for (const Loose& l : g_app.loose)
            if (l.path == c.key) {
                found = true;
                if (!l.icon.empty()) { const Pic* p = pic_from_png(l.path, l.icon, size); if (p) return p; }
                return pic_generated(ui_hash((uint32_t)std::hash<std::string>()(l.path)), size);
            }
    } else {
        for (const Title& t : g_app.lib.titles)
            if (t.id == c.key) { found = true; return title_pic(t, size); }
    }
    return nullptr;
}

} // namespace

void draw_develop()
{
    const int cx0 = TABLE_X + 64;
    ui_text(cx0, TABLE_Y + 24, "DARKROOM", 44, kAmber, F_EDGE_B, 0, 8);
    ui_text(cx0 + 270, TABLE_Y + 38, "SAFELIGHT ON  -  YOU CAN KEEP USING LOUPE, THE WORK GOES ON IN THE BACKGROUND", 17, kDim, F_EDGE_M, 0, 4);

    // the tray with the frame that is being developed
    int tx = cx0, ty = TABLE_Y + 110, tw = 470;
    ui_shadow(tx, ty, tw, tw, 14, 24, 10, 160);
    ui_rrect(tx, ty, tw, tw, 14, 0xFF220A05);
    ui_rrect_outline(tx + 3, ty + 3, tw - 6, tw - 6, 12, 2.0f, 0x66FF7A4A);
    bool found = false;
    const Pic* pic = g_jv.busy ? current_pic(420, found) : nullptr;
    float prog = g_jv.file_total ? (float)((double)g_jv.file_done / (double)g_jv.file_total) : 0.0f;
    bool proof = g_jv.current.depth == D_PROOF && g_jv.current.kind != JOB_EDITION;
    float dev = proof ? prog : 0.0f;
    // the solution moves a little: the frame sways in the tray
    float sway = sinf(ui_time() * 1.4f) * 2.0f;
    ui_fill(tx + 25, ty + 25 + (int)sway, 420, 420, 0xFF000000);
    if (pic) pic_draw(pic, tx + 25, ty + 25 + (int)sway, dev);
    else ui_text_center(tx + tw / 2, ty + tw / 2 - 30, "--", 60, kDim, F_EDGE_B);
    // red light over everything in the tray
    ui_fill(tx + 25, ty + 25, 420, 420, 0x30FF2A10);
    ui_text(tx + 6, ty + tw + 14, g_jv.current.kind == JOB_EDITION ? "ASKING SONY" : proof ? "DEVELOPING" : "A QUICK LOOK", 21, kAmber, F_EDGE_M, 0, 5);

    // timer
    int rx = 640;
    ui_text(rx, TABLE_Y + 112, "TIME LEFT", 20, kDim, F_EDGE_M, 0, 6);
    ui_shadow(rx - 8, TABLE_Y + 140, 1060, 190, 12, 18, 8, 150);
    ui_rrect(rx - 8, TABLE_Y + 140, 1060, 190, 12, 0xFF1A0503);
    double eta = g_jv.proving ? g_jv.eta : -1;
    led_time((float)rx + 30, (float)TABLE_Y + 168, 134, eta);
    // beside the timer: the overall counts
    int nx = rx + 560;
    ui_text(nx, TABLE_Y + 164, strf("%d", std::min(g_jv.total, g_jv.done + (g_jv.busy ? 1 : 0))), 62, kPale, F_EDGE_B, 0, 2);
    ui_text(nx + ui_text_width(strf("%d", std::min(g_jv.total, g_jv.done + 1)), 62, F_EDGE_B, 2) + 12, TABLE_Y + 190, strf("OF %d FILES", g_jv.total), 26, kAmber, F_EDGE_M, 0, 4);
    std::string bytes = g_jv.bytes_total ? human_size(g_jv.bytes_done) + " OF " + human_size(g_jv.bytes_total) : "";
    ui_text(nx, TABLE_Y + 252, bytes, 22, kAmber, F_EDGE_M, 0, 3);
    if (g_jv.rate > 0) ui_text(nx, TABLE_Y + 284, strf("%.0f MB A SECOND", g_jv.rate / 1.0e6), 20, kDim, F_EDGE_M, 0, 3);
    if (g_jv.eta >= 0 && g_jv.proving) ui_text(rx, TABLE_Y + 340, "ABOUT " + upper(duration_text(g_jv.eta)) + " TO GO", 22, kAmber, F_EDGE_M, 0, 4);
    else if (g_jv.proving) ui_text(rx, TABLE_Y + 340, "MEASURING HOW FAST THE DRIVE READS...", 20, kDim, F_EDGE_M, 0, 4);

    // what is in the tray
    int ly = TABLE_Y + 392;
    std::string label = g_jv.current.label;
    ui_text(rx, ly, ui_fit(label, 34, F_BODY_B, 1060), 34, kPale, F_BODY_B);
    ui_text(rx, ly + 46, ui_fit(g_jv.current.path.empty() ? "" : g_jv.current.path, 17, F_MONO, 1060), 17, kDim, F_MONO);
    if (proof && g_jv.file_total) {
        // the file in the tray: a thin bar like the level of fluid
        int bw = 1060;
        ui_rrect(rx, ly + 84, bw, 14, 7, 0x40FF7A4A);
        ui_rrect(rx, ly + 84, std::max(14, (int)(bw * prog)), 14, 7, C_SAFE);
        ui_text(rx, ly + 108, strf("%d%%   %s OF %s", (int)(prog * 100), human_size(g_jv.file_done).c_str(), human_size(g_jv.file_total).c_str()), 20, kAmber, F_EDGE_M, 0, 3);
    }
    int flawed = attention_count();
    if (flawed > 0) ui_text(rx, ly + 150, strf("%d TITLE%s WITH PROBLEMS SO FAR", flawed, flawed == 1 ? "" : "S"), 24, 0xFFFF6B5E, F_EDGE_B, 0, 4);
    if (!g_jv.note.empty()) ui_paragraph(rx, ly + 190, 1060, g_jv.note, 21, 0xFFFFC27A, F_BODY, 28, 3);

    // next in the tray
    int by = TABLE_Y + 696;
    ui_text(cx0, by - 34, "NEXT IN THE TRAY", 17, kDim, F_EDGE_M, 0, 6);
    ui_rrect(cx0, by, TABLE_W - 128, 114, 8, 0xFF160604);
    ui_rrect_outline(cx0, by, TABLE_W - 128, 114, 8, 1.5f, 0x44FF7A4A);
    int fx = cx0 + 20;
    int shown = 0;
    for (const JobItem& it : g_jv.upcoming) {
        if (fx + 88 > cx0 + TABLE_W - 128 - 20) break;
        const Pic* p = nullptr;
        if (it.kind == JOB_LOOSE) {
            for (const Loose& l : g_app.loose)
                if (l.path == it.key) { p = !l.icon.empty() ? pic_from_png(l.path, l.icon, 86) : nullptr; if (!p) p = pic_generated(ui_hash((uint32_t)std::hash<std::string>()(l.path)), 86); }
        } else {
            for (const Title& t : g_app.lib.titles) if (t.id == it.key) { p = title_pic(t, 86); break; }
        }
        if (p) pic_draw(p, fx, by + 14, 0.0f, 255);
        ui_fill(fx, by + 14, 86, 86, 0x30FF2A10);
        fx += 104;
        shown++;
    }
    if (shown == 0) ui_text(cx0 + 24, by + 38, "Nothing else is waiting.", 30, kDim, F_HAND);
    if (g_jv.queued > shown) ui_text_right(cx0 + TABLE_W - 128 - 24, by + 40, strf("+ %d MORE", g_jv.queued - shown), 24, kAmber, F_EDGE_M, 4);

    draw_hints({{BTN_CIRCLE, "Keep working in the background"}, {BTN_TRIANGLE, "Stop"}});
}

bool develop_input(uint32_t b)
{
    if (b & (BTN_BACK | BTN_OPTIONS)) { g_app.develop = false; ui_set_room(0); return true; }
    if (b & BTN_TRIANGLE) {
        jobs_cancel();
        g_app.toast_say("Stopped. What was finished is kept.");
        g_app.develop = false;
        ui_set_room(0);
        return true;
    }
    return true;
}
