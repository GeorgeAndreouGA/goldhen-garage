// Current weather from Open-Meteo (free, no key; data CC BY 4.0, open-meteo.com).
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <pthread.h>
#include "weather.h"
#include "platform.h"
#include "config.h"
#include "util.h"
#include "../third_party/cJSON.h"

static pthread_mutex_t g_mx = PTHREAD_MUTEX_INITIALIZER;
static WeatherInfo g_w;

const char *weather_label(int c) {
    if (c == 0) return "Clear";
    if (c <= 2) return "Partly cloudy";
    if (c == 3) return "Cloudy";
    if (c == 45 || c == 48) return "Fog";
    if (c >= 51 && c <= 57) return "Drizzle";
    if (c >= 61 && c <= 67) return "Rain";
    if (c >= 71 && c <= 77) return "Snow";
    if (c >= 80 && c <= 82) return "Showers";
    if (c == 85 || c == 86) return "Snow showers";
    if (c >= 95) return "Thunderstorm";
    return "";
}

static cJSON *get(const char *url) {
    static const char *hdr[] = { "User-Agent: AmbientFrame/1.0 (PS4 homebrew)", NULL };
    uint8_t *b; size_t n;
    int st = plat_http_get(url, hdr, &b, &n, 256 * 1024);
    if (st != 200) { if (st > 0) free(b); return NULL; }
    cJSON *j = cJSON_ParseWithLength((const char *)b, n);
    free(b);
    return j;
}

static void *worker(void *arg) {
    (void)arg;
    char lat[32], lon[32];
    snprintf(lat, sizeof lat, "%s", g_cfg.weather_lat);
    snprintf(lon, sizeof lon, "%s", g_cfg.weather_lon);
    for (;;) {
        if (!g_cfg.show_weather) { plat_sleep_ms(5000); continue; }
        if ((!lat[0] || !lon[0]) && g_cfg.weather_city[0]) {
            char enc[200], url[400];
            url_encode(g_cfg.weather_city, enc, sizeof enc);
            snprintf(url, sizeof url, "https://geocoding-api.open-meteo.com/v1/search?count=1&format=json&name=%s", enc);
            cJSON *j = get(url);
            cJSON *r = j ? cJSON_GetArrayItem(cJSON_GetObjectItem(j, "results"), 0) : NULL;
            cJSON *la = cJSON_GetObjectItem(r, "latitude"), *lo = cJSON_GetObjectItem(r, "longitude");
            if (cJSON_IsNumber(la) && cJSON_IsNumber(lo)) {
                snprintf(lat, sizeof lat, "%.4f", la->valuedouble);
                snprintf(lon, sizeof lon, "%.4f", lo->valuedouble);
            }
            cJSON_Delete(j);
        }
        if (!lat[0] || !lon[0]) { plat_sleep_ms(60000); continue; }
        char url[400];
        snprintf(url, sizeof url, "https://api.open-meteo.com/v1/forecast?latitude=%s&longitude=%s"
                 "&current=temperature_2m,weather_code&daily=temperature_2m_max,temperature_2m_min"
                 "&forecast_days=1&timezone=auto%s", lat, lon, g_cfg.fahrenheit ? "&temperature_unit=fahrenheit" : "");
        cJSON *j = get(url);
        cJSON *cur = j ? cJSON_GetObjectItem(j, "current") : NULL;
        cJSON *t = cJSON_GetObjectItem(cur, "temperature_2m"), *c = cJSON_GetObjectItem(cur, "weather_code");
        cJSON *daily = j ? cJSON_GetObjectItem(j, "daily") : NULL;
        cJSON *hi = cJSON_GetArrayItem(cJSON_GetObjectItem(daily, "temperature_2m_max"), 0);
        cJSON *lo = cJSON_GetArrayItem(cJSON_GetObjectItem(daily, "temperature_2m_min"), 0);
        int ok = 0;
        if (cJSON_IsNumber(t)) {
            pthread_mutex_lock(&g_mx);
            g_w.valid = 1;
            g_w.temp = (float)t->valuedouble;
            g_w.code = cJSON_IsNumber(c) ? c->valueint : -1;
            g_w.has_range = cJSON_IsNumber(hi) && cJSON_IsNumber(lo);
            if (g_w.has_range) { g_w.hi = (float)hi->valuedouble; g_w.lo = (float)lo->valuedouble; }
            pthread_mutex_unlock(&g_mx);
            ok = 1;
        }
        cJSON_Delete(j);
        plat_sleep_ms(ok ? 20 * 60 * 1000 : 2 * 60 * 1000);
    }
    return NULL;
}

void weather_start(void) {
#ifdef PF_DESKTOP
    if (getenv("PF_FAKE_WEATHER")) {   // test screenshots without network
        g_w.valid = 1; g_w.code = atoi(getenv("PF_FAKE_WEATHER")); g_w.temp = 14; g_w.hi = 17; g_w.lo = 9; g_w.has_range = 1;
        return;
    }
#endif
    pthread_t t;
    pthread_attr_t a;
    pthread_attr_init(&a);
    pthread_attr_setstacksize(&a, 256 * 1024);
    pthread_create(&t, &a, worker, NULL);
}

int weather_get(WeatherInfo *w) {
    pthread_mutex_lock(&g_mx);
    *w = g_w;
    pthread_mutex_unlock(&g_mx);
    if (!g_cfg.show_weather) w->valid = 0;
    return w->valid;
}
