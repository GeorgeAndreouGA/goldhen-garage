// Longwave - stations and the Radio Browser directory (https://www.radio-browser.info, a free community list).
#pragma once

#include "common.h"

struct Station {
    std::string uuid;        // Radio Browser id
    std::string name;
    std::string url;         // the address to play (url_resolved)
    std::string country;
    std::string cc;          // ISO country code
    std::string codec;       // MP3, AAC, AAC+, OGG ...
    std::string tags;        // comma separated
    std::string language;
    int bitrate = 0;
    int votes = 0;
    int hls = 0;
    int trend = 0;
    bool valid() const { return !url.empty(); }
    bool same(const Station& o) const { return !uuid.empty() ? uuid == o.uuid : url == o.url; }
};

// False for streams Longwave cannot play (Ogg/Opus, FLAC, video).
bool station_playable(const Station& s);
// "PARIS  MP3 128" style tag line for the dial.
std::string station_detail(const Station& s);
std::string country_name_title(const std::string& country);

struct NamedCount {
    std::string name;     // shown
    std::string code;     // country code, or the tag itself
    int count = 0;
};

enum QueryKind { Q_VOTES, Q_TREND, Q_CLICKS, Q_COUNTRY, Q_TAG, Q_SEARCH, Q_RANDOM };
struct Query {
    QueryKind kind = Q_VOTES;
    std::string arg;      // country code, tag or search text
    int offset = 0;
    int limit = 200;
};

// Both calls block (run them from a worker thread). They fail with a readable `err`.
bool rb_stations(const Query& q, std::vector<Station>& out, bool& more, std::string& err);
bool rb_countries(std::vector<NamedCount>& out, std::string& err);
bool rb_tags(std::vector<NamedCount>& out, std::string& err);
// Counts a listener for the station (the directory asks apps to do this), from a thread of its own.
void rb_click_async(const std::string& uuid);
// Parses stations out of a Radio Browser JSON array (also used by the tests).
bool rb_parse_stations(const std::string& json, std::vector<Station>& out);
