#include "art.h"

#include <math.h>

static const float PI_F = 3.14159265f;

void art_plane(float cx, float cy, float size, float angle_deg, uint32_t c1, uint32_t c2)
{
    float a = angle_deg * PI_F / 180.0f, ca = cosf(a), sa = sinf(a), s = size * 0.5f;
    auto P = [&](float x, float y, float* o) { o[0] = cx + (x * ca - y * sa) * s; o[1] = cy + (x * sa + y * ca) * s; };
    float up[6], lo[6];
    P(1.0f, 0.0f, up); P(-0.95f, -0.68f, up + 2); P(-0.40f, 0.02f, up + 4);
    P(1.0f, 0.0f, lo); P(-0.40f, 0.02f, lo + 2); P(-0.66f, 0.52f, lo + 4);
    ui_poly(up, 3, c1);
    ui_poly(lo, 3, c2);
}

void art_icon(int icon, float cx, float cy, float size, uint32_t color)
{
    float t = fmaxf(2.4f, size * 0.07f), h = size * 0.5f;
    int x = (int)(cx - h), y = (int)(cy - h);
    switch (icon) {
    case IC_CAMERA:
        ui_rrect_outline((int)(cx - size * 0.46f), (int)(cy - size * 0.27f), (int)(size * 0.92f), (int)(size * 0.64f), (int)(size * 0.1f), t, color);
        ui_rrect_outline((int)(cx - size * 0.28f), (int)(cy - size * 0.38f), (int)(size * 0.22f), (int)(size * 0.14f), 2, t, color);
        ui_ring(cx, cy + size * 0.05f, size * 0.18f, t, color);
        ui_circle(cx + size * 0.30f, cy - size * 0.13f, t * 0.7f, color);
        break;
    case IC_FILM:
        ui_rrect_outline((int)(cx - size * 0.46f), (int)(cy - size * 0.33f), (int)(size * 0.92f), (int)(size * 0.66f), (int)(size * 0.08f), t, color);
        {
            float tri[6] = {cx - size * 0.10f, cy - size * 0.15f, cx + size * 0.19f, cy, cx - size * 0.10f, cy + size * 0.15f};
            ui_poly(tri, 3, color);
        }
        for (int i = 0; i < 3; i++) {
            ui_circle(cx - size * 0.36f, cy - size * 0.18f + i * size * 0.18f, t * 0.45f, color);
            ui_circle(cx + size * 0.36f, cy - size * 0.18f + i * size * 0.18f, t * 0.45f, color);
        }
        break;
    case IC_SAVE: {   // a floppy: the PS4's saves are the one thing everybody recognises it by
        float l = cx - size * 0.38f, r = cx + size * 0.38f, tp = cy - size * 0.38f, b = cy + size * 0.38f, cut = size * 0.16f;
        float pts[] = {l, tp, r - cut, tp, r, tp + cut, r, b, l, b, l, tp};
        ui_polyline(pts, 6, t, color);
        ui_rrect_outline((int)(cx - size * 0.22f), (int)(tp), (int)(size * 0.40f), (int)(size * 0.20f), 1, t, color);
        ui_rrect_outline((int)(cx - size * 0.24f), (int)(cy + size * 0.06f), (int)(size * 0.48f), (int)(size * 0.32f), 2, t, color);
        break;
    }
    case IC_USB:
        ui_rrect_outline((int)(cx - size * 0.18f), (int)(cy - size * 0.17f), (int)(size * 0.62f), (int)(size * 0.34f), (int)(size * 0.07f), t, color);
        ui_rrect_outline((int)(cx - size * 0.46f), (int)(cy - size * 0.10f), (int)(size * 0.28f), (int)(size * 0.20f), 2, t, color);
        ui_circle(cx - size * 0.38f, cy, t * 0.5f, color);
        ui_circle(cx - size * 0.26f, cy, t * 0.5f, color);
        break;
    case IC_FOLDER: {
        float l = cx - size * 0.46f, r = cx + size * 0.46f, tp = cy - size * 0.30f, b = cy + size * 0.34f;
        float pts[] = {l, b, l, tp, l + size * 0.30f, tp, l + size * 0.40f, tp + size * 0.10f, r, tp + size * 0.10f, r, b, l, b};
        ui_polyline(pts, 7, t, color);
        break;
    }
    case IC_FILE: {
        float l = cx - size * 0.30f, r = cx + size * 0.30f, tp = cy - size * 0.42f, b = cy + size * 0.42f, f = size * 0.22f;
        float pts[] = {l, tp, r - f, tp, r, tp + f, r, b, l, b, l, tp};
        ui_polyline(pts, 6, t, color);
        float fold[] = {r - f, tp, r - f, tp + f, r, tp + f};
        ui_polyline(fold, 3, t, color);
        ui_line(l + size * 0.12f, cy, r - size * 0.12f, cy, t * 0.9f, color);
        ui_line(l + size * 0.12f, cy + size * 0.16f, r - size * 0.12f, cy + size * 0.16f, t * 0.9f, color);
        break;
    }
    case IC_USER:
        ui_ring(cx, cy - size * 0.14f, size * 0.17f, t, color);
        {
            float arc[20];
            for (int i = 0; i < 10; i++) {
                float a = PI_F + PI_F * i / 9.0f;
                arc[2 * i] = cx + cosf(a) * size * 0.34f;
                arc[2 * i + 1] = cy + size * 0.42f + sinf(a) * size * 0.34f;
            }
            ui_polyline(arc, 10, t, color);
        }
        break;
    case IC_DISK:
        ui_rrect_outline((int)(cx - size * 0.44f), (int)(cy - size * 0.30f), (int)(size * 0.88f), (int)(size * 0.60f), (int)(size * 0.08f), t, color);
        ui_line(cx - size * 0.30f, cy + size * 0.10f, cx + size * 0.10f, cy + size * 0.10f, t, color);
        ui_circle(cx + size * 0.28f, cy + size * 0.10f, t * 0.8f, color);
        break;
    case IC_PLUS:
        ui_line(cx - size * 0.28f, cy, cx + size * 0.28f, cy, t * 1.2f, color);
        ui_line(cx, cy - size * 0.28f, cx, cy + size * 0.28f, t * 1.2f, color);
        break;
    case IC_MOVE: {   // a folder with an arrow going into it
        float l = cx - size * 0.46f, r = cx + size * 0.46f, tp = cy - size * 0.30f, b = cy + size * 0.34f;
        float pts[] = {l, cy - size * 0.08f, l, tp, l + size * 0.30f, tp, l + size * 0.40f, tp + size * 0.10f, r, tp + size * 0.10f, r, b, l, b, l, cy + size * 0.20f};
        ui_polyline(pts, 8, t, color);
        ui_line(cx - size * 0.40f, cy + size * 0.06f, cx + size * 0.14f, cy + size * 0.06f, t, color);
        float head[] = {cx + size * 0.01f, cy - size * 0.09f, cx + size * 0.18f, cy + size * 0.06f, cx + size * 0.01f, cy + size * 0.21f};
        ui_polyline(head, 3, t, color);
        break;
    }
    case IC_COPY: {   // two sheets, one behind the other
        ui_rrect_outline((int)(cx - size * 0.16f), (int)(cy - size * 0.22f), (int)(size * 0.54f), (int)(size * 0.64f), 3, t, color);
        float back[] = {cx - size * 0.24f, cy + size * 0.24f, cx - size * 0.38f, cy + size * 0.24f, cx - size * 0.38f, cy - size * 0.42f,
                        cx + size * 0.20f, cy - size * 0.42f, cx + size * 0.20f, cy - size * 0.30f};
        ui_polyline(back, 5, t, color);
        break;
    }
    case IC_RENAME: {   // a pencil on a line
        float body[] = {cx - size * 0.34f, cy + size * 0.24f, cx - size * 0.28f, cy + size * 0.06f, cx + size * 0.20f, cy - size * 0.42f,
                        cx + size * 0.34f, cy - size * 0.28f, cx - size * 0.16f, cy + size * 0.20f, cx - size * 0.34f, cy + size * 0.24f};
        ui_polyline(body, 6, t, color);
        ui_line(cx - size * 0.40f, cy + size * 0.42f, cx + size * 0.40f, cy + size * 0.42f, t, color);
        break;
    }
    case IC_BIN: {
        ui_line(cx - size * 0.38f, cy - size * 0.24f, cx + size * 0.38f, cy - size * 0.24f, t, color);
        float lid[] = {cx - size * 0.13f, cy - size * 0.25f, cx - size * 0.11f, cy - size * 0.40f, cx + size * 0.11f, cy - size * 0.40f, cx + size * 0.13f, cy - size * 0.25f};
        ui_polyline(lid, 4, t, color);
        float can[] = {cx - size * 0.28f, cy - size * 0.22f, cx - size * 0.22f, cy + size * 0.42f, cx + size * 0.22f, cy + size * 0.42f, cx + size * 0.28f, cy - size * 0.22f};
        ui_polyline(can, 4, t, color);
        ui_line(cx - size * 0.08f, cy - size * 0.06f, cx - size * 0.07f, cy + size * 0.26f, t * 0.8f, color);
        ui_line(cx + size * 0.08f, cy - size * 0.06f, cx + size * 0.07f, cy + size * 0.26f, t * 0.8f, color);
        break;
    }
    case IC_INFO:
        ui_ring(cx, cy, size * 0.42f, t, color);
        ui_circle(cx, cy - size * 0.18f, t * 0.9f, color);
        ui_line(cx, cy - size * 0.02f, cx, cy + size * 0.22f, t * 1.3f, color);
        break;
    case IC_RESTORE: {   // an arrow coming back
        float head[] = {cx - size * 0.14f, cy - size * 0.34f, cx - size * 0.36f, cy - size * 0.14f, cx - size * 0.14f, cy + size * 0.06f};
        ui_polyline(head, 3, t, color);
        float back[] = {cx - size * 0.36f, cy - size * 0.14f, cx + size * 0.12f, cy - size * 0.14f, cx + size * 0.30f, cy - size * 0.04f,
                        cx + size * 0.36f, cy + size * 0.14f, cx + size * 0.28f, cy + size * 0.30f, cx + size * 0.10f, cy + size * 0.38f};
        ui_polyline(back, 6, t, color);
        break;
    }
    case IC_SORT:
        for (int i = 0; i < 3; i++)
            ui_line(cx - size * 0.38f, cy - size * 0.24f + i * size * 0.24f, cx + size * (0.38f - 0.24f * i), cy - size * 0.24f + i * size * 0.24f, t, color);
        break;
    case IC_SEND:
        art_plane(cx, cy, size * 0.94f, -18, color, color);
        break;
    case IC_AGAIN: {   // a turn of an arrow
        float arc[24];
        for (int i = 0; i < 12; i++) {
            float a = -PI_F * 0.35f + PI_F * 1.65f * i / 11.0f;
            arc[2 * i] = cx + cosf(a) * size * 0.34f;
            arc[2 * i + 1] = cy + sinf(a) * size * 0.34f;
        }
        ui_polyline(arc, 12, t, color);
        float head[] = {arc[0] - size * 0.22f, arc[1] - size * 0.02f, arc[0], arc[1], arc[0] + size * 0.03f, arc[1] - size * 0.22f};
        ui_polyline(head, 3, t, color);
        break;
    }
    case IC_TICK: {
        ui_rrect_outline((int)(cx - size * 0.38f), (int)(cy - size * 0.38f), (int)(size * 0.76f), (int)(size * 0.76f), 4, t, color);
        float v[] = {cx - size * 0.20f, cy + size * 0.02f, cx - size * 0.04f, cy + size * 0.18f, cx + size * 0.24f, cy - size * 0.18f};
        ui_polyline(v, 3, t * 1.2f, color);
        break;
    }
    }
    (void)x; (void)y;
}

static void cloud_shapes(float cx, float cy, float s, float inset, uint32_t color)
{
    ui_circle(cx - 0.20f * s, cy + 0.04f * s, 0.20f * s - inset, color);
    ui_circle(cx + 0.02f * s, cy - 0.10f * s, 0.27f * s - inset, color);
    ui_circle(cx + 0.26f * s, cy + 0.06f * s, 0.18f * s - inset, color);
    ui_rrect((int)(cx - 0.38f * s + inset), (int)(cy + 0.04f * s), (int)(0.82f * s - 2 * inset), (int)(0.20f * s - inset), (int)(0.10f * s - inset), color);
}

// With `fill` the cloud is drawn as an outline of `color` around that fill; without it, a solid silhouette.
void art_cloud(float cx, float cy, float size, uint32_t color, uint32_t fill)
{
    cloud_shapes(cx, cy, size, 0, color);
    if (fill) cloud_shapes(cx, cy, size, fmaxf(2.6f, size * 0.035f), fill);
}

void art_console(float cx, float cy, float size, uint32_t color)
{
    // a PS4 seen from the front and a little above: a slanted top, a darker front, and the light slot between them
    float s = size;
    float top[] = {cx - 0.50f * s, cy + 0.02f * s, cx - 0.36f * s, cy - 0.20f * s, cx + 0.50f * s, cy - 0.20f * s, cx + 0.36f * s, cy + 0.02f * s};
    float front[] = {cx - 0.50f * s, cy + 0.06f * s, cx + 0.36f * s, cy + 0.06f * s, cx + 0.40f * s, cy + 0.22f * s, cx - 0.46f * s, cy + 0.22f * s};
    ui_poly(top, 4, (color & 0x00FFFFFFu) | 0xB0000000u);
    ui_poly(front, 4, color);
}

void art_note(float cx, float cy, float size, uint32_t color)
{
    float s = size;
    float lx = cx - 0.26f * s, rx = cx + 0.24f * s, hy = cy + 0.28f * s;
    ui_circle(lx, hy, 0.14f * s, color);
    ui_circle(rx, hy - 0.08f * s, 0.14f * s, color);
    float t = fmaxf(2.0f, 0.065f * s);
    ui_line(lx + 0.12f * s, hy, lx + 0.12f * s, cy - 0.34f * s, t, color);
    ui_line(rx + 0.12f * s, hy - 0.08f * s, rx + 0.12f * s, cy - 0.42f * s, t, color);
    float beam[] = {lx + 0.10f * s, cy - 0.38f * s, rx + 0.14f * s, cy - 0.46f * s, rx + 0.14f * s, cy - 0.30f * s, lx + 0.10f * s, cy - 0.22f * s};
    ui_poly(beam, 4, color);
}

void art_checkbox(int x, int y, int size, bool checked, uint32_t box_color)
{
    ui_rrect_outline(x, y, size, size, (int)(size * 0.14f), fmaxf(2.4f, size * 0.075f), box_color);
    if (!checked) return;
    float s = (float)size;
    float pts[] = {x + 0.20f * s, y + 0.54f * s, x + 0.42f * s, y + 0.78f * s, x + 1.08f * s, y - 0.12f * s};
    ui_polyline(pts, 3, fmaxf(3.6f, s * 0.13f), C_RED);
}

void art_monogram(float cx, float cy, float r, const std::string& letters, uint32_t color, bool filled, uint32_t fill_text_color)
{
    if (filled) ui_circle(cx, cy, r, color);
    else {
        ui_ring(cx, cy, r, fmaxf(2.4f, r * 0.09f), color);
        ui_ring(cx, cy, r - r * 0.17f, fmaxf(1.2f, r * 0.04f), (color & 0x00FFFFFFu) | 0x80000000u);
    }
    int size = (int)(r * (letters.size() > 1 ? 0.62f : 0.9f));
    int th = ui_text_height(size, F_LABEL);
    ui_text_center((int)cx, (int)(cy - th * 0.5f + size * 0.02f), letters, size, filled ? fill_text_color : color, F_LABEL, 1);
}

void art_chevron(float cx, float cy, float size, float t, uint32_t color)
{
    float pts[] = {cx - size * 0.3f, cy - size * 0.5f, cx + size * 0.3f, cy, cx - size * 0.3f, cy + size * 0.5f};
    ui_polyline(pts, 3, t, color);
}

void art_arc_point(float x0, float y0, float x1, float y1, float lift, float t, float* px, float* py, float* angle_deg)
{
    // a quadratic bezier whose control point sits above the middle of the chord
    float mx = (x0 + x1) * 0.5f, my = (y0 + y1) * 0.5f - lift * 2.0f;
    float u = 1 - t;
    if (px) *px = u * u * x0 + 2 * u * t * mx + t * t * x1;
    if (py) *py = u * u * y0 + 2 * u * t * my + t * t * y1;
    if (angle_deg) {
        float dx = 2 * u * (mx - x0) + 2 * t * (x1 - mx), dy = 2 * u * (my - y0) + 2 * t * (y1 - my);
        *angle_deg = atan2f(dy, dx) * 180.0f / PI_F;
    }
}

void art_dotted_arc(float x0, float y0, float x1, float y1, float lift, float t0, float t1, float dot_r, float gap, uint32_t color)
{
    float len = hypotf(x1 - x0, y1 - y0) * 1.1f;
    int n = (int)(len * fabsf(t1 - t0) / gap);
    for (int i = 0; i <= n; i++) {
        float t = t0 + (t1 - t0) * (n ? (float)i / n : 0);
        float px, py;
        art_arc_point(x0, y0, x1, y1, lift, t, &px, &py, nullptr);
        ui_circle(px, py, dot_r, color);
    }
}
