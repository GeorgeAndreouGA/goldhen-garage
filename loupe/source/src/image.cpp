// Loupe - pictures: a title's icon as a developed positive or as the orange negative it starts out as.
#include "ui_internal.h"

#include <stdlib.h>
#include <map>
#include <memory>

#define STB_IMAGE_IMPLEMENTATION
#define STBI_ONLY_PNG
#define STBI_NO_LINEAR
#define STBI_NO_HDR
#include "../third_party/stb_image.h"

struct Pic {
    int size = 0;
    std::vector<uint32_t> pos;   // 0xAARRGGBB
    std::vector<uint32_t> neg;
};

namespace {
std::map<std::string, std::unique_ptr<Pic>> g_pics;

// Colour negative film: an orange base with the picture's colours reversed on it, flat and low in contrast.
uint32_t negative_of(uint32_t c)
{
    float r = ((c >> 16) & 255) / 255.0f, g = ((c >> 8) & 255) / 255.0f, b = (c & 255) / 255.0f;
    float nr = 236.0f * (1.0f - 0.80f * r), ng = 142.0f * (1.0f - 0.84f * g), nb = 64.0f * (1.0f - 0.78f * b);
    return (c & 0xFF000000u) | ((uint32_t)nr << 16) | ((uint32_t)ng << 8) | (uint32_t)nb;
}

Pic* build(const unsigned char* rgba, int w, int h, int size)
{
    auto p = std::make_unique<Pic>();
    p->size = size;
    p->pos.assign((size_t)size * size, 0);
    p->neg.assign((size_t)size * size, 0);
    for (int y = 0; y < size; y++) {
        float y0 = (float)y * h / size, y1 = (float)(y + 1) * h / size;
        for (int x = 0; x < size; x++) {
            float x0 = (float)x * w / size, x1 = (float)(x + 1) * w / size;
            float sr = 0, sg = 0, sb = 0, sa = 0, wt = 0;
            for (int yy = (int)y0; yy < (int)ceilf(y1) && yy < h; yy++) {
                float wy = fminf((float)yy + 1, y1) - fmaxf((float)yy, y0);
                for (int xx = (int)x0; xx < (int)ceilf(x1) && xx < w; xx++) {
                    float wx = fminf((float)xx + 1, x1) - fmaxf((float)xx, x0);
                    float k = wx * wy;
                    const unsigned char* q = rgba + ((size_t)yy * w + xx) * 4;
                    sr += q[0] * k; sg += q[1] * k; sb += q[2] * k; sa += q[3] * k; wt += k;
                }
            }
            if (wt <= 0) continue;
            uint32_t a = (uint32_t)(sa / wt + 0.5f);
            // an icon with transparent corners is laid on black, like the film base
            float af = a / 255.0f;
            uint32_t c = 0xFF000000u | ((uint32_t)(sr / wt * af + 0.5f) << 16) | ((uint32_t)(sg / wt * af + 0.5f) << 8) | (uint32_t)(sb / wt * af + 0.5f);
            p->pos[(size_t)y * size + x] = c;
            p->neg[(size_t)y * size + x] = negative_of(c);
        }
    }
    Pic* raw = p.release();
    return raw;
}

size_t g_pic_bytes = 0;

// Pictures come in sizes from 86 to 472 pixels (1.8 MB for the one under the lens), so the cache is bounded by memory, not by count.
const Pic* store(const std::string& key, Pic* p)
{
    size_t need = (size_t)p->size * p->size * 8;
    if (g_pic_bytes + need > (64u << 20)) { g_pics.clear(); g_pic_bytes = 0; }
    g_pic_bytes += need;
    g_pics[key].reset(p);
    return p;
}
} // namespace

const Pic* pic_from_png(const std::string& key, const std::string& png, int size)
{
    std::string k = strf("%d|%zu|", size, png.size()) + key;   // the size too: another file under the same name has another picture
    auto it = g_pics.find(k);
    if (it != g_pics.end()) return it->second.get();
    int w = 0, h = 0, n = 0;
    unsigned char* px = stbi_load_from_memory((const unsigned char*)png.data(), (int)png.size(), &w, &h, &n, 4);
    if (!px) return nullptr;
    Pic* p = build(px, w, h, size);
    stbi_image_free(px);
    return store(k, p);
}

const Pic* pic_load(const std::string& path, int size)
{
    std::string k = strf("%d|", size) + path;
    auto it = g_pics.find(k);
    if (it != g_pics.end()) return it->second.get();
    int w = 0, h = 0, n = 0;
    unsigned char* px = stbi_load(path.c_str(), &w, &h, &n, 4);
    if (!px) return nullptr;
    Pic* p = build(px, w, h, size);
    stbi_image_free(px);
    return store(k, p);
}

const Pic* pic_generated(uint32_t seed, int size)
{
    std::string k = strf("%d|gen%u", size, seed);
    auto it = g_pics.find(k);
    if (it != g_pics.end()) return it->second.get();
    std::vector<unsigned char> px((size_t)128 * 128 * 4);
    uint32_t h1 = ui_hash(seed, 1), h2 = ui_hash(seed, 2), h3 = ui_hash(seed, 3);
    float ca[3] = {(float)(40 + h1 % 150), (float)(40 + (h1 >> 8) % 150), (float)(60 + (h1 >> 16) % 150)};
    float cb[3] = {(float)(120 + h2 % 120), (float)(100 + (h2 >> 8) % 120), (float)(80 + (h2 >> 16) % 120)};
    float cx = 20 + h3 % 88, cy = 20 + (h3 >> 8) % 88, r = 24 + (h3 >> 16) % 30;
    for (int y = 0; y < 128; y++)
        for (int x = 0; x < 128; x++) {
            float t = (float)y / 127.0f;
            float d = hypotf(x - cx, y - cy);
            float in = d < r ? 1.0f : 0.0f;
            for (int c = 0; c < 3; c++) {
                float v = ca[c] + (cb[c] - ca[c]) * t;
                v = v * (1.0f - in) + (255 - v) * in * 0.9f;
                px[((size_t)y * 128 + x) * 4 + c] = (unsigned char)v;
            }
            px[((size_t)y * 128 + x) * 4 + 3] = 255;
        }
    return store(k, build(px.data(), 128, 128, size));
}

void pic_draw(const Pic* p, int x0, int y0, float develop, int alpha)
{
    if (!p) return;
    float d = develop < 0 ? 0 : develop > 1 ? 1 : develop;
    d = d * d * (3 - 2 * d);
    int di = (int)(d * 256);
    int sz = p->size;
    for (int y = 0; y < sz; y++) {
        int sy = y0 + y;
        if (sy < 0 || sy >= SCREEN_H) continue;
        const uint32_t* pr = &p->pos[(size_t)y * sz];
        const uint32_t* nr = &p->neg[(size_t)y * sz];
        uint32_t* dst = g_px + (size_t)sy * g_pitch;
        for (int x = 0; x < sz; x++) {
            int sx = x0 + x;
            if (sx < 0 || sx >= SCREEN_W) continue;
            uint32_t a = pr[x], b = nr[x];
            uint32_t r = (((b >> 16) & 255) * (256 - di) + ((a >> 16) & 255) * di) >> 8;
            uint32_t g = (((b >> 8) & 255) * (256 - di) + ((a >> 8) & 255) * di) >> 8;
            uint32_t bl = ((b & 255) * (256 - di) + (a & 255) * di) >> 8;
            // half-developed film is milky: lift the shadows a little in between
            if (di > 8 && di < 248) { int fog = (int)(24.0f * sinf(d * 3.14159f)); r = std::min<uint32_t>(255, r + fog); g = std::min<uint32_t>(255, g + fog); bl = std::min<uint32_t>(255, bl + fog); }
            if (alpha >= 255) dst[sx] = 0xFF000000u | (r << 16) | (g << 8) | bl;
            else {
                uint32_t o = dst[sx], ia = 255 - alpha;
                dst[sx] = 0xFF000000u | (div255(r * alpha + ((o >> 16) & 255) * ia) << 16) | (div255(g * alpha + ((o >> 8) & 255) * ia) << 8) | div255(bl * alpha + (o & 255) * ia);
            }
        }
    }
}

void pic_draw_lens(const Pic* p, float cx, float cy, float radius, float develop)
{
    if (!p) return;
    float d = develop < 0 ? 0 : develop > 1 ? 1 : develop;
    d = d * d * (3 - 2 * d);
    int sz = p->size;
    float half = sz / 2.0f;
    int x0 = (int)(cx - radius) - 1, y0 = (int)(cy - radius) - 1, x1 = (int)(cx + radius) + 2, y1 = (int)(cy + radius) + 2;
    auto sample = [&](const std::vector<uint32_t>& v, float u, float w, float& r, float& g, float& b) {
        float fu = u - 0.5f, fw = w - 0.5f;
        int iu = (int)floorf(fu), iw = (int)floorf(fw);
        float tu = fu - iu, tw = fw - iw;
        auto at = [&](int xx, int yy) -> uint32_t { xx = xx < 0 ? 0 : xx >= sz ? sz - 1 : xx; yy = yy < 0 ? 0 : yy >= sz ? sz - 1 : yy; return v[(size_t)yy * sz + xx]; };
        uint32_t c00 = at(iu, iw), c10 = at(iu + 1, iw), c01 = at(iu, iw + 1), c11 = at(iu + 1, iw + 1);
        auto mix = [&](int sh) { return (float)((c00 >> sh) & 255) * (1 - tu) * (1 - tw) + (float)((c10 >> sh) & 255) * tu * (1 - tw) + (float)((c01 >> sh) & 255) * (1 - tu) * tw + (float)((c11 >> sh) & 255) * tu * tw; };
        r = mix(16); g = mix(8); b = mix(0);
    };
    for (int y = y0; y < y1; y++) {
        if (y < 0 || y >= SCREEN_H) continue;
        for (int x = x0; x < x1; x++) {
            if (x < 0 || x >= SCREEN_W) continue;
            float dx = x + 0.5f - cx, dy = y + 0.5f - cy;
            float dist = hypotf(dx, dy);
            float edge = radius - dist;
            if (edge <= -0.5f) continue;
            float u = dist / radius;
            // magnified in the middle, bent in towards the rim (a simple lens: the picture is pushed outwards there)
            float zoom = 1.0f / (1.0f + 0.16f * u * u);
            float su = half + dx / radius * half * 0.94f * (1.0f - 0.10f * u * u) * zoom * 1.0f;
            float sv = half + dy / radius * half * 0.94f * (1.0f - 0.10f * u * u) * zoom * 1.0f;
            float pr, pg, pb, nr, ng, nb;
            sample(p->pos, su, sv, pr, pg, pb);
            sample(p->neg, su, sv, nr, ng, nb);
            float r = nr + (pr - nr) * d, g = ng + (pg - ng) * d, b = nb + (pb - nb) * d;
            float dark = 1.0f - 0.38f * powf(u, 3.0f);   // the rim of a lens is darker than its middle
            r *= dark; g *= dark; b *= dark;
            float cov = edge >= 0.5f ? 1.0f : edge + 0.5f;
            uint32_t o = g_px[(size_t)y * g_pitch + x];
            float ia = 1.0f - cov;
            g_px[(size_t)y * g_pitch + x] = 0xFF000000u | ((uint32_t)(r * cov + ((o >> 16) & 255) * ia) << 16) | ((uint32_t)(g * cov + ((o >> 8) & 255) * ia) << 8) | (uint32_t)(b * cov + (o & 255) * ia);
        }
    }
}

void pic_clear_cache() { g_pics.clear(); g_pic_bytes = 0; }
