#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#include "config.h"

Config g_cfg;

static const char *k_src_ids[SRC_COUNT] = {
    "mix", "wikimedia", "nasa", "picsum", "unsplash", "pexels", "local"
};
static const char *k_src_names[SRC_COUNT] = {
    "Best of", "Wikimedia", "NASA", "Picsum", "Unsplash", "Pexels", "This PS4"
};
static const char *k_clock_ids[CLOCK_STYLE_COUNT] = { "corner", "center", "clock_only", "hidden" };

const char *source_name(int src) { return (src >= 0 && src < SRC_COUNT) ? k_src_names[src] : "?"; }

void config_defaults(Config *c) {
    memset(c, 0, sizeof *c);
    c->source = SRC_MIX;
    c->interval_sec = 60;
    c->clock_style = CLOCK_CORNER;
    c->use_24h = 1;
    c->music = 0;
    c->volume = 60;
    c->show_weather = 1;
    c->show_credit = 1;
    c->night_mode = 1;
    c->night_start = 23;
    c->night_end = 7;
    strcpy(c->unsplash_query, "nature,landscape");
    strcpy(c->pexels_query, "nature landscape");
    strcpy(c->nasa_key, "DEMO_KEY");
    c->nasa_public_domain_only = 1;
    strcpy(c->mix_sources, "wikimedia,wikimedia,nasa,picsum,unsplash");
    c->keep_awake = 1;
    c->verify_tls = 0;
    c->utc_offset_min = 9999;
    c->cache_max = 300;
}

static int find_id(const char *v, const char **ids, int n) {
    for (int i = 0; i < n; i++) if (!strcmp(v, ids[i])) return i;
    return -1;
}

static void trim(char *s) {
    char *e = s + strlen(s);
    while (e > s && isspace((unsigned char)e[-1])) *--e = 0;
    char *b = s;
    while (*b && isspace((unsigned char)*b)) b++;
    if (b != s) memmove(s, b, strlen(b) + 1);
}

#define STR(k, field) else if (!strcmp(key, k)) { snprintf(c->field, sizeof c->field, "%s", val); }
#define INT(k, field) else if (!strcmp(key, k)) { c->field = atoi(val); }

void config_load(Config *c, const char *path) {
    FILE *f = fopen(path, "r");
    if (!f) return;
    char line[1024];
    while (fgets(line, sizeof line, f)) {
        char *hash = strchr(line, '#');
        if (hash && (hash == line || isspace((unsigned char)hash[-1]))) *hash = 0;
        char *eq = strchr(line, '=');
        if (!eq) continue;
        *eq = 0;
        char *key = line, *val = eq + 1;
        trim(key); trim(val);
        if (!strcmp(key, "source")) { int i = find_id(val, k_src_ids, SRC_COUNT); if (i >= 0) c->source = i; }
        else if (!strcmp(key, "clock_style")) { int i = find_id(val, k_clock_ids, CLOCK_STYLE_COUNT); if (i >= 0) c->clock_style = i; }
        INT("interval_sec", interval_sec)
        INT("use_24h", use_24h)
        INT("music", music)
        INT("volume", volume)
        INT("show_weather", show_weather)
        INT("show_credit", show_credit)
        INT("night_mode", night_mode)
        INT("night_start", night_start)
        INT("night_end", night_end)
        STR("unsplash_key", unsplash_key)
        STR("unsplash_query", unsplash_query)
        STR("pexels_key", pexels_key)
        STR("pexels_query", pexels_query)
        STR("nasa_key", nasa_key)
        INT("nasa_public_domain_only", nasa_public_domain_only)
        INT("offline_ps4", offline_ps4)
        STR("mix_sources", mix_sources)
        STR("weather_city", weather_city)
        STR("weather_lat", weather_lat)
        STR("weather_lon", weather_lon)
        INT("fahrenheit", fahrenheit)
        INT("keep_awake", keep_awake)
        INT("verify_tls", verify_tls)
        INT("utc_offset_min", utc_offset_min)
        INT("cache_max", cache_max)
    }
    fclose(f);
    if (c->interval_sec < 5) c->interval_sec = 5;
    if (c->volume < 0) c->volume = 0;
    if (c->volume > 100) c->volume = 100;
    if (c->cache_max < 10) c->cache_max = 10;
}

void config_save(const Config *c, const char *path) {
    FILE *f = fopen(path, "w");
    if (!f) return;
    fprintf(f,
        "# Ambient Frame settings. Edit over FTP, then restart the app.\n"
        "# Lines starting with # are comments. Most settings can also be changed\n"
        "# in the app with the OPTIONS button.\n\n"
        "# Photo source: mix, wikimedia, nasa, picsum, unsplash, pexels, local\n"
        "# (local = My PS4 pictures: screenshots, /data/photoframe/photos, USB:/photos)\n"
        "source = %s\n"
        "# Sources used by mix. A name listed twice comes up twice as often.\n"
        "# Unsplash/Pexels are skipped until you add a key below.\n"
        "mix_sources = %s\n"
        "# Seconds each photo stays on screen\n"
        "interval_sec = %d\n"
        "# When the internet is down show: 0 = photos downloaded earlier, 1 = My PS4 pictures\n"
        "offline_ps4 = %d\n\n"
        "# Clock: corner, center, clock_only, hidden\n"
        "clock_style = %s\n"
        "use_24h = %d\n"
        "show_weather = %d\n"
        "show_credit = %d\n"
        "# Night mode shows a dim clock between these hours (0-23)\n"
        "night_mode = %d\n"
        "night_start = %d\n"
        "night_end = %d\n\n"
        "# Music: 0 = off, 1.. = built-in ambient styles, last = files in music folder\n"
        "music = %d\n"
        "volume = %d\n\n"
        "# Weather (Open-Meteo, no key needed). Set a city name, or lat/lon.\n"
        "weather_city = %s\n"
        "weather_lat = %s\n"
        "weather_lon = %s\n"
        "fahrenheit = %d\n\n"
        "# Optional API keys (free developer keys from unsplash.com/developers and pexels.com/api)\n"
        "unsplash_key = %s\n"
        "unsplash_query = %s\n"
        "pexels_key = %s\n"
        "pexels_query = %s\n"
        "# NASA: DEMO_KEY works for a few dozen requests per day; a free key from api.nasa.gov is better\n"
        "nasa_key = %s\n"
        "# 1 = skip APOD images that carry a third-party copyright\n"
        "nasa_public_domain_only = %d\n\n"
        "# Advanced\n"
        "keep_awake = %d\n"
        "verify_tls = %d\n"
        "utc_offset_min = %d\n"
        "cache_max = %d\n",
        k_src_ids[c->source], c->mix_sources, c->interval_sec, c->offline_ps4,
        k_clock_ids[c->clock_style], c->use_24h, c->show_weather, c->show_credit,
        c->night_mode, c->night_start, c->night_end, c->music, c->volume,
        c->weather_city, c->weather_lat, c->weather_lon, c->fahrenheit,
        c->unsplash_key, c->unsplash_query, c->pexels_key, c->pexels_query,
        c->nasa_key, c->nasa_public_domain_only,
        c->keep_awake, c->verify_tls, c->utc_offset_min, c->cache_max);
    fclose(f);
}
