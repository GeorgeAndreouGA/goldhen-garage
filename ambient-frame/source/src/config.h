#pragma once

enum { CLOCK_CORNER, CLOCK_CENTER, CLOCK_ONLY, CLOCK_HIDDEN, CLOCK_STYLE_COUNT };

enum {
    SRC_MIX, SRC_WIKIMEDIA, SRC_NASA, SRC_PICSUM, SRC_UNSPLASH, SRC_PEXELS,
    SRC_LOCAL, SRC_COUNT
};

typedef struct {
    // Settings that can be changed from the on-screen menu
    int  source;            // SRC_*
    int  interval_sec;      // time per photo
    int  clock_style;       // CLOCK_*
    int  use_24h;
    int  music;             // index into music styles (0 = off)
    int  volume;            // 0..100
    int  show_weather;
    int  show_credit;
    int  night_mode;        // dim clock-only view at night
    int  night_start, night_end;   // hours, e.g. 23 and 7
    int  offline_ps4;       // when the internet is down: 0 = saved downloads, 1 = PS4 pictures

    // Settings only in config.ini (edited over FTP)
    char unsplash_key[128];
    char unsplash_query[128];
    char pexels_key[128];
    char pexels_query[128];
    char nasa_key[64];
    int  nasa_public_domain_only;
    char mix_sources[128];  // e.g. "picsum,wikimedia,nasa,nas"
    char weather_city[96];
    char weather_lat[24], weather_lon[24];
    int  fahrenheit;
    int  keep_awake;
    int  verify_tls;
    int  utc_offset_min;    // only used if the console clock can't be read; 9999 = unset
    int  cache_max;         // photos kept on disk for offline use
} Config;

extern Config g_cfg;

void config_defaults(Config *c);
void config_load(Config *c, const char *path);
void config_save(const Config *c, const char *path);
const char *source_name(int src);
