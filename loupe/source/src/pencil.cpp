// Loupe - grease pencil strokes, masking tape, paper cards and turned text.
#include "ui_internal.h"

#include <stdlib.h>
#include <map>

static const float PI = 3.14159265f;
static inline float hash01(int x, int y, uint32_t seed) { return (ui_hash((uint32_t)x, (uint32_t)y, seed) & 0xFFFFFF) / 16777215.0f; }

// RAII: change the blend mode for a scope
struct BlendScope {
    int saved_mode;
    bool saved_grain;
    BlendScope(int mode, int grain = -1) : saved_mode(g_blend), saved_grain(g_grain)
    {
        g_blend = mode;
        if (grain >= 0) g_grain = grain != 0;
    }
    ~BlendScope() { g_blend = saved_mode; g_grain = saved_grain; }
};

namespace {
struct Sprite {
    int w = 0, h = 0;
    std::vector<uint8_t> a;
};
std::map<std::string, Sprite> g_sprites;
}

void ui_text_tilted(float cx, float cy, const std::string& s, int size, int face, uint32_t color, float angle_deg, int tracking)
{
    std::string key = strf("%d|%d|%d|%.2f|", size, face, tracking, angle_deg) + s;
    auto it = g_sprites.find(key);
    if (it == g_sprites.end()) {
        int tw = ui_text_width(s, size, face, tracking) + 8, th = ui_text_height(size, face) + 8;
        Mask m(0, 0, tw, th);
        ui_glyph_run(s, 4, 4, size, face, tracking, [&](int px, int py, unsigned v) { m.max_at(px, py, v); });
        float ang = angle_deg * PI / 180.0f, ca = cosf(ang), sa = sinf(ang);
        float hw = tw * 0.5f, hh = th * 0.5f;
        float ex = fabsf(ca) * hw + fabsf(sa) * hh, ey = fabsf(sa) * hw + fabsf(ca) * hh;
        Sprite sp;
        sp.w = (int)ceilf(ex * 2) + 2;
        sp.h = (int)ceilf(ey * 2) + 2;
        sp.a.assign((size_t)sp.w * sp.h, 0);
        for (int y = 0; y < sp.h; y++)
            for (int x = 0; x < sp.w; x++) {
                float dx = x + 0.5f - sp.w * 0.5f, dy = y + 0.5f - sp.h * 0.5f;
                float u = dx * ca + dy * sa + hw - 0.5f, v = -dx * sa + dy * ca + hh - 0.5f;
                int iu = (int)floorf(u), iv = (int)floorf(v);
                if (iu < -1 || iv < -1 || iu >= m.w || iv >= m.h) continue;
                float fu = u - iu, fv = v - iv;
                auto at = [&](int xx, int yy) -> float { return xx < 0 || yy < 0 || xx >= m.w || yy >= m.h ? 0.0f : m.a[(size_t)yy * m.w + xx]; };
                float v4 = at(iu, iv) * (1 - fu) * (1 - fv) + at(iu + 1, iv) * fu * (1 - fv) + at(iu, iv + 1) * (1 - fu) * fv + at(iu + 1, iv + 1) * fu * fv;
                sp.a[(size_t)y * sp.w + x] = (uint8_t)v4;
            }
        if (g_sprites.size() > 400) g_sprites.clear();
        it = g_sprites.emplace(key, std::move(sp)).first;
    }
    const Sprite& sp = it->second;
    Rgb c(color);
    int x0 = (int)floorf(cx - sp.w * 0.5f + 0.5f), y0 = (int)floorf(cy - sp.h * 0.5f + 0.5f);
    for (int y = 0; y < sp.h; y++) {
        int sy = y0 + y;
        if (sy < 0 || sy >= SCREEN_H) continue;
        for (int x = 0; x < sp.w; x++) {
            int sx = x0 + x;
            unsigned v = sp.a[(size_t)y * sp.w + x];
            if (!v || sx < 0 || sx >= SCREEN_W) continue;
            blend_px(sx, sy, c, div255(v * c.a));
        }
    }
}

// ---------------------------------------------------------------- felt-tip strokes

namespace {
struct Pt { float x, y; };

// A stroke along pts: a round brush of width w whose radius wanders a little, drawn into a mask and laid down once.
void stroke(const std::vector<Pt>& pts, float w, uint32_t ink, uint32_t seed, bool taper = true, bool flat = false)
{
    if (pts.size() < 2) return;
    // dense, hand-shaky path
    std::vector<Pt> path;
    float total = 0;
    for (size_t i = 0; i + 1 < pts.size(); i++) {
        float dx = pts[i + 1].x - pts[i].x, dy = pts[i + 1].y - pts[i].y, len = hypotf(dx, dy);
        int steps = std::max(1, (int)(len / 1.1f));
        for (int s = 0; s < steps; s++) {
            float t = (float)s / steps;
            path.push_back({pts[i].x + dx * t, pts[i].y + dy * t});
        }
        total += len;
    }
    path.push_back(pts.back());
    float minx = 1e9f, maxx = -1e9f, miny = 1e9f, maxy = -1e9f;
    for (auto& p : path) { minx = fminf(minx, p.x); maxx = fmaxf(maxx, p.x); miny = fminf(miny, p.y); maxy = fmaxf(maxy, p.y); }
    int pad = (int)(w * 0.8f) + 3;
    int ox = (int)floorf(minx) - pad, oy = (int)floorf(miny) - pad;
    int mw = (int)ceilf(maxx) - ox + pad, mh = (int)ceilf(maxy) - oy + pad;
    if (mw <= 0 || mh <= 0 || (long)mw * mh > 4000000) return;
    Mask m(ox, oy, mw, mh);
    float s = 0;
    for (size_t i = 0; i < path.size(); i++) {
        if (i) s += hypotf(path[i].x - path[i - 1].x, path[i].y - path[i - 1].y);
        float r = w * 0.5f * (1.0f + 0.07f * ui_noise(s * 0.04f, 0.5f, seed));
        if (taper) {
            float e = fminf(s, total - s);
            if (e < 5) r *= 0.72f + 0.056f * e;
        }
        m.disc(path[i].x, path[i].y, r);
    }
    (void)flat;
    std::function<float(int, int)> tex = [&](int px, int py) {
        // dry streaks: the felt tip leaves faint lines in the direction it moved
        return 0.90f + 0.10f * ui_noise(px * 0.9f, py * 0.9f, seed + 3) - 0.06f * fabsf(ui_noise(px * 0.15f, py * 0.15f, seed + 5));
    };
    BlendScope bs(BL_NORMAL, 0);   // grease pencil is waxy and opaque, not transparent ink
    m.paint(ink, &tex);
}

std::vector<Pt> wobble_line(float x0, float y0, float x1, float y1, uint32_t seed, float bow_frac = 0.012f)
{
    float dx = x1 - x0, dy = y1 - y0, len = hypotf(dx, dy);
    if (len < 1) return {{x0, y0}, {x1, y1}};
    float nx = -dy / len, ny = dx / len;
    float bow = ui_noise(0.3f, 0.7f, seed) * len * bow_frac + ((int)(ui_hash(seed, 4) % 3) - 1) * 0.5f;
    int n = std::max(4, (int)(len / 14));
    std::vector<Pt> p;
    for (int i = 0; i <= n; i++) {
        float t = (float)i / n;
        float off = bow * sinf(t * PI) + ui_noise(t * len * 0.03f, 1.7f, seed) * 0.9f;
        p.push_back({x0 + dx * t + nx * off, y0 + dy * t + ny * off});
    }
    return p;
}
} // namespace

void ui_marker_line(float x0, float y0, float x1, float y1, float w, uint32_t ink, uint32_t seed) { stroke(wobble_line(x0, y0, x1, y1, seed), w, ink, seed); }

void ui_marker_path(const float* xy, int n, float w, uint32_t ink, uint32_t seed)
{
    std::vector<Pt> p;
    for (int i = 0; i < n; i++) p.push_back({xy[2 * i], xy[2 * i + 1]});
    stroke(p, w, ink, seed);
}

void ui_marker_circle(float cx, float cy, float rx, float ry, float w, uint32_t ink, uint32_t seed, float turns)
{
    std::vector<Pt> p;
    float a0 = (ui_hash(seed, 1) % 628) / 100.0f;
    int n = std::max(24, (int)(turns * (rx + ry) * 0.5f));
    float dir = (ui_hash(seed, 2) & 1) ? 1.0f : -1.0f;
    for (int i = 0; i <= n; i++) {
        float t = (float)i / n;
        float a = a0 + dir * t * turns * 2 * PI;
        // the second lap lands a little outside the first, the way a circle drawn in one go does
        float g = 0.93f + 0.14f * t + 0.025f * ui_noise(t * 6, 2.2f, seed);
        p.push_back({cx + cosf(a) * rx * g, cy + sinf(a) * ry * g});
    }
    stroke(p, w, ink, seed);
}

void ui_marker_underline(float x, float y, float len, float w, uint32_t ink, uint32_t seed)
{
    stroke(wobble_line(x, y + ui_noise(0.2f, 0.2f, seed) * 1.5f, x + len, y + ui_noise(0.8f, 0.2f, seed) * 2.5f, seed, 0.02f), w, ink, seed);
}

void ui_marker_check(float cx, float cy, float s, float w, uint32_t ink, uint32_t seed)
{
    std::vector<Pt> p = {{cx - 0.50f * s, cy + 0.05f * s}, {cx - 0.30f * s, cy + 0.28f * s}, {cx - 0.12f * s, cy + 0.40f * s}, {cx + 0.15f * s, cy - 0.05f * s}, {cx + 0.55f * s, cy - 0.50f * s}};
    stroke(p, w, ink, seed);
}

void ui_marker_cross(float cx, float cy, float s, float w, uint32_t ink, uint32_t seed)
{
    stroke(wobble_line(cx - s * 0.5f, cy - s * 0.5f, cx + s * 0.5f, cy + s * 0.5f, seed), w, ink, seed);
    stroke(wobble_line(cx + s * 0.5f, cy - s * 0.5f, cx - s * 0.5f, cy + s * 0.5f, seed + 1), w, ink, seed + 1);
}

void ui_marker_arrow(float x0, float y0, float x1, float y1, float w, uint32_t ink, uint32_t seed)
{
    float dx = x1 - x0, dy = y1 - y0, len = hypotf(dx, dy);
    if (len < 4) return;
    float ux = dx / len, uy = dy / len, nx = -uy, ny = ux;
    // a lazy curve
    std::vector<Pt> p;
    int n = std::max(6, (int)(len / 12));
    float bow = len * 0.10f * (ui_noise(0.4f, 0.4f, seed) > 0 ? 1.0f : -1.0f);
    for (int i = 0; i <= n; i++) {
        float t = (float)i / n;
        float off = bow * sinf(t * PI);
        p.push_back({x0 + dx * t + nx * off, y0 + dy * t + ny * off});
    }
    stroke(p, w, ink, seed);
    // head: tangent at the end
    float tx = p.back().x - p[p.size() - 2].x, ty = p.back().y - p[p.size() - 2].y, tl = hypotf(tx, ty);
    if (tl > 0) { tx /= tl; ty /= tl; }
    float hl = std::max(14.0f, w * 3.2f);
    stroke({{x1 - tx * hl + ty * hl * 0.55f, y1 - ty * hl - tx * hl * 0.55f}, {x1, y1}}, w, ink, seed + 7, false);
    stroke({{x1 - tx * hl - ty * hl * 0.55f, y1 - ty * hl + tx * hl * 0.55f}, {x1, y1}}, w, ink, seed + 8, false);
}

// ---------------------------------------------------------------- paper things

static void rot_rect(float cx, float cy, float w, float h, float angle_deg, float* out)
{
    float a = angle_deg * PI / 180.0f, ca = cosf(a), sa = sinf(a);
    float pts[4][2] = {{-w / 2, -h / 2}, {w / 2, -h / 2}, {w / 2, h / 2}, {-w / 2, h / 2}};
    for (int i = 0; i < 4; i++) {
        out[2 * i] = cx + pts[i][0] * ca - pts[i][1] * sa;
        out[2 * i + 1] = cy + pts[i][0] * sa + pts[i][1] * ca;
    }
}

void ui_tape(float cx, float cy, float w, float h, float angle_deg, uint32_t color, uint32_t seed)
{
    // zig-zag ends, like torn-off masking tape
    std::vector<float> p;
    int teeth = std::max(3, (int)(h / 5));
    float a = angle_deg * PI / 180.0f, ca = cosf(a), sa = sinf(a);
    auto put = [&](float lx, float ly) { p.push_back(cx + lx * ca - ly * sa); p.push_back(cy + lx * sa + ly * ca); };
    for (int i = 0; i <= teeth; i++) put(-w / 2 + ((i & 1) ? 3.5f : 0) + ((ui_hash(seed, (uint32_t)i) % 3) * 0.6f), -h / 2 + h * i / teeth);
    for (int i = teeth; i >= 0; i--) put(w / 2 - ((i & 1) ? 3.5f : 0) - ((ui_hash(seed, (uint32_t)i + 50) % 3) * 0.6f), -h / 2 + h * i / teeth);
    BlendScope bs(BL_NORMAL, 0);
    ui_poly(p.data(), (int)p.size() / 2, color);
}

void ui_card(int x, int y, int w, int h, float angle_deg, uint32_t color, uint32_t seed, int shadow)
{
    (void)seed;
    float pts[8];
    rot_rect(x + w / 2.0f, y + h / 2.0f, (float)w, (float)h, angle_deg, pts);
    if (shadow > 0) ui_shadow(x + 2, y + 2, w - 4, h - 4, 3, 16, 7, shadow);
    int saved = g_blend;
    g_blend = BL_NORMAL;
    ui_poly(pts, 4, color);
    g_blend = saved;
}

void ui_registration(float cx, float cy, float r, uint32_t ink)
{
    BlendScope bs(BL_NORMAL, 0);
    ui_ring(cx, cy, r, 1.6f, ink);
    ui_line(cx - r * 1.5f, cy, cx + r * 1.5f, cy, 1.4f, ink);
    ui_line(cx, cy - r * 1.5f, cx, cy + r * 1.5f, 1.4f, ink);
}
