#include "audio.h"
#include "platform.h"
#include "common.h"

#include <math.h>
#include <string.h>
#include <stdlib.h>
#include <stdio.h>

#ifdef __PS4__
#include <orbis/AudioOut.h>
#endif

namespace {

const int GRAIN = 1024;                  // frames per output buffer (21 ms)
const size_t RING = 1u << 19;            // frames: 10.9 s at 48 kHz (2 MB)

int16_t g_ring[RING * 2];
volatile int64_t g_wr = 0, g_rd = 0;     // frames written / consumed
volatile int g_flush = 0, g_playing = 0, g_underrun = 0;
volatile float g_vol = 0.6f, g_static_target = 0, g_master = 1.0f, g_level = 0, g_click = 0;
volatile int g_static_on = 1;
volatile int g_started = 0, g_ok = 0;

#ifdef __PS4__
int g_port = -1;
#endif

uint32_t g_rng = 0x1234567u;
inline float rnd()   // -1..1
{
    g_rng = g_rng * 1664525u + 1013904223u;
    return (float)(int32_t)g_rng * (1.0f / 2147483648.0f);
}

// One grain of output into out[GRAIN*2].
void render(int16_t* out)
{
    static float vol_s = 0, stat_s = 0, master_s = 1, lp = 0, lp2 = 0, env_pop = 0, whistle_ph = 0, level_s = 0;
    static float click_env = 0, click_lp = 0;
    static int pop_wait = 3000;
    if (g_flush) {
        g_rd = g_wr;
        __atomic_thread_fence(__ATOMIC_SEQ_CST);
        g_flush = 0;
    }
    int64_t avail = g_wr - g_rd;
    bool playing = g_playing != 0;
    int n = 0;
    if (playing) {
        n = avail < GRAIN ? (int)avail : GRAIN;
        if (n < GRAIN) g_underrun = 1;   // ran dry: the stream thread turns the static on and refills
    }
    float vol_t = g_vol * g_vol, stat_t = g_static_on ? g_static_target : 0.0f, master_t = g_master;
    float click_in = g_click;
    if (click_in > 0) { click_env = click_in; g_click = 0; }
    double ss = 0;
    for (int i = 0; i < GRAIN; i++) {
        vol_s += (vol_t - vol_s) * 0.002f;
        stat_s += (stat_t - stat_s) * 0.0006f;
        master_s += (master_t - master_s) * 0.0008f;
        float l = 0, r = 0;
        if (i < n) {
            size_t idx = (size_t)((g_rd + i) & (RING - 1)) * 2;
            l = g_ring[idx] * (1.0f / 32768.0f);
            r = g_ring[idx + 1] * (1.0f / 32768.0f);
            ss += 0.5 * (l * l + r * r);
        }
        l *= vol_s * master_s;
        r *= vol_s * master_s;
        if (stat_s > 0.0008f) {
            // static: hiss with a little low rumble, crackles, and a faint heterodyne whistle that drifts
            float w = rnd();
            lp += (w - lp) * 0.30f;
            lp2 += (lp - lp2) * 0.05f;
            float hiss = lp * 0.55f + w * 0.25f + lp2 * 0.8f;
            if (--pop_wait <= 0) { env_pop = 0.4f + 0.5f * fabsf(rnd()); pop_wait = 400 + (int)(fabsf(rnd()) * 9000); }
            float pop = env_pop * rnd();
            env_pop *= 0.985f;
            whistle_ph += 6.2831853f * (1100.0f + 700.0f * sinf(whistle_ph * 0.0004f)) / 48000.0f;
            if (whistle_ph > 6.2831853f * 1000) whistle_ph -= 6.2831853f * 1000;
            float whistle = sinf(whistle_ph) * 0.05f;
            float s = (hiss * 0.20f + pop * 0.22f + whistle) * stat_s * vol_s * master_s * 1.6f;
            l += s;
            r += s * 0.93f;
        }
        if (click_env > 0.001f) {
            float w = rnd();
            click_lp += (w - click_lp) * 0.6f;
            float c = (w - click_lp) * click_env * 0.5f * vol_s * 2.2f;   // high-passed noise: a tick
            l += c; r += c;
            click_env *= 0.992f;
        }
        // soft clip
        l = l > 0.92f ? 0.92f + (l - 0.92f) * 0.2f : l < -0.92f ? -0.92f + (l + 0.92f) * 0.2f : l;
        r = r > 0.92f ? 0.92f + (r - 0.92f) * 0.2f : r < -0.92f ? -0.92f + (r + 0.92f) * 0.2f : r;
        l = l > 1 ? 1 : l < -1 ? -1 : l;
        r = r > 1 ? 1 : r < -1 ? -1 : r;
        out[i * 2] = (int16_t)lrintf(l * 32767.0f);
        out[i * 2 + 1] = (int16_t)lrintf(r * 32767.0f);
    }
    // meter: RMS of the stream before volume; fast attack, slower release
    float rms = (float)sqrt(ss / GRAIN);
    float lv = rms > 0.0001f ? (20.0f * log10f(rms) + 48.0f) / 40.0f : 0.0f;
    lv = lv < 0 ? 0 : lv > 1 ? 1 : lv;
    level_s = lv > level_s ? lv : level_s + (lv - level_s) * 0.25f;
    g_level = level_s;
    if (n > 0) {
        __atomic_thread_fence(__ATOMIC_SEQ_CST);
        g_rd = g_rd + n;
    }
}

#ifdef __PS4__

void* thread_main(void*)
{
    static int16_t out[GRAIN * 2];
    for (;;) {
        render(out);
        sceAudioOutOutput(g_port, out);   // blocks until the previous buffer has started playing
    }
    return nullptr;
}

#else

FILE* g_wav = nullptr;
uint32_t g_wav_bytes = 0;

void wav_close()
{
    if (!g_wav) return;
    uint32_t v;
    fseek(g_wav, 4, SEEK_SET); v = 36 + g_wav_bytes; fwrite(&v, 4, 1, g_wav);
    fseek(g_wav, 40, SEEK_SET); v = g_wav_bytes; fwrite(&v, 4, 1, g_wav);
    fclose(g_wav);
    g_wav = nullptr;
}

void* thread_main(void*)
{
    static int16_t out[GRAIN * 2];
    double next = now_s();
    const bool fast = getenv("LONGWAVE_FAST") != nullptr;   // tests: do not wait in real time
    for (;;) {
        render(out);
        if (g_wav) {
            fwrite(out, 4, GRAIN, g_wav);
            g_wav_bytes += GRAIN * 4;
            fflush(g_wav);
            // keep the header honest while running
            long pos = ftell(g_wav);
            uint32_t v = 36 + g_wav_bytes;
            fseek(g_wav, 4, SEEK_SET); fwrite(&v, 4, 1, g_wav);
            fseek(g_wav, 40, SEEK_SET); v = g_wav_bytes; fwrite(&v, 4, 1, g_wav);
            fseek(g_wav, pos, SEEK_SET);
        }
        next += (double)GRAIN / 48000.0;
        double d = next - now_s();
        if (!fast && d > 0) sleep_ms((int)(d * 1000));
        else if (fast) sleep_ms(1);
        else next = now_s();
    }
    return nullptr;
}

#endif

} // namespace

bool audio_start()
{
    if (g_started) return g_ok != 0;
    g_started = 1;
#ifdef __PS4__
    int ri = sceAudioOutInit();   // (an error if already initialised: harmless)
    // the main port belongs to the system user (255); the console user as a fallback (Lumen does the same)
    int32_t users[2] = {255, platform_user()};
    for (int u = 0; u < 2 && g_port < 0; u++) {
        g_port = sceAudioOutOpen(users[u], ORBIS_AUDIO_OUT_PORT_TYPE_MAIN, 0, GRAIN, 48000, ORBIS_AUDIO_OUT_PARAM_FORMAT_S16_STEREO);
        if (g_port < 0) logf("audio out: open (user %d) -> 0x%08x", users[u], (unsigned)g_port);
    }
    if (g_port < 0) { logf("audio out: init 0x%08x, no port", (unsigned)ri); return false; }
    int32_t vol[8] = {32768, 32768, 32768, 32768, 32768, 32768, 32768, 32768};   // SCE_AUDIO_VOLUME_0DB
    sceAudioOutSetVolume(g_port, 0xFF, vol);
    logf("audio out: port %d", g_port);
#else
    if (const char* w = getenv("LONGWAVE_WAV")) {
        g_wav = fopen(w, "wb");
        if (g_wav) {
            uint8_t h[44] = {'R','I','F','F',0,0,0,0,'W','A','V','E','f','m','t',' ',16,0,0,0,1,0,2,0,0x80,0xBB,0,0,0,0xEE,2,0,4,0,16,0,'d','a','t','a',0,0,0,0};
            fwrite(h, 1, 44, g_wav);
        }
    }
#endif
    if (!thread_start(thread_main, nullptr, 256 << 10, "lw_audio", true)) { logf("audio: thread did not start"); return false; }
    g_ok = 1;
    return true;
}

bool audio_available() { return g_ok != 0; }
size_t audio_free_frames() { return RING - 1 - (size_t)(g_wr - g_rd); }
size_t audio_fill_frames() { int64_t d = g_wr - g_rd; return d < 0 ? 0 : (size_t)d; }

void audio_push(const int16_t* stereo, size_t frames)
{
    int64_t w = g_wr;
    for (size_t i = 0; i < frames; i++) {
        size_t idx = (size_t)((w + (int64_t)i) & (RING - 1)) * 2;
        g_ring[idx] = stereo[i * 2];
        g_ring[idx + 1] = stereo[i * 2 + 1];
    }
    __atomic_thread_fence(__ATOMIC_SEQ_CST);
    g_wr = w + (int64_t)frames;
}

void audio_flush()
{
    if (!g_ok) { g_rd = g_wr; return; }
    g_flush = 1;
    for (int i = 0; i < 80 && g_flush; i++) sleep_ms(1);   // the playback thread drops the rest within ~20 ms
}

void audio_set_playing(bool on)
{
    if (on && !g_playing) g_underrun = 0;   // an underrun from before (a flush under a playing ring) is not this playback's
    g_playing = on ? 1 : 0;
}
bool audio_playing() { return g_playing != 0; }
bool audio_take_underrun() { if (!g_underrun) return false; g_underrun = 0; return true; }
void audio_set_volume(float v) { g_vol = v < 0 ? 0 : v > 1 ? 1 : v; }
float audio_volume() { return g_vol; }
void audio_set_static(float level) { g_static_target = level < 0 ? 0 : level > 1 ? 1 : level; }
void audio_set_master(float gain) { g_master = gain < 0 ? 0 : gain > 1 ? 1 : gain; }
void audio_click(float strength) { g_click = strength; }
void audio_set_static_enabled(bool on) { g_static_on = on ? 1 : 0; }
float audio_level() { return g_level; }
