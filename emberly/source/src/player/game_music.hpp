#pragma once

#include <cstdint>
#include <map>
#include <string>
#include <vector>

#include "jellyfin/client.hpp"
#include "player/queue.hpp"

namespace playfin::player {

// The music queue handed to the Emberly in-game music plugin (ps4/emberly_bgm), which plays it on inside games.
// A plain text file in the data folder; the plugin's own parser is ps4/emberly_bgm/source/bgm_core.c.
inline constexpr const char* kGameMusicFile = "game-music.txt";
inline constexpr std::size_t kGameMusicMaxTracks = 500;  // the plugin's limit

// The stream the plugin plays: the server turns the track into 48 kHz stereo MP3 (one decoder on the console). It
// carries the plugin's own token (session.gameToken), never Emberly's.
std::string gameMusicStreamUrl(const jellyfin::Session& session, const std::string& itemId);

struct GameMusicSnapshot {
    std::uint64_t stamp = 0;  // a new one each time: the plugin's saved place belongs to the snapshot it read
    bool playing = false;
    int volume = 100;
    double positionSeconds = 0;  // into the current track
};

// The certificates the plugin trusts (game-music-ca.pem): the server's own (read over a checked connection), then
// the authorities Emberly trusts. The first line names the server, so Emberly writes it again for another one.
inline constexpr const char* kGameMusicCaFile = "game-music-ca.pem";
std::string gameMusicCaHeader(const std::string& baseUrl);
std::string gameMusicCaText(const std::string& baseUrl, const std::vector<std::string>& serverChain,
                            const std::string& authorities);

// The file's text: the tracks in play order from the current one (all of them, wrapped, when the queue repeats).
// USB files are left out (the plugin plays from the server). An empty queue: no tracks, nothing plays.
std::string gameMusicText(const jellyfin::Session& session, const Queue& queue, const GameMusicSnapshot& snapshot);

// The item ids of the file's tracks, in order, each once.
std::vector<std::string> gameMusicTrackIds(const std::string& text);

// The file's text with each track's MediaSourceId (by item id) in its address: Emby converts a track only when
// told which of its files (1.05's log: "Value cannot be null (Parameter 'mediaSource')").
std::string gameMusicWithSources(const std::string& text, const std::map<std::string, std::string>& sources);

}  // namespace playfin::player
