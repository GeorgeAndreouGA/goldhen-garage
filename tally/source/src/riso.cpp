// Tally - print effects: halftone separations, felt-tip strokes, tape, paper cards.
#include "ui_internal.h"

#include <stdlib.h>
#include <map>
#include <list>

#define STB_IMAGE_IMPLEMENTATION
#define STBI_NO_LINEAR
#define STBI_NO_HDR
#include "../third_party/stb_image.h"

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

// ---------------------------------------------------------------- text effects

void ui_text_over(int x, int y, const std::string& s, int size, int face, uint32_t ink_top, uint32_t ink_back, int dx, int dy, int max_w, int tracking)
{
    BlendScope bs(BL_MULTIPLY, 1);
    if (ink_back) ui_text(x + dx, y + dy, s, size, ink_back, face, max_w, tracking);
    ui_text(x, y, s, size, ink_top, face, max_w, tracking);
}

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

// ---------------------------------------------------------------- halftone

struct Halftone {
    int w = 0, h = 0;
    std::vector<uint8_t> plane[4];   // pink, blue, yellow, black
    std::vector<uint8_t> alpha;      // the picture's outline
    size_t bytes() const { return (size_t)w * h * 5; }
};

namespace {
std::map<std::string, Halftone*> g_ht_cache;
std::list<std::string> g_ht_lru;
size_t g_ht_bytes = 0;

const uint32_t INK_COL[4] = {INK_PINK, INK_BLUE, INK_YELLOW, INK_BLACK};

void ht_cache_put(const std::string& key, Halftone* h)
{
    g_ht_cache[key] = h;
    g_ht_lru.push_back(key);
    if (h) g_ht_bytes += h->bytes();
    while (g_ht_bytes > 64u * 1024 * 1024 && !g_ht_lru.empty()) {
        std::string old = g_ht_lru.front();
        g_ht_lru.pop_front();
        if (old == key) { g_ht_lru.push_back(old); break; }
        auto it = g_ht_cache.find(old);
        if (it != g_ht_cache.end()) {
            if (it->second) { g_ht_bytes -= it->second->bytes(); delete it->second; }
            g_ht_cache.erase(it);
        }
    }
}

// The picture as ink densities (0..1) per plane at size x size, from an RGB float image of the same size.
struct Sep { int w, h; std::vector<float> d[3]; std::vector<float> k; };

Sep separate(const std::vector<float>& rgb, int w, int h, int tone)
{
    Sep s;
    s.w = w; s.h = h;
    for (int i = 0; i < 3; i++) s.d[i].assign((size_t)w * h, 0);
    s.k.assign((size_t)w * h, 0);
    for (size_t i = 0; i < (size_t)w * h; i++) {
        float r = rgb[i * 3], g = rgb[i * 3 + 1], b = rgb[i * 3 + 2];
        // a little more contrast and colour than the picture has: print is never shy
        auto curve = [&](float v) { v = v < 0 ? 0 : v > 1 ? 1 : v; return v * v * (3 - 2 * v) * 0.55f + v * 0.45f; };
        r = curve(r); g = curve(g); b = curve(b);
        float lum = 0.3f * r + 0.59f * g + 0.11f * b;
        float c = 1 - r, m = 1 - g, y = 1 - b;
        float k = fminf(c, fminf(m, y));
        float kk = powf(k, 1.7f);            // the black plate takes only the deepest shadows
        float ucr = kk * 0.75f;
        c -= ucr; m -= ucr; y -= ucr;
        m = fmaxf(0.0f, m - 0.55f * fminf(c, y));   // greens come from blue and yellow alone; pink under them only turns them to mud
        if (tone == 1) { c *= 0.7f; m *= 1.2f; }       // warmer
        if (tone == 2) { m *= 0.6f; y *= 0.6f; c *= 1.2f; }   // cooler
        // riso blue absorbs more than a pure cyan would: keep it under pink so shadows do not turn muddy
        s.d[0][i] = fminf(1.0f, m * 0.92f);   // pink
        s.d[1][i] = fminf(1.0f, c * 0.80f);   // blue
        s.d[2][i] = fminf(1.0f, y * 0.95f);   // yellow
        s.k[i] = fminf(1.0f, kk * 0.8f + (lum < 0.12f ? (0.12f - lum) * 3.0f : 0));
    }
    return s;
}

// Screens: pink 75, blue 15, yellow 0 (offset a little), black 45 degrees.
const float ANGLE[4] = {75, 15, 0, 45};

void make_halftone(Halftone& h, const Sep& s, float cell)
{
    const int nw = s.w, nh = s.h;
    h.w = nw; h.h = nh;
    for (int p = 0; p < 4; p++) h.plane[p].assign((size_t)nw * nh, 0);
    for (int p = 0; p < 4; p++) {
        const std::vector<float>& dens = p == 3 ? s.k : s.d[p];
        float ang = ANGLE[p] * PI / 180.0f, ca = cosf(ang), sa = sinf(ang);
        for (int y = 0; y < nh; y++)
            for (int x = 0; x < nw; x++) {
                float u = (x + 0.5f) * ca + (y + 0.5f) * sa, v = -(x + 0.5f) * sa + (y + 0.5f) * ca;
                float iu = floorf(u / cell), iv = floorf(v / cell);
                float cu = (iu + 0.5f) * cell, cv = (iv + 0.5f) * cell;
                float du = u - cu, dv = v - cv;
                // where that dot's centre is in the picture
                float px = cu * ca - cv * sa, py = cu * sa + cv * ca;
                // a few taps around the centre so a dot reflects its neighbourhood
                float dsum = 0;
                static const float tx[5] = {0, 0.3f, -0.3f, 0, 0}, ty[5] = {0, 0, 0, 0.3f, -0.3f};
                for (int t = 0; t < 5; t++) {
                    int sx = (int)(px + tx[t] * cell), sy = (int)(py + ty[t] * cell);
                    sx = sx < 0 ? 0 : sx >= nw ? nw - 1 : sx;
                    sy = sy < 0 ? 0 : sy >= nh ? nh - 1 : sy;
                    dsum += dens[(size_t)sy * nw + sx];
                }
                float d = dsum / 5;
                if (d <= 0.02f) continue;
                float r = cell * sqrtf(fminf(d * 1.28f, 1.6f) / PI);
                float dist = sqrtf(du * du + dv * dv);
                float cov = r - dist + 0.5f;
                if (d > 0.93f) cov = 1;
                if (cov <= 0) continue;
                h.plane[p][(size_t)y * nw + x] = (uint8_t)(255 * (cov > 1 ? 1 : cov));
            }
    }
}

void make_shape(Halftone& h, int shape)
{
    const int nw = h.w, nh = h.h, n = nw < nh ? nw : nh;
    h.alpha.assign((size_t)nw * nh, 255);
    if (shape == 0) return;
    float r = shape == 2 ? n * 0.5f : n * 0.1f;
    for (int y = 0; y < nh; y++)
        for (int x = 0; x < nw; x++) {
            float px = x + 0.5f, py = y + 0.5f;
            float qx = fabsf(px - nw * 0.5f) - (nw * 0.5f - r), qy = fabsf(py - nh * 0.5f) - (nh * 0.5f - r);
            float ox = qx > 0 ? qx : 0, oy = qy > 0 ? qy : 0;
            float d = sqrtf(ox * ox + oy * oy) + fminf(fmaxf(qx, qy), 0.0f) - r;
            float cov = 0.5f - d;
            h.alpha[(size_t)y * nw + x] = (uint8_t)(255 * (cov < 0 ? 0 : cov > 1 ? 1 : cov));
        }
}

Halftone* rotate_halftone(Halftone* h, float tilt)
{
    if (fabsf(tilt) < 0.05f) return h;
    float a = tilt * PI / 180.0f, ca = cosf(a), sa = sinf(a);
    const int nw = h->w, nh = h->h;
    const int mw = (int)ceilf(nw * fabsf(ca) + nh * fabsf(sa)) + 2, mh = (int)ceilf(nw * fabsf(sa) + nh * fabsf(ca)) + 2;
    Halftone* r = new Halftone;
    r->w = mw; r->h = mh;
    for (int p = 0; p < 4; p++) r->plane[p].assign((size_t)mw * mh, 0);
    r->alpha.assign((size_t)mw * mh, 0);
    for (int y = 0; y < mh; y++)
        for (int x = 0; x < mw; x++) {
            float dx = x + 0.5f - mw * 0.5f, dy = y + 0.5f - mh * 0.5f;
            float u = dx * ca + dy * sa + nw * 0.5f - 0.5f, v = -dx * sa + dy * ca + nh * 0.5f - 0.5f;
            int iu = (int)floorf(u), iv = (int)floorf(v);
            if (iu < -1 || iv < -1 || iu >= nw || iv >= nh) continue;
            float fu = u - iu, fv = v - iv;
            auto samp = [&](const std::vector<uint8_t>& pl) {
                auto at = [&](int xx, int yy) -> float { return xx < 0 || yy < 0 || xx >= nw || yy >= nh ? 0.0f : pl[(size_t)yy * nw + xx]; };
                return at(iu, iv) * (1 - fu) * (1 - fv) + at(iu + 1, iv) * fu * (1 - fv) + at(iu, iv + 1) * (1 - fu) * fv + at(iu + 1, iv + 1) * fu * fv;
            };
            r->alpha[(size_t)y * mw + x] = (uint8_t)samp(h->alpha);
            for (int p = 0; p < 4; p++) r->plane[p][(size_t)y * mw + x] = (uint8_t)samp(h->plane[p]);
        }
    delete h;
    return r;
}

// Resamples an RGBA image to n x n by area averaging, over a paper-coloured backdrop.
std::vector<float> to_float_rgb(const unsigned char* px, int w, int h, int nw, int nh, int cx = 0, int cy = 0, int cw = 0, int ch = 0)
{
    if (cw <= 0) { cw = w; ch = h; }
    std::vector<float> o((size_t)nw * nh * 3);
    for (int y = 0; y < nh; y++)
        for (int x = 0; x < nw; x++) {
            int x0 = cx + (int)((int64_t)x * cw / nw), x1 = std::max(x0 + 1, cx + (int)((int64_t)(x + 1) * cw / nw)), y0 = cy + (int)((int64_t)y * ch / nh), y1 = std::max(y0 + 1, cy + (int)((int64_t)(y + 1) * ch / nh));
            float r = 0, g = 0, b = 0;
            int cnt = 0;
            for (int yy = y0; yy < y1 && yy < h; yy++)
                for (int xx = x0; xx < x1 && xx < w; xx++) {
                    const unsigned char* p = px + ((size_t)yy * w + xx) * 4;
                    float a = p[3] / 255.0f;
                    r += (p[0] * a + 255 * (1 - a)) / 255.0f;
                    g += (p[1] * a + 255 * (1 - a)) / 255.0f;
                    b += (p[2] * a + 255 * (1 - a)) / 255.0f;
                    cnt++;
                }
            if (!cnt) cnt = 1;
            o[((size_t)y * nw + x) * 3] = r / cnt; o[((size_t)y * nw + x) * 3 + 1] = g / cnt; o[((size_t)y * nw + x) * 3 + 2] = b / cnt;
        }
    return o;
}
} // namespace

const Halftone* ui_halftone_load(const std::string& path, int size, float tilt, int shape, int tone)
{
    std::string key = strf("%s|%d|%.1f|%d|%d", path.c_str(), size, tilt, shape, tone);
    auto it = g_ht_cache.find(key);
    if (it != g_ht_cache.end()) return it->second;
    std::string data;
    Halftone* res = nullptr;
    if (read_binary_file(path, data)) {
        int w = 0, h = 0, ch = 0;
        unsigned char* px = stbi_load_from_memory((const unsigned char*)data.data(), (int)data.size(), &w, &h, &ch, 4);
        if (px && w > 0 && h > 0) {
            std::vector<float> rgb = to_float_rgb(px, w, h, size, size);
            Sep s = separate(rgb, size, size, tone);
            res = new Halftone;
            make_halftone(*res, s, std::max(2.6f, size / 52.0f));
            make_shape(*res, shape);
            res = rotate_halftone(res, tilt);
        }
        if (px) stbi_image_free(px);
    }
    ht_cache_put(key, res);
    return res;
}

const Halftone* ui_halftone_load_photo(const std::string& path, int w, int h, float tilt, int tone)
{
    std::string key = strf("photo|%s|%d|%d|%.1f|%d", path.c_str(), w, h, tilt, tone);
    auto it = g_ht_cache.find(key);
    if (it != g_ht_cache.end()) return it->second;
    std::string data;
    Halftone* res = nullptr;
    if (read_binary_file(path, data)) {
        int iw = 0, ih = 0, ch = 0;
        unsigned char* px = stbi_load_from_memory((const unsigned char*)data.data(), (int)data.size(), &iw, &ih, &ch, 4);
        if (px && iw > 0 && ih > 0) {
            // crop the picture to the shape of the frame (centre), then average it down
            int cw = iw, chh = ih;
            if ((int64_t)iw * h > (int64_t)ih * w) cw = (int)((int64_t)ih * w / h); else chh = (int)((int64_t)iw * h / w);
            if (cw < 1) cw = 1;
            if (chh < 1) chh = 1;
            std::vector<float> rgb = to_float_rgb(px, iw, ih, w, h, (iw - cw) / 2, (ih - chh) / 2, cw, chh);
            Sep s = separate(rgb, w, h, tone);
            res = new Halftone;
            make_halftone(*res, s, std::max(3.2f, w / 130.0f));   // finer dots than the cover art: a photo has to stay recognisable
            make_shape(*res, 0);
            res = rotate_halftone(res, tilt);
        }
        if (px) stbi_image_free(px);
    }
    ht_cache_put(key, res);
    return res;
}

const Halftone* ui_halftone_generate(uint32_t seed, int size, float tilt, int shape)
{
    std::string key = strf("gen|%u|%d|%.1f|%d", seed, size, tilt, shape);
    auto it = g_ht_cache.find(key);
    if (it != g_ht_cache.end()) return it->second;
    // Cover art in two or three flat colours: a sun or moon over bands of colour, different for every seed.
    static const float PAL[][3] = {{0.95f, 0.30f, 0.55f}, {0.15f, 0.45f, 0.80f}, {1.0f, 0.86f, 0.25f}, {0.2f, 0.62f, 0.55f}, {0.96f, 0.5f, 0.2f}, {0.45f, 0.3f, 0.7f}};
    int np = 6;
    const float* bg = PAL[ui_hash(seed, 1) % np];
    const float* fg = PAL[(ui_hash(seed, 2) % (np - 1) + 1 + ui_hash(seed, 1) % np) % np];
    const float* sun = PAL[ui_hash(seed, 3) % np];
    std::vector<float> rgb((size_t)size * size * 3);
    float sx = 0.25f + 0.5f * hash01(0, 0, seed * 7 + 1), sy = 0.2f + 0.3f * hash01(1, 0, seed * 7 + 2), sr = 0.14f + 0.12f * hash01(2, 0, seed * 7 + 3);
    float ang = hash01(3, 0, seed * 7 + 4) * 0.6f - 0.3f, hor = 0.55f + 0.2f * hash01(4, 0, seed * 7 + 5);
    int bands = 2 + (int)(ui_hash(seed, 9) % 3);
    for (int y = 0; y < size; y++)
        for (int x = 0; x < size; x++) {
            float u = (x + 0.5f) / size, v = (y + 0.5f) / size;
            float col[3] = {1 - (1 - bg[0]) * 0.45f, 1 - (1 - bg[1]) * 0.45f, 1 - (1 - bg[2]) * 0.45f};
            float yy = v - (u - 0.5f) * ang;
            if (yy > hor) {
                float t = (yy - hor) / (1 - hor);
                int band = (int)(t * bands * 1.6f);
                float k = (band % 2 == 0) ? 1.0f : 0.55f;
                for (int c = 0; c < 3; c++) col[c] = 1 - (1 - fg[c]) * k;
            }
            if (hypotf(u - sx, v - sy) < sr) for (int c = 0; c < 3; c++) col[c] = sun[c];
            for (int c = 0; c < 3; c++) rgb[((size_t)y * size + x) * 3 + c] = col[c];
        }
    Sep s = separate(rgb, size, size, 0);
    Halftone* res = new Halftone;
    make_halftone(*res, s, std::max(2.6f, size / 52.0f));
    make_shape(*res, shape);
    res = rotate_halftone(res, tilt);
    ht_cache_put(key, res);
    return res;
}

void ui_halftone_draw(const Halftone* h, int x, int y, int alpha)
{
    if (!h) return;
    BlendScope bs(BL_MULTIPLY, 0);
    for (int p = 0; p < 4; p++) {
        Rgb c(INK_COL[p]);
        const std::vector<uint8_t>& pl = h->plane[p];
        for (int yy = 0; yy < h->h; yy++) {
            int sy = y + yy;
            if (sy < 0 || sy >= SCREEN_H) continue;
            for (int xx = 0; xx < h->w; xx++) {
                int sx = x + xx;
                if (sx < 0 || sx >= SCREEN_W) continue;
                size_t i = (size_t)yy * h->w + xx;
                unsigned v = pl[i];
                if (!v) continue;
                v = div255(v * h->alpha[i]);
                if (alpha < 255) v = div255(v * (unsigned)alpha);
                if (v) blend_px(sx, sy, c, v);
            }
        }
    }
}

int ui_halftone_size(const Halftone* h) { return h ? h->w : 0; }
int ui_halftone_height(const Halftone* h) { return h ? h->h : 0; }

void ui_halftone_clear_cache()
{
    for (auto& kv : g_ht_cache) delete kv.second;
    g_ht_cache.clear();
    g_ht_lru.clear();
    g_ht_bytes = 0;
}

void ui_dots(int x, int y, int w, int h, float cell, float angle_deg, uint32_t ink, const std::function<float(float, float)>& density)
{
    BlendScope bs(BL_MULTIPLY, 0);
    Rgb c(ink);
    float ang = angle_deg * PI / 180.0f, ca = cosf(ang), sa = sinf(ang);
    // walk the rotated grid over the rectangle's bounding circle
    float cx = x + w * 0.5f, cy = y + h * 0.5f, rad = hypotf(w * 0.5f, h * 0.5f) + cell;
    int n = (int)ceilf(rad / cell);
    for (int j = -n; j <= n; j++)
        for (int i = -n; i <= n; i++) {
            float gx = i * cell, gy = j * cell;
            float px = cx + gx * ca - gy * sa, py = cy + gx * sa + gy * ca;
            if (px < x || py < y || px >= x + w || py >= y + h) continue;
            float d = density(px, py);
            if (d <= 0.02f) continue;
            float r = cell * sqrtf(fminf(d, 1.0f) * 1.2f / PI);
            int x0 = (int)floorf(px - r - 1), x1 = (int)ceilf(px + r + 1), y0 = (int)floorf(py - r - 1), y1 = (int)ceilf(py + r + 1);
            for (int yy = std::max(y0, y); yy < std::min(y1, y + h); yy++)
                for (int xx = std::max(x0, x); xx < std::min(x1, x + w); xx++) {
                    if (xx < 0 || yy < 0 || xx >= SCREEN_W || yy >= SCREEN_H) continue;
                    float cov = r - hypotf(xx + 0.5f - px, yy + 0.5f - py) + 0.5f;
                    if (cov <= 0) continue;
                    blend_px(xx, yy, c, (uint32_t)(255 * (cov > 1 ? 1 : cov) * c.a / 255));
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
    BlendScope bs(BL_MULTIPLY, 1);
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

int ui_marker_tally(int x, int y, int n, int h, float w, uint32_t ink, uint32_t seed)
{
    int gap = (int)(h * 0.36f), px = x;
    for (int i = 0; i < n; i++) {
        int in_group = i % 5;
        if (in_group == 4) {
            // the slash across the previous four
            ui_marker_line((float)(px - 3 * gap - h * 0.28f), (float)(y + h * 0.78f), (float)(px + h * 0.12f), (float)(y + h * 0.18f), w, ink, seed + (uint32_t)i * 13);
            px += (int)(h * 0.55f);
        } else {
            float lean = ((int)(ui_hash(seed, (uint32_t)i) % 7) - 3) * 0.5f;
            ui_marker_line(px + lean, (float)y, px - lean * 0.6f, (float)(y + h), w, ink, seed + (uint32_t)i * 13);
            px += gap;
        }
    }
    return px - x;
}

void ui_highlighter(float x, float y, float w, float h, uint32_t ink, int alpha, uint32_t seed)
{
    int pad = 6;
    Mask m((int)x - pad, (int)y - pad, (int)w + 2 * pad, (int)h + 2 * pad);
    for (int cx = (int)x; cx < (int)(x + w); cx++) {
        float top = y + ui_noise(cx * 0.05f, 0.1f, seed) * 1.6f + 1.0f, bot = y + h + ui_noise(cx * 0.05f, 0.9f, seed) * 1.6f;
        // slanted, slightly rough ends
        float slant = (cx - x < 8) ? (8 - (cx - x)) * 0.35f : (x + w - cx < 8 ? (8 - (x + w - cx)) * 0.35f : 0);
        for (int cy = (int)floorf(top + slant); cy <= (int)ceilf(bot - slant); cy++) {
            float cov = fminf(1.0f, fminf(cy + 1 - (top + slant), (bot - slant) - cy));
            if (cov > 0) m.max_at(cx, cy, (unsigned)(255 * cov));
        }
    }
    std::function<float(int, int)> tex = [&](int px, int py) { return 0.9f + 0.1f * ui_noise(px * 0.03f, py * 1.1f, seed + 9); };
    BlendScope bs(BL_MULTIPLY, 1);
    m.paint((ink & 0x00FFFFFFu) | ((uint32_t)alpha << 24), &tex);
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
    BlendScope bs(BL_MULTIPLY, 0);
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
