#include "stream.h"
#include "audio.h"
#include "net.h"
#include "platform.h"

#include <algorithm>
#include <functional>
#include <math.h>
#include <memory>
#include <string.h>

#define MINIMP3_IMPLEMENTATION
#include "../third_party/minimp3.h"
#include <fdk-aac/aacdecoder_lib.h>

namespace {

Mutex g_mx;
volatile int g_gen = 0;                    // every request bumps it; a session whose number is out of date stops
struct Request { std::string url; bool hls = false; int buffer_ms = 2500; bool stop = false; };
Request g_req;
StreamInfo g_info;
bool g_started = false;

// ---------------------------------------------------------------- shared status

void set_state(StreamState s, const std::string& err = "")
{
    Guard g(g_mx);
    g_info.state = s;
    g_info.error = err;
}
void set_title(const std::string& t) { Guard g(g_mx); g_info.title = t; }

// Station metadata arrives in whatever the broadcaster's software uses: UTF-8 or Latin-1. Make it UTF-8.
bool valid_utf8(const std::string& s)
{
    for (size_t i = 0; i < s.size();) {
        unsigned char c = (unsigned char)s[i];
        int n = c < 0x80 ? 0 : (c >> 5) == 6 ? 1 : (c >> 4) == 14 ? 2 : (c >> 3) == 30 ? 3 : -1;
        if (n < 0 || i + (size_t)n >= s.size() + (n == 0 ? 1 : 0)) return false;
        for (int k = 1; k <= n; k++) if (((unsigned char)s[i + k] >> 6) != 2) return false;
        i += (size_t)n + 1;
    }
    return true;
}

std::string to_utf8(const std::string& s)
{
    if (valid_utf8(s)) return s;
    std::string o;
    for (unsigned char c : s) {
        if (c < 0x80) o += (char)c;
        else { o += (char)(0xC0 | (c >> 6)); o += (char)(0x80 | (c & 0x3F)); }
    }
    return o;
}

// ---------------------------------------------------------------- sample sink: any rate / channel count -> 48 kHz stereo ring

struct Sink {
    static const int TAPS = 16, PH = 128;   // windowed-sinc resampler: 16 taps, 128 phases (linear between phases)
    std::function<bool()> cancel;
    std::function<void()> tick;             // called after samples were queued
    int in_rate = 0;
    double pos = 8.0;                       // read position in `buf`, in input frames (the first 8 are history)
    std::vector<float> buf;                 // interleaved L R
    std::vector<int16_t> out;
    float tab[PH + 1][TAPS];
    uint64_t frames_in = 0;

    void build_table(int rate)
    {
        double r = (double)rate / 48000.0;
        double cut = r > 1.0 ? 0.94 / r : 0.97;   // relative to the input's Nyquist: no aliasing when going down
        for (int ph = 0; ph <= PH; ph++) {
            double f = (double)ph / PH, sum = 0;
            double t[TAPS];
            for (int k = 0; k < TAPS; k++) {
                double x = (k - (TAPS / 2 - 1)) - f;   // tap k is input sample i-7+k; x = its distance from the read position
                double a = M_PI * x * cut;
                double sinc = fabs(x) < 1e-9 ? cut : sin(a) / (M_PI * x);
                double w = 0.42 + 0.5 * cos(M_PI * x / (TAPS / 2)) + 0.08 * cos(2 * M_PI * x / (TAPS / 2));
                t[k] = sinc * w;
                sum += t[k];
            }
            for (int k = 0; k < TAPS; k++) tab[ph][k] = (float)(t[k] / sum);
        }
    }

    uint64_t frames_total = 0;   // sound delivered so far (for the bit-rate readout)

    bool wait_room(size_t frames)
    {
        while (audio_free_frames() < frames) {
            if (cancel()) return false;
            if (tick) tick();
            sleep_ms(8);
        }
        return true;
    }

    static int16_t clip(float v)
    {
        v *= 32767.0f;
        return (int16_t)(v > 32767 ? 32767 : v < -32768 ? -32768 : lrintf(v));
    }

    // pcm: interleaved S16, `ch` channels. Returns false when cancelled.
    bool push(const int16_t* pcm, int frames, int ch, int rate)
    {
        if (frames <= 0 || ch <= 0 || rate <= 0) return true;
        if (rate != in_rate) {
            in_rate = rate;
            buf.assign(8 * 2, 0.0f);
            pos = 8.0;
            build_table(rate);
        }
        frames_in += (uint64_t)frames;
        for (int i = 0; i < frames; i++) {
            float l = pcm[i * ch] * (1.0f / 32768.0f);
            float r = ch > 1 ? pcm[i * ch + 1] * (1.0f / 32768.0f) : l;
            buf.push_back(l);
            buf.push_back(r);
        }
        size_t nframes = buf.size() / 2;
        const double step = (double)in_rate / 48000.0;
        out.clear();
        if (in_rate == 48000) {
            for (size_t i = (size_t)pos; i < nframes; i++) { out.push_back(clip(buf[i * 2])); out.push_back(clip(buf[i * 2 + 1])); }
            pos = (double)nframes;
        } else {
            while (pos + 9.0 < (double)nframes) {
                size_t i = (size_t)pos;
                double fr = (pos - (double)i) * PH;
                int ph = (int)fr;
                float a = (float)(fr - ph);
                const float* t0 = tab[ph];
                const float* t1 = tab[ph + 1];
                const float* x = &buf[(i - 7) * 2];
                float yl = 0, yr = 0;
                for (int k = 0; k < TAPS; k++) {
                    float c = t0[k] + (t1[k] - t0[k]) * a;
                    yl += c * x[k * 2];
                    yr += c * x[k * 2 + 1];
                }
                out.push_back(clip(yl));
                out.push_back(clip(yr));
                pos += step;
            }
        }
        // drop what is behind us, keep 8 frames of history
        size_t keep_from = pos >= 8.0 ? (size_t)pos - 8 : 0;
        if (keep_from > 0) {
            buf.erase(buf.begin(), buf.begin() + (long)(keep_from * 2));
            pos -= (double)keep_from;
        }
        size_t total = out.size() / 2, done = 0;
        while (done < total) {
            size_t n = total - done > 4096 ? 4096 : total - done;
            if (!wait_room(n)) return false;
            audio_push(out.data() + done * 2, n);
            frames_total += n;
            done += n;
        }
        if (tick) tick();
        return true;
    }
};

// ---------------------------------------------------------------- decoders

struct Decoder {
    virtual ~Decoder() {}
    virtual bool feed(const uint8_t* d, size_t n, Sink& sink) = 0;   // false = cancelled
    virtual std::string format() const = 0;
    int rate = 0, channels = 0;
};

struct Mp3Decoder : Decoder {
    mp3dec_t dec;
    std::vector<uint8_t> buf;
    int layer = 3;
    size_t need = 4096;   // bytes that must be queued before a frame is decoded: minimp3 forgets its bit reservoir when it cannot
                          // see the header of the frame after this one (a partial buffer), so keep two frames of look-ahead
    Mp3Decoder() { mp3dec_init(&dec); buf.reserve(32768); }
    std::string format() const override { return layer == 2 ? "MP2" : "MP3"; }
    bool feed(const uint8_t* d, size_t n, Sink& sink) override
    {
        buf.insert(buf.end(), d, d + n);
        size_t pos = 0;
        int16_t pcm[MINIMP3_MAX_SAMPLES_PER_FRAME];
        while (buf.size() - pos >= need) {
            mp3dec_frame_info_t info;
            int samples = mp3dec_decode_frame(&dec, buf.data() + pos, (int)(buf.size() - pos), pcm, &info);
            if (info.frame_bytes <= 0) break;
            pos += (size_t)info.frame_bytes;
            if (samples > 0) {
                rate = info.hz; channels = info.channels; layer = info.layer;
                need = (size_t)info.frame_bytes * 2 + 16;
                if (need < 600) need = 600;
                if (!sink.push(pcm, samples, info.channels, info.hz)) return false;
            }
        }
        if (pos) buf.erase(buf.begin(), buf.begin() + (long)pos);
        if (buf.size() > 262144) buf.clear();   // nothing in it decodes: do not grow forever
        return true;
    }
};

struct AacDecoder : Decoder {
    HANDLE_AACDECODER h = nullptr;
    bool he = false;
    int errors = 0;
    explicit AacDecoder(bool loas)
    {
        h = aacDecoder_Open(loas ? TT_MP4_LOAS : TT_MP4_ADTS, 1);
        if (h) {
            aacDecoder_SetParam(h, AAC_PCM_MAX_OUTPUT_CHANNELS, 2);
            aacDecoder_SetParam(h, AAC_PCM_MIN_OUTPUT_CHANNELS, 2);
        }
    }
    ~AacDecoder() override { if (h) aacDecoder_Close(h); }
    std::string format() const override { return he ? "HE-AAC" : "AAC"; }
    bool feed(const uint8_t* d, size_t n, Sink& sink) override
    {
        if (!h) return true;
        while (n > 0) {
            UCHAR* bufs[1] = {(UCHAR*)d};
            UINT sizes[1] = {(UINT)n}, valid = (UINT)n;
            aacDecoder_Fill(h, bufs, sizes, &valid);
            size_t used = n - valid;
            d += used;
            n = valid;
            for (;;) {
                INT_PCM pcm[2 * 2048 * 2];
                AAC_DECODER_ERROR e = aacDecoder_DecodeFrame(h, pcm, (INT)(sizeof(pcm) / sizeof(pcm[0])), 0);
                if (e == AAC_DEC_NOT_ENOUGH_BITS) break;
                if (e != AAC_DEC_OK) { errors++; if (e == AAC_DEC_TRANSPORT_SYNC_ERROR) break; continue; }
                CStreamInfo* si = aacDecoder_GetStreamInfo(h);
                if (!si || si->numChannels <= 0 || si->frameSize <= 0 || si->sampleRate <= 0) continue;
                rate = si->sampleRate; channels = si->numChannels;
                he = he || si->sampleRate > si->aacSampleRate || si->extAot == AOT_SBR || si->extAot == AOT_PS;
                if (!sink.push(pcm, si->frameSize, si->numChannels, si->sampleRate)) return false;
            }
            if (used == 0 && n > 0) break;   // the decoder took nothing: do not spin
        }
        return true;
    }
};

// ---------------------------------------------------------------- Shoutcast / Icecast metadata

struct IcyFilter {
    int metaint = 0;
    int to_meta = 0;       // audio bytes left before the next metadata block
    int meta_left = -1;    // -1: expecting the length byte
    std::string meta;
    std::function<void(const std::string&)> on_title;

    void process(const uint8_t* d, size_t n, std::vector<uint8_t>& audio)
    {
        if (metaint <= 0) { audio.insert(audio.end(), d, d + n); return; }
        size_t i = 0;
        while (i < n) {
            if (meta_left >= 0) {
                if (meta_left == 0) { finish(); meta_left = -1; to_meta = metaint; continue; }
                size_t take = std::min((size_t)meta_left, n - i);
                meta.append((const char*)d + i, take);
                i += take;
                meta_left -= (int)take;
                if (meta_left == 0) { finish(); meta_left = -1; to_meta = metaint; }
                continue;
            }
            if (to_meta == 0) {
                int len = d[i++] * 16;
                meta.clear();
                meta_left = len;
                if (len == 0) { meta_left = -1; to_meta = metaint; }
                continue;
            }
            size_t take = std::min((size_t)to_meta, n - i);
            audio.insert(audio.end(), d + i, d + i + take);
            i += take;
            to_meta -= (int)take;
        }
    }
    void finish()
    {
        size_t p = meta.find("StreamTitle='");
        if (p == std::string::npos) return;
        p += 13;
        size_t e = meta.find("';", p);
        if (e == std::string::npos) e = meta.find('\'', p);
        if (e == std::string::npos) return;
        std::string t = trim(to_utf8(meta.substr(p, e - p)));
        if (on_title) on_title(t);
    }
};

// ---------------------------------------------------------------- MPEG transport stream (HLS segments)

struct TsDemux {
    std::function<bool(const uint8_t*, size_t)> on_es;
    std::vector<uint8_t> carry;
    int pmt_pid = -1, audio_pid = -1, audio_type = 0;
    bool synced = false;

    bool feed(const uint8_t* d, size_t n)
    {
        carry.insert(carry.end(), d, d + n);
        size_t pos = 0;
        while (carry.size() - pos >= 188) {
            if (carry[pos] != 0x47) { pos++; continue; }
            if (carry.size() - pos >= 376 && carry[pos + 188] != 0x47) { pos++; continue; }   // not really a packet start
            if (!packet(&carry[pos])) { carry.clear(); return false; }
            pos += 188;
        }
        carry.erase(carry.begin(), carry.begin() + (long)pos);
        return true;
    }

    bool packet(const uint8_t* p)
    {
        bool start = (p[1] & 0x40) != 0;
        int pid = ((p[1] & 0x1F) << 8) | p[2];
        int afc = (p[3] >> 4) & 3;
        int off = 4;
        if (afc & 2) off += 1 + p[4];
        if (!(afc & 1) || off >= 188) return true;
        const uint8_t* pl = p + off;
        int len = 188 - off;
        if (pid == 0 && start && pmt_pid < 0) {            // PAT
            int ptr = pl[0];
            if (ptr + 12 > len) return true;
            const uint8_t* t = pl + 1 + ptr;
            int sec_len = ((t[1] & 0x0F) << 8) | t[2];
            for (int i = 8; i + 4 <= 3 + sec_len - 4 && (t - pl) + i + 4 <= len; i += 4) {
                int prog = (t[i] << 8) | t[i + 1];
                if (prog != 0) { pmt_pid = ((t[i + 2] & 0x1F) << 8) | t[i + 3]; break; }
            }
        } else if (pid == pmt_pid && start && audio_pid < 0) {   // PMT
            int ptr = pl[0];
            if (ptr + 12 > len) return true;
            const uint8_t* t = pl + 1 + ptr;
            int sec_len = ((t[1] & 0x0F) << 8) | t[2];
            int pinfo = ((t[10] & 0x0F) << 8) | t[11];
            int i = 12 + pinfo, end = 3 + sec_len - 4;
            while (i + 5 <= end && (t - pl) + i + 5 <= len) {
                int st = t[i], ep = ((t[i + 1] & 0x1F) << 8) | t[i + 2], il = ((t[i + 3] & 0x0F) << 8) | t[i + 4];
                if (st == 0x0F || st == 0x11 || st == 0x03 || st == 0x04) { audio_pid = ep; audio_type = st; break; }
                i += 5 + il;
            }
        } else if (pid == audio_pid && audio_pid >= 0) {
            if (start) {
                if (len < 9 || pl[0] != 0 || pl[1] != 0 || pl[2] != 1) return true;
                int hl = pl[8];
                if (9 + hl >= len) return true;
                pl += 9 + hl;
                len -= 9 + hl;
            }
            if (on_es && len > 0 && !on_es(pl, (size_t)len)) return false;
        }
        return true;
    }
};

// ---------------------------------------------------------------- one listening session

enum Kind { K_UNKNOWN, K_MP3, K_AAC, K_PLAYLIST, K_OGG, K_BAD };

Kind kind_from_ctype(std::string ct)
{
    for (auto& c : ct) c = (char)tolower((unsigned char)c);
    size_t sc = ct.find(';');
    if (sc != std::string::npos) ct = ct.substr(0, sc);
    ct = trim(ct);
    if (ct == "audio/mpeg" || ct == "audio/mp3" || ct == "audio/x-mpeg" || ct == "audio/mpeg3" || ct == "audio/x-mp3") return K_MP3;
    if (ct == "audio/aac" || ct == "audio/aacp" || ct == "audio/x-aac" || ct == "audio/aac+" || ct == "audio/x-aacp" || ct == "audio/mp4a-latm") return K_AAC;
    if (ct == "application/ogg" || ct == "audio/ogg" || ct == "audio/opus" || ct == "audio/x-ogg" || ct == "audio/vorbis" || ct == "audio/flac" || ct == "audio/x-flac") return K_OGG;
    if (ct == "application/vnd.apple.mpegurl" || ct == "application/x-mpegurl" || ct == "audio/mpegurl" || ct == "audio/x-mpegurl" ||
        ct == "audio/x-scpls" || ct == "application/pls+xml" || ct == "video/x-ms-asf" || ct == "application/vnd.ms-asf" ||
        ct == "video/x-ms-wvx" || ct == "audio/x-ms-wax" || ct == "application/x-winamp-playlist")
        return K_PLAYLIST;
    if (ct == "text/html" || ct == "application/xhtml+xml" || ct == "image/jpeg" || ct == "image/png") return K_BAD;
    return K_UNKNOWN;
}

// Looks at the first bytes of a stream. ADTS frames start FFF(1|9); MPEG audio FFE/FFF with a layer other than 00.
Kind kind_from_bytes(const uint8_t* d, size_t n, bool* loas = nullptr)
{
    if (n >= 4 && memcmp(d, "OggS", 4) == 0) return K_OGG;
    if (n >= 4 && memcmp(d, "fLaC", 4) == 0) return K_OGG;
    if (n >= 7 && (memcmp(d, "#EXTM3U", 7) == 0 || memcmp(d, "[playlist]", n < 10 ? n : 10) == 0)) return K_PLAYLIST;
    if (n >= 5 && (d[0] == '<' || d[0] == 0xEF)) {
        std::string head((const char*)d, n < 64 ? n : 64);
        for (auto& c : head) c = (char)tolower((unsigned char)c);
        if (head.find("<asx") != std::string::npos) return K_PLAYLIST;
        if (head.find("<html") != std::string::npos || head.find("<!doc") != std::string::npos) return K_BAD;
    }
    size_t i = 0;
    if (n >= 10 && memcmp(d, "ID3", 3) == 0) {   // skip the tag
        size_t sz = ((d[6] & 0x7F) << 21) | ((d[7] & 0x7F) << 14) | ((d[8] & 0x7F) << 7) | (d[9] & 0x7F);
        i = 10 + sz;
    }
    for (; i + 3 < n; i++) {
        if (d[i] == 0xFF && (d[i + 1] & 0xF6) == 0xF0) return K_AAC;                       // ADTS
        if (d[i] == 0xFF && (d[i + 1] & 0xE0) == 0xE0 && (d[i + 1] & 0x06) != 0 && (d[i + 2] & 0xF0) != 0xF0) return K_MP3;
        if (d[i] == 0x56 && (d[i + 1] & 0xE0) == 0xE0) { if (loas) *loas = true; return K_AAC; }   // LOAS/LATM
        if (i > 4096) break;
    }
    return K_UNKNOWN;
}

enum Result { R_ENDED, R_CANCEL, R_FATAL, R_RETRY };

struct Session {
    int gen = 0;
    int buffer_frames = 120000;
    Sink sink;
    std::unique_ptr<Decoder> dec;   // plain streams
    Decoder* cur = nullptr;         // whichever decoder is running (plain or HLS), for the status line
    uint64_t bytes = 0;
    double rate_t0 = 0;
    uint64_t rate_bytes = 0;
    double started_at = 0;
    double playing_since = 0;
    std::string fatal;           // set with R_FATAL
    std::string prefix;          // "HLS " in front of the codec name
    int depth = 0;

    bool cancelled() const { return g_gen != gen; }

    void update()
    {
        // buffering <-> playing
        size_t fill = audio_fill_frames();
        {
            Guard g(g_mx);
            g_info.buffer_s = (float)fill / 48000.0f;
            if (cur) { g_info.rate = cur->rate; g_info.channels = cur->channels; g_info.format = prefix + cur->format(); }
        }
        StreamInfo s;
        { Guard g(g_mx); s = g_info; }
        if (s.state == ST_PLAYING && audio_take_underrun()) {
            audio_set_playing(false);
            audio_set_static(0.35f);
            set_state(ST_BUFFERING);
        } else if ((s.state == ST_BUFFERING || s.state == ST_CONNECTING || s.state == ST_RECONNECTING) && (int)fill >= buffer_frames) {
            audio_set_playing(true);
            audio_set_static(0);
            set_state(ST_PLAYING);
            if (playing_since == 0) playing_since = now_s();
        }
        // bit rate: bytes received per second of sound delivered (immune to the burst stations send when you connect)
        if (sink.frames_total >= 48000 * 8 && bytes > 0) {
            int kbps = (int)((double)bytes * 8.0 / 1000.0 / ((double)sink.frames_total / 48000.0));
            Guard g(g_mx);
            g_info.kbps = kbps;
        }
    }
};

Session* S = nullptr;

std::string lower(std::string s) { for (auto& c : s) c = (char)tolower((unsigned char)c); return s; }

bool is_hls_text(const std::string& body) { return body.find("#EXT-X-") != std::string::npos || (body.find("#EXTINF") != std::string::npos && body.find("#EXT-X-TARGETDURATION") != std::string::npos); }

std::string origin_of(const std::string& u)
{
    size_t p = u.find("://");
    if (p == std::string::npos) return "";
    size_t e = u.find('/', p + 3);
    return e == std::string::npos ? u : u.substr(0, e);
}

} // namespace

std::string stream_resolve_url(const std::string& base, const std::string& ref)
{
    if (ref.find("://") != std::string::npos) return ref;
    if (ref.compare(0, 2, "//") == 0) return base.substr(0, base.find("://") + 1) + ref;
    if (!ref.empty() && ref[0] == '/') return origin_of(base) + ref;
    std::string b = base;
    size_t q = b.find_first_of("?#");
    if (q != std::string::npos) b = b.substr(0, q);
    size_t sl = b.rfind('/');
    size_t schemeEnd = b.find("://");
    if (sl == std::string::npos || (schemeEnd != std::string::npos && sl < schemeEnd + 3)) return b + "/" + ref;
    return b.substr(0, sl + 1) + ref;
}

namespace {

// Makes a decoder for what the first bytes say.
std::unique_ptr<Decoder> make_decoder(Kind k, const uint8_t* head, size_t n)
{
    if (k == K_MP3) return std::unique_ptr<Decoder>(new Mp3Decoder());
    bool loas = false;
    kind_from_bytes(head, n, &loas);
    return std::unique_ptr<Decoder>(new AacDecoder(loas));
}

Result play_url(const std::string& url, int depth);

// Reads a whole small resource (playlist) into `body`.
bool fetch_text(const std::string& url, std::string& body, std::string& final_url, std::string& err, Session* s)
{
    std::string u = url;
    for (int hop = 0; hop < 5; hop++) {
        HttpRequest req;
        req.url = u;
        req.timeout_ms = 12000;
        req.keep_alive = false;
        req.relax_on_cert_error = true;
        req.max_body = 2u << 20;
        req.cancel = [s] { return s->cancelled(); };
        HttpResponse resp;
        if (!http_do(req, resp, err)) return false;
        if (resp.status >= 300 && resp.status < 400 && !resp.header("location").empty()) { u = stream_resolve_url(u, resp.header("location")); continue; }
        if (resp.status != 200) { err = strf("the server answered %d", resp.status); return false; }
        body.swap(resp.body);
        final_url = u;
        return true;
    }
    err = "too many redirects";
    return false;
}

// ---------------------------------------------------------------- HLS

struct HlsSeg { int64_t seq; double dur; std::string uri; };

struct MediaPlaylist {
    double target = 6;
    int64_t first_seq = 0;
    bool endlist = false;
    bool encrypted = false;
    bool fmp4 = false;
    std::vector<HlsSeg> segs;
};

bool parse_media(const std::string& base, const std::string& txt, MediaPlaylist& mp)
{
    mp = MediaPlaylist();
    size_t pos = 0;
    double dur = 0;
    int64_t seq = 0;
    bool seq_set = false;
    while (pos < txt.size()) {
        size_t nl = txt.find('\n', pos);
        std::string line = trim(txt.substr(pos, nl == std::string::npos ? std::string::npos : nl - pos));
        pos = nl == std::string::npos ? txt.size() : nl + 1;
        if (line.empty()) continue;
        if (line[0] == '#') {
            if (line.compare(0, 22, "#EXT-X-TARGETDURATION:") == 0) mp.target = atof(line.c_str() + 22);
            else if (line.compare(0, 22, "#EXT-X-MEDIA-SEQUENCE:") == 0) { mp.first_seq = atoll(line.c_str() + 22); seq = mp.first_seq; seq_set = true; }
            else if (line.compare(0, 14, "#EXT-X-ENDLIST") == 0) mp.endlist = true;
            else if (line.compare(0, 11, "#EXT-X-KEY:") == 0 && line.find("METHOD=NONE") == std::string::npos) mp.encrypted = true;
            else if (line.compare(0, 11, "#EXT-X-MAP:") == 0) mp.fmp4 = true;
            else if (line.compare(0, 8, "#EXTINF:") == 0) dur = atof(line.c_str() + 8);
            continue;
        }
        HlsSeg s;
        s.seq = seq++;
        s.dur = dur;
        s.uri = stream_resolve_url(base, line);
        mp.segs.push_back(s);
        dur = 0;
    }
    (void)seq_set;
    return !mp.segs.empty();
}

// Picks a media playlist out of a master playlist: audio-friendly, about 64-128 kbit/s.
std::string pick_variant(const std::string& base, const std::string& txt)
{
    size_t pos = 0;
    long best_bw = -1;
    long best_score = 1L << 60;
    std::string best;
    long bw = 0;
    while (pos < txt.size()) {
        size_t nl = txt.find('\n', pos);
        std::string line = trim(txt.substr(pos, nl == std::string::npos ? std::string::npos : nl - pos));
        pos = nl == std::string::npos ? txt.size() : nl + 1;
        if (line.compare(0, 18, "#EXT-X-STREAM-INF:") == 0) {
            size_t b = line.find("BANDWIDTH=");
            bw = b == std::string::npos ? 0 : atol(line.c_str() + b + 10);
            if (line.find("RESOLUTION=") != std::string::npos) bw = 1L << 40;   // video: only if nothing else
        } else if (!line.empty() && line[0] != '#' && bw) {
            long score = labs(bw - 96000);
            if (best.empty() || score < best_score) { best_score = score; best = stream_resolve_url(base, line); best_bw = bw; }
            bw = 0;
        }
    }
    (void)best_bw;
    return best;
}

Result play_hls(const std::string& url0, const std::string& body0)
{
    Session* s = S;
    std::string url = url0, txt = body0, err;
    // master -> media
    if (txt.find("#EXT-X-STREAM-INF") != std::string::npos) {
        std::string v = pick_variant(url, txt);
        if (v.empty()) { s->fatal = "This HLS stream has no audio the radio can use."; return R_FATAL; }
        if (!fetch_text(v, txt, url, err, s)) return s->cancelled() ? R_CANCEL : (s->fatal = err, R_RETRY);
    }
    int64_t last_seq = -1;
    bool first = true;
    TsDemux ts;
    std::unique_ptr<Decoder> dec;
    int idle_polls = 0;
    int bad_segs = 0;
    struct Clear { Session* s; ~Clear() { s->cur = nullptr; s->prefix.clear(); } } clear_cur{s};
    {
        Guard g(g_mx);
        g_info.format = "HLS";
    }
    s->prefix = "HLS ";
    for (;;) {
        if (s->cancelled()) return R_CANCEL;
        MediaPlaylist mp;
        if (!parse_media(url, txt, mp)) { s->fatal = "The HLS playlist is empty."; return R_RETRY; }
        if (mp.encrypted) { s->fatal = "This HLS stream is encrypted, which Longwave cannot play."; return R_FATAL; }
        if (mp.fmp4) { s->fatal = "This HLS stream uses fragmented MP4, which Longwave cannot play yet."; return R_FATAL; }
        size_t start = 0;
        if (first && !mp.endlist) start = mp.segs.size() > 3 ? mp.segs.size() - 3 : 0;   // live: a little behind the edge
        bool got_new = false;
        for (size_t i = start; i < mp.segs.size(); i++) {
            const HlsSeg& sg = mp.segs[i];
            if (sg.seq <= last_seq) continue;
            first = false;
            got_new = true;
            // download and unpack, piece by piece, so the sound starts with the first bytes
            HttpRequest req;
            req.url = sg.uri;
            req.timeout_ms = 15000;
            req.keep_alive = true;
            req.relax_on_cert_error = true;
            req.cancel = [s] { return s->cancelled(); };
            bool first_chunk = true, is_ts = true;
            std::vector<uint8_t> head_hold;
            Sink& sink = s->sink;
            auto feed_es = [&](const uint8_t* d, size_t n) -> bool {
                if (!dec) {
                    head_hold.insert(head_hold.end(), d, d + n);
                    if (head_hold.size() < 1024 && (ts.audio_type == 0)) return true;
                    Kind k = ts.audio_type == 0x03 || ts.audio_type == 0x04 ? K_MP3 : K_AAC;
                    if (ts.audio_type == 0) k = kind_from_bytes(head_hold.data(), head_hold.size());
                    if (k != K_MP3 && k != K_AAC) { if (head_hold.size() < 8192) return true; k = K_AAC; }
                    dec = make_decoder(k, head_hold.data(), head_hold.size());
                    s->cur = dec.get();
                    std::vector<uint8_t> h; h.swap(head_hold);
                    return dec->feed(h.data(), h.size(), sink);
                }
                return dec->feed(d, n, sink);
            };
            ts.on_es = feed_es;
            req.on_body = [&](const uint8_t* d, size_t n) -> bool {
                s->bytes += n;
                if (first_chunk) {
                    first_chunk = false;
                    is_ts = n > 0 && d[0] == 0x47;
                }
                bool ok;
                if (is_ts) ok = ts.feed(d, n);
                else ok = feed_es(d, n);   // a bare AAC or MP3 segment
                if (!ok) return false;
                s->update();
                return !s->cancelled();
            };
            HttpResponse resp;
            std::string e2;
            bool ok = http_do(req, resp, e2);
            if (s->cancelled()) return R_CANCEL;
            if (!ok || resp.status != 200) { s->fatal = ok ? strf("segment answered %d", resp.status) : e2; if (++bad_segs > 4) return R_RETRY; }
            else bad_segs = 0;
            last_seq = sg.seq;
            s->update();
            if (dec) {
                Guard g(g_mx);
                g_info.format = s->prefix + dec->format();
            }
        }
        if (mp.endlist && !got_new) return R_ENDED;
        if (!got_new) {
            // wait about half a segment, then ask again
            idle_polls++;
            int wait_ms = (int)(mp.target * 500);
            if (wait_ms < 800) wait_ms = 800;
            if (wait_ms > 4000) wait_ms = 4000;
            for (int w = 0; w < wait_ms; w += 50) {
                if (s->cancelled()) return R_CANCEL;
                s->update();
                sleep_ms(50);
            }
            if (idle_polls > 40) return R_RETRY;
        } else idle_polls = 0;
        if (!fetch_text(url, txt, url, err, s)) { if (s->cancelled()) return R_CANCEL; s->fatal = err; return R_RETRY; }
    }
}

// ---------------------------------------------------------------- plain streams

std::string playlist_first_url(const std::string& base, const std::string& body)
{
    std::string low = lower(body);
    if (low.find("[playlist]") != std::string::npos) {
        size_t p = low.find("file1=");
        if (p != std::string::npos) {
            size_t e = body.find_first_of("\r\n", p);
            return trim(body.substr(p + 6, e == std::string::npos ? std::string::npos : e - p - 6));
        }
    }
    if (low.find("<asx") != std::string::npos) {
        size_t p = low.find("href=");
        if (p != std::string::npos && p + 6 < body.size()) {
            char q = body[p + 5];
            size_t e = body.find(q, p + 6);
            if ((q == '"' || q == '\'') && e != std::string::npos) return trim(body.substr(p + 6, e - p - 6));
        }
    }
    size_t pos = 0;
    while (pos < body.size()) {
        size_t nl = body.find('\n', pos);
        std::string line = trim(body.substr(pos, nl == std::string::npos ? std::string::npos : nl - pos));
        pos = nl == std::string::npos ? body.size() : nl + 1;
        if (!line.empty() && line[0] != '#') return stream_resolve_url(base, line);
    }
    return "";
}

Result play_url(const std::string& url, int depth)
{
    Session* s = S;
    if (depth > 5) { s->fatal = "Too many redirects."; return R_FATAL; }
    std::string cur = url;
    // follow redirects by hand so that every hop keeps the cancel and the metadata headers
    for (int hop = 0; hop < 8; hop++) {
        HttpRequest req;
        req.url = cur;
        req.timeout_ms = 15000;
        req.keep_alive = false;
        req.relax_on_cert_error = true;
        req.headers.push_back({"Icy-MetaData", "1"});
        req.cancel = [s] { return s->cancelled(); };

        Kind kind = K_UNKNOWN;
        IcyFilter icy;
        icy.on_title = [](const std::string& t) { set_title(t); };
        std::string redirect, text_body;
        bool accept_body = false;
        std::vector<uint8_t> sniff;
        std::vector<uint8_t> audio;
        int status = 0;
        std::string head_err;

        req.on_head = [&](const HttpResponse& r) -> bool {
            status = r.status;
            if (r.status >= 300 && r.status < 400) { redirect = r.header("location"); return false; }
            if (r.status != 200 && r.status != 206) return false;
            kind = kind_from_ctype(r.header("content-type"));
            std::string mi = r.header("icy-metaint");
            icy.metaint = mi.empty() ? 0 : atoi(mi.c_str());
            icy.to_meta = icy.metaint;
            std::string nm = to_utf8(r.header("icy-name"));
            if (!nm.empty()) { Guard g(g_mx); g_info.name = nm; }
            accept_body = true;
            return true;
        };
        auto start_decoder = [&]() -> bool {
            // sniff has the first audio bytes
            if (kind == K_UNKNOWN) kind = kind_from_bytes(sniff.data(), sniff.size());
            if (kind == K_AAC) { Kind k2 = kind_from_bytes(sniff.data(), sniff.size()); if (k2 == K_MP3) kind = K_MP3; }
            if (kind == K_MP3 && !(sniff.size() > 0)) return false;
            s->dec = make_decoder(kind, sniff.data(), sniff.size());
            s->cur = s->dec.get();
            return true;
        };
        req.on_body = [&](const uint8_t* d, size_t n) -> bool {
            if (!accept_body) return false;
            s->bytes += n;
            if (kind == K_PLAYLIST) {
                text_body.append((const char*)d, n);
                return text_body.size() < (1u << 20);
            }
            if (kind == K_UNKNOWN || (!s->dec && kind != K_BAD && kind != K_OGG)) {
                // in-band metadata must come out before sniffing
                audio.clear();
                icy.process(d, n, audio);
                sniff.insert(sniff.end(), audio.begin(), audio.end());
                if (kind == K_UNKNOWN && sniff.size() < 2048) return true;
                if (kind == K_UNKNOWN) kind = kind_from_bytes(sniff.data(), sniff.size());
                if (kind == K_PLAYLIST) { text_body.assign((const char*)sniff.data(), sniff.size()); return true; }
                if (kind == K_UNKNOWN && sniff.size() < 16384) return true;
                if (kind == K_UNKNOWN) { s->fatal = "Longwave could not tell what kind of audio this is."; return false; }
                if (kind == K_OGG) { s->fatal = "This station sends Ogg or Opus audio, which Longwave cannot play yet."; return false; }
                if (kind == K_BAD) { s->fatal = "That address is a web page, not a radio stream."; return false; }
                if (!start_decoder()) return true;
                std::vector<uint8_t> first; first.swap(sniff);
                bool ok = s->dec->feed(first.data(), first.size(), s->sink);
                s->update();
                return ok && !s->cancelled();
            }
            if (kind == K_BAD) { s->fatal = "That address is a web page, not a radio stream."; return false; }
            if (kind == K_OGG) { s->fatal = "This station sends Ogg or Opus audio, which Longwave cannot play yet."; return false; }
            audio.clear();
            icy.process(d, n, audio);
            bool ok = s->dec->feed(audio.data(), audio.size(), s->sink);
            s->update();
            return ok && !s->cancelled();
        };

        HttpResponse resp;
        std::string err;
        bool ok = http_do(req, resp, err);
        s->cur = nullptr;
        s->dec.reset();
        if (s->cancelled()) return R_CANCEL;
        logf("stream: GET %.110s -> %d%s", cur.c_str(), status, redirect.empty() ? "" : " (redirect)");
        if (!redirect.empty()) { cur = stream_resolve_url(cur, redirect); continue; }
        if (!s->fatal.empty() && (kind == K_OGG || kind == K_BAD || (kind == K_UNKNOWN && !sniff.empty()))) return R_FATAL;
        if (status && status != 200 && status != 206) {
            if (status == 404 || status == 410) { s->fatal = strf("The station's server says %d: the stream is not there (any more).", status); return R_FATAL; }
            if (status == 403 || status == 401) { s->fatal = strf("The station's server refuses this connection (%d).", status); return R_FATAL; }
            s->fatal = strf("The station's server answered %d.", status);
            return R_RETRY;
        }
        if (kind == K_PLAYLIST || (!text_body.empty())) {
            if (is_hls_text(text_body)) return play_hls(cur, text_body);
            std::string next = playlist_first_url(cur, text_body);
            if (next.empty()) { s->fatal = "The playlist for this station is empty."; return R_FATAL; }
            cur = next;
            if (depth + hop > 6) { s->fatal = "Too many playlists."; return R_FATAL; }
            continue;
        }
        if (!ok) { s->fatal = err.empty() ? "The connection failed." : err; return R_RETRY; }
        return R_ENDED;
    }
    s->fatal = "Too many redirects.";
    return R_FATAL;
}

void run_session(const Request& rq, int gen)
{
    Session sess;
    sess.gen = gen;
    sess.buffer_frames = rq.buffer_ms * 48;
    S = &sess;
    sess.sink.cancel = [&sess] { return sess.cancelled(); };
    sess.sink.tick = [&sess] { sess.update(); };
    sess.started_at = now_s();
    audio_flush();
    audio_set_playing(false);
    audio_set_static(0.5f);
    {
        Guard g(g_mx);
        g_info = StreamInfo();
        g_info.state = ST_CONNECTING;
        g_info.generation = gen;
    }
    int attempts = 0;
    for (;;) {
        sess.fatal.clear();
        sess.bytes = 0;
        sess.sink.frames_total = 0;
        sess.rate_bytes = 0;
        sess.rate_t0 = 0;
        sess.sink.in_rate = 0;
        sess.playing_since = 0;
        Result r;
        if (rq.hls) {
            std::string body, final_url, err;
            if (!fetch_text(rq.url, body, final_url, err, &sess)) r = sess.cancelled() ? R_CANCEL : (sess.fatal = err, R_RETRY);
            else r = play_hls(final_url, body);
        } else r = play_url(rq.url, 0);
        if (r == R_CANCEL || sess.cancelled()) break;
        if (r == R_FATAL) { logf("stream: %s", sess.fatal.c_str()); set_state(ST_ERROR, sess.fatal); audio_set_playing(false); audio_set_static(0.3f); break; }
        // ended or failed: a long, good listen resets the count
        if (sess.playing_since > 0 && now_s() - sess.playing_since > 30) attempts = 0;
        attempts++;
        logf("stream: %s (attempt %d)", sess.fatal.empty() ? "ended" : sess.fatal.c_str(), attempts);
        if (attempts > 6) {
            set_state(ST_ERROR, sess.fatal.empty() ? "The station stopped broadcasting." : sess.fatal);
            audio_set_playing(false);
            audio_set_static(0.3f);
            break;
        }
        if (audio_fill_frames() < 4800) { audio_set_playing(false); audio_set_static(0.35f); }
        set_state(ST_RECONNECTING);
        int wait_ms = attempts == 1 ? 600 : attempts * 1500;
        for (int w = 0; w < wait_ms && !sess.cancelled(); w += 50) { sess.update(); sleep_ms(50); }
        if (sess.cancelled()) break;
    }
    S = nullptr;
}

void* worker_main(void*)
{
    int done = 0;
    for (;;) {
        Request rq;
        int gen;
        {
            Guard g(g_mx);
            gen = g_gen;
            rq = g_req;
        }
        if (gen == done) { sleep_ms(15); continue; }
        done = gen;
        if (rq.stop) {
            audio_set_playing(false);
            audio_set_static(0);
            audio_flush();
            Guard g(g_mx);
            g_info = StreamInfo();
            g_info.generation = gen;
            continue;
        }
        run_session(rq, gen);
    }
    return nullptr;
}

} // namespace

void stream_init()
{
    if (g_started) return;
    g_started = true;
    g_mx.init();
    thread_start(worker_main, nullptr, 1u << 20, "lw_stream");
}

void stream_play(const std::string& url, bool hls, int buffer_ms)
{
    Guard g(g_mx);
    g_req.url = url;
    g_req.hls = hls;
    g_req.buffer_ms = buffer_ms;
    g_req.stop = false;
    g_info = StreamInfo();
    g_info.state = ST_CONNECTING;
    g_gen = g_gen + 1;
    g_info.generation = g_gen;
}

void stream_stop()
{
    Guard g(g_mx);
    g_req.stop = true;
    g_info = StreamInfo();
    g_gen = g_gen + 1;
    g_info.generation = g_gen;
}

StreamInfo stream_info()
{
    Guard g(g_mx);
    return g_info;
}
