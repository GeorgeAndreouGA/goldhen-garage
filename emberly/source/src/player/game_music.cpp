#include "player/game_music.hpp"

#include <algorithm>
#include <cstdlib>

#include "net/url.hpp"

namespace playfin::player {

namespace {

// a field of a tab separated line: no tabs or line breaks inside
std::string field(const std::string& text) {
    std::string out;
    out.reserve(text.size());
    for (const char c : text) {
        out.push_back(c == '\t' || c == '\n' || c == '\r' ? ' ' : c);
    }
    return out;
}

std::string artistOf(const jellyfin::Item& item) {
    std::string out;
    for (const std::string& artist : item.artists) {
        if (!artist.empty()) {
            out += (out.empty() ? "" : ", ") + artist;
        }
    }
    return out.empty() ? item.albumArtist : out;
}

}  // namespace

std::string gameMusicStreamUrl(const jellyfin::Session& session, const std::string& itemId) {
    net::Query query;
    query.add("AudioCodec", "mp3");
    query.add("AudioBitRate", 192000);
    query.add("AudioSampleRate", 48000);
    query.add("AudioChannels", 2);
    query.add("static", "false");
    query.add("DeviceId", session.deviceId + "-game");
    // the plugin sends no headers: the token goes in the address (Emby's api_key, Jellyfin's ApiKey)
    query.add(session.emby ? "api_key" : "ApiKey", session.gameToken);
    return session.baseUrl + "/Audio/" + itemId + "/stream.mp3" + query.str();
}

std::string gameMusicCaHeader(const std::string& baseUrl) { return "# emberly game music: " + baseUrl + "\n"; }

std::string gameMusicCaText(const std::string& baseUrl, const std::vector<std::string>& serverChain,
                            const std::string& authorities) {
    std::string text = gameMusicCaHeader(baseUrl);
    for (const std::string& pem : serverChain) {
        text += pem;
        if (!pem.empty() && pem.back() != '\n') {
            text += '\n';
        }
    }
    return text + authorities;
}

namespace {

// USB files stay out (the plugin plays from the server), and everything without the plugin's sign-in
bool handedOver(const jellyfin::Session& session, const jellyfin::Item& track) {
    return track.localUrl.empty() && !track.id.empty() && !session.gameToken.empty();
}

}  // namespace

std::vector<int> gameMusicOffsets(const jellyfin::Session& session, const Queue& queue) {
    std::vector<int> offsets;
    const std::vector<const jellyfin::Item*> tracks =
        queue.fromCurrent(queue.repeat() != Repeat::Off, kGameMusicMaxTracks);
    for (std::size_t i = 0; i < tracks.size(); ++i) {
        if (handedOver(session, *tracks[i])) {
            offsets.push_back(static_cast<int>(i));
        }
    }
    return offsets;
}

std::optional<GameMusicPlace> parseGameMusicState(const std::string& text) {
    GameMusicPlace place;
    bool stamp = false;
    std::size_t at = 0;
    while (at < text.size()) {
        std::size_t end = text.find('\n', at);
        if (end == std::string::npos) {
            end = text.size();
        }
        const std::string line = text.substr(at, end - at);
        const std::size_t space = line.find(' ');
        if (space != std::string::npos) {
            const std::string key = line.substr(0, space);
            const char* value = line.c_str() + space + 1;
            char* rest = nullptr;
            const long long number = std::strtoll(value, &rest, 10);
            if (rest != value) {
                if (key == "stamp") {
                    place.stamp = std::strtoull(value, nullptr, 10);
                    stamp = place.stamp != 0;
                } else if (key == "index") {
                    place.index = static_cast<int>(number);
                } else if (key == "position_ms") {
                    place.positionMs = number < 0 ? 0 : number;
                } else if (key == "playing") {
                    place.playing = number != 0;
                } else if (key == "volume") {
                    place.volume = number < 0 ? 0 : number > 100 ? 100 : static_cast<int>(number);
                }
            }
        }
        at = end + 1;
    }
    if (!stamp || place.index < 0) {
        return std::nullopt;
    }
    return place;
}

std::string gameMusicText(const jellyfin::Session& session, const Queue& queue, const GameMusicSnapshot& snapshot) {
    std::string text = "emberly-game-music 1\n";
    text += "stamp " + std::to_string(snapshot.stamp) + "\n";
    const int volume = snapshot.volume < 0 ? 0 : snapshot.volume > 100 ? 100 : snapshot.volume;
    text += "volume " + std::to_string(volume) + "\n";
    const Repeat repeat = queue.repeat();
    text += std::string("repeat ") + (repeat == Repeat::All ? "all" : repeat == Repeat::One ? "one" : "off") + "\n";
    const std::vector<const jellyfin::Item*> tracks = queue.fromCurrent(repeat != Repeat::Off, kGameMusicMaxTracks);
    const bool currentPlays = !tracks.empty() && tracks.front()->localUrl.empty();
    const long long position = currentPlays && snapshot.positionSeconds > 0
                                   ? static_cast<long long>(snapshot.positionSeconds * 1000)
                                   : 0;
    text += "position_ms " + std::to_string(position) + "\n";
    std::string lines;
    int written = 0;
    for (const jellyfin::Item* track : tracks) {
        if (!handedOver(session, *track)) {
            continue;
        }
        lines += "track " + std::to_string(track->runTimeTicks / 10000) + "\t" + field(track->name) + "\t" +
                 field(artistOf(*track)) + "\t" + gameMusicStreamUrl(session, track->id) + "\n";
        ++written;
    }
    text += std::string("playing ") + (snapshot.playing && written > 0 ? "1" : "0") + "\n";
    if (session.gameToken.empty() && !tracks.empty()) {
        text += "needs_signin 1\n";  // signed in before game music had its own sign-in
    }
    return text + lines;
}

namespace {

constexpr const char* kAudioPath = "/Audio/";
constexpr const char* kStreamPath = "/stream.mp3?";

// where a track line's item id starts and how long it is: npos when the line holds no stream address
std::pair<std::size_t, std::size_t> trackIdIn(const std::string& line) {
    if (line.rfind("track ", 0) != 0) {
        return {std::string::npos, 0};
    }
    const std::size_t audio = line.rfind(kAudioPath);
    if (audio == std::string::npos) {
        return {std::string::npos, 0};
    }
    const std::size_t start = audio + std::char_traits<char>::length(kAudioPath);
    const std::size_t stream = line.find(kStreamPath, start);
    if (stream == std::string::npos || stream == start || line.find('/', start) != stream) {
        return {std::string::npos, 0};
    }
    return {start, stream - start};
}

}  // namespace

std::vector<std::string> gameMusicTrackIds(const std::string& text) {
    std::vector<std::string> ids;
    std::size_t at = 0;
    while (at < text.size()) {
        std::size_t end = text.find('\n', at);
        if (end == std::string::npos) {
            end = text.size();
        }
        const std::string line = text.substr(at, end - at);
        const auto [start, length] = trackIdIn(line);
        if (start != std::string::npos) {
            std::string id = line.substr(start, length);
            if (std::find(ids.begin(), ids.end(), id) == ids.end()) {
                ids.push_back(std::move(id));
            }
        }
        at = end + 1;
    }
    return ids;
}

std::string gameMusicWithSources(const std::string& text, const std::map<std::string, std::string>& sources) {
    std::string out;
    out.reserve(text.size() + sources.size() * 48);
    std::size_t at = 0;
    while (at < text.size()) {
        std::size_t end = text.find('\n', at);
        const bool last = end == std::string::npos;
        if (last) {
            end = text.size();
        }
        std::string line = text.substr(at, end - at);
        const auto [start, length] = trackIdIn(line);
        if (start != std::string::npos && line.find("MediaSourceId=") == std::string::npos) {
            const auto found = sources.find(line.substr(start, length));
            if (found != sources.end() && !found->second.empty()) {
                const std::size_t query = start + length + std::char_traits<char>::length(kStreamPath);
                line.insert(query, "MediaSourceId=" + net::urlEncode(found->second) + "&");
            }
        }
        out += line;
        if (!last) {
            out += '\n';
        }
        at = end + 1;
    }
    return out;
}

}  // namespace playfin::player
