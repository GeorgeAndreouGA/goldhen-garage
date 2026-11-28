#pragma once

#include <cstdint>
#include <string>

#include "jellyfin/client.hpp"
#include "player/queue.hpp"

namespace playfin::player {

// The music queue handed to the Emberly in-game music plugin (ps4/emberly_bgm), which plays it on inside games.
// A plain text file in the data folder; the plugin's own parser is ps4/emberly_bgm/source/bgm_core.c.
inline constexpr const char* kGameMusicFile = "game-music.txt";
inline constexpr std::size_t kGameMusicMaxTracks = 500;  // the plugin's limit

// The stream the plugin plays: the server turns the track into 48 kHz stereo MP3 (one decoder on the console).
std::string gameMusicStreamUrl(const jellyfin::Session& session, const std::string& itemId);

struct GameMusicSnapshot {
    std::uint64_t stamp = 0;  // a new one each time: the plugin's saved place belongs to the snapshot it read
    bool playing = false;
    int volume = 100;
    double positionSeconds = 0;  // into the current track
};

// The file's text: the tracks in play order from the current one (all of them, wrapped, when the queue repeats).
// USB files are left out (the plugin plays from the server). An empty queue: no tracks, nothing plays.
std::string gameMusicText(const jellyfin::Session& session, const Queue& queue, const GameMusicSnapshot& snapshot);

}  // namespace playfin::player
