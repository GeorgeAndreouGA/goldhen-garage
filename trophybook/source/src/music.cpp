// Trophy Book - calm background music, made up on the spot. No audio files: a slightly wobbly electric piano rolling through
// warm chords in G major, a kalimba that wanders over them, a soft bass, a muffled kick, a brushed rim-shot and hats with a
// lazy swing, and a thin bed of paper-and-vinyl crackle, all through a small reverb. 72 beats a minute, sixteen bars
// (53 seconds), then round again; the loop has no seam because the sound simply carries on over the bar line.
// The sound design is shared with Tally (same author); the tune is a different one.
#include "music.h"

#include <math.h>
#include <string.h>
#include <stdlib.h>
#if defined(__SSE__)
#include <xmmintrin.h>
#endif

#ifdef __PS4__
#include <pthread.h>
#include <orbis/AudioOut.h>
#include "common.h"
#include "platform.h"
#endif

namespace {

const int SR = 48000;
const int BEAT = SR * 60 / 72;            // 40000 samples
const int EIGHTH = BEAT / 2;
const int SWING = 3000;                   // the off-beat eighths come a little late
const int BAR = BEAT * 4;
const int BARS = 16;
const int LOOP = BAR * BARS;
const float TAU = 6.2831853f;

// ---- the score. Chords: the bass note and four notes for the piano (MIDI numbers, 60 = middle C).
struct Chord { int bass; int pf[4]; };
const Chord CHORDS[BARS] = {
    {43, {59, 62, 66, 69}},   //  1 Gmaj9
    {40, {55, 59, 62, 66}},   //  2 Em9
    {48, {59, 62, 64, 67}},   //  3 Cmaj9
    {50, {57, 60, 64, 66}},   //  4 D9
    {47, {57, 62, 66, 69}},   //  5 Bm7
    {40, {55, 59, 62, 67}},   //  6 Em7
    {45, {55, 59, 60, 64}},   //  7 Am9
    {50, {57, 60, 62, 66}},   //  8 D7
    {43, {59, 62, 66, 69}},   //  9 Gmaj9
    {47, {57, 62, 66, 69}},   // 10 Bm7
    {48, {59, 62, 64, 67}},   // 11 Cmaj9
    {45, {55, 60, 64, 67}},   // 12 Am7
    {40, {55, 59, 62, 66}},   // 13 Em9
    {45, {55, 59, 61, 64}},   // 14 A9
    {50, {57, 60, 62, 66}},   // 15 D7
    {43, {59, 62, 66, 69}},   // 16 Gmaj9
};

// Kalimba melody: eight eighth-note slots a bar, 0 = rest. Every note belongs to the chord under it (or passes by one).
const int MELODY[BARS][8] = {
    {74, 0, 0, 71, 0, 0, 69, 0},
    {0, 0, 71, 0, 67, 0, 0, 0},
    {76, 0, 0, 74, 0, 71, 0, 0},
    {72, 0, 0, 69, 0, 0, 66, 0},
    {74, 0, 0, 71, 0, 0, 66, 0},
    {67, 0, 71, 0, 74, 0, 0, 0},
    {72, 0, 0, 71, 0, 67, 0, 0},
    {69, 0, 72, 0, 0, 0, 66, 0},
    {79, 0, 0, 78, 0, 74, 0, 0},
    {78, 0, 74, 0, 0, 71, 0, 0},
    {76, 0, 0, 74, 0, 71, 0, 67},
    {72, 0, 0, 69, 0, 0, 67, 0},
    {71, 0, 74, 0, 78, 0, 0, 0},
    {76, 0, 0, 73, 0, 0, 71, 0},
    {74, 0, 72, 0, 69, 0, 0, 66},
    {71, 0, 0, 0, 74, 0, 0, 0},
};

float mtof(int n) { return 440.0f * powf(2.0f, (n - 69) / 12.0f); }

float g_sin[4097];
inline float tsin(float ph)   // ph in cycles
{
    ph += 4.0f;
    ph -= (float)(int)ph;
    float x = ph * 4096.0f;
    int i = (int)x;
    float f = x - i;
    return g_sin[i] + (g_sin[i + 1] - g_sin[i]) * f;
}
inline float wrap1(float p) { return p - (float)(int)p; }

// ---- voices
struct Tine {            // electric piano / kalimba note
    bool on;
    float ph, mph, tph, inc, minc, tinc;
    float env, edecay, idx, idecay, tine, level, pan;
    bool kalimba;
};
struct Kick { float ph, f, env, tone; };
struct Pad { float ph[4][2], inc[4][2]; float gain, target; };
struct Comb { float buf[1500]; int len, pos; float store; };
struct Allpass { float buf[700]; int len, pos; };

struct Synth {
    long pos;
    Tine t[16];
    int t_next;
    Pad pad[2];
    int pad_active;
    float bass_ph, bass_inc, bass_env, bass_decay, bass_level;
    Kick kick;
    float rim_env, rim_tone_ph, hat_env, hat_pan, rim_lp, rim_hp, noise_prev, hat_hp;
    float crackle_env, crackle_pan;
    uint32_t rng;
    float lfo1, lfo2;
    float delayL[30000], delayR[30000];
    int dpos;
    float dlpL, dlpR;
    Comb combL[4], combR[4];
    Allpass apL[2], apR[2];
    float mlpL, mlpR, padlpL, padlpR, hissL, hissR;
    float gain, target;
    bool ready;
};
Synth S;
const float DN = 1e-18f;

void synth_init()
{
    for (int i = 0; i < 4097; i++) g_sin[i] = sinf(TAU * i / 4096.0f);
    memset(&S, 0, sizeof(S));
    S.rng = 20261215u;
    S.target = 1.0f;
    static const int cl[4] = {1117, 1188, 1277, 1356}, cr[4] = {1142, 1213, 1302, 1381};
    static const int al[2] = {556, 441}, ar[2] = {581, 466};
    for (int i = 0; i < 4; i++) { S.combL[i].len = cl[i]; S.combR[i].len = cr[i]; }
    for (int i = 0; i < 2; i++) { S.apL[i].len = al[i]; S.apR[i].len = ar[i]; }
    S.pos = LOOP - 1;
    S.ready = true;
}

inline float noise()
{
    S.rng = S.rng * 1664525u + 1013904223u;
    return ((S.rng >> 9) & 0xFFFF) / 32768.0f - 1.0f;
}

void new_tine(int note, float level, float pan, bool kalimba)
{
    Tine& p = S.t[S.t_next];
    S.t_next = (S.t_next + 1) % 16;
    p.on = true;
    p.ph = p.mph = p.tph = 0;
    p.kalimba = kalimba;
    float f = mtof(note);
    p.inc = f / SR;
    if (kalimba) {
        p.minc = p.inc * 5.4f;            // the metallic overtone of a tine
        p.tinc = p.inc * 2.0f;
        p.edecay = expf(-1.0f / (1.0f * SR));
        p.idecay = expf(-1.0f / (0.11f * SR));
        p.idx = 0.55f;
    } else {
        p.minc = p.inc;                   // electric piano: a body that is a little bell-like at first
        p.tinc = p.inc * 14.0f;           // and a short high "tine" on the attack
        p.edecay = expf(-1.0f / ((2.4f - (note - 48) * 0.02f) * SR));
        p.idecay = expf(-1.0f / (0.45f * SR));
        p.idx = 0.9f;
    }
    p.env = 0.0f;
    p.tine = 1.0f;
    p.level = level;
    p.pan = pan;
}

void new_pad(int bar)
{
    const Chord& c = CHORDS[bar];
    const Chord& prev = CHORDS[(bar + BARS - 1) % BARS];
    if (memcmp(c.pf, prev.pf, sizeof(c.pf)) == 0 && S.pad[S.pad_active].target > 0.5f) return;
    S.pad_active ^= 1;
    Pad& g = S.pad[S.pad_active];
    for (int v = 0; v < 4; v++) {
        float f = mtof(c.pf[v] - 12);
        g.inc[v][0] = f * 1.0019f / SR;
        g.inc[v][1] = f * 0.9981f / SR;
    }
    g.target = 1.0f;
    S.pad[S.pad_active ^ 1].target = 0.0f;
}

void new_bass(int note, float level, float decay_s)
{
    S.bass_inc = mtof(note) / SR;
    S.bass_env = 0.0f;
    S.bass_decay = expf(-1.0f / (decay_s * SR));
    S.bass_level = level;
}

// one step of the grid: slot 0..7 of a bar
void on_slot(int bar, int slot)
{
    const Chord& c = CHORDS[bar];
    if (slot == 0) {
        new_pad(bar);
        new_bass(c.bass, 1.0f, 1.9f);
        // the chord is rolled, lowest note first, each a few milliseconds after the one before
        for (int v = 0; v < 4; v++) new_tine(c.pf[v], 0.060f - v * 0.005f, -0.2f + v * 0.13f, false);
        S.kick.env = 1.0f; S.kick.f = 125.0f; S.kick.ph = 0;
    }
    if (slot == 3) { new_tine(c.pf[2] + 12, 0.028f, 0.25f, false); new_tine(c.pf[3] + 12, 0.024f, 0.05f, false); }
    if (slot == 5) { new_bass(c.bass + (bar % 2 ? 7 : 0), 0.55f, 0.9f); S.kick.env = 0.8f; S.kick.f = 120.0f; S.kick.ph = 0; }
    if (slot == 6) { new_tine(c.pf[1] + 12, 0.026f, -0.2f, false); }
    if (slot == 2 || slot == 6) { S.rim_env = 1.0f; S.rim_tone_ph = 0; }
    S.hat_env = (slot & 1) ? 0.55f : 1.0f;
    S.hat_pan = ((slot * 3) % 5 - 2) * 0.12f;
    int m = MELODY[bar][slot];
    if (m) new_tine(m, 0.060f, ((slot * 7) % 5 - 2) * 0.14f, true);
}

}  // namespace

double music_loop_seconds() { return (double)LOOP / SR; }

static volatile float g_target_gain = 1.0f;
static volatile bool g_enabled = true;

void music_set_enabled(bool on)
{
    g_enabled = on;
    g_target_gain = on ? 1.0f : 0.0f;
}

bool music_enabled() { return g_enabled; }

void music_render(int16_t* out, int frames)
{
    if (!S.ready) synth_init();
    S.target = g_target_gain;
    if (S.target == 0.0f && S.gain < 1e-4f) {
        memset(out, 0, (size_t)frames * 4);
        return;
    }
    const float pad_atk = 1.0f - expf(-1.0f / (0.6f * SR)), pad_rel = 1.0f - expf(-1.0f / (1.1f * SR));
    const float fade = 1.0f - expf(-1.0f / (0.7f * SR));
    const float lp_m = 1.0f - expf(-TAU * 6200.0f / SR), lp_pad = 1.0f - expf(-TAU * 1500.0f / SR), lp_d = 1.0f - expf(-TAU * 2400.0f / SR);
    const float rim_lp_c = 1.0f - expf(-TAU * 5200.0f / SR), rim_hp_c = 1.0f - expf(-TAU * 900.0f / SR);
    const float hat_decay = expf(-1.0f / (0.028f * SR)), rim_decay = expf(-1.0f / (0.085f * SR));
    const float kick_decay = expf(-1.0f / (0.20f * SR)), kick_pitch = expf(-1.0f / (0.035f * SR));
    const float bass_atk = 1.0f / (0.015f * SR);
    const float crackle_decay = expf(-1.0f / (0.0012f * SR));
    const float hiss_lp = 1.0f - expf(-TAU * 3000.0f / SR);

    for (int i = 0; i < frames; i++) {
        S.pos = (S.pos + 1) % LOOP;
        int within = (int)(S.pos % EIGHTH);
        int slot = (int)(S.pos / EIGHTH);
        // even eighths land on the grid, odd ones a little late
        if (within == 0 && !(slot & 1)) on_slot(slot / 8, slot % 8);
        else if ((slot & 1) && within == SWING) on_slot(slot / 8, slot % 8);
        else if (!(slot & 1) && false) {}
        // the tape wobble: a slow drift and a faster flutter, a few cents each
        S.lfo1 = wrap1(S.lfo1 + 0.31f / SR);
        S.lfo2 = wrap1(S.lfo2 + 3.3f / SR);
        float wob = 1.0f + 0.0022f * tsin(S.lfo1) + 0.0007f * tsin(S.lfo2);

        // pad: four sines a bar of warmth under the piano
        float padL = 0, padR = 0;
        for (int g = 0; g < 2; g++) {
            Pad& pg = S.pad[g];
            pg.gain += (pg.target - pg.gain) * (pg.target > pg.gain ? pad_atk : pad_rel);
            if (pg.gain < 1e-5f) continue;
            float l = 0, r = 0;
            for (int v = 0; v < 4; v++) {
                float a = 0, b = 0;
                for (int k = 0; k < 2; k++) {
                    pg.ph[v][k] = wrap1(pg.ph[v][k] + pg.inc[v][k] * wob);
                    (k ? b : a) = tsin(pg.ph[v][k]) + 0.15f * tsin(pg.ph[v][k] * 2.0f);
                }
                l += a * 0.7f + b * 0.3f;
                r += a * 0.3f + b * 0.7f;
            }
            padL += l * pg.gain * 0.020f;
            padR += r * pg.gain * 0.020f;
        }
        S.padlpL += lp_pad * (padL - S.padlpL);
        S.padlpR += lp_pad * (padR - S.padlpR);
        padL = S.padlpL; padR = S.padlpR;

        // bass
        float bass = 0;
        if (S.bass_inc > 0) {
            S.bass_ph = wrap1(S.bass_ph + S.bass_inc);
            if (S.bass_env < 1.0f && S.bass_level > 0) { S.bass_env += bass_atk; if (S.bass_env > 1.0f) S.bass_env = 1.0f; }
            else S.bass_env *= S.bass_decay;
            bass = (tsin(S.bass_ph) + 0.35f * tsin(S.bass_ph * 2.0f) + 0.1f * tsin(S.bass_ph * 3.0f)) * S.bass_env * S.bass_level * 0.105f;
            if (S.bass_env < 1e-4f && S.bass_decay < 1.0f && S.bass_env < 0.99f && S.bass_level > 0) {}
        }

        // piano and kalimba notes
        float pL = 0, pR = 0;
        for (int k = 0; k < 16; k++) {
            Tine& p = S.t[k];
            if (!p.on) continue;
            p.ph = wrap1(p.ph + p.inc * wob);
            p.mph = wrap1(p.mph + p.minc * wob);
            p.tph = wrap1(p.tph + p.tinc * wob);
            if (p.env < 1.0f) { p.env += 1.0f / (0.004f * SR); if (p.env > 1.0f) p.env = 1.0f; p.tine = 1.0f; }
            else p.level *= p.edecay;
            p.idx *= p.idecay;
            p.tine *= 0.9992f * 0.9992f * 0.9992f;   // the tine dies in about 40 ms
            float s;
            if (p.kalimba) s = tsin(p.ph + p.idx * 0.35f * tsin(p.mph)) + 0.25f * p.idx * tsin(p.mph) + 0.08f * tsin(p.tph);
            else s = tsin(p.ph + 0.55f * p.idx * tsin(p.mph)) + 0.05f * p.tine * tsin(p.tph) * 3.0f;
            s *= p.level * (p.env < 1.0f ? p.env : 1.0f);
            pL += s * (0.5f - p.pan);
            pR += s * (0.5f + p.pan);
            if (p.level < 2e-5f) p.on = false;
        }

        // drums
        float drums = 0;
        if (S.kick.env > 1e-4f) {
            S.kick.f = 52.0f + (S.kick.f - 52.0f) * kick_pitch;
            S.kick.ph = wrap1(S.kick.ph + S.kick.f / SR);
            S.kick.env *= kick_decay;
            drums += tsin(S.kick.ph) * S.kick.env * 0.17f;
        }
        float nz = noise();
        float hp = nz - S.noise_prev;
        S.noise_prev = nz;
        float rimn = 0;
        if (S.rim_env > 1e-4f) {
            S.rim_env *= rim_decay;
            S.rim_lp += rim_lp_c * (nz - S.rim_lp);          // band-limited noise (a brush on a snare) ...
            S.rim_hp += rim_hp_c * (S.rim_lp - S.rim_hp);
            S.rim_tone_ph = wrap1(S.rim_tone_ph + 188.0f / SR);
            rimn = ((S.rim_lp - S.rim_hp) * 0.9f + tsin(S.rim_tone_ph) * 0.35f * S.rim_env) * S.rim_env * 0.14f;   // ... and a touch of the shell
        }
        S.hat_env *= hat_decay;
        float hat = hp * S.hat_env * 0.0105f;
        float hatL = hat * (0.5f - S.hat_pan), hatR = hat * (0.5f + S.hat_pan);

        // paper and vinyl: a faint hiss and now and then a tick
        S.hissL += hiss_lp * (noise() - S.hissL);
        S.hissR += hiss_lp * (noise() - S.hissR);
        float crL = S.hissL * 0.0022f, crR = S.hissR * 0.0022f;
        S.rng = S.rng * 1664525u + 1013904223u;
        if ((S.rng >> 8) % 9000u == 0) { S.crackle_env = 0.5f + ((S.rng >> 3) & 0xFF) / 400.0f; S.crackle_pan = (((S.rng >> 5) & 0xFF) / 255.0f - 0.5f); }
        if (S.crackle_env > 1e-3f) {
            float c = (noise() * 0.5f + 0.5f * (S.crackle_env > 0.6f ? 1.0f : -1.0f)) * S.crackle_env * 0.010f;
            S.crackle_env *= crackle_decay;
            crL += c * (0.5f - S.crackle_pan); crR += c * (0.5f + S.crackle_pan);
        }

        // ping-pong echo of the kalimba line, a dotted eighth apart
        const int DL = (BEAT * 3) / 4;
        int rp = (S.dpos + 30000 - DL) % 30000;
        float eL = S.delayL[rp], eR = S.delayR[rp];
        S.dlpL += lp_d * (eL - S.dlpL);
        S.dlpR += lp_d * (eR - S.dlpR);
        S.delayL[S.dpos] = pL * 0.5f + S.dlpR * 0.38f + DN;
        S.delayR[S.dpos] = pR * 0.5f + S.dlpL * 0.38f + DN;
        S.dpos = (S.dpos + 1) % 30000;

        // reverb: a small room fed by piano, pad, brush and echo
        float in = (pL + pR) * 0.42f + (padL + padR) * 0.25f + rimn * 0.5f + (S.dlpL + S.dlpR) * 0.16f + (hatL + hatR) * 0.15f;
        float revL = 0, revR = 0;
        for (int c = 0; c < 4; c++) {
            Comb& a = S.combL[c];
            float o = a.buf[a.pos];
            a.store = o * 0.62f + a.store * 0.38f;
            a.buf[a.pos] = in + a.store * 0.84f + DN;
            if (++a.pos >= a.len) a.pos = 0;
            revL += o;
            Comb& b = S.combR[c];
            o = b.buf[b.pos];
            b.store = o * 0.62f + b.store * 0.38f;
            b.buf[b.pos] = in + b.store * 0.84f + DN;
            if (++b.pos >= b.len) b.pos = 0;
            revR += o;
        }
        for (int c = 0; c < 2; c++) {
            Allpass& a = S.apL[c];
            float bo = a.buf[a.pos];
            float o = -revL + bo;
            a.buf[a.pos] = revL + bo * 0.5f + DN;
            if (++a.pos >= a.len) a.pos = 0;
            revL = o;
            Allpass& b = S.apR[c];
            bo = b.buf[b.pos];
            o = -revR + bo;
            b.buf[b.pos] = revR + bo * 0.5f + DN;
            if (++b.pos >= b.len) b.pos = 0;
            revR = o;
        }

        float L = padL + bass * 0.9f + pL + drums + rimn * 0.95f + hatL + crL + S.dlpL * 0.5f + revL * 0.15f;
        float R = padR + bass * 0.9f + pR + drums + rimn * 1.05f + hatR + crR + S.dlpR * 0.5f + revR * 0.15f;

        // soften the top end, ease the volume in and out, never clip
        S.mlpL += lp_m * (L - S.mlpL);
        S.mlpR += lp_m * (R - S.mlpR);
        S.gain += (S.target - S.gain) * fade;
        float oL = tanhf(S.mlpL * 1.4f) * 0.66f * S.gain, oR = tanhf(S.mlpR * 1.4f) * 0.66f * S.gain;
        out[i * 2] = (int16_t)(oL * 32000.0f);
        out[i * 2 + 1] = (int16_t)(oR * 32000.0f);
    }
}

// ---------------------------------------------------------------- the console's audio output

#ifdef __PS4__
static volatile int g_audio_state = 0;   // 0 starting, 1 playing, 2 no audio output could be opened

static void* music_thread(void*)
{
#if defined(__SSE__)
    _mm_setcsr(_mm_getcsr() | 0x8040);   // flush denormals to zero
#endif
    sceAudioOutInit();
    // Which user owns the sound is not important to the console, but it has to be one it takes: the system user first (a real
    // console refused the controller's user here with 0x809b0001), then the controller's user, then everybody listed.
    std::vector<int> ids;
    ids.push_back(0xFF);
    ids.push_back(platform_initial_user());
    std::vector<LocalEntry> ents;
    local_list("/user/home", ents);
    for (auto& e : ents) {
        if (!e.dir || e.name.size() != 8) continue;
        char* end = nullptr;
        unsigned long id = strtoul(e.name.c_str(), &end, 16);
        if (end && !*end) ids.push_back((int)id);
    }
    const int GRAIN = 1024;
    int port = -1;
    for (int id : ids) {
        port = sceAudioOutOpen(id, ORBIS_AUDIO_OUT_PORT_TYPE_MAIN, 0, GRAIN, SR, ORBIS_AUDIO_OUT_PARAM_FORMAT_S16_STEREO);
        if (port >= 0) { logf("music: audio port %d opened for user 0x%x", port, id); break; }
        logf("music: sceAudioOutOpen(user 0x%x) failed: 0x%08x", id, (unsigned)port);
    }
    if (port < 0) { g_audio_state = 2; return nullptr; }
    g_audio_state = 1;
    static int16_t buf[1024 * 2];
    for (;;) {
        music_render(buf, GRAIN);
        if (sceAudioOutOutput(port, buf) < 0) break;   // blocks until the hardware wants the next buffer
    }
    sceAudioOutClose(port);
    g_audio_state = 2;
    return nullptr;
}

bool music_start()
{
    static bool started = false;
    if (started) return g_audio_state != 2;
    started = true;
    pthread_t t;
    pthread_attr_t at;
    pthread_attr_init(&at);
    pthread_attr_setstacksize(&at, 512 * 1024);
    int rc = pthread_create(&t, &at, music_thread, nullptr);
    pthread_attr_destroy(&at);
    if (rc != 0) { logf("music: could not start the thread (%d)", rc); g_audio_state = 2; return false; }
    return true;
}

bool music_available() { return g_audio_state != 2; }
#else
bool music_start() { return true; }
bool music_available() { return true; }
#endif
