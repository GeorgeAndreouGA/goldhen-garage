// Generative ambient audio. Every sound here is synthesised in real time
// from oscillators and filtered noise, so there are no recordings involved.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <pthread.h>
#include <dirent.h>
#include <sys/stat.h>
#include "music.h"
#include "platform.h"
#include "util.h"

#define DR_MP3_IMPLEMENTATION
#include "../third_party/dr_mp3.h"
#define DR_WAV_IMPLEMENTATION
#include "../third_party/dr_wav.h"

#define SR 48000.0f
#define TWO_PI 6.28318530718f

enum { M_OFF, M_PADS, M_PIANO, M_RAIN, M_OCEAN, M_FOREST, M_CHIMES, M_SPACE, M_BROWN, M_FILES, M_COUNT };
static const char *k_names[M_COUNT] = {
    "Off", "Ambient pads", "Soft piano", "Rain", "Ocean waves", "Night forest",
    "Wind chimes", "Deep space", "Brown noise (sleep)", "My music (USB / folder)"
};

int music_style_count(void) { return M_COUNT; }
const char *music_style_name(int s) { return (s >= 0 && s < M_COUNT) ? k_names[s] : "?"; }

/* ------------------------------------------------------------------ */
/* basics                                                             */

static uint32_t g_seed = 0x12345678;
static inline float frand(void) { g_seed = g_seed * 1664525u + 1013904223u; return (g_seed >> 8) * (1.0f / 16777216.0f); }
static inline float frand2(void) { return frand() * 2.0f - 1.0f; }
static inline float rrange(float a, float b) { return a + (b - a) * frand(); }

#define SIN_N 4096
static float g_sin[SIN_N + 1];
static inline float fsin(float ph) {   // ph in cycles
    ph -= (float)(int)ph; if (ph < 0) ph += 1.0f;
    float x = ph * SIN_N; int i = (int)x; float f = x - i;
    return g_sin[i] + (g_sin[i + 1] - g_sin[i]) * f;
}

static inline float mtof(float m) { return 440.0f * powf(2.0f, (m - 69.0f) / 12.0f); }
static inline float lp_coef(float fc) { return 1.0f - expf(-TWO_PI * fc / SR); }
static inline float sec(float s) { return s * SR; }

typedef struct { float b0, b1, b2, b3, b4, b5, b6; } Pink;
static inline float pink(Pink *p) {
    float w = frand2();
    p->b0 = 0.99886f * p->b0 + w * 0.0555179f; p->b1 = 0.99332f * p->b1 + w * 0.0750759f;
    p->b2 = 0.96900f * p->b2 + w * 0.1538520f; p->b3 = 0.86650f * p->b3 + w * 0.3104856f;
    p->b4 = 0.55000f * p->b4 + w * 0.5329522f; p->b5 = -0.7616f * p->b5 - w * 0.0168980f;
    float o = p->b0 + p->b1 + p->b2 + p->b3 + p->b4 + p->b5 + p->b6 + w * 0.5362f;
    p->b6 = w * 0.115926f;
    return o * 0.11f;
}
static inline float brown(float *s) { *s = (*s + 0.02f * frand2()) / 1.02f; return *s * 3.5f; }

typedef struct { float low, band; } Svf;
static inline float svf_bp(Svf *s, float in, float f, float q) {
    s->low += f * s->band;
    float high = in - s->low - q * s->band;
    s->band += f * high;
    return s->band;
}

/* Freeverb-style reverb */
static const int k_comb[8] = { 1116, 1188, 1277, 1356, 1422, 1491, 1557, 1617 };
static const int k_ap[4] = { 556, 441, 341, 225 };
typedef struct { float buf[1800]; int len, pos; float store; } Comb;
typedef struct { float buf[620]; int len, pos; } Ap;
typedef struct { Comb c[2][8]; Ap a[2][4]; float room, damp; } Reverb;
static Reverb g_rev;

static void reverb_init(Reverb *r, float room, float damp) {
    memset(r, 0, sizeof *r);
    for (int ch = 0; ch < 2; ch++) {
        for (int i = 0; i < 8; i++) r->c[ch][i].len = (int)((k_comb[i] + ch * 23) * SR / 44100.0f);
        for (int i = 0; i < 4; i++) r->a[ch][i].len = (int)((k_ap[i] + ch * 23) * SR / 44100.0f);
    }
    r->room = room; r->damp = damp;
}

static inline void reverb(Reverb *r, float inL, float inR, float *oL, float *oR) {
    float in = (inL + inR) * 0.015f;
    float out[2];
    for (int ch = 0; ch < 2; ch++) {
        float acc = 0;
        for (int i = 0; i < 8; i++) {
            Comb *c = &r->c[ch][i];
            float y = c->buf[c->pos];
            c->store = y * (1 - r->damp) + c->store * r->damp;
            c->buf[c->pos] = in + c->store * r->room;
            if (++c->pos >= c->len) c->pos = 0;
            acc += y;
        }
        for (int i = 0; i < 4; i++) {
            Ap *a = &r->a[ch][i];
            float b = a->buf[a->pos];
            float y = -acc + b;
            a->buf[a->pos] = acc + b * 0.5f;
            if (++a->pos >= a->len) a->pos = 0;
            acc = y;
        }
        out[ch] = acc;
    }
    *oL = out[0]; *oR = out[1];
}

/* Additive voice: either sustained (pads, drones) or struck (piano, chimes) */
#define NPART 6
typedef struct {
    int on, struck;
    float f, pan;
    int np;
    float ratio[NPART], amp[NPART], lvl[NPART], dec[NPART], ph[NPART];
    float env, target, att, rel;      // sustained envelope
    float strike;                     // struck attack ramp 0..1
    float lfo_ph, lfo_rate, lfo_depth;
} Voice;

#define NVOICE 40
static Voice g_v[NVOICE];

static Voice *voice_alloc(void) {
    for (int i = 0; i < NVOICE; i++) if (!g_v[i].on) { memset(&g_v[i], 0, sizeof g_v[i]); g_v[i].on = 1; return &g_v[i]; }
    // steal the quietest struck voice
    int best = -1; float bl = 1e9f;
    for (int i = 0; i < NVOICE; i++) if (g_v[i].struck && g_v[i].lvl[0] < bl) { bl = g_v[i].lvl[0]; best = i; }
    if (best < 0) return NULL;
    memset(&g_v[best], 0, sizeof g_v[best]); g_v[best].on = 1;
    return &g_v[best];
}

static Voice *pad_note(float midi, float detune_cents, float level, float pan, float attack_s, float bright) {
    Voice *v = voice_alloc();
    if (!v) return NULL;
    v->f = mtof(midi + detune_cents / 100.0f);
    v->pan = pan;
    v->np = 3;
    v->ratio[0] = 1; v->ratio[1] = 2; v->ratio[2] = 3;
    v->amp[0] = level; v->amp[1] = level * 0.22f * bright; v->amp[2] = level * 0.07f * bright;
    for (int i = 0; i < 3; i++) { v->lvl[i] = 1; v->ph[i] = frand(); }
    v->target = 1; v->att = 1.0f / sec(attack_s); v->rel = 1.0f / sec(6);
    v->lfo_ph = frand(); v->lfo_rate = rrange(0.03f, 0.11f) / SR; v->lfo_depth = 0.35f;
    return v;
}

static void struck_note(float freq, const float *ratios, const float *amps, const float *decays_s, int np,
                        float level, float pan, float attack_s) {
    Voice *v = voice_alloc();
    if (!v) return;
    v->struck = 1; v->f = freq; v->pan = pan; v->np = np;
    for (int i = 0; i < np; i++) {
        v->ratio[i] = ratios[i]; v->amp[i] = amps[i] * level; v->lvl[i] = 1;
        v->dec[i] = expf(-1.0f / sec(decays_s[i])); v->ph[i] = 0;
    }
    v->strike = 0; v->att = 1.0f / sec(attack_s);
}

static inline void voices_render(float *L, float *R) {
    float l = 0, r = 0;
    for (int i = 0; i < NVOICE; i++) {
        Voice *v = &g_v[i];
        if (!v->on) continue;
        float s = 0;
        if (v->struck) {
            if (v->strike < 1) { v->strike += v->att; if (v->strike > 1) v->strike = 1; }
            for (int k = 0; k < v->np; k++) {
                s += fsin(v->ph[k]) * v->amp[k] * v->lvl[k];
                v->ph[k] += v->f * v->ratio[k] / SR; if (v->ph[k] > 1) v->ph[k] -= 1;
                v->lvl[k] *= v->dec[k];
            }
            s *= v->strike;
            if (v->lvl[0] < 0.0005f) v->on = 0;
        } else {
            if (v->env < v->target) { v->env += v->att; if (v->env > v->target) v->env = v->target; }
            else if (v->env > v->target) { v->env -= v->rel; if (v->env <= 0) { v->env = 0; v->on = 0; continue; } }
            float lfo = 1.0f - v->lfo_depth * 0.5f * (1 + fsin(v->lfo_ph));
            v->lfo_ph += v->lfo_rate;
            for (int k = 0; k < v->np; k++) {
                s += fsin(v->ph[k]) * v->amp[k];
                v->ph[k] += v->f * v->ratio[k] / SR; if (v->ph[k] > 1) v->ph[k] -= 1;
            }
            float e = v->env * v->env * (3 - 2 * v->env);   // smoothstep
            s *= e * lfo;
        }
        l += s * (0.5f - 0.5f * v->pan) * 1.41f;
        r += s * (0.5f + 0.5f * v->pan) * 1.41f;
    }
    *L += l; *R += r;
}

static void voices_release_all(void) { for (int i = 0; i < NVOICE; i++) g_v[i].target = 0; }

/* ------------------------------------------------------------------ */
/* style state                                                        */

typedef struct {
    long t;                 // sample counter
    long next_a, next_b, next_c;
    int chord, step;
    Pink pk[2]; float br[2];
    float lp[4], hp[4];
    float gust, gust_target;
    // rain droplets
    struct { Svf s; float f, q, env, dec, amp, pan; int on; } drop[24];
    // thunder / owl
    long ev_t; float ev_len; int ev_on; float ev_lp; float ev_amp;
    // ocean waves
    struct { int on; long t, rise, fall; float amp, pan, lp[2]; } wave[3];
    // crickets
    struct { float f, amp, pan, ph; long period, next; int pulses; float pulse_len, gap; } cr[6];
    // brook
    Svf bk[3]; float bk_amp[3], bk_f[3];
    float wet;
} StyleState;

static StyleState S;
static int g_style = M_OFF, g_target_style = M_OFF;
static float g_fade = 1;            // 0..1 gain of the current style
static float g_vol = 0.6f, g_vol_smooth = 0;
static pthread_mutex_t g_mx = PTHREAD_MUTEX_INITIALIZER;

// Chord sets (MIDI notes). Calm, mostly major-seventh / add9 colours.
static const int k_chords[4][5] = {
    { 50, 57, 62, 66, 73 },   // Dmaj9-ish: D3 A3 D4 F#4 C#5
    { 47, 54, 62, 66, 69 },   // Bm7(add11)
    { 43, 50, 59, 62, 66 },   // Gmaj7
    { 45, 52, 57, 61, 64 },   // A(add9 feel)
};
static const int k_penta[] = { 62, 64, 66, 69, 71, 74, 76, 78, 81, 83 };  // D major pentatonic

static void style_init(int st) {
    memset(&S, 0, sizeof S);
    memset(g_v, 0, sizeof g_v);
    switch (st) {
    case M_PADS:   reverb_init(&g_rev, 0.88f, 0.4f); S.wet = 0.55f; break;
    case M_PIANO:  reverb_init(&g_rev, 0.86f, 0.35f); S.wet = 0.5f; break;
    case M_RAIN:   reverb_init(&g_rev, 0.7f, 0.5f); S.wet = 0.18f; break;
    case M_OCEAN:  reverb_init(&g_rev, 0.75f, 0.5f); S.wet = 0.15f; break;
    case M_FOREST: reverb_init(&g_rev, 0.84f, 0.4f); S.wet = 0.3f; break;
    case M_CHIMES: reverb_init(&g_rev, 0.86f, 0.3f); S.wet = 0.4f; break;
    case M_SPACE:  reverb_init(&g_rev, 0.93f, 0.25f); S.wet = 0.65f; break;
    default:       reverb_init(&g_rev, 0.5f, 0.5f); S.wet = 0; break;
    }
    S.next_a = 0; S.next_b = (long)sec(2); S.next_c = (long)sec(rrange(30, 80));
    S.gust = 0.5f; S.gust_target = 0.5f;
    if (st == M_FOREST) {
        for (int i = 0; i < 6; i++) {
            S.cr[i].f = rrange(3900, 4900); S.cr[i].amp = rrange(0.006f, 0.03f) * (i < 2 ? 1.6f : 1);
            S.cr[i].pan = rrange(-0.9f, 0.9f); S.cr[i].period = (long)sec(rrange(0.55f, 1.3f));
            S.cr[i].next = (long)sec(rrange(0, 1.5f)); S.cr[i].pulses = 2 + rng_u32() % 3;
            S.cr[i].pulse_len = sec(rrange(0.012f, 0.02f)); S.cr[i].gap = sec(rrange(0.025f, 0.04f));
        }
        for (int i = 0; i < 3; i++) { S.bk_f[i] = 2 * sinf(3.14159f * rrange(500, 1800) / SR); }
    }
}

/* -------- individual styles: each adds into *l / *r -------- */

static void pads_tick(float *l, float *r, int piano) {
    long chord_len = (long)sec(piano ? 16 : 13);
    if (S.t >= S.next_a) {          // new chord
        voices_release_all();
        S.chord = (S.chord + 1 + (rng_u32() % 4 == 0)) % 4;
        const int *c = k_chords[S.chord];
        float lvl = piano ? 0.018f : 0.05f;
        for (int i = 0; i < 5; i++) {
            if (piano && i > 2) break;
            float pan = (i - 2) * 0.35f;
            pad_note(c[i], -6, lvl, pan, piano ? 4 : 5, piano ? 0.5f : 1);
            if (!piano) pad_note(c[i], +6, lvl, -pan, 5, 1);
        }
        if (!piano) pad_note(c[0] - 12, 0, 0.06f, 0, 6, 0.3f);
        S.next_a = S.t + chord_len;
    }
    if (S.t >= S.next_b) {          // melody (piano) or a soft shimmer note (pads)
        const int *c = k_chords[S.chord];
        if (piano) {
            static const float ra[] = { 1, 2.0016f, 3.004f, 4.009f, 5.017f, 6.03f };
            static const float am[] = { 1, 0.45f, 0.2f, 0.12f, 0.06f, 0.03f };
            static const float de[] = { 2.8f, 1.6f, 1.0f, 0.7f, 0.5f, 0.35f };
            int idx;
            if (frand() < 0.35f) idx = c[2 + rng_u32() % 3] + 12;     // chord tone
            else idx = k_penta[rng_u32() % 10];                        // scale tone
            if (idx > 86) idx -= 12;
            float vel = rrange(0.05f, 0.11f);
            struck_note(mtof((float)idx), ra, am, de, 6, vel, rrange(-0.4f, 0.4f), 0.004f);
            if (frand() < 0.2f) struck_note(mtof((float)(idx - 12)), ra, am, de, 6, vel * 0.6f, 0, 0.004f);
            float gap = frand() < 0.15f ? rrange(2.5f, 4.0f) : rrange(0.45f, 1.4f);
            S.next_b = S.t + (long)sec(gap);
        } else {
            static const float ra[] = { 1, 2.0f, 3.0f };
            static const float am[] = { 1, 0.2f, 0.05f };
            static const float de[] = { 5.0f, 3.0f, 1.5f };
            int idx = c[2 + rng_u32() % 3] + 12;
            struck_note(mtof((float)idx), ra, am, de, 3, 0.018f, rrange(-0.7f, 0.7f), 0.6f);
            S.next_b = S.t + (long)sec(rrange(3, 9));
        }
    }
    voices_render(l, r);
}

static void rain_tick(float *l, float *r) {
    // steady rain body: pink noise, band-limited
    for (int ch = 0; ch < 2; ch++) {
        float n = pink(&S.pk[ch]);
        S.lp[ch] += lp_coef(4000) * (n - S.lp[ch]);
        S.hp[ch] += lp_coef(350) * (S.lp[ch] - S.hp[ch]);
        float body = (S.lp[ch] - S.hp[ch]);
        float rumble = brown(&S.br[ch]);
        S.lp[2 + ch] += lp_coef(180) * (rumble - S.lp[2 + ch]);
        float v = body * 0.5f + S.lp[2 + ch] * 0.18f;
        if (ch) *r += v * (0.85f + 0.15f * S.gust); else *l += v * (0.85f + 0.15f * S.gust);
    }
    if ((S.t & 4095) == 0) S.gust_target = rrange(0.3f, 1.0f);
    S.gust += 0.00002f * (S.gust_target - S.gust);
    // droplets
    if (frand() < 30.0f / SR || frand() < 0.4f / SR * 0) {
        for (int i = 0; i < 24; i++) if (!S.drop[i].on) {
            int big = frand() < 0.06f;
            S.drop[i].on = 1;
            float fc = big ? rrange(700, 1400) : rrange(1800, 5200);
            S.drop[i].f = 2 * sinf(3.14159f * fc / SR);
            S.drop[i].q = big ? 0.12f : rrange(0.15f, 0.3f);
            S.drop[i].env = 1; S.drop[i].dec = expf(-1.0f / sec(big ? 0.006f : 0.002f));
            S.drop[i].amp = (big ? 0.5f : 0.12f) * frand() * frand();
            S.drop[i].pan = frand2();
            memset(&S.drop[i].s, 0, sizeof(Svf));
            break;
        }
    }
    for (int i = 0; i < 24; i++) if (S.drop[i].on) {
        float ex = frand2() * S.drop[i].env;
        float y = svf_bp(&S.drop[i].s, ex, S.drop[i].f, S.drop[i].q) * S.drop[i].amp;
        S.drop[i].env *= S.drop[i].dec;
        *l += y * (0.5f - 0.5f * S.drop[i].pan); *r += y * (0.5f + 0.5f * S.drop[i].pan);
        if (S.drop[i].env < 0.0005f && fabsf(S.drop[i].s.band) < 1e-4f) S.drop[i].on = 0;
    }
    // distant thunder now and then
    if (!S.ev_on && S.t >= S.next_c) { S.ev_on = 1; S.ev_t = 0; S.ev_len = sec(rrange(6, 10)); S.ev_amp = rrange(0.4f, 0.9f); }
    if (S.ev_on) {
        float x = S.ev_t / S.ev_len;
        float env = x < 0.08f ? x / 0.08f : expf(-(x - 0.08f) * 5.0f);
        env *= 0.7f + 0.3f * fsin(S.ev_t * 2.3f / SR) * fsin(S.ev_t * 0.7f / SR);
        float n = brown(&S.br[0]) + frand2() * 0.05f;
        S.ev_lp += lp_coef(110) * (n - S.ev_lp);
        float y = S.ev_lp * env * S.ev_amp * 1.4f;
        *l += y; *r += y * 0.9f;
        if (++S.ev_t > S.ev_len) { S.ev_on = 0; S.next_c = S.t + (long)sec(rrange(70, 200)); }
    }
}

static void ocean_tick(float *l, float *r) {
    if (S.t >= S.next_a) {
        for (int i = 0; i < 3; i++) if (!S.wave[i].on) {
            S.wave[i].on = 1; S.wave[i].t = 0;
            S.wave[i].rise = (long)sec(rrange(2.5f, 4.0f));
            S.wave[i].fall = (long)sec(rrange(4.5f, 7.5f));
            S.wave[i].amp = rrange(0.55f, 1.0f);
            S.wave[i].pan = rrange(-0.5f, 0.5f);
            break;
        }
        S.next_a = S.t + (long)sec(rrange(6, 10.5f));
    }
    float wn = frand2(), pn = pink(&S.pk[0]), pn2 = pink(&S.pk[1]);
    for (int i = 0; i < 3; i++) if (S.wave[i].on) {
        float env;
        if (S.wave[i].t < S.wave[i].rise) { float x = (float)S.wave[i].t / S.wave[i].rise; env = x * x * (3 - 2 * x); }
        else { float x = (float)(S.wave[i].t - S.wave[i].rise) / S.wave[i].fall; env = expf(-x * 3.2f) * (1 - x); }
        if (env < 0) env = 0;
        float fc = 250 + 3200 * env * env;
        float a = lp_coef(fc);
        float in = pn * 0.8f + wn * 0.35f * env;
        S.wave[i].lp[0] += a * (in - S.wave[i].lp[0]);
        S.wave[i].lp[1] += a * (S.wave[i].lp[0] - S.wave[i].lp[1]);
        float y = S.wave[i].lp[1] * env * S.wave[i].amp * 1.1f;
        *l += y * (0.5f - 0.5f * S.wave[i].pan) * 1.4f;
        *r += y * (0.5f + 0.5f * S.wave[i].pan) * 1.4f;
        if (++S.wave[i].t > S.wave[i].rise + S.wave[i].fall) S.wave[i].on = 0;
    }
    // constant low wash
    for (int ch = 0; ch < 2; ch++) {
        float b = brown(&S.br[ch]);
        S.lp[ch] += lp_coef(300) * (b - S.lp[ch]);
    }
    S.lp[2] += lp_coef(900) * (pn2 - S.lp[2]);
    *l += S.lp[0] * 0.12f + S.lp[2] * 0.05f;
    *r += S.lp[1] * 0.12f + S.lp[2] * 0.05f;
}

static void wind_tick(float *l, float *r, float level) {
    if ((S.t % 9600) == 0) S.gust_target = rrange(0.15f, 1.0f);
    S.gust += 0.000012f * (S.gust_target - S.gust);
    for (int ch = 0; ch < 2; ch++) {
        float n = pink(&S.pk[ch]);
        float fc = 300 + 700 * S.gust;
        S.lp[ch] += lp_coef(fc) * (n - S.lp[ch]);
        S.hp[ch] += lp_coef(120) * (S.lp[ch] - S.hp[ch]);
        float y = (S.lp[ch] - S.hp[ch]) * (0.25f + 0.75f * S.gust) * level;
        if (ch) *r += y; else *l += y;
    }
}

static void forest_tick(float *l, float *r) {
    wind_tick(l, r, 0.35f);
    // crickets
    for (int i = 0; i < 6; i++) {
        long since = S.t - S.cr[i].next;
        if (since >= 0) {
            float per = S.cr[i].pulse_len + S.cr[i].gap;
            int p = (int)(since / per);
            float in = since - p * per;
            if (p < S.cr[i].pulses) {
                if (in < S.cr[i].pulse_len) {
                    float w = fsin(0.5f * in / S.cr[i].pulse_len); w *= w;
                    float y = fsin(S.cr[i].ph) * w * S.cr[i].amp;
                    *l += y * (0.5f - 0.5f * S.cr[i].pan); *r += y * (0.5f + 0.5f * S.cr[i].pan);
                }
            } else {
                S.cr[i].next = S.t + S.cr[i].period + (long)sec(rrange(-0.05f, 0.05f));
                if (frand() < 0.04f) S.cr[i].next += (long)sec(rrange(2, 6));   // pause
            }
        }
        S.cr[i].ph += S.cr[i].f / SR; if (S.cr[i].ph > 1) S.cr[i].ph -= 1;
    }
    // little brook: band-passed noise with bubbling amplitude
    float n = frand2();
    for (int i = 0; i < 3; i++) {
        if (frand() < 12.0f / SR) { S.bk_amp[i] = rrange(0.0f, 0.06f); S.bk_f[i] = 2 * sinf(3.14159f * rrange(400, 1600) / SR); }
        float y = svf_bp(&S.bk[i], n, S.bk_f[i], 0.25f) * S.bk_amp[i];
        if (i == 0) *l += y; else if (i == 1) *r += y; else { *l += y * 0.5f; *r += y * 0.5f; }
    }
    // an owl, far away, once in a while
    if (!S.ev_on && S.t >= S.next_c) { S.ev_on = 1; S.ev_t = 0; S.ev_len = sec(1.3f); S.ev_amp = rrange(0.02f, 0.04f); S.ev_lp = rrange(-0.8f, 0.8f); }
    if (S.ev_on) {
        float tt = S.ev_t / SR;
        float y = 0;
        float st[2] = { 0.0f, 0.55f }, ln[2] = { 0.35f, 0.6f };
        for (int k = 0; k < 2; k++) {
            float x = (tt - st[k]) / ln[k];
            if (x >= 0 && x <= 1) {
                float env = fsin(0.5f * x); env *= env;
                float f = 390 - 25 * x + 4 * fsin(tt * 5);
                S.lp[3] += f / SR;
                y += fsin(S.lp[3]) * env;
            }
        }
        y *= S.ev_amp;
        *l += y * (0.5f - 0.5f * S.ev_lp); *r += y * (0.5f + 0.5f * S.ev_lp);
        if (++S.ev_t > S.ev_len) { S.ev_on = 0; S.next_c = S.t + (long)sec(rrange(40, 110)); }
    }
}

static void chimes_tick(float *l, float *r) {
    wind_tick(l, r, 0.4f);
    float rate = 0.15f + 2.2f * S.gust * S.gust;
    if (frand() < rate / SR) {
        static const int notes[] = { 74, 76, 78, 81, 83, 86 };
        static const float ra[] = { 1, 2.756f, 5.404f, 8.933f };
        static const float am[] = { 1, 0.45f, 0.22f, 0.1f };
        static const float de[] = { 5.0f, 2.6f, 1.2f, 0.6f };
        int k = rng_u32() % 6;
        float f = mtof((float)notes[k] - 12);
        float lvl = rrange(0.02f, 0.06f) * (0.5f + S.gust);
        float pan = -0.75f + k * 0.3f;
        struck_note(f, ra, am, de, 4, lvl, pan, 0.002f);
        struck_note(f + 0.7f, ra, am, de, 4, lvl * 0.4f, pan, 0.002f);   // slow beating
    }
    voices_render(l, r);
}

static void space_tick(float *l, float *r) {
    if (S.t == 0) {
        static const int dr[] = { 33, 40, 45, 52, 59 };
        for (int i = 0; i < 5; i++) {
            Voice *v = pad_note(dr[i], i & 1 ? 4.f : -4.f, i < 2 ? 0.07f : 0.035f, (i - 2) * 0.3f, 8, 0.8f);
            if (v) { v->lfo_rate = rrange(0.02f, 0.05f) / SR; v->lfo_depth = 0.6f; }
            v = pad_note(dr[i], i & 1 ? -3.f : 3.f, i < 2 ? 0.05f : 0.025f, -(i - 2) * 0.3f, 10, 0.8f);
            if (v) { v->lfo_rate = rrange(0.02f, 0.05f) / SR; v->lfo_depth = 0.6f; }
        }
        S.next_b = (long)sec(10);
    }
    if (S.t >= S.next_b) {   // high shimmer that swells in and out
        static const int hi[] = { 76, 81, 83, 88 };
        static const float ra[] = { 1, 2.0f };
        static const float am[] = { 1, 0.2f };
        static const float de[] = { 7.0f, 4.0f };
        struck_note(mtof((float)hi[rng_u32() % 4]), ra, am, de, 2, 0.02f, rrange(-0.8f, 0.8f), 3.0f);
        S.next_b = S.t + (long)sec(rrange(7, 16));
    }
    float dl = 0, dr = 0;
    voices_render(&dl, &dr);
    // slow filter sweep over the drone
    float fc = 500 + 450 * fsin(S.t / SR * 0.017f);
    float a = lp_coef(fc);
    S.lp[0] += a * (dl - S.lp[0]); S.lp[1] += a * (dr - S.lp[1]);
    *l += S.lp[0] * 1.6f; *r += S.lp[1] * 1.6f;
}

static void brown_tick(float *l, float *r) {
    for (int ch = 0; ch < 2; ch++) {
        float b = brown(&S.br[ch]);
        S.lp[ch] += lp_coef(700) * (b - S.lp[ch]);
    }
    float m = 1.0f + 0.06f * fsin(S.t / SR * 0.05f);
    *l += S.lp[0] * 0.55f * m; *r += S.lp[1] * 0.55f * m;
}

/* ------------------------------------------------------------------ */
/* My music: MP3 / WAV files                                           */

typedef struct { char **items; int n, cap, pos; } Playlist;
static Playlist g_pl;
static drmp3 g_mp3; static drwav g_wav;
static int g_file_kind;       // 0 none, 1 mp3, 2 wav
static float g_src_rate = 44100, g_src_ch = 2, g_rs_pos;
static float g_rs_buf[2][4096 * 2]; static int g_rs_have, g_rs_idx;
static char g_track[128];
static double g_last_scan;

static void pl_scan_dir(const char *dir, int depth) {
    DIR *d = opendir(dir);
    if (!d) return;
    struct dirent *e;
    while ((e = readdir(d)) != NULL) {
        if (e->d_name[0] == '.') continue;
        char p[1024]; snprintf(p, sizeof p, "%s/%s", dir, e->d_name);
        struct stat st; if (stat(p, &st)) continue;
        if (S_ISDIR(st.st_mode)) { if (depth < 3) pl_scan_dir(p, depth + 1); continue; }
        const char *dot = strrchr(e->d_name, '.');
        if (!dot || (strcasecmp(dot, ".mp3") && strcasecmp(dot, ".wav"))) continue;
        if (g_pl.n == g_pl.cap) { g_pl.cap = g_pl.cap ? g_pl.cap * 2 : 64; g_pl.items = (char **)realloc(g_pl.items, g_pl.cap * sizeof(char *)); }
        g_pl.items[g_pl.n++] = strdup(p);
    }
    closedir(d);
}

static void pl_scan(void) {
    for (int i = 0; i < g_pl.n; i++) free(g_pl.items[i]);
    g_pl.n = 0; g_pl.pos = 0;
    char p[512]; snprintf(p, sizeof p, "%s/music", plat_data_dir());
    pl_scan_dir(p, 0);
    pl_scan_dir("/mnt/usb0/music", 0);
    pl_scan_dir("/mnt/usb1/music", 0);
    for (int i = g_pl.n - 1; i > 0; i--) { int j = rng_u32() % (i + 1); char *t = g_pl.items[i]; g_pl.items[i] = g_pl.items[j]; g_pl.items[j] = t; }
    g_last_scan = plat_now();
}

static void file_close(void) {
    if (g_file_kind == 1) drmp3_uninit(&g_mp3);
    if (g_file_kind == 2) drwav_uninit(&g_wav);
    g_file_kind = 0;
}

static int file_open_next(void) {
    file_close();
    if (!g_pl.n && plat_now() - g_last_scan > 10) pl_scan();
    for (int tries = 0; tries < g_pl.n; tries++) {
        const char *p = g_pl.items[g_pl.pos++ % g_pl.n];
        const char *dot = strrchr(p, '.');
        if (dot && !strcasecmp(dot, ".mp3") && drmp3_init_file(&g_mp3, p, NULL)) {
            g_file_kind = 1; g_src_rate = (float)g_mp3.sampleRate; g_src_ch = (float)g_mp3.channels;
        } else if (dot && !strcasecmp(dot, ".wav") && drwav_init_file(&g_wav, p, NULL)) {
            g_file_kind = 2; g_src_rate = (float)g_wav.sampleRate; g_src_ch = (float)g_wav.channels;
        } else continue;
        const char *name = strrchr(p, '/');
        pthread_mutex_lock(&g_mx);
        snprintf(g_track, sizeof g_track, "%s", name ? name + 1 : p);
        char *d2 = strrchr(g_track, '.'); if (d2) *d2 = 0;
        pthread_mutex_unlock(&g_mx);
        g_rs_have = 0; g_rs_idx = 0; g_rs_pos = 0;
        return 1;
    }
    pthread_mutex_lock(&g_mx);
    snprintf(g_track, sizeof g_track, "No MP3/WAV files in /data/photoframe/music or USB:/music");
    pthread_mutex_unlock(&g_mx);
    return 0;
}

// Pull one stereo source frame (after mono->stereo). Returns 0 at end of track.
static int file_frame(float *L, float *R) {
    if (g_rs_idx >= g_rs_have) {
        static float tmp[4096 * 2];
        drmp3_uint64 got = 0;
        if (g_file_kind == 1) got = drmp3_read_pcm_frames_f32(&g_mp3, 4096, tmp);
        else if (g_file_kind == 2) got = drwav_read_pcm_frames_f32(&g_wav, 4096, tmp);
        if (!got) return 0;
        int ch = (int)g_src_ch;
        for (int i = 0; i < (int)got; i++) {
            g_rs_buf[0][i] = tmp[i * ch];
            g_rs_buf[1][i] = ch > 1 ? tmp[i * ch + 1] : tmp[i * ch];
        }
        g_rs_have = (int)got; g_rs_idx = 0;
    }
    *L = g_rs_buf[0][g_rs_idx]; *R = g_rs_buf[1][g_rs_idx]; g_rs_idx++;
    return 1;
}

static float g_prev[2], g_cur[2];
static void files_tick(float *l, float *r) {
    if (!g_file_kind) {
        static long wait;
        if (wait-- > 0) return;
        if (!file_open_next()) { wait = (long)sec(15); return; }
        if (!file_frame(&g_prev[0], &g_prev[1]) || !file_frame(&g_cur[0], &g_cur[1])) { file_close(); return; }
    }
    // linear resampler to 48 kHz
    float step = g_src_rate / SR;
    *l += (g_prev[0] + (g_cur[0] - g_prev[0]) * g_rs_pos) * 0.8f;
    *r += (g_prev[1] + (g_cur[1] - g_prev[1]) * g_rs_pos) * 0.8f;
    g_rs_pos += step;
    while (g_rs_pos >= 1) {
        g_rs_pos -= 1;
        g_prev[0] = g_cur[0]; g_prev[1] = g_cur[1];
        if (!file_frame(&g_cur[0], &g_cur[1])) { file_close(); break; }
    }
}

/* ------------------------------------------------------------------ */

void music_set_style(int s) {
    if (s < 0 || s >= M_COUNT) s = 0;
    pthread_mutex_lock(&g_mx); g_target_style = s; pthread_mutex_unlock(&g_mx);
}
void music_set_volume(int v) { g_vol = v / 100.0f; }
void music_now_playing(char *out, int sz) {
    pthread_mutex_lock(&g_mx);
    snprintf(out, sz, "%s", g_style == M_FILES ? g_track : "");
    pthread_mutex_unlock(&g_mx);
}

// rough loudness matching between styles
static const float k_gain[M_COUNT] = { 0, 0.75f, 1.2f, 1.45f, 1.6f, 2.4f, 1.4f, 0.6f, 0.8f, 1.0f };

static float soft_clip(float x) {
    if (x > 0.9f) return 0.9f + 0.1f * tanhf((x - 0.9f) * 10);
    if (x < -0.9f) return -0.9f + 0.1f * tanhf((x + 0.9f) * 10);
    return x;
}

void music_render(int16_t *out, int frames) {
    if (g_sin[1] == 0) for (int i = 0; i <= SIN_N; i++) g_sin[i] = sinf(TWO_PI * i / SIN_N);
    pthread_mutex_lock(&g_mx);
    int target = g_target_style;
    pthread_mutex_unlock(&g_mx);
    for (int i = 0; i < frames; i++) {
        if (target != g_style) {
            g_fade -= 1.0f / sec(1.2f);
            if (g_fade <= 0) {
                g_fade = 0;
                if (g_style == M_FILES) file_close();
                g_style = target; style_init(g_style);
            }
        } else if (g_fade < 1) {
            g_fade += 1.0f / sec(3.0f); if (g_fade > 1) g_fade = 1;
        }
        float l = 0, r = 0;
        switch (g_style) {
        case M_PADS:   pads_tick(&l, &r, 0); break;
        case M_PIANO:  pads_tick(&l, &r, 1); break;
        case M_RAIN:   rain_tick(&l, &r); break;
        case M_OCEAN:  ocean_tick(&l, &r); break;
        case M_FOREST: forest_tick(&l, &r); break;
        case M_CHIMES: chimes_tick(&l, &r); break;
        case M_SPACE:  space_tick(&l, &r); break;
        case M_BROWN:  brown_tick(&l, &r); break;
        case M_FILES:  files_tick(&l, &r); break;
        default: break;
        }
        if (S.wet > 0) {
            float wl, wr;
            reverb(&g_rev, l, r, &wl, &wr);
            l = l * (1 - S.wet * 0.5f) + wl * S.wet * 3.0f;
            r = r * (1 - S.wet * 0.5f) + wr * S.wet * 3.0f;
        }
        l *= k_gain[g_style]; r *= k_gain[g_style];
        S.t++;
        g_vol_smooth += 0.0005f * (g_vol - g_vol_smooth);
        float g = g_fade * g_vol_smooth * g_vol_smooth;   // perceptual-ish curve
        l = soft_clip(l * g); r = soft_clip(r * g);
        out[i * 2] = (int16_t)(l * 32000);
        out[i * 2 + 1] = (int16_t)(r * 32000);
    }
}

static void *audio_thread(void *arg) {
    (void)arg;
    static int16_t buf[AUDIO_BLOCK * 2];
    if (plat_audio_open() < 0) { plat_log("audio: open failed"); return NULL; }
    for (;;) {
        music_render(buf, AUDIO_BLOCK);
        plat_audio_write(buf);
    }
    return NULL;
}

void music_start(void) {
    char p[512];
    snprintf(p, sizeof p, "%s/music", plat_data_dir());
    make_dirs(p);
    g_seed ^= rng_u32();
    pthread_t t;
    pthread_attr_t a;
    pthread_attr_init(&a);
    pthread_attr_setstacksize(&a, 512 * 1024);
    pthread_create(&t, &a, audio_thread, NULL);
}
