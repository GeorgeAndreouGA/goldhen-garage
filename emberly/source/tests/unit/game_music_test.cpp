#include <doctest/doctest.h>

#include <string>
#include <vector>

#include "player/game_music.hpp"
#include "player/queue.hpp"

extern "C" {
#include "../ps4/emberly_bgm/source/bgm_core.h"
}

using namespace playfin;
using player::Queue;
using player::Repeat;

namespace {

jellyfin::Session embySession() {
    jellyfin::Session session;
    session.baseUrl = "https://media.example.com:8443/emby";
    session.token = "main";
    session.gameToken = "tok en";
    session.deviceId = "dev1";
    session.emby = true;
    return session;
}

std::vector<jellyfin::Item> tracks(int count) {
    std::vector<jellyfin::Item> out;
    for (int i = 0; i < count; ++i) {
        jellyfin::Item item;
        item.id = "id" + std::to_string(i);
        item.name = "Song\t" + std::to_string(i);
        item.artists = {"Artist A", "B"};
        item.runTimeTicks = (180 + i) * 10000000LL;
        out.push_back(item);
    }
    return out;
}

// what the plugin reads out of the text
bgm_queue parse(const std::string& text) {
    bgm_queue queue;
    REQUIRE(bgm_parse_queue(text.data(), text.size(), &queue) == 0);
    return queue;
}

}  // namespace

TEST_CASE("the game music stream asks the server for 48 kHz stereo MP3 with the token in the address") {
    const std::string url = player::gameMusicStreamUrl(embySession(), "abc");
    CHECK(url.rfind("https://media.example.com:8443/emby/Audio/abc/stream.mp3?", 0) == 0);
    CHECK(url.find("AudioCodec=mp3") != std::string::npos);
    CHECK(url.find("AudioSampleRate=48000") != std::string::npos);
    CHECK(url.find("AudioChannels=2") != std::string::npos);
    CHECK(url.find("api_key=tok%20en") != std::string::npos);
    jellyfin::Session jelly = embySession();
    jelly.emby = false;
    const std::string jellyUrl = player::gameMusicStreamUrl(jelly, "abc");
    CHECK(jellyUrl.find("ApiKey=tok%20en") != std::string::npos);
    CHECK(jellyUrl.find("api_key") == std::string::npos);
    CHECK(url.find("main") == std::string::npos);  // Emberly's own token never goes to the plugin
}

TEST_CASE("without a game music sign-in nothing is handed over, and the plugin can say why") {
    jellyfin::Session session = embySession();
    session.gameToken.clear();
    Queue queue(1);
    queue.set(tracks(2), 0, false);
    player::GameMusicSnapshot snapshot;
    snapshot.playing = true;
    const std::string text = player::gameMusicText(session, queue, snapshot);
    CHECK(text.find("main") == std::string::npos);
    bgm_queue read = parse(text);
    CHECK(read.count == 0);
    CHECK(read.playing == 0);
    CHECK(read.needs_signin == 1);
    bgm_free_queue(&read);
}

TEST_CASE("the plugin's certificates: the server's own first, then the authorities, named by server") {
    const std::string pemA = "-----BEGIN CERTIFICATE-----\nTWFu\n-----END CERTIFICATE-----";
    const std::string pemB = "-----BEGIN CERTIFICATE-----\nAAEC\n-----END CERTIFICATE-----\n";
    const std::string text = player::gameMusicCaText("https://h:8443/emby", {pemA, pemB}, pemB);
    CHECK(text.rfind(player::gameMusicCaHeader("https://h:8443/emby"), 0) == 0);
    CHECK(text.rfind(player::gameMusicCaHeader("https://other"), 0) != 0);
    const char* starts[8];
    std::size_t lengths[8];
    CHECK(bgm_split_pem(text.data(), text.size(), starts, lengths, 8) == 3);
    std::uint8_t der[8];
    CHECK(bgm_pem_to_der(starts[0], lengths[0], der, sizeof(der)) == 3);
}

TEST_CASE("the plugin reads the queue Emberly hands over, from the current track on") {
    Queue queue(1);
    queue.set(tracks(5), 2, false);
    player::GameMusicSnapshot snapshot;
    snapshot.stamp = 1732700000123ULL;
    snapshot.playing = true;
    snapshot.volume = 65;
    snapshot.positionSeconds = 42.5;
    bgm_queue read = parse(player::gameMusicText(embySession(), queue, snapshot));
    CHECK(read.stamp == 1732700000123ULL);
    CHECK(read.playing == 1);
    CHECK(read.volume == 65);
    CHECK(read.repeat == BGM_REPEAT_OFF);
    CHECK(read.position_ms == 42500);
    REQUIRE(read.count == 3);  // tracks 2, 3, 4
    CHECK(std::string(read.tracks[0].title) == "Song 2");  // the tab is gone
    CHECK(std::string(read.tracks[0].artist) == "Artist A, B");
    CHECK(read.tracks[0].duration_ms == 182000);
    CHECK(std::string(read.tracks[2].url).find("/Audio/id4/stream.mp3?") != std::string::npos);
    bgm_free_queue(&read);
}

TEST_CASE("a repeating queue hands over every track, wrapped from the current one") {
    Queue queue(1);
    queue.set(tracks(4), 2, false);
    queue.setRepeat(Repeat::All);
    bgm_queue read = parse(player::gameMusicText(embySession(), queue, {}));
    CHECK(read.repeat == BGM_REPEAT_ALL);
    REQUIRE(read.count == 4);
    CHECK(std::string(read.tracks[0].url).find("/id2/") != std::string::npos);
    CHECK(std::string(read.tracks[3].url).find("/id1/") != std::string::npos);
    CHECK(read.playing == 0);
    bgm_free_queue(&read);
}

TEST_CASE("USB tracks are left out and an empty queue plays nothing") {
    std::vector<jellyfin::Item> items = tracks(3);
    items[0].localUrl = "/mnt/usb0/a.mp3";
    Queue queue(1);
    queue.set(items, 0, false);
    player::GameMusicSnapshot snapshot;
    snapshot.playing = true;
    snapshot.positionSeconds = 30;
    bgm_queue read = parse(player::gameMusicText(embySession(), queue, snapshot));
    CHECK(read.count == 2);
    CHECK(read.position_ms == 0);  // the position was the USB track's
    bgm_free_queue(&read);

    bgm_queue none = parse(player::gameMusicText(embySession(), Queue{}, snapshot));
    CHECK(none.count == 0);
    CHECK(none.playing == 0);
    bgm_free_queue(&none);
}

TEST_CASE("a queue's play order from the current track") {
    Queue queue(1);
    queue.set(tracks(4), 1, false);
    const auto rest = queue.fromCurrent(false, 10);
    REQUIRE(rest.size() == 3);
    CHECK(rest[0]->id == "id1");
    CHECK(rest[2]->id == "id3");
    const auto all = queue.fromCurrent(true, 10);
    REQUIRE(all.size() == 4);
    CHECK(all[3]->id == "id0");
    CHECK(queue.fromCurrent(true, 2).size() == 2);
    CHECK(Queue{}.fromCurrent(true, 5).empty());
}

TEST_CASE("game music: each track is told its media source (Emby converts only a named one)") {
    Queue queue(1);
    auto list = tracks(3);
    list.push_back(list[0]);  // the same song twice
    queue.set(list, 0, false);
    player::GameMusicSnapshot snapshot;
    snapshot.playing = true;
    const std::string text = player::gameMusicText(embySession(), queue, snapshot);
    const auto ids = player::gameMusicTrackIds(text);
    CHECK(ids == std::vector<std::string>{"id0", "id1", "id2"});
    const std::string out = player::gameMusicWithSources(text, {{"id0", "mediasource_7"}, {"id2", "a b"}});
    CHECK(out.find("/Audio/id0/stream.mp3?MediaSourceId=mediasource_7&AudioCodec=mp3") != std::string::npos);
    CHECK(out.find("/Audio/id2/stream.mp3?MediaSourceId=a%20b&") != std::string::npos);
    CHECK(out.find("/Audio/id1/stream.mp3?AudioCodec=mp3") != std::string::npos);  // unknown: as it was
    CHECK(player::gameMusicWithSources(out, {{"id0", "other"}}) == out);          // never twice
    // the plugin still reads it, with the same tracks
    bgm_queue parsed = parse(out);
    CHECK(parsed.count == 4);
    CHECK(std::string(parsed.tracks[0].url).find("MediaSourceId=mediasource_7") != std::string::npos);
    bgm_free_queue(&parsed);
}

TEST_CASE("game music: Emberly reads where the plugin was, and finds its track in the queue") {
    const auto place = player::parseGameMusicState("stamp 1795981209409\nindex 2\nposition_ms 61500\nplaying 0\nvolume 70\n");
    REQUIRE(place.has_value());
    CHECK(place->stamp == 1795981209409ULL);
    CHECK(place->index == 2);
    CHECK(place->positionMs == 61500);
    CHECK_FALSE(place->playing);
    CHECK(place->volume == 70);
    CHECK_FALSE(player::parseGameMusicState("index 1\n").has_value());  // no queue: nothing to follow
    // a USB file in the queue is not handed over: the plugin's track 1 is the queue's third
    Queue queue(1);
    auto list = tracks(4);
    list[1].localUrl = "usb0/song.mp3";
    queue.set(list, 0, false);
    const auto offsets = player::gameMusicOffsets(embySession(), queue);
    CHECK(offsets == std::vector<int>{0, 2, 3});
    // and a repeating queue goes round: from the last track, the plugin's next one is the first
    queue.setRepeat(Repeat::All);
    queue.jump(3);
    CHECK(queue.current()->id == "id3");
    queue.jumpAround(1);
    CHECK(queue.current()->id == "id0");
}
