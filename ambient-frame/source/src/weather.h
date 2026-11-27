#pragma once
typedef struct { int valid; int code; float temp, hi, lo; int has_range; } WeatherInfo;
void weather_start(void);
int  weather_get(WeatherInfo *w);         // 1 when there is a reading to show
const char *weather_label(int wmo_code);  // "Partly cloudy"
