// Background music: a small original synth tune generated in real time
// (no audio files, nothing licensed). Calm synthwave loop in A minor.
#include "music.h"
#include <math.h>
#include <string.h>
#include <stdint.h>

#define SR 48000
#define BPM 96
static const int kStep = SR * 60 / BPM / 4; // one 16th note in samples

// 16-bar loop, one chord per bar: i VI III VII | i VI iv V ...
static const int kChordRoot[16] = { 57, 53, 48, 55, 57, 53, 50, 52, 57, 53, 48, 55, 50, 53, 52, 52 };
static const int kChordQual[16] = { 0, 1, 1, 1, 0, 1, 0, 1, 0, 1, 1, 1, 0, 1, 1, 1 }; // 0 minor, 1 major
// sparse lead melody, one entry per 8th note (-1 rest), plays on bars 9-16
static const int8_t kLead[64] = {
    76, -1, 74, 72, -1, 71, 72, -1,  72, -1, 69, -1, 67, -1, 69, -1,
    67, -1, 64, 67, -1, 72, 71, -1,  71, -1, 67, -1, 74, -1, 71, -1,
    74, -1, 72, 69, -1, 72, 74, -1,  77, -1, 76, -1, 72, -1, 69, -1,
    71, -1, 72, 71, -1, 68, 71, -1,  76, -1, -1, -1, 75, -1, 76, -1,
};

static inline float mtof(float n) { return 440.f * powf(2.f, (n - 69.f) / 12.f); }

struct Voice { float ph = 0, inc = 0, env = 0, decay = 0.9995f, amp = 0; };
// smooths envelope jumps so new notes don't click
static inline float smoothAmp(Voice &v) { v.amp += (v.env - v.amp) * 0.02f; return v.amp; }

static struct State {
    uint64_t pos = 0;
    // pad: 3 notes x 2 detuned saws
    float padPh[6] = {}, padInc[6] = {}, padLp = 0, padLp2 = 0, padEnv = 0;
    Voice bass, arp, lead, kick;
    float kickPitch = 0;
    float hatEnv = 0, hatPrev = 0;
    uint32_t noise = 22222;
    float delayL[SR], delayR[SR];
    int dpos = 0;
    float gain = 0, target = 1;
    int lastBar = -1;
} S;

static void chordNotes(int bar, int out[3]) {
    int r = kChordRoot[bar % 16];
    out[0] = r; out[1] = r + (kChordQual[bar % 16] ? 4 : 3); out[2] = r + 7;
}

void musicSetEnabled(bool on) { S.target = on ? 1.f : 0.f; }
bool musicEnabled() { return S.target > 0.5f; }

void musicRender(int16_t *out, int frames) {
    const int stepsPerBar = 16;
    for (int i = 0; i < frames; i++, S.pos++) {
        uint64_t step = S.pos / kStep;
        bool onStep = (S.pos % kStep) == 0;
        int bar = (int)((step / stepsPerBar) % 16);
        int s16 = (int)(step % stepsPerBar);
        int ch[3];
        chordNotes(bar, ch);

        if (onStep) {
            if (bar != S.lastBar) {
                S.lastBar = bar;
                for (int n = 0; n < 3; n++) {
                    float f = mtof(ch[n] - 12 + (n == 0 ? 12 : 0));
                    S.padInc[n * 2] = f * 1.0015f / SR;
                    S.padInc[n * 2 + 1] = f * 0.9985f / SR;
                }
                S.padEnv = 0.25f;
            }
            // bass: root on 8ths with an octave jump on the off-beat
            if (s16 % 2 == 0) {
                float n = ch[0] - 24 + ((s16 % 4 == 2) ? 12 : 0);
                S.bass.inc = mtof(n) / SR; S.bass.env = 1; S.bass.decay = 0.99985f;
            }
            // arpeggio on every 16th: up through the chord over two octaves
            static const int pat[8] = { 0, 1, 2, 3, 4, 3, 2, 1 };
            int idx = pat[s16 % 8];
            int note = ch[idx % 3] + 12 * (idx / 3) + 12;
            S.arp.inc = mtof(note) / SR; S.arp.env = 0.9f; S.arp.decay = 0.99955f;
            // soft kick on beats 1 and 3, hat on the off-beat 8ths
            if (s16 % 8 == 0) { S.kick.env = 1; S.kickPitch = 1; S.kick.ph = 0; }
            if (s16 % 4 == 2) S.hatEnv = 1;
            // lead melody in the second half of the loop
            if (bar >= 8 && s16 % 2 == 0) {
                int li = (bar - 8) * 8 + s16 / 2;
                int ln = kLead[li % 64];
                if (ln >= 0) { S.lead.inc = mtof(ln) / SR; S.lead.env = 1; S.lead.decay = 0.99993f; }
            }
        }

        // pad: detuned saws through two one-pole low-passes, slow swell
        float pad = 0;
        for (int v = 0; v < 6; v++) {
            S.padPh[v] += S.padInc[v]; if (S.padPh[v] >= 1) S.padPh[v] -= 1;
            pad += S.padPh[v] * 2 - 1;
        }
        S.padEnv += (1.f - S.padEnv) * 0.00004f;
        float cutoff = 0.035f + 0.02f * sinf((float)S.pos / SR * 0.25f * 6.2832f);
        S.padLp += (pad - S.padLp) * cutoff;
        S.padLp2 += (S.padLp - S.padLp2) * cutoff;
        float padOut = S.padLp2 * 0.09f * S.padEnv;

        // bass: triangle
        S.bass.ph += S.bass.inc; if (S.bass.ph >= 1) S.bass.ph -= 1;
        float tri = 4 * fabsf(S.bass.ph - 0.5f) - 1;
        S.bass.env *= S.bass.decay;
        float bass = tri * smoothAmp(S.bass) * 0.22f;

        // arp: sine plus a little 2nd harmonic
        S.arp.ph += S.arp.inc; if (S.arp.ph >= 1) S.arp.ph -= 1;
        S.arp.env *= S.arp.decay;
        float arp = (sinf(S.arp.ph * 6.2832f) + 0.3f * sinf(S.arp.ph * 12.5664f)) * smoothAmp(S.arp) * 0.075f;

        // lead: soft square-ish (sine through tanh) with vibrato
        float vib = 1 + 0.003f * sinf((float)S.pos / SR * 5.5f * 6.2832f);
        S.lead.ph += S.lead.inc * vib; if (S.lead.ph >= 1) S.lead.ph -= 1;
        S.lead.env *= S.lead.decay;
        float lead = tanhf(2.2f * sinf(S.lead.ph * 6.2832f)) * smoothAmp(S.lead) * 0.07f;

        // kick: falling sine
        S.kickPitch *= 0.9993f;
        S.kick.ph += (45.f + 110.f * S.kickPitch) / SR; if (S.kick.ph >= 1) S.kick.ph -= 1;
        S.kick.env *= 0.99975f;
        float kick = sinf(S.kick.ph * 6.2832f) * S.kick.env * 0.28f;

        // hat: high-passed noise
        S.noise = S.noise * 1664525u + 1013904223u;
        float nz = ((S.noise >> 9) & 0xFFFF) / 32768.f - 1.f;
        float hp = nz - S.hatPrev; S.hatPrev = nz;
        S.hatEnv *= 0.9988f;
        float hat = hp * S.hatEnv * 0.025f;

        // stereo: arp and lead into a ping-pong delay (dotted 8th)
        const int dl = kStep * 3;
        int rp = (S.dpos - dl + SR) % SR;
        float wet = arp + lead * 0.6f;
        float dL = S.delayL[rp], dR = S.delayR[rp];
        S.delayL[S.dpos] = wet + dR * 0.38f;
        S.delayR[S.dpos] = dL * 0.38f;
        S.dpos = (S.dpos + 1) % SR;

        float mono = padOut + bass + kick + hat;
        float L = mono + arp * 0.8f + lead + dL * 0.5f;
        float R = mono + arp * 0.6f + lead + dR * 0.5f;

        // fade in/out when toggled
        S.gain += (S.target - S.gain) * 0.0002f;
        L = tanhf(L * 1.5f) * S.gain * 0.8f;
        R = tanhf(R * 1.5f) * S.gain * 0.8f;
        out[i * 2] = (int16_t)(L * 32000);
        out[i * 2 + 1] = (int16_t)(R * 32000);
    }
}

#ifndef HOST_PREVIEW
#include <pthread.h>
#include <orbis/AudioOut.h>

static void *musicThread(void *) {
    int port = sceAudioOutOpen(0xFF, ORBIS_AUDIO_OUT_PORT_TYPE_MAIN, 0, 256, SR, ORBIS_AUDIO_OUT_PARAM_FORMAT_S16_STEREO);
    if (port < 0) return nullptr;
    static int16_t buf[256 * 2];
    for (;;) {
        musicRender(buf, 256);
        if (sceAudioOutOutput(port, buf) < 0) break; // blocks until the hardware wants more
    }
    sceAudioOutClose(port);
    return nullptr;
}

bool musicStart() {
    if (sceAudioOutInit() != 0) { /* already initialised is fine */ }
    pthread_t t;
    return pthread_create(&t, nullptr, musicThread, nullptr) == 0;
}
#else
bool musicStart() { return true; }
#endif
