#include "player/game_music.hpp"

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
        if (!track->localUrl.empty() || track->id.empty() || session.gameToken.empty()) {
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

}  // namespace playfin::player
