// The Emby side of the client: server detection, the /Users/{id}/… paths, the X-Emby-* headers and stream URLs
// that carry the token. A small in-process Emby 4.8 that answers only Emby's paths (Jellyfin's are 404 here).

#include <doctest/doctest.h>

#include <algorithm>
#include <mutex>
#include <string>
#include <vector>

#include "jellyfin/client.hpp"
#include "jellyfin/models.hpp"
#include "player/session.hpp"
#include "support/fake_server.hpp"
#include "support/files.hpp"

using namespace playfin;
using core::ErrorKind;
using jellyfin::Client;
using jellyfin::Session;

namespace {

constexpr const char* kItems = R"({"Items":[{"Id":"m-1","Name":"Movie","Type":"Movie","UserData":{"IsFavorite":true}}],
"TotalRecordCount":1,"StartIndex":0})";

class FakeEmby {
public:
    // `prefix`: the subpath a reverse proxy serves it under ("/emby"), empty at the root
    explicit FakeEmby(std::string version = "4.8.10.0", std::string prefix = {})
        : version_(std::move(version)), prefix_(std::move(prefix)) {
        const std::string& at = prefix_;
        auto& http = server_.http();
        http.set_logger([this](const httplib::Request& req, const httplib::Response&) {
            std::lock_guard<std::mutex> lock(mutex_);
            Seen seen;
            seen.method = req.method;
            seen.path = req.path.substr(std::min(req.path.size(), prefix_.size()));
            seen.embyToken = req.get_header_value("X-Emby-Token");
            seen.embyAuthorization = req.get_header_value("X-Emby-Authorization");
            seen.query = req.params.size();
            seen_.push_back(seen);
        });
        http.Get(at + "/System/Info/Public", [this](const httplib::Request&, httplib::Response& res) {
            res.set_content(R"({"LocalAddress":"http://10.0.0.2:8096","ServerName":"Home Emby","Version":")" +
                                version_ + R"(","Id":"emby-1"})",
                            "application/json");
        });
        http.Post(at + "/Users/AuthenticateByName", [](const httplib::Request& req, httplib::Response& res) {
            if (req.body.find(R"("Pw":"secret")") == std::string::npos) {
                res.status = 401;
                return;
            }
            res.set_content(R"({"User":{"Id":"u-1","Name":"george"},"AccessToken":"tok-emby","ServerId":"emby-1"})",
                            "application/json");
        });
        const auto authed = [](const httplib::Request& req, httplib::Response& res) {
            if (req.get_header_value("X-Emby-Token") != "tok-emby") {
                res.status = 401;
                return false;
            }
            return true;
        };
        http.Get(at + "/Users/u-1", [authed](const httplib::Request& req, httplib::Response& res) {
            if (authed(req, res)) {
                res.set_content(R"({"Id":"u-1","Name":"george"})", "application/json");
            }
        });
        http.Get(at + "/Users/u-1/Views", [authed](const httplib::Request& req, httplib::Response& res) {
            if (authed(req, res)) {
                res.set_content(
                    R"({"Items":[{"Id":"lib-music","Name":"Music","Type":"CollectionFolder","CollectionType":"music"}],"TotalRecordCount":1})",
                    "application/json");
            }
        });
        for (const char* path : {"/Users/u-1/Items", "/Users/u-1/Items/Resume"}) {
            http.Get(at + path, [authed](const httplib::Request& req, httplib::Response& res) {
                if (authed(req, res)) {
                    res.set_content(kItems, "application/json");
                }
            });
        }
        http.Get(at + "/Artists", [authed](const httplib::Request& req, httplib::Response& res) {
            if (authed(req, res)) {
                res.set_content(R"({"Items":[{"Id":"ar-1","Name":"Songbird","Type":"MusicArtist"}],"TotalRecordCount":1})",
                                "application/json");
            }
        });
        http.Get(at + "/Users/u-1/Items/Latest", [authed](const httplib::Request& req, httplib::Response& res) {
            if (authed(req, res)) {
                res.set_content(R"([{"Id":"a-1","Name":"Album","Type":"MusicAlbum"}])", "application/json");
            }
        });
        http.Get(at + "/Users/u-1/Items/m-1", [authed](const httplib::Request& req, httplib::Response& res) {
            if (authed(req, res)) {
                res.set_content(R"({"Id":"m-1","Name":"Movie","Type":"Movie","UserData":{"IsFavorite":true}})",
                                "application/json");
            }
        });
        for (const char* path : {"/Users/u-1/FavoriteItems/m-1", "/Users/u-1/PlayedItems/m-1"}) {
            const auto answer = [authed](const httplib::Request& req, httplib::Response& res) {
                if (authed(req, res)) {
                    res.set_content(R"({"IsFavorite":true})", "application/json");
                }
            };
            http.Post(at + path, answer);
            http.Delete(at + path, answer);
        }
        server_.start();
    }

    std::string baseUrl() const { return server_.baseUrl(); }

    struct Seen {
        std::string method;
        std::string path;
        std::string embyToken;
        std::string embyAuthorization;
        std::size_t query = 0;
    };
    Seen last() const {
        std::lock_guard<std::mutex> lock(mutex_);
        return seen_.empty() ? Seen{} : seen_.back();
    }
    std::size_t count() const {
        std::lock_guard<std::mutex> lock(mutex_);
        return seen_.size();
    }

private:
    test::FakeServer server_;
    std::string version_;
    std::string prefix_;
    mutable std::mutex mutex_;
    std::vector<Seen> seen_;
};

net::HttpClient http() { return net::HttpClient(net::HttpConfig{}); }

Session embySession(const std::string& baseUrl) {
    Session s;
    s.baseUrl = baseUrl;
    s.deviceId = "dev-1";
    s.deviceName = "PlayStation 4";
    s.emby = true;
    return s;
}

}  // namespace

TEST_CASE("Emby: public info without a Jellyfin product name is an Emby server") {
    const auto emby = jellyfin::parseServerInfo(R"({"ServerName":"E","Version":"4.8.10.0","Id":"e"})");
    REQUIRE(emby.ok());
    CHECK(emby.value().emby);
    const auto jf = jellyfin::parseServerInfo(
        R"({"ServerName":"J","Version":"10.10.7","Id":"j","ProductName":"Jellyfin Server"})");
    REQUIRE(jf.ok());
    CHECK_FALSE(jf.value().emby);
}

TEST_CASE("Emby: connect accepts Emby 4.x and refuses 3.x") {
    FakeEmby server;
    const auto client = http();
    const auto connection = jellyfin::connect(client, server.baseUrl(), "");
    REQUIRE(connection.ok());
    CHECK(connection.value().info.emby);
    CHECK(connection.value().info.name == "Home Emby");

    FakeEmby old("3.5.3.0");
    const auto refused = jellyfin::connect(client, old.baseUrl(), "");
    REQUIRE_FALSE(refused.ok());
    CHECK(refused.error().kind == ErrorKind::UnsupportedServer);
    CHECK(refused.error().message == "Emby 3.5.3.0");
}

TEST_CASE("Emby: sign in, then the user's paths with the X-Emby headers") {
    FakeEmby server;
    const auto httpClient = http();
    Client client(httpClient, embySession(server.baseUrl()));
    REQUIRE_FALSE(client.signIn("george", "nope").ok());
    const auto auth = client.signIn("george", "secret");
    REQUIRE(auth.ok());
    CHECK(auth.value().token == "tok-emby");
    CHECK(server.last().embyToken.empty());  // no token before sign-in
    CHECK(server.last().embyAuthorization.find("MediaBrowser Client=") == 0);

    client.setToken("tok-emby", "u-1");
    const auto user = client.currentUser();
    REQUIRE(user.ok());
    CHECK(user.value().name == "george");
    CHECK(server.last().path == "/Users/u-1");
    CHECK(server.last().embyToken == "tok-emby");

    const auto views = client.libraries();
    REQUIRE(views.ok());
    CHECK(views.value().items.size() == 1);
    CHECK(server.last().path == "/Users/u-1/Views");

    jellyfin::ItemQuery query;
    query.searchTerm = "song";
    query.includeTypes = {"Audio", "MusicAlbum"};
    REQUIRE(client.items(query).ok());
    CHECK(server.last().path == "/Users/u-1/Items");

    // artists are not in Emby's /Items: the search asks /Artists for them and puts them first
    query.includeTypes = {"MusicAlbum", "MusicArtist", "Audio"};
    const auto found = client.items(query);
    REQUIRE(found.ok());
    REQUIRE(found.value().items.size() == 2);
    CHECK(found.value().items[0].name == "Songbird");
    CHECK(found.value().items[1].id == "m-1");
    CHECK(found.value().total == 2);
    CHECK(server.last().path == "/Users/u-1/Items");

    REQUIRE(client.latest("lib-music", 10).ok());
    CHECK(client.latest("lib-music", 10).value().items.size() == 1);
    CHECK(server.last().path == "/Users/u-1/Items/Latest");

    REQUIRE(client.resume(10).ok());
    CHECK(server.last().path == "/Users/u-1/Items/Resume");

    const auto movie = client.item("m-1");
    REQUIRE(movie.ok());
    CHECK(movie.value().userData.favorite);
    CHECK(server.last().path == "/Users/u-1/Items/m-1");

    REQUIRE(client.setFavorite("m-1", true).ok());
    CHECK(server.last().method == "POST");
    CHECK(server.last().path == "/Users/u-1/FavoriteItems/m-1");
    REQUIRE(client.setPlayed("m-1", false).ok());
    CHECK(server.last().method == "DELETE");
    CHECK(server.last().path == "/Users/u-1/PlayedItems/m-1");
}

TEST_CASE("Emby: game music signs in as a device of its own and signs out alone") {
    FakeEmby server;
    const auto httpClient = http();
    Session session = embySession(server.baseUrl());
    session.token = "tok-emby";
    session.userId = "u-1";
    Client client(httpClient, session);
    const auto game = client.signInGameMusic("george", "secret");
    REQUIRE(game.ok());
    CHECK(game.value() == "tok-emby");  // the fake answers every sign-in alike
    CHECK(server.last().path == "/Users/AuthenticateByName");
    CHECK(server.last().embyAuthorization.find("DeviceId=\"dev-1-game\"") != std::string::npos);
    CHECK(server.last().embyAuthorization.find("Device=\"Emberly game music\"") != std::string::npos);
    CHECK(server.last().embyToken.empty());
    CHECK_FALSE(client.signInGameMusic("george", "nope").ok());
    CHECK(client.session().token == "tok-emby");  // Emberly's own sign-in is untouched
    (void)client.signOutGameMusic("tok-game");
    CHECK(server.last().path == "/Sessions/Logout");
    CHECK(server.last().embyToken == "tok-game");
}

TEST_CASE("Emby: no Quick Connect and no media segments, without asking the server") {
    FakeEmby server;
    const auto httpClient = http();
    Client client(httpClient, embySession(server.baseUrl()));
    client.setToken("tok-emby", "u-1");
    const std::size_t before = server.count();
    REQUIRE(client.quickConnectEnabled().ok());
    CHECK_FALSE(client.quickConnectEnabled().value());
    REQUIRE(client.mediaSegments("m-1").ok());
    CHECK(client.mediaSegments("m-1").value().empty());
    CHECK(server.count() == before);
}

TEST_CASE("Emby: stream URLs carry the api_key, Jellyfin's do not") {
    Session emby = embySession("https://h:8920");
    emby.token = "tok-demo";
    const auto direct = jellyfin::parsePlaybackInfo(test::readFixture("jellyfin/playbackinfo_direct.json")).value();
    const auto choice = player::chooseStream(emby, "e-1", direct);
    REQUIRE(choice.ok());
    CHECK(choice.value().url ==
          "https://h:8920/Videos/e-1/stream?static=true&mediaSourceId=ms-1&playSessionId=ps-direct-1&api_key=tok-demo");
    REQUIRE(choice.value().externalSubtitles.size() == 1);
    CHECK(choice.value().externalSubtitles[0].url ==
          "https://h:8920/Videos/e-1/ms-1/Subtitles/4/0/Stream.srt?api_key=tok-demo");

    const auto transcode =
        jellyfin::parsePlaybackInfo(test::readFixture("jellyfin/playbackinfo_transcode.json")).value();
    const auto hls = player::chooseStream(emby, "m-transcode", transcode);
    REQUIRE(hls.ok());
    CHECK(hls.value().transcoding);
    CHECK(hls.value().url.find("api_key=tok-demo") != std::string::npos);
    CHECK(hls.value().url.find("api_key=", hls.value().url.find("api_key=") + 1) == std::string::npos);  // once

    Session jf = emby;
    jf.emby = false;
    CHECK(player::chooseStream(jf, "m-transcode", transcode).value().url.find("api_key") == std::string::npos);
    CHECK(jellyfin::withToken(jf, "https://h/x") == "https://h/x");
}

TEST_CASE("Emby: the X-Emby headers go only to Emby servers") {
    Session s = embySession("http://x");
    s.token = "t1";
    const auto headers = jellyfin::authHeaders(s);
    REQUIRE(headers.size() == 3);
    CHECK(headers[0].first == "Authorization");
    CHECK(headers[1].first == "X-Emby-Authorization");
    CHECK(headers[2] == std::make_pair(std::string("X-Emby-Token"), std::string("t1")));
    s.emby = false;
    CHECK(jellyfin::authHeaders(s).size() == 1);
}

TEST_CASE("Emby: behind a reverse proxy on a subpath and a port of its own") {
    FakeEmby server("4.8.10.0", "/media/emby");  // the fake listens on a free port, never 443
    const auto httpClient = http();
    const std::string address = server.baseUrl() + "/media/emby";
    const auto connection = jellyfin::connect(httpClient, address, "");
    REQUIRE(connection.ok());
    CHECK(connection.value().baseUrl == address);
    CHECK(connection.value().info.emby);
    // pasted from the browser
    const auto pasted = jellyfin::connect(httpClient, address + "/web/index.html#!/home", "");
    REQUIRE(pasted.ok());
    CHECK(pasted.value().baseUrl == address);
    // the root of that host is not the server
    CHECK_FALSE(jellyfin::connect(httpClient, server.baseUrl(), "").ok());

    Client client(httpClient, embySession(connection.value().baseUrl));
    const auto auth = client.signIn("george", "secret");
    REQUIRE(auth.ok());
    client.setToken(auth.value().token, auth.value().user.id);
    REQUIRE(client.libraries().ok());
    CHECK(server.last().path == "/Users/u-1/Views");
    Session s = client.session();
    const auto direct = jellyfin::parsePlaybackInfo(test::readFixture("jellyfin/playbackinfo_direct.json")).value();
    const auto choice = player::chooseStream(s, "e-1", direct);
    REQUIRE(choice.ok());
    CHECK(choice.value().url.rfind(address + "/Videos/e-1/stream?", 0) == 0);
}
