// Longwave - what the set remembers between evenings: volume, presets, the last station, recent stations, a few switches.
#pragma once

#include "radio.h"

struct Store {
    float volume = 0.6f;
    bool tuning_noise = true;       // static between stations
    int buffer_idx = 1;             // index into buffer_ms()
    int blank_idx = 2;              // screen goes dark after blank_minutes()
    bool has_last = false;
    Station last;
    std::vector<Station> favs;      // the first 8 sit on the keys
    std::vector<Station> recent;
};

int store_buffer_ms(int idx);
const char* store_buffer_name(int idx);
int store_buffer_count();
int store_blank_minutes(int idx);     // 0 = never
const char* store_blank_name(int idx);
int store_blank_count();

void store_load(Store& s);
void store_save(const Store& s);

// Favourites and recents
int store_find(const std::vector<Station>& v, const Station& st);   // index or -1
bool store_toggle_fav(Store& s, const Station& st);                 // returns true if it is now a favourite
int store_max_favs();
void store_note_played(Store& s, const Station& st);
