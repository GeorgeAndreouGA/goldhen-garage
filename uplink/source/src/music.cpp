// Uplink - calm background music, made up on the spot. No audio files: a soft pad, a slow bass, a music-box melody with
// echoes, and a hint of shaker, all through a small reverb. 72 beats a minute, sixteen bars (53 seconds), then it
// starts again on the chord it ended on, so the loop has no seam.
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
const int BAR = BEAT * 4;
const int BARS = 16;
const int LOOP = BAR * BARS;
const float TAU = 6.2831853f;

// ---- the score. Chords are given as the bass note and four pad notes (MIDI numbers, 60 = middle C).
struct Chord { int bass; int pad[4]; };
const Chord CHORDS[BARS] = {
    {48, {52, 55, 59, 64}},   //  1 Cmaj7
    {45, {55, 60, 64, 67}},   //  2 Am7
    {41, {57, 60, 64, 67}},   //  3 Fmaj9
    {43, {59, 62, 64, 67}},   //  4 G6
    {48, {52, 55, 59, 64}},   //  5 Cmaj7
    {40, {55, 59, 62, 67}},   //  6 Em7
    {41, {57, 60, 64, 67}},   //  7 Fmaj9
    {43, {55, 59, 62, 67}},   //  8 G
    {45, {55, 60, 64, 67}},   //  9 Am7
    {50, {53, 57, 60, 64}},   // 10 Dm9
    {41, {57, 60, 64, 67}},   // 11 Fmaj9
    {48, {52, 55, 59, 64}},   // 12 Cmaj7
    {45, {55, 60, 64, 67}},   // 13 Am7
    {50, {53, 57, 60, 64}},   // 14 Dm9
    {43, {59, 62, 64, 67}},   // 15 G6
    {48, {52, 55, 59, 64}},   // 16 Cmaj7
};

// Melody: eight eighth-note slots per bar, 0 = rest. Every note is a tone of the chord under it.
const int MELODY[BARS][8] = {
    {76, 0, 0, 79, 0, 83, 0, 79},
    {76, 0, 0, 72, 0, 0, 74, 0},
    {77, 0, 0, 81, 0, 77, 0, 0},
    {79, 0, 76, 0, 74, 0, 0, 0},
    {76, 0, 79, 0, 0, 84, 0, 83},
    {79, 0, 0, 76, 0, 74, 0, 0},
    {77, 0, 81, 0, 0, 79, 0, 77},
    {74, 0, 79, 0, 83, 0, 0, 0},
    {81, 0, 0, 79, 0, 76, 0, 0},
    {77, 0, 74, 0, 0, 69, 0, 72},
    {72, 0, 77, 0, 81, 0, 0, 0},
    {79, 0, 76, 0, 0, 72, 0, 0},
    {76, 0, 0, 79, 0, 81, 0, 84},
    {81, 0, 0, 77, 0, 74, 0, 0},
    {79, 0, 83, 0, 86, 0, 83, 0},
    {84, 0, 0, 0, 76, 0, 0, 0},
};

float mtof(int n) { return 440.0f * powf(2.0f, (n - 69) / 12.0f); }

// ---- sine table, so the oscillators stay cheap on the console
float g_sin[4097];
bool g_sin_ready = false;
inline float tsin(float ph)   // ph in cycles, anything above -4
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
struct PadGroup {
    float ph[4][2], inc[4][2];
    float gain, target;
};

struct Pluck {
    bool on;
    float ph, mph, inc, minc, amp_env, idx_env, level, pan;
};

struct Bass { float ph, inc, env, decay, level; bool attacking; };

struct Comb { float buf[1600]; int len, pos; float store; };
struct Allpass { float buf[700]; int len, pos; };

struct Synth {
    long pos;                    // sample position inside the loop
    PadGroup pad[2];
    int pad_active;
    Pluck pl[12];
    int pl_next;
    Bass bass;
    uint32_t rng;
    float shaker_env, shaker_pan, hp_prev;
    float delayL[30000], delayR[30000];
    int dpos;
    float dlpL, dlpR;
    Comb combL[4], combR[4];
    Allpass apL[2], apR[2];
    float mlpL, mlpR, padlpL, padlpR;
    float gain, target;
    bool ready;
};
Synth S;

const float DN = 1e-18f;   // keeps the feedback loops out of denormal territory

void synth_init()
{
    for (int i = 0; i < 4097; i++) g_sin[i] = sinf(TAU * i / 4096.0f);
    g_sin_ready = true;
    memset(&S, 0, sizeof(S));
    S.rng = 12345;
    S.target = 1.0f;
    static const int cl[4] = {1215, 1293, 1390, 1476}, cr[4] = {1240, 1318, 1415, 1501};
    static const int al[2] = {605, 480}, ar[2] = {630, 505};
    for (int i = 0; i < 4; i++) { S.combL[i].len = cl[i]; S.combR[i].len = cr[i]; }
    for (int i = 0; i < 2; i++) { S.apL[i].len = al[i]; S.apR[i].len = ar[i]; }
    S.pos = LOOP - 1;   // so that the first sample lands on a bar line
    S.ready = true;
}

inline float noise()
{
    S.rng = S.rng * 1664525u + 1013904223u;
    return ((S.rng >> 9) & 0xFFFF) / 32768.0f - 1.0f;
}

void new_bar(int bar)
{
    const Chord& c = CHORDS[bar];
    const Chord& prev = CHORDS[(bar + BARS - 1) % BARS];
    if (memcmp(c.pad, prev.pad, sizeof(c.pad)) == 0 && S.pad[S.pad_active].target > 0.5f) return;   // same chord again: keep holding it
    S.pad_active ^= 1;
    PadGroup& g = S.pad[S.pad_active];
    for (int v = 0; v < 4; v++) {
        float f = mtof(c.pad[v]);
        g.inc[v][0] = f * 1.0023f / SR;    // two copies, a few cents apart, make the pad shimmer slowly
        g.inc[v][1] = f * 0.9977f / SR;
    }
    g.target = 1.0f;
    S.pad[S.pad_active ^ 1].target = 0.0f;
}

void new_bass(int note, float level, float decay_s)
{
    S.bass.inc = mtof(note) / SR;
    S.bass.env = 0.0f;
    S.bass.attacking = true;   // rises over a few milliseconds, then dies away, see the render loop
    S.bass.level = level;
    S.bass.decay = expf(-1.0f / (decay_s * SR));
}

void new_pluck(int note, int slot)
{
    Pluck& p = S.pl[S.pl_next];
    S.pl_next = (S.pl_next + 1) % 12;
    p.on = true;
    p.ph = p.mph = 0;
    p.inc = mtof(note) / SR;
    p.minc = p.inc * 2.0f * 1.002f;
    p.amp_env = 0;      // attack handled by idx_env/age below
    p.idx_env = 1.0f;
    p.level = 0.075f;
    p.pan = ((slot * 7) % 5 - 2) * 0.16f;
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
    // paused: nothing to compute once the fade-out has finished
    if (S.target == 0.0f && S.gain < 1e-4f) {
        memset(out, 0, (size_t)frames * 4);
        return;
    }
    const float pad_atk = 1.0f - expf(-1.0f / (0.45f * SR)), pad_rel = 1.0f - expf(-1.0f / (0.9f * SR));
    const float fade = 1.0f - expf(-1.0f / (0.7f * SR));
    const float shaker_decay = expf(-1.0f / (0.045f * SR));
    const float lp_m = 1.0f - expf(-TAU * 7500.0f / SR), lp_pad = 1.0f - expf(-TAU * 2200.0f / SR), lp_d = 1.0f - expf(-TAU * 2600.0f / SR);
    const float bass_atk = 1.0f / (0.012f * SR);

    for (int i = 0; i < frames; i++) {
        S.pos = (S.pos + 1) % LOOP;
        if (S.pos % EIGHTH == 0) {
            int slot = (int)(S.pos / EIGHTH), bar = slot / 8, step = slot % 8;
            if (step == 0) { new_bar(bar); new_bass(CHORDS[bar].bass, 1.0f, 1.7f); }
            if (step == 4) new_bass(CHORDS[bar].bass, 0.55f, 1.0f);
            if (MELODY[bar][step]) new_pluck(MELODY[bar][step], slot);
            S.shaker_env = (step & 1) ? 1.0f : 0.55f;
            S.shaker_pan = ((slot % 3) - 1) * 0.3f;
        }

        // pad: four notes, two slightly detuned copies each, split across the stereo field
        float padL = 0, padR = 0;
        for (int g = 0; g < 2; g++) {
            PadGroup& pg = S.pad[g];
            pg.gain += (pg.target - pg.gain) * (pg.target > pg.gain ? pad_atk : pad_rel);
            if (pg.gain < 1e-5f) continue;
            float l = 0, r = 0;
            for (int v = 0; v < 4; v++) {
                float a = 0, b = 0;
                for (int k = 0; k < 2; k++) {
                    pg.ph[v][k] = wrap1(pg.ph[v][k] + pg.inc[v][k]);
                    float s = tsin(pg.ph[v][k]) + 0.28f * tsin(pg.ph[v][k] * 2.0f) + 0.07f * tsin(pg.ph[v][k] * 3.0f);
                    (k ? b : a) = s;
                }
                l += a * 0.72f + b * 0.28f;
                r += a * 0.28f + b * 0.72f;
            }
            padL += l * pg.gain * 0.038f;
            padR += r * pg.gain * 0.038f;
        }
        S.padlpL += lp_pad * (padL - S.padlpL);
        S.padlpR += lp_pad * (padR - S.padlpR);
        padL = S.padlpL; padR = S.padlpR;

        // bass: a sine with a little second and third harmonic so small TV speakers still show it
        float bass = 0;
        if (S.bass.inc > 0) {
            S.bass.ph = wrap1(S.bass.ph + S.bass.inc);
            if (S.bass.attacking) {
                S.bass.env += bass_atk;
                if (S.bass.env >= 1.0f) { S.bass.env = 1.0f; S.bass.attacking = false; }
            } else {
                S.bass.env *= S.bass.decay;
            }
            bass = (tsin(S.bass.ph) + 0.32f * tsin(S.bass.ph * 2.0f) + 0.10f * tsin(S.bass.ph * 3.0f)) * S.bass.env * S.bass.level * 0.16f;
        }

        // melody: soft bell, phase modulation that fades faster than the tone itself
        float pL = 0, pR = 0;
        const float amp_decay = expf(-1.0f / (0.95f * SR)), idx_decay = expf(-1.0f / (0.30f * SR));
        for (int k = 0; k < 12; k++) {
            Pluck& p = S.pl[k];
            if (!p.on) continue;
            p.ph = wrap1(p.ph + p.inc);
            p.mph = wrap1(p.mph + p.minc);
            p.amp_env = p.amp_env < 1.0f ? p.amp_env + 1.0f / (0.004f * SR) : p.amp_env;   // 4 ms attack (the ramp never decays below 1 here)
            p.idx_env *= idx_decay;
            p.level *= amp_decay;
            float s = tsin(p.ph + 0.30f * p.idx_env * tsin(p.mph)) + 0.12f * tsin(p.ph * 4.0f + 0.1f);
            s *= p.level * (p.amp_env > 1.0f ? 1.0f : p.amp_env);
            pL += s * (0.5f - p.pan);
            pR += s * (0.5f + p.pan);
            if (p.level < 1e-4f) p.on = false;
        }

        // shaker: a whisper of high-passed noise on every eighth
        float nz = noise();
        float hp = nz - S.hp_prev;
        S.hp_prev = nz;
        S.shaker_env *= shaker_decay;
        float shk = hp * S.shaker_env * 0.0085f;
        float shL = shk * (0.5f - S.shaker_pan), shR = shk * (0.5f + S.shaker_pan);

        // ping-pong echo of the melody, a dotted eighth apart
        const int DL = (BEAT * 3) / 4;
        int rp = (S.dpos + 30000 - DL) % 30000;
        float eL = S.delayL[rp], eR = S.delayR[rp];
        S.dlpL += lp_d * (eL - S.dlpL);
        S.dlpR += lp_d * (eR - S.dlpR);
        S.delayL[S.dpos] = pL + S.dlpR * 0.40f + DN;
        S.delayR[S.dpos] = pR + S.dlpL * 0.40f + DN;
        S.dpos = (S.dpos + 1) % 30000;

        // reverb (a small Freeverb-style room) fed by pad, melody and shaker
        float in = (padL + padR) * 0.30f + (pL + pR) * 0.55f + (shL + shR) * 0.3f + (S.dlpL + S.dlpR) * 0.18f;
        float revL = 0, revR = 0;
        for (int c = 0; c < 4; c++) {
            Comb& a = S.combL[c];
            float o = a.buf[a.pos];
            a.store = o * 0.65f + a.store * 0.35f;
            a.buf[a.pos] = in + a.store * 0.86f + DN;
            if (++a.pos >= a.len) a.pos = 0;
            revL += o;
            Comb& b = S.combR[c];
            o = b.buf[b.pos];
            b.store = o * 0.65f + b.store * 0.35f;
            b.buf[b.pos] = in + b.store * 0.86f + DN;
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

        float L = padL + bass * 0.9f + pL + shL + S.dlpL * 0.55f + revL * 0.16f;
        float R = padR + bass * 0.9f + pR + shR + S.dlpR * 0.55f + revR * 0.16f;

        // keep the top end gentle, ease the volume in and out, and never clip
        S.mlpL += lp_m * (L - S.mlpL);
        S.mlpR += lp_m * (R - S.mlpR);
        S.gain += (S.target - S.gain) * fade;
        float oL = tanhf(S.mlpL * 1.4f) * 0.72f * S.gain, oR = tanhf(S.mlpR * 1.4f) * 0.72f * S.gain;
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
    // Which user owns the sound is not important to the console, but it has to be one it knows: try the controller's user
    // first (what Lumen uses), then the system user, then everybody else.
    std::vector<int> ids;
    ids.push_back(platform_initial_user());
    ids.push_back(0xFF);
    for (auto& u : platform_users()) ids.push_back(u.id);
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
