#include <doctest/doctest.h>

#include <unistd.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <functional>
#include <memory>
#include <string>
#include <thread>
#include <vector>

#include "app/shell/cards.hpp"
#include "app/shell/downloads.hpp"
#include "app/shell/music_player.hpp"
#include "player/queue.hpp"
#include "app/shell/nav_bar.hpp"
#include "app/shell/screens.hpp"
#include "app/shell/screensaver.hpp"
#include "app/shell/session.hpp"
#include "app/shell/theme_backdrop.hpp"
#include "app/shell/trickplay_preview.hpp"
#include "app/shell/tv_guide.hpp"
#include "app/shell/usb.hpp"
#include "app/settings.hpp"
#include "core/data_dir.hpp"
#include "core/task.hpp"
#include "core/version.hpp"
#include "support/fake_ftp.hpp"
#include "support/fake_jellyfin.hpp"
#include "support/files.hpp"
#include "support/fixed_metrics.hpp"
#include "ui/application.hpp"
#include "ui/hints.hpp"
#include "ui/i18n.hpp"
#include "ui/image_view.hpp"
#include "ui/label.hpp"
#include "ui/theme.hpp"
#include "ui/video_source.hpp"
#include "ui/scroll.hpp"
#include "ui/widgets.hpp"

using namespace playfin;
using platform::Action;
using platform::Event;

namespace {

struct TempDir {
    std::string path;
    TempDir() {
        char tmpl[] = "/tmp/playfin-screens-XXXXXX";
        REQUIRE(mkdtemp(tmpl) != nullptr);
        path = tmpl;
    }
    ~TempDir() { std::filesystem::remove_all(path); }
};

net::HttpConfig testHttp() {
    net::HttpConfig config;
    config.caFile = test::fixturePath("tls/ca.crt");
    return config;
}

// The shell on an Application with network jobs inline (as in the screenshot tests).
struct Shell {
    TempDir dir;
    core::WorkerPool pool{1};
    core::MainQueue mainQueue;
    test::FixedMetrics metrics;
    app::AppSession session{testHttp(), dir.path + "/servers.json", dir.path + "/settings.json"};
    std::unique_ptr<ui::Application> application;
    Shell() {
        ui::translator().load(std::string(PLAYFIN_SOURCE_DIR) + "/resources/i18n", "en");
        REQUIRE(session.load().ok());
        session.synchronous = true;
        session.discovery = false;
        // downloads keep 512 MB free: the tests must not depend on this computer's disk (a test sets its own)
        session.downloadsFreeSpace = [] { return std::int64_t{64} * 1024 * 1024 * 1024; };
        session.licensesDir = std::string(PLAYFIN_SOURCE_DIR) + "/resources/licenses";
        session.noticesFile = std::string(PLAYFIN_SOURCE_DIR) + "/THIRD_PARTY_LICENSES";
        application =
            std::make_unique<ui::Application>(ui::Application::Services{pool, mainQueue, metrics, nullptr});
    }
    // A server known at `url` with user u-demo signed in with `token`, used last.
    void remember(const std::string& url, const std::string& token) {
        auto& server = jellyfin::upsertServer(session.data(), "f1e2d3c4b5a6");
        server.name = "Test Server";
        jellyfin::rememberUrl(server, url);
        auto& user = jellyfin::upsertUser(server, "u-demo");
        user.name = "demo";
        user.token = token;
        session.data().lastServerId = "f1e2d3c4b5a6";
        session.data().lastUserId = "u-demo";
        REQUIRE(session.save());
    }
    void frames(int count = 5) {
        for (int i = 0; i < count; ++i) {
            session.updateMusic();
            application->update(1000.0f / 60.0f);
        }
    }
    void press(Action action) {
        Event event;
        event.type = Event::Type::ActionDown;
        event.action = action;
        application->handle(event);
        frames();
    }
    std::string storedToken() {
        jellyfin::ServerStore store(dir.path + "/servers.json");
        const auto data = store.load();
        REQUIRE(data.ok());
        for (const auto& server : data.value().servers) {
            for (const auto& user : server.users) {
                if (user.id == "u-demo") {
                    return user.token;
                }
            }
        }
        return {};
    }
};

// Every visible label text under `view`.
void texts(const ui::View& view, std::vector<std::string>& out) {
    if (!view.visible) {
        return;
    }
    if (const auto* label = dynamic_cast<const ui::Label*>(&view)) {
        out.push_back(label->text());
    }
    for (const auto& child : view.children()) {
        texts(*child, out);
    }
}

// a visible label holding `part`
bool showsSomewhere(ui::Application& app, const std::string& part) {
    std::vector<std::string> all;
    texts(app.root(), all);
    for (const std::string& t : all) {
        if (t.find(part) != std::string::npos) {
            return true;
        }
    }
    return false;
}

bool shows(ui::Application& app, const std::string& text) {
    std::vector<std::string> all;
    texts(app.root(), all);
    for (const std::string& t : all) {
        if (t == text) {
            return true;
        }
    }
    return false;
}

jellyfin::Item episode() {
    jellyfin::Item item;
    item.id = "e-1";
    item.name = "Pilot";
    item.type = jellyfin::ItemType::Episode;
    item.seriesId = "s-1";
    item.seasonId = "se-1";
    item.indexNumber = 1;
    item.runTimeTicks = 40000000;
    return item;
}

// The shell signed in on a fake server (direct play of the test clip).
struct Playing {
    test::FakeJellyfin server;
    Shell shell;
    Playing() {
        shell.remember(server.baseUrl(), "tok-demo");
        shell.session.useServer("f1e2d3c4b5a6", server.baseUrl());
        jellyfin::StoredUser user;
        user.id = "u-demo";
        user.token = "tok-demo";
        shell.session.useStoredUser(user);
        shell.application->push(std::make_unique<ui::Screen>());  // what the player goes back to
    }
    // frames with the video source polled, as the app's frame loop does
    void frames(int count = 5) {
        for (int i = 0; i < count; ++i) {
            if (ui::VideoSource* video = shell.application->videoSource()) {
                video->renderVideo();
            }
            shell.application->update(1000.0f / 60.0f);
        }
    }
};

}  // namespace

TEST_CASE("details of a partly watched item offer to resume or to start over") {
    test::FakeJellyfin server;
    Shell shell;
    shell.remember(server.baseUrl(), "tok-demo");
    shell.session.useServer("f1e2d3c4b5a6", server.baseUrl());
    jellyfin::StoredUser user;
    user.id = "u-demo";
    user.token = "tok-demo";
    shell.session.useStoredUser(user);
    jellyfin::Item movie;
    movie.id = "m-1";
    movie.type = jellyfin::ItemType::Movie;
    shell.application->push(app::makeDetails(shell.session, movie));
    shell.frames(10);
    CHECK(shows(*shell.application, "Resume (2:00)"));
    CHECK(shows(*shell.application, "Play from the beginning"));
}

TEST_CASE("the player reports the session to the server and stops when leaving") {
    Playing p;
    jellyfin::Item alone = episode();
    alone.seriesId.clear();  // no next episode: no card takes the first ◯
    p.shell.application->push(app::makePlayer(p.shell.session, alone, 0));
    p.frames(10);
    REQUIRE(p.shell.application->videoSource() != nullptr);
    CHECK(p.shell.application->videoSource()->videoLayer().width == 320);
    auto reports = p.server.reports();
    REQUIRE_FALSE(reports.empty());
    CHECK(reports[0].path == "/Sessions/Playing");
    CHECK(reports[0].body.find(R"("PlaySessionId":"ps-direct-1")") != std::string::npos);
    p.shell.press(Action::Back);
    CHECK(p.shell.application->depth() == 1);
    CHECK(p.shell.application->videoSource() == nullptr);
    reports = p.server.reports();
    CHECK(reports.back().path == "/Sessions/Playing/Stopped");
}

TEST_CASE("the player asks for the quality chosen in the settings") {
    Playing p;
    p.shell.session.settings().maxBitrate = 4000000;
    p.shell.application->push(app::makePlayer(p.shell.session, episode(), 0));
    p.frames(10);
    CHECK(p.server.playbackInfoBody().find(R"("MaxStreamingBitrate":4000000)") != std::string::npos);
    p.shell.press(Action::Back);
}

TEST_CASE("settings are saved next to servers.json and read back by a new session") {
    TempDir dir;
    {
        app::AppSession session(testHttp(), dir.path + "/servers.json", dir.path + "/settings.json");
        session.settings().accent = "green";
        CHECK(session.saveSettings());
    }
    app::AppSession session(testHttp(), dir.path + "/servers.json", dir.path + "/settings.json");
    CHECK(session.settings().accent == "green");
    app::AppSession noFile(testHttp(), dir.path + "/servers.json");
    CHECK_FALSE(noFile.saveSettings());
}

TEST_CASE("the intro skip button shows at the start of an episode with an intro and seeks past it") {
    Playing p;
    jellyfin::Item alone = episode();
    alone.seriesId.clear();  // no next episode: the 4 s clip is all "last 10 s", the next-episode card would win
    p.shell.application->push(app::makePlayer(p.shell.session, alone, 0));
    p.frames(10);
    CHECK(shows(*p.shell.application, "Skip intro"));
    p.shell.press(Action::Confirm);
    p.frames(30);
    CHECK_FALSE(shows(*p.shell.application, "Skip intro"));
}

TEST_CASE("without the server's markers, a chapter named Opening gives the intro skip button") {
    Playing p;
    jellyfin::Item film = episode();
    film.id = "m-chapters";
    film.type = jellyfin::ItemType::Movie;
    film.seriesId.clear();
    p.shell.application->push(app::makePlayer(p.shell.session, film, 0));
    p.frames(10);
    CHECK(shows(*p.shell.application, "Skip intro"));
    p.shell.press(Action::Back);
}

TEST_CASE("the track menu lists the audio and subtitle choices") {
    Playing p;
    p.shell.application->push(app::makePlayer(p.shell.session, episode(), 0));
    p.frames(10);
    p.shell.press(Action::Options);
    CHECK(p.shell.application->hasModal());
    CHECK(shows(*p.shell.application, "Audio"));
    CHECK(shows(*p.shell.application, "Subtitles"));
    p.shell.press(Action::Back);
    CHECK_FALSE(p.shell.application->hasModal());
}

TEST_CASE("an audio change that restarts a transcode ends the first play session and starts the next") {
    Playing p;
    jellyfin::Item film = episode();
    film.id = "m-transcode";
    p.shell.application->push(app::makePlayer(p.shell.session, film, 0));
    p.frames(10);
    p.shell.press(Action::Options);
    p.shell.press(Action::Confirm);  // Audio
    p.frames(2);
    REQUIRE(p.shell.application->hasModal());
    p.shell.press(Action::Confirm);  // the first audio track: a transcode restarts for it
    p.frames(10);
    CHECK(p.server.count("/Items/m-transcode/PlaybackInfo") == 2);
    std::vector<std::string> paths;
    for (const auto& report : p.server.reports()) {
        if (report.path != "/Sessions/Playing/Progress") {
            paths.push_back(report.path);
        }
    }
    CHECK(paths == std::vector<std::string>{"/Sessions/Playing", "/Sessions/Playing/Stopped", "/Sessions/Playing"});
    p.shell.press(Action::Back);
}

TEST_CASE("next-episode card: in the last 10 s, \u2715 plays the next episode now") {
    Playing p;
    p.shell.application->push(app::makePlayer(p.shell.session, episode(), 0));  // the 4 s clip: all last 10 s
    p.frames(10);
    CHECK(shows(*p.shell.application, "Next episode"));
    CHECK(showsSomewhere(*p.shell.application, "In 4 s"));
    CHECK(showsSomewhere(*p.shell.application, "E2"));
    p.shell.press(Action::Confirm);
    p.frames(10);
    CHECK(p.server.count("/Items/e-2/PlaybackInfo") == 1);
    CHECK(p.shell.application->depth() == 2);  // the next episode took the player's place
    p.shell.press(Action::Back);
}

TEST_CASE("next-episode card: a dialog over it gives the focus back to it when it closes") {
    Playing p;
    p.shell.application->push(app::makePlayer(p.shell.session, episode(), 0));
    p.frames(1);
    p.shell.press(Action::Options);  // the options dialog
    REQUIRE(p.shell.application->hasModal());
    p.frames(10);
    CHECK(showsSomewhere(*p.shell.application, "Next episode"));
    p.shell.press(Action::Back);  // the dialog closes
    p.frames(2);
    REQUIRE_FALSE(p.shell.application->hasModal());
    p.shell.press(Action::Confirm);  // ✕ on the card
    p.frames(10);
    CHECK(p.server.count("/Items/e-2/PlaybackInfo") == 1);
    p.shell.press(Action::Back);
}

namespace {

void sendUp(Shell& shell, Action action) {
    Event event;
    event.type = Event::Type::ActionUp;
    event.action = action;
    shell.application->handle(event);
}

// an episode paused at its start, its next card dismissed: the shoulder buttons alone act
void pausedEpisode(Playing& p) {
    p.shell.application->push(app::makePlayer(p.shell.session, episode(), 0));
    p.frames(10);
    p.shell.press(Action::Back);  // the next card (the 4 s clip is all last 10 s)
    sendUp(p.shell, Action::Back);
    p.shell.press(Action::Confirm);  // pause
    sendUp(p.shell, Action::Confirm);
    p.frames(5);
}

}  // namespace

TEST_CASE("player: □ hides the bar, even paused, and shows it again") {
    Playing p;
    pausedEpisode(p);
    CHECK(showsSomewhere(*p.shell.application, " / 0:04"));
    p.shell.press(Action::Context);
    sendUp(p.shell, Action::Context);
    p.frames(5);
    CHECK_FALSE(showsSomewhere(*p.shell.application, " / 0:04"));  // paused, it stays hidden
    p.shell.press(Action::Context);
    sendUp(p.shell, Action::Context);
    p.frames(2);
    CHECK(showsSomewhere(*p.shell.application, " / 0:04"));
    p.shell.press(Action::Back);
}

TEST_CASE("the player asks for the play method chosen in the settings") {
    Playing p;
    p.shell.session.settings().playMethod = "transcode";
    jellyfin::Item film = episode();
    film.id = "m-transcode";
    p.shell.application->push(app::makePlayer(p.shell.session, film, 0));
    p.frames(10);
    CHECK(p.server.playbackInfoBody().find(R"("EnableDirectPlay":false)") != std::string::npos);
    CHECK(p.server.playbackInfoBody().find(R"("AllowVideoStreamCopy":false)") != std::string::npos);
    p.shell.press(Action::Back);
    sendUp(p.shell, Action::Back);
    p.frames(5);
}

TEST_CASE("player: R1 seeks as the right arrow does") {
    Playing p;
    pausedEpisode(p);
    p.shell.press(Action::R1);
    sendUp(p.shell, Action::R1);
    p.frames(2);
    CHECK(showsSomewhere(*p.shell.application, "0:03 / 0:04"));  // 10 s on, kept inside the clip
    p.shell.press(Action::Back);
}

TEST_CASE("player: R2 held 3 s plays the next episode; a short press does nothing") {
    Playing p;
    pausedEpisode(p);
    p.shell.press(Action::R2);  // pressed half a second
    CHECK(showsSomewhere(*p.shell.application, "Next episode"));
    p.frames(25);
    sendUp(p.shell, Action::R2);
    p.frames(240);
    CHECK(p.server.count("/Items/e-2/PlaybackInfo") == 0);
    CHECK(p.shell.application->depth() == 2);
    p.shell.press(Action::R2);  // held
    p.frames(190);
    p.frames(10);
    CHECK(p.server.count("/Items/e-2/PlaybackInfo") == 1);
    sendUp(p.shell, Action::R2);
    p.shell.press(Action::Back);
}

TEST_CASE("player: L2 on the first episode has nothing before it") {
    Playing p;
    pausedEpisode(p);
    p.shell.press(Action::L2);
    p.frames(200);
    sendUp(p.shell, Action::L2);
    CHECK_FALSE(showsSomewhere(*p.shell.application, "Previous episode"));
    CHECK(p.shell.application->depth() == 2);
    p.shell.press(Action::Back);
}

TEST_CASE("next-episode card: \u25cb cancels it, the episode ends and the player closes") {
    Playing p;
    p.shell.application->push(app::makePlayer(p.shell.session, episode(), 30000000));  // 3 s of 4
    p.frames(10);
    REQUIRE(shows(*p.shell.application, "Next episode"));
    p.shell.press(Action::Back);
    p.frames(2);
    CHECK_FALSE(shows(*p.shell.application, "Next episode"));
    CHECK(p.shell.application->depth() == 2);  // still playing
    // its credits are on screen there: "Skip credits" took the focus; the player itself plays on
    REQUIRE(p.shell.application->focus().focus(p.shell.application->top()));
    p.shell.press(Action::Confirm);  // the test player starts paused: play to the end
    for (int i = 0; i < 400 && p.shell.application->depth() == 2; ++i) {
        p.frames(1);
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    CHECK(p.shell.application->depth() == 1);
    CHECK(p.server.count("/Items/e-2/PlaybackInfo") == 0);
}

TEST_CASE("next-episode card: left alone, the next episode plays when the episode ends") {
    Playing p;
    p.shell.application->push(app::makePlayer(p.shell.session, episode(), 30000000));  // 3 s of 4
    p.frames(10);
    REQUIRE(shows(*p.shell.application, "Next episode"));
    REQUIRE(p.shell.application->focus().focus(p.shell.application->top()));
    p.shell.press(Action::Confirm);  // the player itself: play (the test player starts paused)
    for (int i = 0; i < 400 && p.server.count("/Items/e-2/PlaybackInfo") == 0; ++i) {
        p.frames(1);
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    CHECK(p.server.count("/Items/e-2/PlaybackInfo") == 1);
    p.frames(5);
    p.shell.press(Action::Back);
}

TEST_CASE("at the end of a film the player closes itself cleanly") {
    Playing p;
    jellyfin::Item film = episode();
    film.id = "m-1";        // no segments: no skip button takes the Confirm press
    film.seriesId.clear();  // no next episode: the end goes back
    p.shell.application->push(app::makePlayer(p.shell.session, film, 35000000));  // 3.5 s of 4
    p.frames(5);
    REQUIRE(p.shell.application->depth() == 2);
    p.shell.press(Action::Confirm);  // the test player starts paused: play to the end
    for (int i = 0; i < 400 && p.shell.application->depth() == 2; ++i) {
        p.frames(1);
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    CHECK(p.shell.application->depth() == 1);
    CHECK(p.shell.application->videoSource() == nullptr);
}

TEST_CASE("leaving the player while it opens the stream is clean and reports at most one stop") {
    Playing p;
    p.shell.application->push(app::makePlayer(p.shell.session, episode(), 0));
    p.shell.press(Action::Back);
    p.frames(5);
    int stops = 0;
    for (const auto& report : p.server.reports()) {
        stops += report.path == "/Sessions/Playing/Stopped" ? 1 : 0;
    }
    CHECK(stops <= 1);
    CHECK(p.shell.application->videoSource() == nullptr);
}

TEST_CASE("a refused PlaybackInfo shows the error with retry and back") {
    test::FakeServer refusing;
    refusing.http().Post(R"(/Items/([^/]+)/PlaybackInfo)", [](const httplib::Request&, httplib::Response& res) {
        res.set_content(R"({"MediaSources":[],"ErrorCode":"NoCompatibleStream"})", "application/json");
    });
    refusing.start();
    Shell shell;
    shell.remember(refusing.baseUrl(), "tok-demo");
    shell.session.useServer("f1e2d3c4b5a6", refusing.baseUrl());
    shell.application->push(std::make_unique<ui::Screen>());
    shell.application->push(app::makePlayer(shell.session, episode(), 0));
    shell.frames(10);
    CHECK(shell.application->hasModal());
    CHECK(shows(*shell.application, "This video cannot be played."));
    CHECK(shows(*shell.application, "Try again"));
}

TEST_CASE("a library whose server counts more items than it returns stops asking") {
    test::FakeServer server;
    std::atomic<int> pages{0};
    server.http().Get(R"(/(Users/[^/]+/)?Items)", [&pages](const httplib::Request& req, httplib::Response& res) {
        ++pages;
        const bool first = !req.has_param("startIndex") || req.get_param_value("startIndex") == "0";
        std::string items;
        for (int i = 0; first && i < 20; ++i) {
            items += std::string(i > 0 ? "," : "") + R"({"Id":"m-)" + std::to_string(i) + R"(","Name":"Film","Type":"Movie"})";
        }
        res.set_content(R"({"Items":[)" + items + R"(],"TotalRecordCount":50})", "application/json");
    });
    server.start();
    Shell shell;
    shell.remember(server.baseUrl(), "tok-demo");
    shell.session.useServer("f1e2d3c4b5a6", server.baseUrl());
    shell.session.useStoredUser(shell.session.data().servers.front().users.front());
    jellyfin::Item library;
    library.id = "lib-movies";
    library.collectionType = "movies";
    library.type = jellyfin::ItemType::CollectionFolder;
    shell.application->push(app::makeLibrary(shell.session, library));
    shell.frames(10);
    for (int i = 0; i < 4; ++i) {
        shell.press(Action::Down);
    }
    for (int i = 0; i < 6; ++i) {
        shell.press(i % 2 == 0 ? Action::Right : Action::Left);
    }
    CHECK(pages == 2);
}

TEST_CASE("a network error when picking a saved user keeps the saved token") {
    test::FakeServer flaky;
    flaky.http().Get("/Users/Public", [](const httplib::Request&, httplib::Response& res) {
        res.set_content(test::readFixture("jellyfin/users_public.json"), "application/json");
    });
    flaky.http().Get("/QuickConnect/Enabled", [](const httplib::Request&, httplib::Response& res) {
        res.set_content("false", "application/json");
    });
    flaky.http().Get("/Users/Me", [](const httplib::Request&, httplib::Response& res) { res.status = 503; });
    flaky.start();
    Shell shell;
    shell.remember(flaky.baseUrl(), "tok-demo");
    shell.session.useServer("f1e2d3c4b5a6", flaky.baseUrl());
    shell.application->push(app::makeUsers(shell.session));
    shell.frames();
    shell.press(Action::Confirm);  // "demo", the first user
    CHECK(shell.storedToken() == "tok-demo");
    CHECK(shell.application->depth() == 1);  // still choosing: the error is shown there
}

TEST_CASE("a token refused at startup leads to the users screen, with the servers screen behind it") {
    test::FakeJellyfin server;
    Shell shell;
    shell.remember(server.baseUrl(), "revoked");
    shell.application->push(app::makeStart(shell.session));
    shell.frames(10);
    CHECK(shell.storedToken().empty());
    REQUIRE(shell.application->depth() == 2);
    shell.press(Action::Back);
    CHECK(shell.application->depth() == 1);
}

TEST_CASE("a server pressed twice while it connects opens one users screen") {
    test::FakeJellyfin server;
    Shell shell;
    shell.remember(server.baseUrl(), "tok");
    shell.session.synchronous = false;
    shell.application->push(app::makeServers(shell.session));
    shell.frames(2);
    Event confirm;
    confirm.type = Event::Type::ActionDown;
    confirm.action = Action::Confirm;
    shell.application->handle(confirm);
    shell.application->handle(confirm);
    for (int i = 0; i < 200; ++i) {
        shell.frames(1);
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    CHECK(shell.application->depth() == 2);
    CHECK(server.count("/System/Info/Public") == 1);
}

TEST_CASE("a card steps forward when focused and back when the focus leaves") {
    Shell shell;
    struct Cards : ui::Screen {
        app::ItemCard* first;
        app::ItemCard* second;
        Cards() {
            auto* row = add<ui::Box>(ui::Axis::Row);
            first = row->add<app::ItemCard>(true);
            second = row->add<app::ItemCard>(true);
        }
    };
    auto* screen = static_cast<Cards*>(shell.application->push(std::make_unique<Cards>()));
    shell.frames(20);  // 333 ms
    CHECK(screen->first->focusProgress() == doctest::Approx(1));
    CHECK(screen->second->focusProgress() == doctest::Approx(0));
    CHECK(screen->first->drawsOwnFocus);
    shell.press(Action::Right);
    shell.frames(20);
    CHECK(screen->first->focusProgress() == doctest::Approx(0));
    CHECK(screen->second->focusProgress() == doctest::Approx(1));
}

TEST_CASE("cards: 3.5 wide ones to a row, posters fill a grid of five") {
    const float page = 1920 - 2 * 96;
    const float gap = ui::theme().cardGap;
    const ui::Size wide = app::cardImageSize(true);
    CHECK(3.5f * wide.width + 3 * gap == doctest::Approx(page).epsilon(0.005));
    CHECK(wide.height == doctest::Approx(wide.width * 9 / 16).epsilon(0.01));
    const ui::Size poster = app::cardImageSize(false);
    CHECK(app::kGridColumns * poster.width + (app::kGridColumns - 1) * gap == doctest::Approx(page).epsilon(0.005));
    CHECK(poster.height == doctest::Approx(poster.width * 1.5f).epsilon(0.01));
}

namespace {
// the URL of every ImageView under `view`
void imageUrls(const ui::View& view, std::vector<std::string>& out) {
    if (const auto* image = dynamic_cast<const ui::ImageView*>(&view)) {
        out.push_back(image->url());
    }
    for (const auto& child : view.children()) {
        imageUrls(*child, out);
    }
}
}  // namespace

TEST_CASE("the home screen shows the logo and who is watching") {
    test::FakeJellyfin server;
    Shell shell;
    shell.remember(server.baseUrl(), "tok-demo");
    shell.session.useServer("f1e2d3c4b5a6", server.baseUrl());
    jellyfin::StoredUser user;
    user.id = "u-demo";
    user.token = "tok-demo";
    shell.session.useStoredUser(user);
    shell.application->push(app::makeHome(shell.session));
    shell.frames(10);
    CHECK(shows(*shell.application, "mberly"));
    CHECK(shows(*shell.application, "Test Server · demo"));
    CHECK(shows(*shell.application, "D"));  // the avatar's initial
}

TEST_CASE("details show the item's backdrop behind the text") {
    test::FakeJellyfin server;
    Shell shell;
    shell.remember(server.baseUrl(), "tok-demo");
    shell.session.useServer("f1e2d3c4b5a6", server.baseUrl());
    jellyfin::StoredUser user;
    user.id = "u-demo";
    user.token = "tok-demo";
    shell.session.useStoredUser(user);
    jellyfin::Item movie;
    movie.id = "m-1";
    movie.type = jellyfin::ItemType::Movie;
    shell.application->push(app::makeDetails(shell.session, movie));
    shell.frames(10);
    std::vector<std::string> urls;
    imageUrls(shell.application->root(), urls);
    bool backdrop = false;
    for (const auto& url : urls) {
        backdrop = backdrop || url.find("/Images/Backdrop") != std::string::npos;
    }
    CHECK(backdrop);
}

namespace {
jellyfin::Item moviesLibrary() {
    jellyfin::Item library;
    library.id = "lib-movies";
    library.name = "Movies";
    library.type = jellyfin::ItemType::CollectionFolder;
    library.collectionType = "movies";
    return library;
}

// Signed in on `server` as demo.
void signIn(Shell& shell, const test::FakeJellyfin& server) {
    shell.remember(server.baseUrl(), "tok-demo");
    shell.session.useServer("f1e2d3c4b5a6", server.baseUrl());
    jellyfin::StoredUser user;
    user.id = "u-demo";
    user.token = "tok-demo";
    user.gameToken = "tok-game";
    shell.session.useStoredUser(user);
}

const ui::Button* focusedButton(ui::Application& app) {
    return dynamic_cast<const ui::Button*>(app.focus().focused());
}

std::string lastItemsTarget(const test::FakeJellyfin& server) {
    std::string target;
    for (const auto& seen : server.requests()) {
        if (seen.path == "/Items") {
            target = seen.target;
        }
    }
    return target;
}
}  // namespace

TEST_CASE("a library can be sorted and filtered, and keeps the choice for the session") {
    test::FakeJellyfin server;
    Shell shell;
    signIn(shell, server);
    shell.application->push(std::make_unique<ui::Screen>());
    shell.application->push(app::makeLibrary(shell.session, moviesLibrary()));
    shell.frames(10);
    CHECK(shows(*shell.application, "250 items"));
    CHECK(shows(*shell.application, "Sort: Name"));
    CHECK(shows(*shell.application, "Ascending"));
    CHECK(shows(*shell.application, "Filter: All"));
    CHECK(dynamic_cast<const app::ItemCard*>(shell.application->focus().focused()) != nullptr);  // content first
    shell.press(Action::Up);
    REQUIRE(focusedButton(*shell.application) != nullptr);
    shell.press(Action::Confirm);
    CHECK(shows(*shell.application, "Sort: Date added"));
    CHECK(shows(*shell.application, "Descending"));
    CHECK(lastItemsTarget(server).find("sortBy=DateCreated") != std::string::npos);
    CHECK(lastItemsTarget(server).find("sortOrder=Descending") != std::string::npos);
    CHECK(shows(*shell.application, "Movie 249"));  // the fake reverses descending lists
    shell.press(Action::Right);  // the order button
    shell.press(Action::Confirm);
    CHECK(shows(*shell.application, "Ascending"));
    CHECK(shows(*shell.application, "Movie 000"));
    shell.press(Action::Right);  // the filter button
    shell.press(Action::Confirm);
    shell.press(Action::Confirm);
    CHECK(shows(*shell.application, "Filter: Favorites"));
    CHECK(shows(*shell.application, "25 items"));
    CHECK(lastItemsTarget(server).find("filters=IsFavorite") != std::string::npos);
    shell.press(Action::Back);
    shell.application->push(app::makeLibrary(shell.session, moviesLibrary()));
    shell.frames(10);
    CHECK(shows(*shell.application, "Sort: Date added"));
    CHECK(shows(*shell.application, "Filter: Favorites"));
    CHECK(shows(*shell.application, "25 items"));
}

TEST_CASE("a page of the previous order arriving after a change of sort is dropped") {
    test::FakeJellyfin server;
    Shell shell;
    signIn(shell, server);
    shell.session.synchronous = false;  // pages arrive later, through the main queue
    shell.application->push(std::make_unique<ui::Screen>());
    shell.application->push(app::makeLibrary(shell.session, moviesLibrary()));
    shell.frames(1);  // the first page is asked for; its answer waits in the main queue until the next frame
    // change the sort before the first page arrived
    std::vector<ui::Button*> buttons;
    std::function<void(ui::View&)> collect = [&](ui::View& view) {
        if (auto* button = dynamic_cast<ui::Button*>(&view)) {
            buttons.push_back(button);
        }
        for (const auto& child : view.children()) {
            collect(*child);
        }
    };
    collect(*shell.application->top());
    REQUIRE(buttons.size() == 3);
    shell.application->focus().focus(buttons[0]);
    shell.press(Action::Confirm);
    for (int i = 0; i < 200 && !shows(*shell.application, "Movie 249"); ++i) {
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
        shell.frames(1);
    }
    shell.frames(20);
    CHECK(shows(*shell.application, "Movie 249"));
    CHECK_FALSE(shows(*shell.application, "Movie 000"));
}

namespace {
// the visible button showing `text` under `view`
ui::Button* findButton(ui::View& view, const std::string& text) {
    if (!view.visible) {
        return nullptr;
    }
    if (auto* button = dynamic_cast<ui::Button*>(&view)) {
        std::vector<std::string> labels;
        texts(*button, labels);
        if (!labels.empty() && labels.front() == text) {
            return button;
        }
    }
    for (const auto& child : view.children()) {
        if (ui::Button* found = findButton(*child, text)) {
            return found;
        }
    }
    return nullptr;
}

// focuses the button showing `text` on the top screen and presses it
void pressButton(Shell& shell, const std::string& text) {
    ui::Button* button = findButton(*shell.application->top(), text);
    REQUIRE_MESSAGE(button != nullptr, text);
    REQUIRE(shell.application->focus().focus(button));
    shell.press(Action::Confirm);
}

jellyfin::Item bigBuckBunny() {
    jellyfin::Item movie;
    movie.id = "m-1";
    movie.name = "Big Buck Bunny";
    movie.type = jellyfin::ItemType::Movie;
    return movie;
}

int requestsTo(const test::FakeJellyfin& server, const std::string& method, const std::string& path) {
    int n = 0;
    for (const auto& seen : server.requests()) {
        n += seen.method == method && seen.path == path ? 1 : 0;
    }
    return n;
}
}  // namespace

TEST_CASE("details show the genres and toggle favourite and watched") {
    test::FakeJellyfin server;
    Shell shell;
    signIn(shell, server);
    shell.application->push(std::make_unique<ui::Screen>());
    shell.application->push(app::makeDetails(shell.session, bigBuckBunny()));
    shell.frames(10);
    CHECK(shows(*shell.application, "Animation · Comedy"));
    CHECK(shows(*shell.application, "\xE2\x99\xA5 Favorite"));  // a favourite already
    CHECK(shows(*shell.application, "Watched"));
    pressButton(shell, "\xE2\x99\xA5 Favorite");
    CHECK(requestsTo(server, "DELETE", "/UserFavoriteItems/m-1") == 1);
    CHECK(shows(*shell.application, "Favorite"));
    CHECK(dynamic_cast<ui::Button*>(shell.application->focus().focused()) == findButton(*shell.application->top(), "Favorite"));
    pressButton(shell, "Watched");
    CHECK(requestsTo(server, "POST", "/UserPlayedItems/m-1") == 1);
    CHECK(shows(*shell.application, "\xE2\x9C\x93 Watched"));
    pressButton(shell, "\xE2\x9C\x93 Watched");
    CHECK(requestsTo(server, "DELETE", "/UserPlayedItems/m-1") == 1);
    CHECK(shows(*shell.application, "Watched"));
}

TEST_CASE("a series opens on the first season with unwatched episodes and switches seasons in place") {
    test::FakeJellyfin server;
    Shell shell;
    signIn(shell, server);
    jellyfin::Item series;
    series.id = "s-1";
    series.name = "Test Show";
    series.type = jellyfin::ItemType::Series;
    shell.application->push(std::make_unique<ui::Screen>());
    shell.application->push(app::makeDetails(shell.session, series));
    shell.frames(10);
    CHECK(shows(*shell.application, "Season 1"));
    CHECK(shows(*shell.application, "Third"));  // season 2's episode
    CHECK_FALSE(shows(*shell.application, "Pilot"));
    shell.press(Action::Down);  // from the action buttons to the seasons, Season 1 first
    REQUIRE(dynamic_cast<app::ItemCard*>(shell.application->focus().focused()) != nullptr);
    shell.press(Action::Confirm);
    CHECK(shows(*shell.application, "Pilot"));
    CHECK_FALSE(shows(*shell.application, "Third"));
    CHECK(shell.application->depth() == 2);
}

TEST_CASE("a series' season is marked watched and unwatched in one press") {
    test::FakeJellyfin server;
    Shell shell;
    signIn(shell, server);
    jellyfin::Item series;
    series.id = "s-1";
    series.name = "Test Show";
    series.type = jellyfin::ItemType::Series;
    shell.application->push(std::make_unique<ui::Screen>());
    shell.application->push(app::makeDetails(shell.session, series));
    shell.frames(10);
    ui::Application& app = *shell.application;
    CHECK(shows(app, "Season watched"));
    CHECK_FALSE(shows(app, "\xE2\x9C\x93 Season watched"));
    const auto episodesBefore = requestsTo(server, "GET", "/Shows/s-1/Episodes");
    pressButton(shell, "Season watched");
    shell.frames(10);
    CHECK(requestsTo(server, "POST", "/UserPlayedItems/se-2") == 1);
    CHECK(shows(app, "\xE2\x9C\x93 Season watched"));
    CHECK(requestsTo(server, "GET", "/Shows/s-1/Episodes") == episodesBefore + 1);
    pressButton(shell, "\xE2\x9C\x93 Season watched");
    shell.frames(10);
    CHECK(requestsTo(server, "DELETE", "/UserPlayedItems/se-2") == 1);
    CHECK(shows(app, "Season watched"));
    CHECK_FALSE(shows(app, "\xE2\x9C\x93 Season watched"));
    // the season shown follows the button: season 1 is already watched on the server. The reply is applied to
    // the season id it was sent for (captured), the harness cannot hold a reply in flight
    shell.press(Action::Down);
    shell.press(Action::Confirm);
    shell.frames(10);
    CHECK(shows(app, "Pilot"));
    CHECK(shows(app, "\xE2\x9C\x93 Season watched"));
}

TEST_CASE("a series marked watched marks its seasons, and a season marked asks the series again") {
    test::FakeJellyfin server;
    Shell shell;
    signIn(shell, server);
    jellyfin::Item series;
    series.id = "s-1";
    series.name = "Test Show";
    series.type = jellyfin::ItemType::Series;
    shell.application->push(std::make_unique<ui::Screen>());
    shell.application->push(app::makeDetails(shell.session, series));
    shell.frames(10);
    ui::Application& app = *shell.application;
    // the series, watched: the season shown (2) and every other one with it
    pressButton(shell, "Watched");
    shell.frames(10);
    CHECK(requestsTo(server, "POST", "/UserPlayedItems/s-1") == 1);
    CHECK(shows(app, "\xE2\x9C\x93 Watched"));
    CHECK(shows(app, "\xE2\x9C\x93 Season watched"));
    // the series, unwatched: season 1 (watched on the server) follows it too
    pressButton(shell, "\xE2\x9C\x93 Watched");
    shell.frames(10);
    CHECK(requestsTo(server, "DELETE", "/UserPlayedItems/s-1") == 1);
    CHECK(shows(app, "Season watched"));
    CHECK_FALSE(shows(app, "\xE2\x9C\x93 Season watched"));
    shell.press(Action::Down);
    shell.press(Action::Confirm);  // season 1
    shell.frames(10);
    CHECK(shows(app, "Pilot"));
    CHECK(shows(app, "Season watched"));
    CHECK_FALSE(shows(app, "\xE2\x9C\x93 Season watched"));
    // a season marked: the series' own state is asked again (it is watched once every season is)
    const int seriesBefore = requestsTo(server, "GET", "/Items/s-1");
    pressButton(shell, "Season watched");
    shell.frames(10);
    CHECK(requestsTo(server, "DELETE", "/UserPlayedItems/se-1") == 0);
    CHECK(requestsTo(server, "POST", "/UserPlayedItems/se-1") == 1);
    CHECK(requestsTo(server, "GET", "/Items/s-1") == seriesBefore + 1);
}

TEST_CASE("back from an episode's page, a series asks its seasons and the season's episodes again") {
    test::FakeJellyfin server;
    Shell shell;
    signIn(shell, server);
    jellyfin::Item series;
    series.id = "s-1";
    series.name = "Test Show";
    series.type = jellyfin::ItemType::Series;
    shell.application->push(std::make_unique<ui::Screen>());
    shell.application->push(app::makeDetails(shell.session, series));
    shell.frames(10);
    ui::Application& app = *shell.application;
    pressButton(shell, "Season watched");  // season 2, marked here (the fake server keeps no state)
    shell.frames(10);
    CHECK(shows(app, "\xE2\x9C\x93 Season watched"));
    app.push(app::makeDetails(shell.session, episode()));  // an episode's page (watched or not there)
    shell.frames(10);
    const int seasonsBefore = requestsTo(server, "GET", "/Shows/s-1/Seasons");
    const int episodesBefore = requestsTo(server, "GET", "/Shows/s-1/Episodes");
    shell.press(Action::Back);
    shell.frames(10);
    REQUIRE(app.depth() == 2);
    CHECK(requestsTo(server, "GET", "/Shows/s-1/Seasons") == seasonsBefore + 1);
    CHECK(requestsTo(server, "GET", "/Shows/s-1/Episodes") == episodesBefore + 1);
    // the season shown is still season 2, as the server tells it now: not watched
    CHECK(shows(app, "Season watched"));
    CHECK_FALSE(shows(app, "\xE2\x9C\x93 Season watched"));
}

TEST_CASE("a series without seasons offers no season button") {
    test::FakeJellyfin server;
    Shell shell;
    signIn(shell, server);
    jellyfin::Item series;
    series.id = "s-2";
    series.name = "Other Show";
    series.type = jellyfin::ItemType::Series;
    shell.application->push(std::make_unique<ui::Screen>());
    shell.application->push(app::makeDetails(shell.session, series));
    shell.frames(10);
    CHECK_FALSE(shows(*shell.application, "Season watched"));
}

TEST_CASE("an episode offers the next one and swaps the page for it") {
    test::FakeJellyfin server;
    Shell shell;
    signIn(shell, server);
    shell.application->push(std::make_unique<ui::Screen>());
    shell.application->push(app::makeDetails(shell.session, episode()));
    shell.frames(10);
    CHECK(shows(*shell.application, "Next episode"));
    CHECK_FALSE(shows(*shell.application, "Previous episode"));
    pressButton(shell, "Next episode");
    shell.frames(10);
    CHECK(shell.application->depth() == 2);
    CHECK(shows(*shell.application, "Second"));
    CHECK(shows(*shell.application, "Previous episode"));
    CHECK(shows(*shell.application, "Next episode"));  // the first of the next season
    pressButton(shell, "Next episode");
    shell.frames(10);
    CHECK(shows(*shell.application, "Third"));
    CHECK_FALSE(shows(*shell.application, "Next episode"));
    shell.press(Action::Back);
    CHECK(shell.application->depth() == 1);
}

TEST_CASE("the last episode of a season goes on to the next season's first") {
    Playing p;
    jellyfin::Item last = episode();
    last.id = "e-2";
    last.name = "Second";
    last.indexNumber = 2;
    p.shell.application->push(app::makePlayer(p.shell.session, last, 0));
    p.frames(10);
    CHECK(showsSomewhere(*p.shell.application, "S2 \xC2\xB7 E1 Third"));
    p.shell.press(Action::Back);
}

TEST_CASE("details reload the item when shown again (back from the player) and keep the focus") {
    test::FakeJellyfin server;
    Shell shell;
    signIn(shell, server);
    shell.application->push(std::make_unique<ui::Screen>());
    shell.application->push(app::makeDetails(shell.session, bigBuckBunny()));
    shell.frames(10);
    CHECK(server.count("/Items/m-1") == 1);
    pressButton(shell, "Watched");
    ui::View* focused = shell.application->focus().focused();
    shell.application->push(std::make_unique<ui::Screen>());  // the player
    shell.frames(5);
    shell.application->pop();
    shell.frames(10);
    CHECK(server.count("/Items/m-1") == 2);
    CHECK(shell.application->focus().focused() == focused);
}

TEST_CASE("details slide up further than other screens") {
    test::FakeJellyfin server;
    Shell shell;
    signIn(shell, server);
    ui::Screen* details = shell.application->push(app::makeDetails(shell.session, bigBuckBunny()));
    CHECK(details->shiftY == doctest::Approx(40));
}

TEST_CASE("replacing the top screen keeps the ones below") {
    Shell shell;
    shell.application->push(std::make_unique<ui::Screen>());
    shell.application->push(std::make_unique<ui::Screen>());
    ui::Screen* swapped = shell.application->replaceTop(std::make_unique<ui::Screen>());
    CHECK(shell.application->depth() == 2);
    CHECK(shell.application->top() == swapped);
}

namespace {
// opens the search field, types `term` and accepts it
void search(Shell& shell, const std::string& term) {
    ui::View* field = nullptr;
    std::function<void(ui::View&)> find = [&](ui::View& view) {
        if (dynamic_cast<ui::TextField*>(&view) != nullptr) {
            field = &view;
        }
        for (const auto& child : view.children()) {
            find(*child);
        }
    };
    find(*shell.application->top());
    REQUIRE(field != nullptr);
    static_cast<ui::TextField*>(field)->setValue("");  // the editor starts from the field's value
    REQUIRE(shell.application->focus().focus(field));
    shell.press(Action::Confirm);
    Event text;
    text.type = Event::Type::Text;
    text.text = term;
    shell.application->handle(text);
    shell.press(Action::Confirm);
    shell.frames(5);
}
}  // namespace

TEST_CASE("search shows movies, series and episodes in their rows and remembers the search") {
    test::FakeJellyfin server;
    Shell shell;
    signIn(shell, server);
    shell.application->push(app::makeSearch(shell.session));
    shell.frames(5);
    search(shell, "movie 01");
    CHECK(shows(*shell.application, "Movies"));
    CHECK(shows(*shell.application, "Movie 010"));
    CHECK_FALSE(shows(*shell.application, "Series"));
    CHECK_FALSE(shows(*shell.application, "Episodes"));
    REQUIRE_FALSE(shell.session.settings().recentSearches.empty());
    CHECK(shell.session.settings().recentSearches.front() == "movie 01");
    CHECK(lastItemsTarget(server).find("searchTerm=movie") != std::string::npos);
    CHECK(lastItemsTarget(server).find("limit=24") != std::string::npos);
    search(shell, "pilot");
    CHECK(shows(*shell.application, "Episodes"));
    CHECK(shows(*shell.application, "Test Show"));
    CHECK_FALSE(shows(*shell.application, "Movies"));
    CHECK_FALSE(shows(*shell.application, "Movie 010"));
}

TEST_CASE("search says when nothing matches") {
    test::FakeJellyfin server;
    Shell shell;
    signIn(shell, server);
    shell.application->push(app::makeSearch(shell.session));
    shell.frames(5);
    search(shell, "zzz");
    CHECK(shows(*shell.application, "No results for \u201Czzz\u201D"));
}

TEST_CASE("recent searches show while the field is empty and search again when chosen") {
    test::FakeJellyfin server;
    Shell shell;
    signIn(shell, server);
    shell.session.settings().recentSearches = {"movie 24", "pilot"};
    shell.application->push(app::makeSearch(shell.session));
    shell.frames(5);
    CHECK(shows(*shell.application, "Recent searches"));
    pressButton(shell, "movie 24");
    shell.frames(5);
    CHECK(shows(*shell.application, "Movie 240"));
    CHECK_FALSE(shows(*shell.application, "Recent searches"));
    CHECK(shell.session.settings().recentSearches.front() == "movie 24");
}

TEST_CASE("search results are still there when coming back from an item") {
    test::FakeJellyfin server;
    Shell shell;
    signIn(shell, server);
    shell.application->push(app::makeSearch(shell.session));
    shell.frames(5);
    search(shell, "movie 01");
    shell.application->push(app::makeDetails(shell.session, bigBuckBunny()));
    shell.frames(5);
    shell.press(Action::Back);
    shell.frames(5);
    CHECK(shows(*shell.application, "Movie 010"));
}

namespace {
// the visible button or value row whose first label is `text`
ui::View* findPressable(ui::View& view, const std::string& text) {
    if (!view.visible) {
        return nullptr;
    }
    if (dynamic_cast<ui::Button*>(&view) != nullptr || dynamic_cast<ui::ValueRow*>(&view) != nullptr) {
        std::vector<std::string> labels;
        texts(view, labels);
        if (!labels.empty() && labels.front() == text) {
            return &view;
        }
    }
    for (const auto& child : view.children()) {
        if (ui::View* found = findPressable(*child, text)) {
            return found;
        }
    }
    return nullptr;
}

// the labels of the hints bar for what has the focus now
std::vector<std::string> hintLabels(Shell& shell) {
    std::vector<std::string> labels;
    for (const ui::HintItem& item : ui::hintItems(shell.application->focus().actionChain(), true, true)) {
        labels.push_back(item.label);
    }
    return labels;
}

bool hasHint(Shell& shell, const std::string& label) {
    const auto labels = hintLabels(shell);
    return std::find(labels.begin(), labels.end(), label) != labels.end();
}

void pressAnywhere(Shell& shell, const std::string& text) {
    ui::View* view = findPressable(shell.application->root(), text);
    REQUIRE_MESSAGE(view != nullptr, text);
    REQUIRE(shell.application->focus().focus(view));
    shell.press(Action::Confirm);
    shell.frames(3);
}

struct SettingsShell {
    test::FakeJellyfin server;
    Shell shell;
    SettingsShell() {
        signIn(shell, server);
        shell.application->push(app::makeSettings(shell.session));
        shell.frames(10);
    }
    ~SettingsShell() { ui::applyAccent(ui::accentPalette().front()); }
};
}  // namespace

TEST_CASE("the accent colour applies at once and is saved") {
    SettingsShell s;
    CHECK(shows(*s.shell.application, "Accent colour"));
    CHECK(shows(*s.shell.application, "Theme colour"));  // the theme's own, by default
    pressAnywhere(s.shell, "Accent colour");
    REQUIRE(s.shell.application->hasModal());
    pressAnywhere(s.shell, "Red");
    CHECK_FALSE(s.shell.application->hasModal());
    CHECK(ui::theme().accent.r == 0xE5);
    CHECK(ui::theme().accent.g == 0x48);
    CHECK(shows(*s.shell.application, "Red"));
    CHECK(app::loadSettings(s.shell.dir.path + "/settings.json").accent == "red");
}

TEST_CASE("the playback quality is saved") {
    SettingsShell s;
    CHECK(shows(*s.shell.application, "Auto (40 Mbit/s)"));
    pressAnywhere(s.shell, "Maximum playback quality");
    pressAnywhere(s.shell, "1.5 Mbit/s");
    CHECK(s.shell.session.settings().maxBitrate == 1500000);
    CHECK(shows(*s.shell.application, "1.5 Mbit/s"));
    CHECK(app::loadSettings(s.shell.dir.path + "/settings.json").maxBitrate == 1500000);
}

TEST_CASE("the play method is saved") {
    SettingsShell s;
    CHECK(shows(*s.shell.application, "Automatic"));
    pressAnywhere(s.shell, "Play method");
    pressAnywhere(s.shell, "Direct play");
    CHECK(s.shell.session.settings().playMethod == "direct");
    CHECK(shows(*s.shell.application, "Direct play"));
    CHECK(app::loadSettings(s.shell.dir.path + "/settings.json").playMethod == "direct");
    pressAnywhere(s.shell, "Play method");
    pressAnywhere(s.shell, "Server transcoding");
    CHECK(s.shell.session.settings().playMethod == "transcode");
}

TEST_CASE("a new language is saved and applies at the next start") {
    SettingsShell s;
    CHECK(shows(*s.shell.application, "System"));
    pressAnywhere(s.shell, "Language");
    pressAnywhere(s.shell, "Deutsch");
    CHECK(s.shell.session.settings().language == "de");
    CHECK(shows(*s.shell.application, "Deutsch (at next start)"));
    pressAnywhere(s.shell, "Language");
    pressAnywhere(s.shell, "System");
    CHECK(shows(*s.shell.application, "System"));
}

TEST_CASE("about shows the version and the server, and the licences page opens each licence") {
    SettingsShell s;
    CHECK(shows(*s.shell.application, core::version()));
    CHECK(shows(*s.shell.application, "Test Server \xC2\xB7 10.10.7"));
    pressAnywhere(s.shell, "Third-party licences");
    s.shell.frames(10);
    CHECK(s.shell.application->depth() == 2);
    CHECK(shows(*s.shell.application, "FFmpeg"));
    CHECK(shows(*s.shell.application, "LGPL-3.0-or-later"));
    pressAnywhere(s.shell, "FFmpeg");
    s.shell.frames(10);
    CHECK(s.shell.application->depth() == 3);
    std::vector<std::string> all;
    texts(s.shell.application->root(), all);
    bool lgpl = false;
    for (const auto& text : all) {
        lgpl = lgpl || text.find("GNU LESSER GENERAL PUBLIC LICENSE") != std::string::npos;
    }
    CHECK(lgpl);
}

TEST_CASE("the licences page opens the copyright notices, with the FreeType credit") {
    SettingsShell s;
    pressAnywhere(s.shell, "Third-party licences");
    s.shell.frames(10);
    pressAnywhere(s.shell, "Copyright notices");
    s.shell.frames(10);
    CHECK(s.shell.application->depth() == 3);
    std::vector<std::string> all;
    texts(s.shell.application->root(), all);
    bool freetype = false;
    bool fribidi = false;
    for (const auto& text : all) {
        freetype = freetype || text.find("Portions of this software are copyright \xC2\xA9 2024 The FreeType Project") !=
                                   std::string::npos;
        fribidi = fribidi || text.find("Copyright (C) 1999-2000, 2017 Dov Grobgeld") != std::string::npos;
    }
    CHECK(freetype);
    CHECK(fribidi);
}

TEST_CASE("signing out from the settings forgets the token and shows the users") {
    SettingsShell s;
    pressAnywhere(s.shell, "Sign out");
    s.shell.frames(10);
    CHECK(s.shell.storedToken().empty());
    CHECK(shows(*s.shell.application, "demo"));
}

namespace {
struct HomeShell {
    test::FakeJellyfin server;
    Shell shell;
    HomeShell() {
        signIn(shell, server);
        shell.application->replace(app::makeHome(shell.session));
        shell.frames(10);
    }
};

bool focusedIsTab(ui::Application& app, const std::string& text) {
    ui::View* focused = app.focus().focused();
    if (focused == nullptr) {
        return false;
    }
    std::vector<std::string> labels;
    texts(*focused, labels);
    return dynamic_cast<app::NavTab*>(focused) != nullptr && !labels.empty() && labels.front() == text;
}
}  // namespace

TEST_CASE("the home screen has the navigation bar and starts on its content") {
    HomeShell h;
    CHECK(shows(*h.shell.application, "Home"));
    CHECK(shows(*h.shell.application, "Search"));
    CHECK(shows(*h.shell.application, "Settings"));
    CHECK(dynamic_cast<app::ItemCard*>(h.shell.application->focus().focused()) != nullptr);
    h.shell.press(Action::Up);
    CHECK(focusedIsTab(*h.shell.application, "Home"));
    h.shell.press(Action::Down);
    CHECK(dynamic_cast<app::ItemCard*>(h.shell.application->focus().focused()) != nullptr);
}

namespace {
std::string focusedText(ui::Application& app) {
    std::vector<std::string> labels;
    if (app.focus().focused() != nullptr) {
        texts(*app.focus().focused(), labels);
    }
    return labels.empty() ? std::string() : labels.front();
}
}  // namespace

TEST_CASE("the search page keeps its field and tabs on screen while a key has the focus") {
    HomeShell h;
    for (int i = 0; i < 8; ++i) {
        h.shell.session.settings().recentSearches.push_back("search " + std::to_string(i));  // a long page
    }
    h.shell.press(Action::Up);
    h.shell.press(Action::Right);
    h.shell.press(Action::Confirm);
    h.shell.frames(5);
    REQUIRE(focusedText(*h.shell.application) == "A");
    bool found = false;
    for (ui::View* view = h.shell.application->focus().focused(); view != nullptr; view = view->parent()) {
        if (const auto* scroll = dynamic_cast<ui::VScroll*>(view)) {
            found = true;
            CHECK(scroll->scrollOffset() == doctest::Approx(0));  // seen cut on the console
        }
    }
    CHECK(found);
}

TEST_CASE("a tab replaces the screen, and back on a tab screen does nothing") {
    HomeShell h;
    h.shell.press(Action::Up);
    h.shell.press(Action::Right);
    REQUIRE(focusedIsTab(*h.shell.application, "Search"));
    h.shell.press(Action::Confirm);
    h.shell.frames(5);
    CHECK(h.shell.application->depth() == 1);
    CHECK(shows(*h.shell.application, "Recent searches") == false);  // none yet
    CHECK(focusedText(*h.shell.application) == "A");  // the keyboard first
    ui::Screen* search = h.shell.application->top();
    h.shell.press(Action::Back);
    CHECK(h.shell.application->depth() == 1);
    CHECK(h.shell.application->top() == search);
    h.shell.press(Action::Up);  // the field
    CHECK(dynamic_cast<ui::TextField*>(h.shell.application->focus().focused()) != nullptr);
    h.shell.press(Action::Up);
    h.shell.press(Action::Right);
    REQUIRE(focusedIsTab(*h.shell.application, "Settings"));
    h.shell.press(Action::Confirm);
    h.shell.frames(10);
    CHECK(shows(*h.shell.application, "Accent colour"));
    CHECK(dynamic_cast<ui::ValueRow*>(h.shell.application->focus().focused()) != nullptr);
    h.shell.press(Action::Up);
    h.shell.press(Action::Left);
    h.shell.press(Action::Left);
    REQUIRE(focusedIsTab(*h.shell.application, "Home"));
    h.shell.press(Action::Confirm);
    h.shell.frames(10);
    CHECK(dynamic_cast<app::ItemCard*>(h.shell.application->focus().focused()) != nullptr);
}

TEST_CASE("coming back to the home screen refreshes Resume without moving the focus") {
    HomeShell h;
    CHECK(h.server.count("/UserItems/Resume") == 1);
    h.shell.press(Action::Right);  // the second card of the first row
    ui::View* focused = h.shell.application->focus().focused();
    h.shell.application->push(app::makeDetails(h.shell.session, bigBuckBunny()));
    h.shell.frames(10);
    h.shell.press(Action::Back);
    h.shell.frames(10);
    CHECK(h.server.count("/UserItems/Resume") == 2);
    CHECK(h.server.count("/Shows/NextUp") == 2);
    CHECK(h.shell.application->focus().focused() == focused);
}

TEST_CASE("home rows arrive one after the other") {
    HomeShell h;  // transitions are on in unit tests; the rows were revealed when loaded
    h.shell.application->replace(app::makeHome(h.shell.session));
    h.shell.frames(2);  // load ran; the rows started their arrival
    bool arriving = false;
    std::function<void(const ui::View&)> scan = [&](const ui::View& view) {
        arriving = arriving || (view.opacity < 1 && view.shiftY > 0);
        for (const auto& child : view.children()) {
            scan(*child);
        }
    };
    scan(*h.shell.application->top());
    CHECK(arriving);
}

TEST_CASE("profiles show the users' pictures or their initial, then another user and Quick Connect") {
    test::FakeJellyfin server;
    Shell shell;
    shell.session.useServer("f1e2d3c4b5a6", server.baseUrl());
    shell.application->push(app::makeUsers(shell.session));
    shell.frames(10);
    std::vector<std::string> urls;
    imageUrls(shell.application->root(), urls);
    bool demoPicture = false;
    for (const auto& url : urls) {
        demoPicture = demoPicture || url.find("/Users/u-demo/Images/Primary?tag=img-demo") != std::string::npos;
    }
    CHECK(demoPicture);
    CHECK(shows(*shell.application, "demo"));
    CHECK(shows(*shell.application, "kids"));
    CHECK(shows(*shell.application, "K"));  // no picture: the initial
    CHECK(shows(*shell.application, "Another user"));
    CHECK(shows(*shell.application, "Quick Connect"));
    CHECK(dynamic_cast<app::ProfileCard*>(shell.application->focus().focused()) != nullptr);
    ui::View* quick = nullptr;
    std::function<void(ui::View&)> find = [&](ui::View& view) {
        if (auto* card = dynamic_cast<app::ProfileCard*>(&view)) {
            std::vector<std::string> labels;
            texts(*card, labels);
            if (!labels.empty() && labels.back() == "Quick Connect") {
                quick = card;
            }
        }
        for (const auto& child : view.children()) {
            find(*child);
        }
    };
    find(*shell.application->top());
    REQUIRE(quick != nullptr);
    REQUIRE(shell.application->focus().focus(quick));
    server.approveQuickConnect();  // the screen polls until the code is approved (inline in tests)
    shell.press(Action::Confirm);
    shell.frames(10);
    CHECK(shell.storedToken() == "tok-demo");  // signed in through Quick Connect
}

TEST_CASE("after coming back to the home screen, up still reaches the navigation bar") {
    HomeShell h;
    h.shell.application->push(app::makeDetails(h.shell.session, bigBuckBunny()));
    h.shell.frames(10);
    h.shell.press(Action::Back);
    h.shell.frames(10);
    REQUIRE(dynamic_cast<app::ItemCard*>(h.shell.application->focus().focused()) != nullptr);
    h.shell.press(Action::Up);
    CHECK(focusedIsTab(*h.shell.application, "Home"));
}

namespace {
std::vector<jellyfin::Item> albumTracks() {
    auto page = jellyfin::parseItemPage(test::readFixture("jellyfin/ts/album_tracks.json"));
    REQUIRE(page.ok());
    return page.value().items;
}

// updates the music player (as the frame loop does) until `done` or 5 s
template <typename Done>
bool pump(app::MusicPlayer& music, Done done) {
    for (int i = 0; i < 500; ++i) {
        music.update();
        if (done()) {
            return true;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    return false;
}

bool reported(const test::FakeJellyfin& server, const std::string& path, const std::string& itemId) {
    for (const auto& report : server.reports()) {
        if (report.path == path && report.body.find(R"("ItemId":")" + itemId + "\"") != std::string::npos) {
            return true;
        }
    }
    return false;
}

jellyfin::Item missingTrack(const std::string& id) {
    jellyfin::Item item;
    item.id = id;
    item.name = id;
    item.type = jellyfin::ItemType::Audio;
    return item;
}
}  // namespace

TEST_CASE("music plays an album from a track, reports it and skips to the next one") {
    test::FakeJellyfin server;
    Shell shell;
    signIn(shell, server);
    app::MusicPlayer& music = shell.session.music();
    CHECK_FALSE(music.active());
    const auto tracks = albumTracks();
    music.play(tracks, 2, false);
    CHECK(music.active());
    REQUIRE(music.status().track != nullptr);
    CHECK(music.status().track->name == "Minuit");
    CHECK(pump(music, [&] { return reported(server, "/Sessions/Playing", tracks[2].id); }));
    CHECK(server.count("/Audio/" + tracks[2].id + "/stream") >= 1);
    music.next();
    CHECK(pump(music, [&] { return reported(server, "/Sessions/Playing", tracks[3].id); }));
    CHECK(reported(server, "/Sessions/Playing/Stopped", tracks[2].id));
    CHECK(music.status().track->name == "Rétroviseur");
    music.stop();
    CHECK_FALSE(music.active());
    CHECK(reported(server, "/Sessions/Playing/Stopped", tracks[3].id));
}

TEST_CASE("the music queue is handed to the in-game music plugin as it plays, pauses and stops") {
    test::FakeJellyfin server;
    Shell shell;
    core::setDataRoot(shell.dir.path);
    const std::string file = shell.dir.path + "/game-music.txt";
    std::filesystem::remove(file);
    signIn(shell, server);
    app::MusicPlayer& music = shell.session.music();
    music.update();
    CHECK_FALSE(std::filesystem::exists(file));  // nothing played yet: the plugin keeps what it has
    const auto tracks = albumTracks();
    music.play(tracks, 1, false);
    CHECK(pump(music, [&] { return reported(server, "/Sessions/Playing", tracks[1].id); }));
    music.update();
    const auto read = [&] {
        std::ifstream in(file);
        return std::string((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    };
    std::string text = read();
    CHECK(text.rfind("emberly-game-music 1\n", 0) == 0);
    CHECK(text.find("playing 1") != std::string::npos);
    CHECK(text.find("/Audio/" + tracks[1].id + "/stream.mp3?") != std::string::npos);
    CHECK(text.find("tok-game") != std::string::npos);  // the plugin's own sign-in
    CHECK(text.find("tok-demo") == std::string::npos);  // never Emberly's
    CHECK(text.find("/Audio/" + tracks[0].id + "/") == std::string::npos);  // before the current one
    CHECK((std::filesystem::status(file).permissions() & std::filesystem::perms::others_read) !=
          std::filesystem::perms::none);
    music.togglePause();
    music.update();
    CHECK(read().find("playing 0") != std::string::npos);
    music.stop();
    music.update();
    text = read();
    CHECK(text.find("playing 0") != std::string::npos);
    CHECK(text.find("track ") == std::string::npos);
    core::setDataRoot({});
}

TEST_CASE("a track that ends hands over to the next one") {
    test::FakeJellyfin server;
    Shell shell;
    signIn(shell, server);
    app::MusicPlayer& music = shell.session.music();
    const auto tracks = albumTracks();
    music.play({tracks[0], tracks[1]}, 0, false);
    CHECK(pump(music, [&] { return reported(server, "/Sessions/Playing", tracks[1].id); }));
    CHECK(music.status().track->name == "Autoroute");
    CHECK(pump(music, [&] { return !music.active(); }));  // the queue ends after the last track
    CHECK(reported(server, "/Sessions/Playing/Stopped", tracks[1].id));
}

TEST_CASE("tracks that cannot be played are skipped; a queue of them stops") {
    test::FakeJellyfin server;
    Shell shell;
    signIn(shell, server);
    app::MusicPlayer& music = shell.session.music();
    const auto tracks = albumTracks();
    music.play({missingTrack("gone-1"), tracks[0]}, 0, false);
    CHECK(pump(music, [&] { return reported(server, "/Sessions/Playing", tracks[0].id); }));
    music.stop();
    music.play({missingTrack("gone-1"), missingTrack("gone-2")}, 0, false);
    CHECK(pump(music, [&] { return !music.active(); }));
}

TEST_CASE("switching user stops the music before the session changes") {
    test::FakeJellyfin server;
    Shell shell;
    signIn(shell, server);
    app::MusicPlayer& music = shell.session.music();
    const auto tracks = albumTracks();
    music.play(tracks, 0, false);
    CHECK(pump(music, [&] { return reported(server, "/Sessions/Playing", tracks[0].id); }));
    shell.session.forgetToken();
    CHECK_FALSE(music.active());
    CHECK(reported(server, "/Sessions/Playing/Stopped", tracks[0].id));
}

namespace {
jellyfin::Item fixtureItem(const char* fixture, const std::string& name) {
    auto page = jellyfin::parseItemPage(test::readFixture(fixture));
    REQUIRE(page.ok());
    for (const auto& item : page.value().items) {
        if (item.name == name) {
            return item;
        }
    }
    FAIL("no item " << name);
    return {};
}

jellyfin::Item musicLibrary() {
    return fixtureItem("jellyfin/ts/views_media.json", "Musique");
}

// the view named `name` under the top screen (track rows are named after their track)
ui::View* named(ui::View& view, const std::string& name) {
    if (view.name == name && view.visible) {
        return &view;
    }
    for (const auto& child : view.children()) {
        if (ui::View* found = named(*child, name)) {
            return found;
        }
    }
    return nullptr;
}

// waits for the music to play (frames with time passing)
void untilPlaying(Shell& shell) {
    for (int i = 0; i < 300 && (!shell.session.music().active() || shell.session.music().status().loading); ++i) {
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
        shell.frames(1);
    }
}
}  // namespace

TEST_CASE("a music library shows its albums, artists and playlists") {
    test::FakeJellyfin server;
    Shell shell;
    signIn(shell, server);
    shell.application->push(std::make_unique<ui::Screen>());
    shell.application->push(app::makeMusicLibrary(shell.session, musicLibrary()));
    shell.frames(10);
    CHECK(shows(*shell.application, "Aurore synthétique"));
    CHECK(shows(*shell.application, "Les Ondes Calmes"));  // the album's artist under its cover
    pressButton(shell, "Artists");
    shell.frames(10);
    CHECK(shows(*shell.application, "Kilohertz"));
    CHECK(server.count("/Artists/AlbumArtists") >= 1);
    pressButton(shell, "Playlists");
    shell.frames(10);
    CHECK(shows(*shell.application, "Soirée tests"));
}

TEST_CASE("an album lists its tracks by disc and plays from the chosen one") {
    test::FakeJellyfin server;
    Shell shell;
    signIn(shell, server);
    shell.application->push(std::make_unique<ui::Screen>());
    shell.application->push(app::makeMusicItem(shell.session, fixtureItem("jellyfin/ts/music_albums.json", "Circuit doré")));
    shell.frames(10);
    CHECK(shows(*shell.application, "Circuit doré"));
    CHECK(shows(*shell.application, "Néon"));
    CHECK(shows(*shell.application, "Disc 2"));
    CHECK(shows(*shell.application, "Rétroviseur"));
    ui::View* row = named(*shell.application->top(), "Minuit");
    REQUIRE(row != nullptr);
    REQUIRE(shell.application->focus().focus(row));
    shell.press(Action::Confirm);
    untilPlaying(shell);
    REQUIRE(shell.session.music().active());
    CHECK(shell.session.music().status().track->name == "Minuit");
    CHECK(shell.application->depth() == 3);  // Now playing on top
    CHECK(shows(*shell.application, "Minuit"));
    CHECK(shows(*shell.application, "Kilohertz"));
    CHECK(shows(*shell.application, "Up next"));
    CHECK(shows(*shell.application, "Rétroviseur"));
    shell.session.music().stop();
}

TEST_CASE("now playing skips, goes back, pauses and jumps in the queue") {
    test::FakeJellyfin server;
    Shell shell;
    signIn(shell, server);
    shell.application->push(std::make_unique<ui::Screen>());
    shell.session.music().play(albumTracks(), 0, false);
    shell.application->push(app::makeNowPlaying(shell.session));
    untilPlaying(shell);
    pressButton(shell, "Next");
    untilPlaying(shell);
    CHECK(shell.session.music().status().track->name == "Autoroute");
    CHECK(shows(*shell.application, "Autoroute"));
    pressButton(shell, "Previous");
    untilPlaying(shell);
    CHECK(shell.session.music().status().track->name == "Néon");
    pressButton(shell, "Pause");
    shell.frames(5);
    CHECK(shell.session.music().status().paused);
    CHECK(findButton(*shell.application->top(), "Play") != nullptr);
    pressButton(shell, "Repeat: off");
    CHECK(shell.session.music().queue().repeat() == player::Repeat::All);
    CHECK(shows(*shell.application, "Repeat: all"));
    ui::View* upcoming = named(*shell.application->top(), "Rétroviseur");
    REQUIRE(upcoming != nullptr);
    REQUIRE(shell.application->focus().focus(upcoming));
    shell.press(Action::Left);  // back to the controls from any track of the list (seen stuck on the console)
    CHECK(focusedText(*shell.application).rfind("Volume", 0) == 0);
    REQUIRE(shell.application->focus().focus(upcoming));
    shell.press(Action::Confirm);
    untilPlaying(shell);
    CHECK(shell.session.music().status().track->name == "Rétroviseur");
    shell.press(Action::R1);
    untilPlaying(shell);
    CHECK(shell.session.music().status().track->name == "Chrome");
    pressButton(shell, "Stop");
    shell.frames(5);
    CHECK_FALSE(shell.session.music().active());
    CHECK(shell.application->depth() == 1);  // nothing left to show: back
}

TEST_CASE("the navigation bar shows the music playing and opens now playing") {
    test::FakeJellyfin server;
    Shell shell;
    signIn(shell, server);
    shell.session.music().play(albumTracks(), 1, false);
    shell.application->replace(app::makeHome(shell.session));
    shell.frames(10);
    ui::View* chip = named(*shell.application->top(), "now playing");
    REQUIRE(chip != nullptr);
    CHECK(shows(*shell.application, "Autoroute"));
    REQUIRE(shell.application->focus().focus(chip));
    shell.press(Action::Confirm);
    shell.frames(5);
    CHECK(shell.application->depth() == 2);
    CHECK(shows(*shell.application, "Up next"));
    shell.session.music().stop();
    shell.press(Action::Back);
    shell.frames(5);
    CHECK(named(*shell.application->top(), "now playing") == nullptr);  // hidden once the music stopped
}

TEST_CASE("the chip that keeps the focus after the music ends does not open an empty screen") {
    test::FakeJellyfin server;
    Shell shell;
    signIn(shell, server);
    shell.session.music().play(albumTracks(), 1, false);
    shell.application->replace(app::makeHome(shell.session));
    shell.frames(10);
    ui::View* chip = named(*shell.application->top(), "now playing");
    REQUIRE(chip != nullptr);
    REQUIRE(shell.application->focus().focus(chip));
    shell.session.music().stop();
    shell.frames(5);
    shell.press(Action::Confirm);
    shell.frames(5);
    CHECK(shell.application->depth() == 1);
}

TEST_CASE("a collection opens as a library of its own items") {
    test::FakeJellyfin server;
    Shell shell;
    signIn(shell, server);
    jellyfin::Item collection;
    collection.id = "bs-1";
    collection.type = jellyfin::ItemType::BoxSet;
    collection.name = "Trilogie";
    app::openItem(shell.session, collection);
    shell.frames(5);
    bool listed = false;
    for (const auto& request : server.requests()) {
        listed = listed || (request.target.find("parentId=bs-1") != std::string::npos &&
                            request.target.find("recursive=false") != std::string::npos);
    }
    CHECK(listed);
}

TEST_CASE("a playlist of videos opens as a library, a playlist of music as music") {
    test::FakeJellyfin server;
    Shell shell;
    signIn(shell, server);
    jellyfin::Item playlist;
    playlist.id = "pl-video";
    playlist.type = jellyfin::ItemType::Playlist;
    playlist.mediaType = "Video";
    app::openItem(shell.session, playlist);
    shell.frames(5);
    bool listed = false;
    for (const auto& request : server.requests()) {
        listed = listed || request.target.find("parentId=pl-video") != std::string::npos;
    }
    CHECK(listed);
    CHECK_FALSE(shows(*shell.application, "Shuffle"));
}

TEST_CASE("starting a video stops the music first") {
    Playing p;
    p.shell.session.music().play(albumTracks(), 0, false);
    untilPlaying(p.shell);
    p.shell.application->push(app::makePlayer(p.shell.session, episode(), 0));
    p.frames(10);
    CHECK_FALSE(p.shell.session.music().active());
    int stopped = -1;
    int videoInfo = -1;
    const auto requests = p.server.requests();
    for (std::size_t i = 0; i < requests.size(); ++i) {
        if (requests[i].path == "/Sessions/Playing/Stopped" && stopped < 0) {
            stopped = static_cast<int>(i);
        }
        if (requests[i].path == "/Items/e-1/PlaybackInfo" && videoInfo < 0) {
            videoInfo = static_cast<int>(i);
        }
    }
    CHECK(stopped >= 0);
    CHECK(stopped < videoInfo);
    p.shell.press(Action::Back);
}

TEST_CASE("home shows music as square covers and no latest row for Live TV") {
    test::FakeJellyfin server;
    server.showMediaViews();
    Shell shell;
    signIn(shell, server);
    shell.application->replace(app::makeHome(shell.session));
    shell.frames(10);
    CHECK(shows(*shell.application, "Musique"));
    CHECK_FALSE(shows(*shell.application, "Latest in Live TV"));
    CHECK(shows(*shell.application, "Latest in Musique"));
    bool square = false;
    std::function<void(const ui::View&)> scan = [&](const ui::View& view) {
        if (const auto* card = dynamic_cast<const app::ItemCard*>(&view)) {
            const ui::Size size = app::cardSize(app::CardShape::Square);
            square = square || (card->frame.width == doctest::Approx(size.width) &&
                                card->frame.height == doctest::Approx(size.height));
        }
        for (const auto& child : view.children()) {
            scan(*child);
        }
    };
    scan(*shell.application->top());
    CHECK(square);
}

namespace {
// signed in on a fake server with Live TV; the guide's clock is 2026-10-16 21:45 in Paris (UTC+2)
struct TvShell {
    test::FakeJellyfin server;
    Shell shell;
    TvShell() {
        server.showMediaViews();
        signIn(shell, server);
        shell.session.fixedNow = jellyfin::parseUtc("2026-10-16T19:45:00Z");
        shell.session.fixedUtcOffset = 120;
        shell.application->push(std::make_unique<ui::Screen>());
    }
    void openLiveTv() {
        shell.application->push(app::makeLiveTv(shell.session, fixtureItem("jellyfin/ts/views_media.json", "Live TV")));
        shell.frames(10);
    }
    int requests(const std::string& method, const std::string& path) const { return requestsTo(server, method, path); }
};
}  // namespace

TEST_CASE("Live TV lists the channels with the programme on now") {
    TvShell tv;
    tv.openLiveTv();
    CHECK(shows(*tv.shell.application, "Playfin Info"));
    CHECK(shows(*tv.shell.application, "Playfin Sport"));
    CHECK(shows(*tv.shell.application, "21:30 \xE2\x80\x93 22:30 \xC2\xB7 Le point du jour"));
    CHECK(dynamic_cast<ui::Button*>(tv.shell.application->focus().focused()) == nullptr);  // a channel first
}

TEST_CASE("the guide lists a channel's programmes by day and records a later one") {
    TvShell tv;
    tv.openLiveTv();
    pressButton(tv.shell, "Guide");
    tv.shell.frames(10);
    CHECK(tv.server.count("/LiveTv/Programs") >= 1);
    CHECK(shows(*tv.shell.application, "Today"));
    CHECK(shows(*tv.shell.application, "Tomorrow"));
    CHECK(shows(*tv.shell.application, "Live"));  // the programme on now
    ui::View* later = named(*tv.shell.application->top(), "Le journal");
    REQUIRE(later != nullptr);
    REQUIRE(tv.shell.application->focus().focus(later));
    tv.shell.press(Action::Confirm);
    REQUIRE(tv.shell.application->hasModal());
    CHECK(shows(*tv.shell.application, "Record"));
    pressAnywhere(tv.shell, "Record");
    CHECK(tv.server.timerBody().find(R"("ProgramId")") != std::string::npos);
    CHECK_FALSE(tv.shell.application->hasModal());
}

TEST_CASE("the guide's channels scroll, however many there are") {
    TvShell tv;
    tv.openLiveTv();
    pressButton(tv.shell, "Guide");
    tv.shell.frames(10);
    ui::View* row = named(*tv.shell.application->top(), "channel Playfin Info");
    REQUIRE(row != nullptr);
    bool scrolled = false;
    for (ui::View* view = row->parent(); view != nullptr; view = view->parent()) {
        scrolled = scrolled || dynamic_cast<ui::VScroll*>(view) != nullptr;
    }
    CHECK(scrolled);
}

TEST_CASE("recordings list the scheduled ones, which can be cancelled") {
    TvShell tv;
    tv.openLiveTv();
    pressButton(tv.shell, "Recordings");
    tv.shell.frames(10);
    CHECK(shows(*tv.shell.application, "No recordings yet."));
    CHECK(shows(*tv.shell.application, "Scheduled"));
    ui::View* timer = named(*tv.shell.application->top(), "Reportage");
    REQUIRE(timer != nullptr);
    REQUIRE(tv.shell.application->focus().focus(timer));
    tv.shell.press(Action::Confirm);
    pressAnywhere(tv.shell, "Cancel the recording");
    CHECK(tv.requests("DELETE", "/LiveTv/Timers/0b4eabd5708f3dc71f2c03c524916899") == 1);
}

TEST_CASE("home shows what is on TV now when the server has Live TV") {
    TvShell tv;
    tv.shell.application->replace(app::makeHome(tv.shell.session));
    tv.shell.frames(10);
    CHECK(shows(*tv.shell.application, "On TV now"));
    CHECK(shows(*tv.shell.application, "Tennis"));
    CHECK(tv.server.count("/LiveTv/Programs/Recommended") == 1);
}

namespace {
jellyfin::Item channel(const std::string& name) { return fixtureItem("jellyfin/ts/livetv_channels.json", name); }

const char* const kLiveStreamId =
    "e2329f4997b378e64ccf8fa396deb76e_af999c25a00715699361240d4c6c7a53_5d3aff9566faa64d7ae0e237d2d7499c";
}  // namespace

TEST_CASE("a channel plays live through the server, cannot be sought and closes its live stream once") {
    Playing p;
    p.server.showMediaViews();
    p.shell.session.fixedNow = jellyfin::parseUtc("2026-10-16T19:45:00Z");
    p.shell.session.fixedUtcOffset = 120;
    p.shell.application->push(app::makePlayer(p.shell.session, channel("Playfin Info"), 0));
    p.frames(10);
    CHECK(p.server.playbackInfoBody().find(R"("AutoOpenLiveStream":true)") != std::string::npos);
    REQUIRE(p.shell.application->videoSource() != nullptr);
    CHECK(shows(*p.shell.application, "Playfin Info \xC2\xB7 Le point du jour"));
    CHECK(shows(*p.shell.application, "21:30 \xE2\x80\x93 22:30"));
    p.shell.press(Action::Right);  // no seeking in a live channel: the bar keeps the programme's times
    p.frames(5);
    CHECK(shows(*p.shell.application, "21:30 \xE2\x80\x93 22:30"));
    p.shell.press(Action::Back);
    p.frames(5);
    CHECK(p.shell.application->depth() == 1);
    CHECK(requestsTo(p.server, "POST", "/LiveStreams/Close") == 1);
    CHECK(p.server.last().target.find(kLiveStreamId) != std::string::npos);
}

TEST_CASE("a channel's own stream plays without the server's relay, and without the Jellyfin header") {
    Playing p;
    p.server.showMediaViews();
    p.shell.application->push(app::makePlayer(p.shell.session, channel("Playfin Info"), 0));
    p.frames(10);
    REQUIRE(p.shell.application->videoSource() != nullptr);
    // HLS: the player follows the playlist to its segment (references are refused for any other file)
    for (int i = 0; i < 300 && p.server.count("/iptv/ch1/clip.ts") == 0; ++i) {
        p.frames(1);
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    int direct = 0;
    for (const auto& seen : p.server.requests()) {
        if (seen.path.rfind("/iptv/ch1/", 0) == 0) {
            ++direct;
            CHECK(seen.authorization.empty());  // the token never goes to the tuner's host
        }
        CHECK(seen.path.find("master.m3u8") == std::string::npos);  // no relay
    }
    CHECK(direct > 0);
    CHECK(p.server.count("/iptv/ch1/clip.ts") > 0);
    p.shell.press(Action::Back);
    p.frames(5);
    CHECK(requestsTo(p.server, "POST", "/LiveStreams/Close") == 1);  // opened by PlaybackInfo, closed all the same
}

TEST_CASE("a channel whose own stream cannot be reached plays through the server's relay") {
    Playing p;
    p.server.showMediaViews();
    p.server.setLiveSource("http://127.0.0.1:9/live");  // nothing listens there
    p.shell.application->push(app::makePlayer(p.shell.session, channel("Playfin Info"), 0));
    p.frames(20);
    REQUIRE(p.shell.application->videoSource() != nullptr);
    bool relayed = false;
    for (const auto& seen : p.server.requests()) {
        relayed = relayed || seen.path.find("master.m3u8") != std::string::npos;
    }
    CHECK(relayed);
    bool segment = false;  // the relay is HLS too: its segment is reached
    for (int i = 0; i < 300 && !segment; ++i) {
        p.frames(1);
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
        for (const auto& seen : p.server.requests()) {
            segment = segment || seen.path.find("/clip.ts") != std::string::npos;
        }
    }
    CHECK(segment);
    CHECK_FALSE(shows(*p.shell.application, "This video cannot be played"));
    p.shell.press(Action::Back);
}

TEST_CASE("R1 and L1 change channel in the live player") {
    Playing p;
    p.server.showMediaViews();
    p.shell.application->push(app::makePlayer(p.shell.session, channel("Playfin Info"), 0));
    p.frames(10);
    p.shell.press(Action::R1);
    p.frames(10);
    CHECK(p.shell.application->depth() == 2);
    CHECK(shows(*p.shell.application, "Playfin Sport \xC2\xB7 Tennis"));
    CHECK(requestsTo(p.server, "POST", "/LiveStreams/Close") == 1);  // the first channel's stream
    CHECK(p.server.count("/Items/" + channel("Playfin Sport").id + "/PlaybackInfo") == 1);
    p.shell.press(Action::L1);
    p.frames(10);
    CHECK(shows(*p.shell.application, "Playfin Info \xC2\xB7 Le point du jour"));
    p.shell.press(Action::L1);  // wraps to the last channel
    p.frames(10);
    CHECK(shows(*p.shell.application, "Playfin Cin\xC3\xA9ma \xC2\xB7 Court m\xC3\xA9trage"));
    p.shell.press(Action::Back);
}

TEST_CASE("a programme on now opens its channel with the channel's name") {
    Playing p;
    p.server.showMediaViews();
    const jellyfin::Item tennis = fixtureItem("jellyfin/ts/livetv_airing.json", "Tennis");
    app::openItem(p.shell.session, tennis);
    p.frames(10);
    CHECK(shows(*p.shell.application, "Playfin Sport \xC2\xB7 Tennis"));
    p.shell.press(Action::Back);
}

TEST_CASE("profiles also offer the users saved on this console that the server does not list") {
    test::FakeJellyfin server;
    Shell shell;
    shell.remember(server.baseUrl(), "tok-demo");
    auto& stored = jellyfin::upsertServer(shell.session.data(), "f1e2d3c4b5a6");
    auto& hidden = jellyfin::upsertUser(stored, "u-hidden");
    hidden.name = "hidden user";
    hidden.token = "tok-demo";
    REQUIRE(shell.session.save());
    shell.session.useServer("f1e2d3c4b5a6", server.baseUrl());
    shell.application->push(app::makeUsers(shell.session));
    shell.frames(10);
    CHECK(shows(*shell.application, "hidden user"));
    CHECK(shows(*shell.application, "demo"));
    int listed = 0;
    std::function<void(ui::View&)> count = [&](ui::View& view) {
        if (dynamic_cast<app::ProfileCard*>(&view) != nullptr) {
            std::vector<std::string> labels;
            texts(view, labels);
            listed += !labels.empty() && labels.back() == "demo" ? 1 : 0;
        }
        for (const auto& child : view.children()) {
            count(*child);
        }
    };
    count(*shell.application->top());
    CHECK(listed == 1);  // a saved user the server lists is shown once
    ui::View* card = nullptr;
    std::function<void(ui::View&)> find = [&](ui::View& view) {
        if (dynamic_cast<app::ProfileCard*>(&view) != nullptr) {
            std::vector<std::string> labels;
            texts(view, labels);
            if (!labels.empty() && labels.back() == "hidden user") {
                card = &view;
            }
        }
        for (const auto& child : view.children()) {
            find(*child);
        }
    };
    find(*shell.application->top());
    REQUIRE(card != nullptr);
    REQUIRE(shell.application->focus().focus(card));
    shell.press(Action::Confirm);
    shell.frames(10);
    CHECK(shell.session.data().lastUserId == "u-hidden");
    CHECK(shell.application->depth() == 1);  // signed in with the saved token: home
}

TEST_CASE("player menu: the volume and the picture, kept for the next videos; the bar says when it ends") {
    Playing p;
    jellyfin::Item alone = episode();
    alone.seriesId.clear();
    p.shell.application->push(app::makePlayer(p.shell.session, alone, 0));
    p.frames(10);
    CHECK(showsSomewhere(*p.shell.application, "Ends at "));
    p.shell.press(Action::Options);
    pressAnywhere(p.shell, "Volume: 100%");
    p.frames(3);
    REQUIRE(p.shell.application->hasModal());
    pressAnywhere(p.shell, "60 %");
    p.frames(2);
    CHECK(p.shell.session.settings().volume == 60);
    p.shell.press(Action::Options);
    pressAnywhere(p.shell, "Picture");
    p.frames(3);
    pressAnywhere(p.shell, "Fill the screen");
    p.frames(2);
    CHECK(p.shell.session.settings().pictureFit == "fill");
    CHECK(p.shell.application->videoSource()->videoLayer().fit == platform::VideoFit::Fill);
    const app::Settings saved = app::loadSettings(p.shell.dir.path + "/settings.json");
    CHECK(saved.volume == 60);
    CHECK(saved.pictureFit == "fill");
    p.shell.press(Action::Back);
}

TEST_CASE("details: the version's quality, when it ends, the director, another version, the cast") {
    Playing p;
    jellyfin::Item movie;
    movie.id = "m-1";
    movie.type = jellyfin::ItemType::Movie;
    p.shell.session.fixedNow = jellyfin::parseUtc("2026-10-16T19:45:00Z");
    p.shell.session.fixedUtcOffset = 120;
    p.shell.application->push(app::makeDetails(p.shell.session, movie));
    p.frames(10);
    CHECK(shows(*p.shell.application, "4K"));
    CHECK(shows(*p.shell.application, "HDR10"));
    CHECK(shows(*p.shell.application, "5.1"));
    CHECK(shows(*p.shell.application, "Ends at 21:52"));
    CHECK(shows(*p.shell.application, "Directed by Sacha Goedegebure"));
    CHECK(shows(*p.shell.application, "Cast and crew"));
    CHECK(shows(*p.shell.application, "Frank Bunny"));
    CHECK(shows(*p.shell.application, "Big Buck Bunny"));  // the role under the actor
    pressAnywhere(p.shell, "Version: Big Buck Bunny 4K");
    REQUIRE(p.shell.application->hasModal());
    pressAnywhere(p.shell, "Big Buck Bunny 1080p");
    p.frames(2);
    CHECK(shows(*p.shell.application, "1080p"));
    CHECK_FALSE(shows(*p.shell.application, "4K"));
    pressAnywhere(p.shell, "Resume (2:00)");
    p.frames(10);
    CHECK(p.server.playbackInfoBody().find(R"("MediaSourceId":"ms-2")") != std::string::npos);
    p.shell.press(Action::Back);
}

TEST_CASE("a person from the cast: their films and series on the server") {
    Playing p;
    jellyfin::Item movie;
    movie.id = "m-1";
    movie.type = jellyfin::ItemType::Movie;
    p.shell.application->push(app::makeDetails(p.shell.session, movie));
    p.frames(10);
    ui::View* card = nullptr;
    std::function<void(ui::View&)> find = [&](ui::View& view) {
        if (auto* c = dynamic_cast<app::ItemCard*>(&view); c != nullptr && card == nullptr) {
            std::vector<std::string> labels;
            texts(view, labels);
            if (!labels.empty() && labels.front() == "Frank Bunny") {
                card = c;
            }
        }
        for (const auto& child : view.children()) {
            find(*child);
        }
    };
    find(*p.shell.application->top());
    REQUIRE(card != nullptr);
    REQUIRE(p.shell.application->focus().focus(card));
    p.shell.press(Action::Confirm);
    p.frames(10);
    CHECK(p.shell.application->depth() == 3);
    CHECK(shows(*p.shell.application, "Movies"));
    CHECK(shows(*p.shell.application, "Series"));
    CHECK(shows(*p.shell.application, "Test Show"));
    bool asked = false;
    for (const auto& request : p.server.requests()) {
        asked = asked || request.target.find("personIds=p-1") != std::string::npos;
    }
    CHECK(asked);
}

TEST_CASE("library: ← in the first column jumps to a letter, the pages up to it are loaded") {
    test::FakeJellyfin server;
    Shell shell;
    signIn(shell, server);
    shell.application->push(std::make_unique<ui::Screen>());
    shell.application->push(app::makeLibrary(shell.session, moviesLibrary()));
    shell.frames(10);
    REQUIRE(dynamic_cast<const app::ItemCard*>(shell.application->focus().focused()) != nullptr);
    shell.press(Action::Left);
    REQUIRE(shell.application->hasModal());
    CHECK(shows(*shell.application, "Go to letter"));
    pressAnywhere(shell, "N");  // every name is "Movie …": all 250 come before N, the last one is focused
    shell.frames(10);
    CHECK_FALSE(shell.application->hasModal());
    std::vector<std::string> labels;
    texts(*shell.application->focus().focused(), labels);
    REQUIRE_FALSE(labels.empty());
    CHECK(labels.front() == "Movie 249");
    bool counted = false;
    for (const auto& request : server.requests()) {
        counted = counted || (request.target.find("nameLessThan=N") != std::string::npos &&
                              request.target.find("limit=0") != std::string::npos);
    }
    CHECK(counted);
}

TEST_CASE("library: \\u25b3 on a card opens a quick look; its details arrive; it opens the details") {
    Playing p;
    jellyfin::Item library;
    library.id = "lib-movies";
    library.name = "Movies";
    library.type = jellyfin::ItemType::CollectionFolder;
    library.collectionType = "movies";
    p.shell.application->push(app::makeLibrary(p.shell.session, library));
    p.frames(10);
    REQUIRE(p.shell.application->focus().focused() != nullptr);
    p.shell.press(Action::Options);
    p.frames(3);
    REQUIRE(p.shell.application->hasModal());
    CHECK(shows(*p.shell.application, "Open"));
    p.shell.press(Action::Back);
    CHECK_FALSE(p.shell.application->hasModal());
}

TEST_CASE("software update: a newer version shows in the settings, its package downloads and is checked") {
    SettingsShell s;
    test::FakeJellyfin github(test::TlsMode::CaSigned);
    const std::string package(150000, 'k');
    github.publishRelease("9.0.0", package);
    s.shell.session.updateUrl = github.baseUrl() + "/github/latest";
    core::setDataRoot(s.shell.dir.path);
    s.shell.session.checkForUpdate();
    CHECK(s.shell.session.update.has_value());
    s.shell.application->replace(app::makeSettings(s.shell.session));
    s.shell.frames(5);
    CHECK(shows(*s.shell.application, "Version 9.0.0 available"));
    pressAnywhere(s.shell, "Software update");
    REQUIRE(s.shell.application->hasModal());
    pressAnywhere(s.shell, "Download");
    s.shell.frames(5);
    CHECK(shows(*s.shell.application, "Ready to install"));
    const std::string path = s.shell.dir.path + "/pkg/Playfin-9.0.0.pkg";
    REQUIRE(std::filesystem::exists(path));
    CHECK(std::filesystem::file_size(path) == package.size());
    s.shell.press(Action::Back);
    core::setDataRoot({});
}

TEST_CASE("software update: a banner at the top of the settings, focused first, downloads the package") {
    SettingsShell s;
    test::FakeJellyfin github(test::TlsMode::CaSigned);
    github.publishRelease("9.0.0", std::string(150000, 'k'));
    s.shell.session.updateUrl = github.baseUrl() + "/github/latest";
    core::setDataRoot(s.shell.dir.path);
    s.shell.session.checkForUpdate();
    s.shell.application->replace(app::makeSettings(s.shell.session));
    s.shell.frames(5);
    CHECK(shows(*s.shell.application, "Emberly 9.0.0 is available"));
    const ui::View* focused = s.shell.application->focus().focused();
    REQUIRE(focused != nullptr);
    CHECK(focused->name == "update banner");
    s.shell.press(Action::Confirm);
    s.shell.frames(3);
    REQUIRE(s.shell.application->hasModal());
    pressAnywhere(s.shell, "Download");
    s.shell.frames(5);
    REQUIRE(s.shell.application->hasModal());  // how to install it
    s.shell.press(Action::Confirm);
    s.shell.frames(3);
    CHECK(shows(*s.shell.application, ui::tr("settings.update.banner_ready")));
    // its longer text wraps beside "Ready to install" and the banner grows to hold its lines
    const ui::View* banner = nullptr;
    std::vector<const ui::View*> pending{&s.shell.application->root()};
    while (!pending.empty() && banner == nullptr) {
        const ui::View* view = pending.back();
        pending.pop_back();
        if (view->name == "update banner") {
            banner = view;
        }
        for (const auto& child : view->children()) {
            pending.push_back(child.get());
        }
    }
    REQUIRE(banner != nullptr);
    const ui::Rect box = banner->absoluteFrame();
    pending = {banner};
    while (!pending.empty()) {
        const ui::View* view = pending.back();
        pending.pop_back();
        for (const auto& child : view->children()) {
            pending.push_back(child.get());
        }
        if (const auto* label = dynamic_cast<const ui::Label*>(view)) {  // its lines, as drawn
            const ui::Rect at = label->absoluteFrame();
            const float drawn = static_cast<float>(label->lines().size()) * label->style.size * 1.25f;
            CHECK(at.y + std::max(at.height, drawn) <= box.y + box.height - banner->padding.bottom + 0.01f);
        }
    }
    CHECK(std::filesystem::exists(s.shell.dir.path + "/pkg/Playfin-9.0.0.pkg"));
    s.shell.press(Action::Confirm);  // the banner again: how to install it, nothing downloaded twice
    s.shell.frames(3);
    CHECK(s.shell.application->hasModal());
    CHECK(shows(*s.shell.application, "OK"));
    s.shell.press(Action::Back);
    core::setDataRoot({});
}

TEST_CASE("software update: no banner when Playfin is up to date") {
    SettingsShell s;
    CHECK_FALSE(s.shell.session.update.has_value());
    CHECK_FALSE(showsSomewhere(*s.shell.application, "is available"));
}

TEST_CASE("software update: nothing newer, the settings say Playfin is up to date") {
    SettingsShell s;
    test::FakeJellyfin github(test::TlsMode::CaSigned);
    github.publishRelease("0.9.0", "old");
    s.shell.session.updateUrl = github.baseUrl() + "/github/latest";
    s.shell.application->replace(app::makeSettings(s.shell.session));
    s.shell.frames(5);
    pressAnywhere(s.shell, "Software update");
    s.shell.frames(3);
    CHECK_FALSE(s.shell.session.update.has_value());
    CHECK(shows(*s.shell.application, "Emberly is up to date"));
}

TEST_CASE("software update: GitHub out of reach, pressing the row says so") {
    SettingsShell s;
    s.shell.session.updateUrl = "https://127.0.0.1:9/github/latest";  // nothing listens there
    s.shell.application->replace(app::makeSettings(s.shell.session));
    s.shell.frames(5);
    pressAnywhere(s.shell, "Software update");
    s.shell.frames(3);
    CHECK_FALSE(s.shell.session.update.has_value());
    CHECK(s.shell.application->toastText() == ui::tr("settings.update.unreachable"));
    CHECK(shows(*s.shell.application, "Check now"));  // may be asked again
}

TEST_CASE("home: the header shows the date and time; the libraries follow the order chosen in the settings") {
    SettingsShell s;
    s.shell.session.fixedNow = jellyfin::parseUtc("2026-10-16T19:45:00Z");
    s.shell.session.fixedUtcOffset = 120;
    pressAnywhere(s.shell, "Order of the libraries");
    s.shell.frames(5);
    std::vector<std::string> before;
    texts(*s.shell.application->top(), before);
    pressAnywhere(s.shell, "Shows");  // takes it
    s.shell.frames(2);
    s.shell.press(Action::Up);        // moves it above Movies
    s.shell.frames(2);
    s.shell.press(Action::Confirm);   // puts it down
    s.shell.frames(2);
    REQUIRE(s.shell.session.settings().libraryOrder.size() >= 2);
    CHECK(s.shell.session.settings().libraryOrder[0] == "lib-shows");
    s.shell.application->replace(app::makeHome(s.shell.session));
    s.shell.frames(10);
    CHECK(shows(*s.shell.application, "Friday 16 \xC2\xB7 21:45"));
    bool showsFirst = false;
    bool moviesSeen = false;
    std::function<void(ui::View&)> walk = [&](ui::View& view) {
        if (auto* card = dynamic_cast<app::ItemCard*>(&view)) {
            std::vector<std::string> labels;
            texts(view, labels);
            if (!labels.empty() && labels.front() == "Shows" && !moviesSeen) {
                showsFirst = true;
            }
            moviesSeen = moviesSeen || (!labels.empty() && labels.front() == "Movies");
            (void)card;
        }
        for (const auto& child : view.children()) {
            walk(*child);
        }
    };
    walk(*s.shell.application->top());
    CHECK(showsFirst);
}

TEST_CASE("search: people are found too; R2 narrows the results to one kind, L2 goes back") {
    test::FakeJellyfin server;
    Shell shell;
    signIn(shell, server);
    shell.application->push(app::makeSearch(shell.session));
    shell.frames(5);
    search(shell, "frank");
    CHECK(shows(*shell.application, "People"));
    CHECK(shows(*shell.application, "Frank Bunny"));
    CHECK(showsSomewhere(*shell.application, "Results: Everything"));
    for (int i = 0; i < 4; ++i) {
        shell.press(Action::R2);  // Movies, Series, Episodes, People
    }
    shell.frames(5);
    CHECK(showsSomewhere(*shell.application, "Results: People"));
    CHECK(shows(*shell.application, "Frank Bunny"));
    CHECK_FALSE(shows(*shell.application, "Movies"));
    for (int i = 0; i < 4; ++i) {
        shell.press(Action::L2);
    }
    shell.frames(5);
    CHECK(showsSomewhere(*shell.application, "Results: Everything"));
}

namespace {
// the item card whose first label is `title`
app::ItemCard* findItemCard(ui::View& view, const std::string& title) {
    if (auto* card = dynamic_cast<app::ItemCard*>(&view)) {
        std::vector<std::string> labels;
        texts(view, labels);
        if (!labels.empty() && labels.front() == title) {
            return card;
        }
    }
    for (const auto& child : view.children()) {
        if (app::ItemCard* found = findItemCard(*child, title)) {
            return found;
        }
    }
    return nullptr;
}
}  // namespace

TEST_CASE("music: the genres and the songs tabs (R2); a genre lists its albums; a song plays with the next ones") {
    test::FakeJellyfin server;
    Shell shell;
    signIn(shell, server);
    shell.application->push(std::make_unique<ui::Screen>());
    shell.application->push(app::makeMusicLibrary(shell.session, musicLibrary()));
    shell.frames(10);
    pressButton(shell, "Genres");
    shell.frames(10);
    CHECK(shows(*shell.application, "Synthwave"));
    CHECK(server.count("/MusicGenres") >= 1);
    auto* card = findItemCard(*shell.application->top(), "Synthwave");
    REQUIRE(card != nullptr);
    REQUIRE(shell.application->focus().focus(card));
    shell.press(Action::Confirm);
    shell.frames(10);
    CHECK(shell.application->depth() == 3);
    CHECK(shows(*shell.application, "Aurore synthétique"));
    bool byGenre = false;
    for (const auto& request : server.requests()) {
        byGenre = byGenre || request.target.find("genreIds=g-synth") != std::string::npos;
    }
    CHECK(byGenre);
    shell.press(Action::Back);
    shell.frames(5);
    shell.press(Action::R2);  // Genres -> Songs
    shell.frames(10);
    auto* song = findItemCard(*shell.application->top(), "Néon");
    REQUIRE(song != nullptr);
    REQUIRE(shell.application->focus().focus(song));
    shell.press(Action::Confirm);
    untilPlaying(shell);
    CHECK(shell.session.music().active());
    CHECK(shell.session.music().queue().items().size() > 1);
    shell.session.music().stop();
}

TEST_CASE("Live TV: a channel made a favourite with \\u25b3, the favourites and the recently watched (R2)") {
    TvShell tv;
    tv.openLiveTv();
    CHECK(showsSomewhere(*tv.shell.application, "Channels: All"));
    ui::View* sport = named(*tv.shell.application->top(), "Playfin Sport");
    REQUIRE(sport != nullptr);
    REQUIRE(tv.shell.application->focus().focus(sport));
    tv.shell.press(Action::Options);
    tv.shell.frames(5);
    CHECK(tv.requests("POST", "/UserFavoriteItems/b70fcc93046e175d801feabfe8d97acd") == 1);
    tv.shell.press(Action::R2);  // Favourites
    tv.shell.frames(5);
    CHECK(showsSomewhere(*tv.shell.application, "Channels: Favourites"));
    CHECK(shows(*tv.shell.application, "\xE2\x99\xA5 Playfin Sport"));
    CHECK_FALSE(shows(*tv.shell.application, "Playfin Info"));
    ui::View* favourite = named(*tv.shell.application->top(), "Playfin Sport");
    REQUIRE(favourite != nullptr);
    REQUIRE(tv.shell.application->focus().focus(favourite));
    tv.shell.press(Action::Confirm);  // watched: it becomes the most recent
    tv.shell.frames(5);
    REQUIRE_FALSE(tv.shell.session.settings().recentChannels.empty());
    CHECK(tv.shell.session.settings().recentChannels.front() == "b70fcc93046e175d801feabfe8d97acd");
    tv.shell.press(Action::Back);
}

TEST_CASE("downloads: a film downloaded from its page, listed, played from the console, deleted") {
    Playing p;
    core::setDataRoot(p.shell.dir.path);
    jellyfin::Item movie;
    movie.id = "m-1";
    movie.type = jellyfin::ItemType::Movie;
    p.shell.application->push(app::makeDetails(p.shell.session, movie));
    p.frames(10);
    pressAnywhere(p.shell, "Download");
    p.frames(5);
    const auto* entry = p.shell.session.downloads().find("m-1");
    REQUIRE(entry != nullptr);
    CHECK(entry->state == app::Downloads::State::Done);
    CHECK(shows(*p.shell.application, "\xE2\x9C\x93 Downloaded"));
    const auto file = p.shell.session.downloads().localFile("m-1");
    REQUIRE(file.has_value());
    CHECK(std::filesystem::file_size(*file) == std::filesystem::file_size(test::fixturePath("media/clip.mp4")));
    CHECK(file->find(p.shell.dir.path + "/downloads/") == 0);  // inside the data folder, nowhere else
    // played from the console: no PlaybackInfo asked for
    const int asked = p.server.count("/Items/m-1/PlaybackInfo");
    p.shell.application->push(app::makeDownloads(p.shell.session));
    p.frames(5);
    CHECK(showsSomewhere(*p.shell.application, "Downloaded \xC2\xB7"));
    p.shell.press(Action::Confirm);
    p.frames(10);
    CHECK(p.shell.application->videoSource() != nullptr);
    CHECK(p.server.count("/Items/m-1/PlaybackInfo") == asked);
    p.shell.press(Action::Options);  // its sound and picture can be changed too
    REQUIRE(p.shell.application->hasModal());
    CHECK(showsSomewhere(*p.shell.application, "Volume: "));
    CHECK(showsSomewhere(*p.shell.application, "Picture"));
    p.shell.press(Action::Back);
    p.frames(2);
    p.shell.press(Action::Back);
    p.frames(5);
    p.shell.press(Action::Options);  // delete
    p.frames(3);
    REQUIRE(p.shell.application->hasModal());
    pressAnywhere(p.shell, "Delete");
    p.frames(3);
    CHECK(p.shell.session.downloads().find("m-1") == nullptr);
    CHECK_FALSE(std::filesystem::exists(*file));
    core::setDataRoot({});
}

TEST_CASE("downloads: a long one runs on its own thread, and the app's closing stops it at once") {
    Playing p;
    core::setDataRoot(p.shell.dir.path);
    p.shell.session.synchronous = false;
    jellyfin::Item movie;
    movie.id = "m-slow";
    movie.type = jellyfin::ItemType::Movie;
    p.shell.session.downloads().add(movie);
    const auto* entry = p.shell.session.downloads().find("m-slow");
    REQUIRE(entry != nullptr);
    CHECK(entry->state == app::Downloads::State::Running);
    // the app's worker pool (one thread here) still runs other jobs meanwhile
    std::atomic<bool> ran{false};
    p.shell.pool.submit([&ran] { ran = true; });
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(3);
    while (!ran && std::chrono::steady_clock::now() < deadline) {
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    CHECK(ran);
    // its progress reaches the screen a megabyte at a time (the length is not known)
    const auto later = std::chrono::steady_clock::now() + std::chrono::seconds(5);
    while (entry->received == 0 && std::chrono::steady_clock::now() < later) {
        std::this_thread::sleep_for(std::chrono::milliseconds(50));
        p.frames(1);
    }
    CHECK(entry->received > 0);
    const auto start = std::chrono::steady_clock::now();
    p.shell.session.stopTransfers();
    CHECK(std::chrono::steady_clock::now() - start < std::chrono::seconds(2));
    core::setDataRoot({});
}

TEST_CASE("downloads: the storage filling up during a transfer stops it, with why, and leaves no part file") {
    Playing p;
    core::setDataRoot(p.shell.dir.path);
    p.shell.session.downloads().freeSpace = [] { return std::int64_t{100 * 1000 * 1000}; };  // under the spare
    jellyfin::Item episode;  // no size known beforehand
    episode.id = "e-1";
    episode.type = jellyfin::ItemType::Episode;
    p.shell.session.downloads().add(episode);
    p.frames(3);
    const auto* entry = p.shell.session.downloads().find("e-1");
    REQUIRE(entry != nullptr);
    CHECK(entry->state == app::Downloads::State::Failed);
    CHECK(entry->error == ui::tr("downloads.no_space"));
    std::size_t files = 0;
    for (const auto& file : std::filesystem::directory_iterator(p.shell.dir.path + "/downloads")) {
        CHECK(file.path().extension() != ".part");
        CHECK(file.path().extension() != ".mkv");
        ++files;
    }
    CHECK(files <= 1);  // its picture at most
    core::setDataRoot({});
}

TEST_CASE("downloads: without the server the first fails and the others wait, queued") {
    Shell shell;
    core::setDataRoot(shell.dir.path);
    shell.remember("http://127.0.0.1:9", "tok-demo");  // nothing listens there
    shell.session.useServer("f1e2d3c4b5a6", "http://127.0.0.1:9");
    jellyfin::StoredUser user;
    user.id = "u-demo";
    user.token = "tok-demo";
    shell.session.useStoredUser(user);
    // three queued when the app closed; the console starts without its network
    std::ofstream(shell.dir.path + "/downloads.json")
        << R"({"version":1,"items":[{"id":"m-1","file":"m-1.mkv","type":"Movie","state":"queued"},)"
           R"({"id":"m-2","file":"m-2.mkv","type":"Movie","state":"queued"},)"
           R"({"id":"m-3","file":"m-3.mkv","type":"Movie","state":"queued"}]})";
    const auto& entries = shell.session.downloads().entries();
    REQUIRE(entries.size() == 3);
    CHECK(entries[0].state == app::Downloads::State::Failed);
    CHECK(entries[1].state == app::Downloads::State::Queued);
    CHECK(entries[2].state == app::Downloads::State::Queued);
    core::setDataRoot({});
}

TEST_CASE("downloads: part files left by a closing are removed at the next start") {
    Shell shell;
    core::setDataRoot(shell.dir.path);
    std::filesystem::create_directories(shell.dir.path + "/downloads");
    const std::string part = shell.dir.path + "/downloads/m-1.mkv.part";
    std::ofstream(part) << "half a film";
    shell.session.downloads();
    CHECK_FALSE(std::filesystem::exists(part));
    core::setDataRoot({});
}

TEST_CASE("downloads: a user without the download right gets a failed download that says why") {
    Playing p;
    core::setDataRoot(p.shell.dir.path);
    jellyfin::Item movie;
    movie.id = "m-transcode";
    movie.type = jellyfin::ItemType::Movie;
    p.shell.session.downloads().add(movie);
    p.frames(3);
    const auto* entry = p.shell.session.downloads().find("m-transcode");
    REQUIRE(entry != nullptr);
    CHECK(entry->state == app::Downloads::State::Failed);
    CHECK(entry->error == "the server does not let this account download");
    core::setDataRoot({});
}

TEST_CASE("screensaver: the server's films with their backdrop, title, synopsis and the time; any button closes it") {
    Playing p;
    p.shell.session.fixedNow = jellyfin::parseUtc("2026-10-16T19:45:00Z");
    p.shell.session.fixedUtcOffset = 120;
    p.shell.application->showModal(app::makeScreensaver(p.shell.session));
    p.frames(3);
    CHECK(app::Screensaver::shown());
    CHECK(shows(*p.shell.application, "Big Buck Bunny"));
    CHECK(shows(*p.shell.application, "A giant rabbit takes on three bullies."));
    CHECK(shows(*p.shell.application, "Friday 16 \xC2\xB7 21:45"));
    p.shell.press(Action::R1);
    CHECK_FALSE(p.shell.application->hasModal());
    CHECK_FALSE(app::Screensaver::shown());
}

namespace {
// the first visible label whose text contains `part`
const ui::Label* labelWith(const ui::View& view, const std::string& part) {
    if (!view.visible) {
        return nullptr;
    }
    if (const auto* label = dynamic_cast<const ui::Label*>(&view);
        label != nullptr && label->text().find(part) != std::string::npos) {
        return label;
    }
    for (const auto& child : view.children()) {
        if (const ui::Label* found = labelWith(*child, part)) {
            return found;
        }
    }
    return nullptr;
}

bool sameColour(ui::Color a, ui::Color b) { return a.r == b.r && a.g == b.g && a.b == b.b && a.a == b.a; }

struct LightTheme {
    LightTheme() { ui::applyTheme(ui::themeById("daylight")); }
    ~LightTheme() { ui::applyTheme(ui::themeById("projecteur")); }
};
}  // namespace

TEST_CASE("on a light theme the player and the screensaver stand on the dark stage, and the theme comes back") {
    LightTheme light;
    const ui::Theme dark;  // Projecteur's colours
    const ui::Color daylightText = ui::theme().text;
    Playing p;
    p.shell.session.fixedNow = jellyfin::parseUtc("2026-10-16T19:45:00Z");
    p.shell.session.fixedUtcOffset = 120;
    jellyfin::Item alone = episode();
    alone.seriesId.clear();
    p.shell.application->push(app::makePlayer(p.shell.session, alone, 0));
    p.frames(10);
    CHECK(ui::darkStage());
    CHECK(sameColour(ui::theme().background, dark.background));
    const ui::Label* title = labelWith(p.shell.application->root(), "Pilot");  // the bar's title
    REQUIRE(title != nullptr);
    CHECK(sameColour(title->color, dark.text));  // built on the stage
    p.shell.press(Action::Back);
    p.frames(3);
    CHECK_FALSE(ui::darkStage());
    CHECK(sameColour(ui::theme().text, daylightText));

    p.shell.application->showModal(app::makeScreensaver(p.shell.session));
    p.frames(3);
    CHECK(ui::darkStage());
    const ui::Label* film = labelWith(p.shell.application->root(), "Big Buck Bunny");
    REQUIRE(film != nullptr);
    CHECK(sameColour(film->color, dark.text));  // light text on its dark shade
    p.shell.press(Action::R1);
    CHECK_FALSE(ui::darkStage());
    CHECK(ui::theme().id == "daylight");
}

TEST_CASE("next-episode countdown: in the accent, on the dark panel, even with the pale accent on a light theme") {
    LightTheme light;
    ui::applyAccent(ui::accentPalette()[1]);  // "light", 0xFFCF8A
    const ui::Color accent = ui::theme().accent;
    Playing p;
    p.shell.application->push(app::makePlayer(p.shell.session, episode(), 0));  // the 4 s clip: all last 10 s
    p.frames(10);
    const ui::Label* countdown = labelWith(p.shell.application->root(), "In 4 s");
    REQUIRE(countdown != nullptr);
    CHECK(sameColour(countdown->color, accent));
    // the card behind it: the first ancestor with a background, the stage's dark raised surface
    const ui::View* panel = countdown->parent();
    while (panel != nullptr && panel->background.a == 0) {
        panel = panel->parent();
    }
    REQUIRE(panel != nullptr);
    const ui::Color behind = ui::withAlpha(panel->background, 0xFF);
    CHECK(sameColour(behind, ui::Theme{}.surfaceRaised));
    CHECK(ui::contrastRatio(accent, behind) >= 4.5);
    p.shell.press(Action::Back);
    p.frames(3);
}

TEST_CASE("a page whose content arrives while the player holds the dark stage is built in its own theme's colours") {
    LightTheme light;
    const ui::Color daylightText = ui::theme().text;
    Playing p;
    p.shell.session.synchronous = false;  // the page's content comes back through the main queue
    jellyfin::Item series;
    series.id = "s-1";
    series.name = "Test Show";
    series.type = jellyfin::ItemType::Series;
    p.shell.application->push(app::makeDetails(p.shell.session, series));
    p.shell.application->update(1000.0f / 60.0f);  // the page asks for its content
    // Play pressed before the answer: the player puts up the dark stage over the page
    p.shell.application->push(app::makePlayer(p.shell.session, episode(), 0));
    REQUIRE(ui::darkStage());
    p.shell.pool.finish(std::chrono::seconds(5));
    p.frames(5);  // the page's answer arrives while the stage is up
    p.shell.pool.finish(std::chrono::seconds(5));
    p.frames(5);
    p.shell.press(Action::Back);  // back to the page: the stage is gone
    for (int i = 0; i < 20; ++i) {
        p.shell.pool.finish(std::chrono::seconds(5));
        p.frames(1);
    }
    CHECK_FALSE(ui::darkStage());
    const ui::Label* seasons = labelWith(p.shell.application->root(), "Seasons");
    REQUIRE(seasons != nullptr);
    CHECK(sameColour(seasons->color, daylightText));
    const ui::Label* title = labelWith(p.shell.application->root(), "Test Show");
    REQUIRE(title != nullptr);
    CHECK(sameColour(title->color, daylightText));
}

TEST_CASE("search: the on-screen keyboard searches while typing, a pause after the last letter") {
    test::FakeJellyfin server;
    Shell shell;
    signIn(shell, server);
    shell.application->push(app::makeSearch(shell.session));
    shell.frames(5);
    const auto searched = [&server] {
        int count = 0;
        for (const auto& request : server.requests()) {
            count += request.target.find("searchTerm=") != std::string::npos ? 1 : 0;
        }
        return count;
    };
    pressAnywhere(shell, "P");
    pressAnywhere(shell, "I");
    shell.frames(2);
    CHECK(searched() == 0);  // still typing
    pressAnywhere(shell, "L");
    shell.frames(40);
    CHECK(searched() > 0);
    CHECK(lastItemsTarget(server).find("searchTerm=pil") != std::string::npos);
    CHECK(shows(*shell.application, "Test Show"));
    CHECK(shell.session.settings().recentSearches.empty());  // kept only when a result is opened
    shell.press(Action::Context);  // □ deletes the last letter
    shell.frames(40);
    CHECK(lastItemsTarget(server).find("searchTerm=pi") != std::string::npos);
    CHECK(lastItemsTarget(server).find("searchTerm=pil") == std::string::npos);
    pressAnywhere(shell, "Clear");
    shell.frames(40);
    CHECK_FALSE(shows(*shell.application, "Test Show"));
}

TEST_CASE("TV guide: an XMLTV address entered in the settings is downloaded and read") {
    SettingsShell s;
    s.shell.session.fixedNow = jellyfin::parseUtc("2026-10-16T19:45:00Z");
    pressAnywhere(s.shell, "TV guide (XMLTV)");
    Event text;
    text.type = Event::Type::Text;
    text.text = s.server.baseUrl() + "/xmltv/guide.xml";
    s.shell.application->handle(text);
    s.shell.press(Action::Confirm);
    s.shell.frames(5);
    CHECK(s.shell.session.settings().xmltvUrl == s.server.baseUrl() + "/xmltv/guide.xml");
    CHECK(shows(*s.shell.application, "3 channels"));
    for (const auto& seen : s.server.requests()) {
        if (seen.path == "/xmltv/guide.xml") {
            CHECK(seen.authorization.empty());  // another host: no token
        }
    }
    jellyfin::Item info;
    info.id = "ch-info";
    info.name = "Playfin Info";
    const auto now = s.shell.session.tvGuide().current(info, s.shell.session.now());
    REQUIRE(static_cast<bool>(now));
    CHECK(now->name == "Guide du console");
}

TEST_CASE("TV guide: an address that is not one is refused, the guide stays off") {
    SettingsShell s;
    pressAnywhere(s.shell, "TV guide (XMLTV)");
    Event text;
    text.type = Event::Type::Text;
    text.text = "ftp://guide.example/epg.xml";
    s.shell.application->handle(text);
    s.shell.press(Action::Confirm);
    s.shell.frames(3);
    CHECK(s.shell.session.settings().xmltvUrl.empty());
    CHECK(s.shell.application->toastText() == ui::tr("settings.tv_guide.invalid"));
}

namespace {

// A USB drive at /mnt/usb0 of a fake FTP server: a film with its subtitle file, a folder of music
struct UsbDrive {
    TempDir root;
    std::unique_ptr<test::FakeFtp> ftp;
    UsbDrive() {
        std::filesystem::create_directories(root.path + "/mnt/usb0/Films");
        std::filesystem::create_directories(root.path + "/mnt/usb0/Music");
        std::filesystem::copy_file(test::fixturePath("media/clip.mp4"), root.path + "/mnt/usb0/Films/Clip.mp4");
        std::ofstream(root.path + "/mnt/usb0/Films/Clip.fr.srt") << "1\n00:00:00,000 --> 00:00:04,000\nBonjour\n";
        std::ofstream(root.path + "/mnt/usb0/Films/notes.txt") << "not shown";
        std::filesystem::copy_file(test::fixturePath("media/tone.mp3"), root.path + "/mnt/usb0/Music/01 Tone.mp3");
        std::filesystem::copy_file(test::fixturePath("media/tone.mp3"), root.path + "/mnt/usb0/Music/02 Tone.mp3");
        ftp = std::make_unique<test::FakeFtp>(root.path);
    }
    std::shared_ptr<const net::FtpClient> client() const { return std::make_shared<const net::FtpClient>(ftp->base()); }
};

}  // namespace

TEST_CASE("a USB drive: its folders browsed, a video played from it with the subtitle file beside it") {
    UsbDrive drive;
    Playing p;
    p.shell.session.usbFtp = drive.client();
    p.shell.application->push(app::makeUsbBrowser(p.shell.session, "/mnt/usb0", "USB drive"));
    p.frames(5);
    CHECK(shows(*p.shell.application, "Films"));
    CHECK(shows(*p.shell.application, "Music"));
    pressAnywhere(p.shell, "Films");
    p.frames(5);
    CHECK(shows(*p.shell.application, "Clip.mp4"));
    CHECK_FALSE(shows(*p.shell.application, "notes.txt"));  // only videos and music
    CHECK_FALSE(shows(*p.shell.application, "Clip.fr.srt"));
    const int asked = p.server.count("/PlaybackInfo");
    pressAnywhere(p.shell, "Clip.mp4");
    p.frames(20);
    REQUIRE(p.shell.application->videoSource() != nullptr);
    CHECK(p.shell.application->videoSource()->videoLayer().width == 320);  // read through FTP
    CHECK(p.server.count("/PlaybackInfo") == asked);  // no server involved
    for (int i = 0; i < 20; ++i) {  // mpv adds the subtitle file on its own thread
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
        p.frames(1);
    }
    p.shell.press(Action::Options);  // the subtitle file is offered
    p.frames(2);
    REQUIRE(p.shell.application->hasModal());
    pressAnywhere(p.shell, "Subtitles");
    p.frames(2);
    CHECK(showsSomewhere(*p.shell.application, "Clip.fr.srt"));
    p.shell.press(Action::Back);
    p.frames(2);
    p.shell.press(Action::Back);
    p.frames(2);
    p.shell.press(Action::Back);
    p.frames(5);
}

TEST_CASE("a USB drive: music plays from its folder without the server") {
    UsbDrive drive;
    Playing p;
    p.shell.session.usbFtp = drive.client();
    p.shell.application->push(app::makeUsbBrowser(p.shell.session, "/mnt/usb0/Music", "Music"));
    p.frames(5);
    pressAnywhere(p.shell, "02 Tone.mp3");
    p.frames(10);
    const app::MusicPlayer& music = p.shell.session.music();
    REQUIRE(music.active());
    REQUIRE(music.status().track != nullptr);
    CHECK(music.queue().items().size() == 2);
    // once loaded, its own tags replace the file name (the test tone is tagged "tone")
    for (int i = 0; i < 50 && music.status().track->name == "02 Tone"; ++i) {
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
        p.shell.frames(1);  // with the music's own update
    }
    CHECK(music.status().track->name == "tone");
    p.shell.session.music().stop();
}

TEST_CASE("downloads: to a USB drive's Playfin folder, played from there, deleted from it") {
    UsbDrive drive;
    Playing p;
    core::setDataRoot(p.shell.dir.path);
    p.shell.session.usbFtp = drive.client();
    p.shell.session.settings().downloadTarget = "usb";
    jellyfin::Item movie;
    movie.id = "m-1";
    movie.type = jellyfin::ItemType::Movie;
    p.shell.session.downloads().add(movie);
    for (int i = 0; i < 200 && p.shell.session.downloads().find("m-1")->state != app::Downloads::State::Done; ++i) {
        p.frames(1);
    }
    const auto* entry = p.shell.session.downloads().find("m-1");
    REQUIRE(entry != nullptr);
    REQUIRE(entry->state == app::Downloads::State::Done);
    CHECK(entry->drive == "/mnt/usb0");
    const std::string onDrive = drive.root.path + "/mnt/usb0/Emberly/" + entry->file;
    REQUIRE(std::filesystem::exists(onDrive));
    CHECK(std::filesystem::file_size(onDrive) == std::filesystem::file_size(test::fixturePath("media/clip.mp4")));
    CHECK_FALSE(std::filesystem::exists(onDrive + ".part"));
    CHECK_FALSE(std::filesystem::exists(p.shell.dir.path + "/downloads/" + entry->file));  // not on the console
    const auto file = p.shell.session.downloads().localFile("m-1");
    REQUIRE(file.has_value());
    CHECK(*file == "pfusb:///mnt/usb0/Emberly/" + entry->file);
    p.shell.application->push(app::makeDownloads(p.shell.session));
    p.frames(5);
    CHECK(showsSomewhere(*p.shell.application, "USB drive"));  // where it is, and where the next ones go
    p.shell.application->push(app::makePlayer(p.shell.session, entry->item, 0));
    p.frames(20);
    REQUIRE(p.shell.application->videoSource() != nullptr);
    CHECK(p.shell.application->videoSource()->videoLayer().width == 320);
    p.shell.press(Action::Back);
    p.frames(5);
    p.shell.session.downloads().remove("m-1");
    CHECK_FALSE(std::filesystem::exists(onDrive));
}

TEST_CASE("downloads: to a USB drive that is not there, a clear failure") {
    Playing p;
    core::setDataRoot(p.shell.dir.path);
    p.shell.session.usbFtp = std::make_shared<const net::FtpClient>("ftp://127.0.0.1:1");
    p.shell.session.settings().downloadTarget = "usb";
    jellyfin::Item movie;
    movie.id = "m-1";
    movie.type = jellyfin::ItemType::Movie;
    p.shell.session.downloads().add(movie);
    p.frames(5);
    const auto* entry = p.shell.session.downloads().find("m-1");
    REQUIRE(entry != nullptr);
    CHECK(entry->state == app::Downloads::State::Failed);
    CHECK(entry->error == "the USB drive is not plugged in");
}

namespace {
bool sameColor(ui::Color a, ui::Color b) { return a.r == b.r && a.g == b.g && a.b == b.b && a.a == b.a; }
struct ThemeReset {
    ~ThemeReset() { ui::applyTheme(ui::themeById("projecteur")); }
};
}  // namespace

TEST_CASE("theme tabs: a pill for ElegantFin and Zesty, no underline for Ultrachromic, Projecteur's underline") {
    ThemeReset reset;
    ui::applyTheme(ui::themeById("slate"));
    app::NavTab current("Home", true, {});
    app::NavTab other("Search", false, [] {});
    CHECK(sameColor(current.background, ui::theme().text));
    CHECK(sameColor(current.labelColor(), ui::theme().background));
    CHECK_FALSE(current.underlineVisible());
    CHECK(sameColor(other.background, ui::theme().surface));  // no bar behind the tabs: each its own pill
    CHECK(sameColor(other.labelColor(), ui::theme().text));

    ui::applyTheme(ui::themeById("mint"));
    app::NavTab mint("Home", true, {});
    app::NavTab mintOther("Search", false, [] {});
    CHECK(sameColor(mint.background, ui::theme().accent));
    CHECK(sameColor(mint.labelColor(), ui::theme().onAccent));
    CHECK(mintOther.background.a == 0);  // inside the bar's pill

    ui::applyTheme(ui::themeById("chroma"));
    app::NavTab plain("Home", true, {});
    CHECK_FALSE(plain.underlineVisible());
    CHECK(plain.background.a == 0);
    CHECK(sameColor(plain.labelColor(), ui::theme().text));

    ui::applyTheme(ui::themeById("projecteur"));
    app::NavTab underlined("Home", true, {});
    CHECK(underlined.underlineVisible());
    CHECK(underlined.background.a == 0);
}

TEST_CASE("an item card keeps the item it shows") {
    app::ItemCard card(false);
    jellyfin::Item item;
    item.id = "m-1";
    item.name = "A film";
    card.show(item, "", 0);
    CHECK(card.item().id == "m-1");
}

namespace {
std::vector<app::ItemCard*> itemCards(ui::View& root) {
    std::vector<app::ItemCard*> out;
    std::function<void(ui::View&)> collect = [&](ui::View& view) {
        if (auto* card = dynamic_cast<app::ItemCard*>(&view)) {
            out.push_back(card);
        }
        for (const auto& child : view.children()) {
            collect(*child);
        }
    };
    collect(root);
    return out;
}
}  // namespace

// the theme backdrop of the top screen, shown or not
app::ThemeBackdrop* themeBackdrop(ui::Application& app) {
    std::function<app::ThemeBackdrop*(ui::View&)> find = [&](ui::View& view) -> app::ThemeBackdrop* {
        if (auto* found = dynamic_cast<app::ThemeBackdrop*>(&view)) {
            return found;
        }
        for (const auto& child : view.children()) {
            if (app::ThemeBackdrop* found = find(*child)) {
                return found;
            }
        }
        return nullptr;
    };
    return app.top() != nullptr ? find(*app.top()) : nullptr;
}

TEST_CASE("Ultrachromic: the home's background follows the focused card's backdrop, after a pause") {
    ThemeReset reset;
    ui::applyTheme(ui::themeById("chroma"));
    test::FakeJellyfin server;
    Shell shell;
    signIn(shell, server);
    shell.application->replace(app::makeHome(shell.session));
    shell.frames(10);
    app::ThemeBackdrop* backdrop = themeBackdrop(*shell.application);
    REQUIRE(backdrop != nullptr);
    CHECK(backdrop->visible);
    app::ItemCard* card = nullptr;
    for (app::ItemCard* candidate : itemCards(*shell.application->top())) {
        if (!candidate->item().images.backdrops.empty()) {
            card = candidate;
            break;
        }
    }
    REQUIRE(card != nullptr);
    REQUIRE(shell.application->focus().focus(card));
    shell.frames(5);  // 83 ms: not yet
    CHECK(backdrop->shownUrl().find(card->item().id) == std::string::npos);
    shell.frames(25);  // past 400 ms
    CHECK(backdrop->shownUrl().find(card->item().id) != std::string::npos);
}

TEST_CASE("Projecteur: no background follows the focus") {
    test::FakeJellyfin server;
    Shell shell;
    signIn(shell, server);
    shell.application->replace(app::makeHome(shell.session));
    shell.frames(10);
    app::ThemeBackdrop* backdrop = themeBackdrop(*shell.application);
    REQUIRE(backdrop != nullptr);
    CHECK_FALSE(backdrop->visible);
    for (app::ItemCard* card : itemCards(*shell.application->top())) {
        if (!card->item().images.backdrops.empty()) {
            REQUIRE(shell.application->focus().focus(card));
            break;
        }
    }
    shell.frames(30);
    CHECK(backdrop->shownUrl().empty());
}

TEST_CASE("the Theme row: choosing Zesty applies it with its own accent; an accent then goes on top") {
    ThemeReset reset;
    SettingsShell s;
    CHECK(shows(*s.shell.application, "Theme"));
    CHECK(shows(*s.shell.application, "Emby"));
    pressAnywhere(s.shell, "Theme");
    REQUIRE(s.shell.application->hasModal());
    CHECK(shows(*s.shell.application, "ElegantFin"));
    pressAnywhere(s.shell, "Zesty");
    s.shell.frames(10);
    CHECK(s.shell.session.settings().theme == "mint");
    CHECK(s.shell.session.settings().accent == "theme");
    CHECK(ui::theme().id == "mint");
    CHECK(shows(*s.shell.application, "Zesty"));
    CHECK(shows(*s.shell.application, "Theme colour"));
    CHECK(app::loadSettings(s.shell.dir.path + "/settings.json").theme == "mint");
    pressAnywhere(s.shell, "Accent colour");
    REQUIRE(s.shell.application->hasModal());
    pressAnywhere(s.shell, "Red");
    s.shell.frames(5);
    CHECK(ui::theme().id == "mint");
    CHECK(ui::theme().accent.r == 0xE5);
    CHECK(s.shell.session.settings().accent == "red");
    pressAnywhere(s.shell, "Accent colour");
    pressAnywhere(s.shell, "Theme colour");
    s.shell.frames(5);
    CHECK(ui::theme().accent.r == 0xBB);
}

TEST_CASE("the licences page credits each theme's authors") {
    SettingsShell s;
    s.shell.application->push(app::makeLicenses(s.shell.session));
    s.shell.frames(5);
    CHECK(shows(*s.shell.application, "Themes"));
    CHECK(showsSomewhere(*s.shell.application, "ElegantFin · lscambo13"));
    CHECK(showsSomewhere(*s.shell.application, "Zesty · stpnwf, Casper Talvio"));
    CHECK(showsSomewhere(*s.shell.application, "Finimalism · tedhinklater"));
}

TEST_CASE("player speed: chosen in the menu, kept for the next episode, back to normal for another video") {
    Playing p;
    p.shell.application->push(app::makePlayer(p.shell.session, episode(), 0));
    p.frames(10);
    p.shell.press(Action::Options);
    p.frames(2);
    REQUIRE(p.shell.application->hasModal());
    CHECK(shows(*p.shell.application, "Speed: Normal"));
    pressAnywhere(p.shell, "Speed: Normal");
    p.frames(2);
    REQUIRE(p.shell.application->hasModal());
    pressAnywhere(p.shell, "1.5\xC3\x97");
    p.frames(2);
    CHECK_FALSE(p.shell.application->hasModal());
    p.shell.press(Action::Options);
    p.frames(2);
    CHECK(shows(*p.shell.application, "Speed: 1.5\xC3\x97"));
    p.shell.press(Action::Back);
    p.frames(2);
    // the next episode, from its card: still 1.5×
    CHECK(shows(*p.shell.application, "Next episode"));
    p.shell.press(Action::Confirm);
    p.frames(10);
    REQUIRE(p.server.count("/Items/e-2/PlaybackInfo") == 1);
    p.shell.press(Action::Options);
    p.frames(2);
    CHECK(shows(*p.shell.application, "Speed: 1.5\xC3\x97"));
    p.shell.press(Action::Back);
    p.frames(2);
    p.shell.press(Action::Back);
    p.frames(5);
    // another video from the menus: normal speed
    jellyfin::Item film = episode();
    film.id = "m-1";
    film.type = jellyfin::ItemType::Movie;
    p.shell.application->push(app::makePlayer(p.shell.session, film, 0));
    p.frames(10);
    p.shell.press(Action::Options);
    p.frames(2);
    CHECK(shows(*p.shell.application, "Speed: Normal"));
    p.shell.press(Action::Back);
    p.frames(2);
    p.shell.press(Action::Back);
}

TEST_CASE("player speed: a live channel offers none") {
    Playing p;
    p.server.showMediaViews();
    p.shell.session.fixedNow = jellyfin::parseUtc("2026-10-16T19:45:00Z");
    p.shell.session.fixedUtcOffset = 120;
    p.shell.application->push(app::makePlayer(p.shell.session, channel("Playfin Info"), 0));
    p.frames(10);
    p.shell.press(Action::Options);
    p.frames(2);
    CHECK_FALSE(showsSomewhere(*p.shell.application, "Speed"));
    p.shell.press(Action::Back);
    p.frames(2);
    p.shell.press(Action::Back);
    p.frames(5);
}

namespace {
ui::View* anyNamed(ui::View& view, const std::string& name) {
    if (view.name == name) {
        return &view;
    }
    for (const auto& child : view.children()) {
        if (ui::View* found = anyNamed(*child, name)) {
            return found;
        }
    }
    return nullptr;
}
}  // namespace

TEST_CASE("trickplay: while seeking, the picture at the target shows above the bar; gone once the seek is done") {
    Playing p;
    jellyfin::Item film = episode();
    film.id = "m-trick";
    film.type = jellyfin::ItemType::Movie;
    p.shell.application->push(app::makePlayer(p.shell.session, film, 0));
    p.frames(10);
    auto* preview = dynamic_cast<app::TrickplayPreview*>(anyNamed(*p.shell.application->top(), "trickplay preview"));
    REQUIRE(preview != nullptr);
    CHECK_FALSE(preview->visible);
    p.shell.press(Action::Right);
    p.frames(1);
    CHECK(preview->visible);
    CHECK(preview->wantedUrl().find("/Videos/m-trick/Trickplay/320/0.jpg?mediaSourceId=ms-1") != std::string::npos);
    for (int i = 0; i < 100 && preview->visible; ++i) {  // the seek applies 300 ms (real time) after the last press
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
        p.frames(1);
    }
    CHECK_FALSE(preview->visible);
    p.shell.press(Action::Back);
}

TEST_CASE("trickplay: nothing shows for a video the server has no pictures for") {
    Playing p;
    p.shell.application->push(app::makePlayer(p.shell.session, episode(), 0));
    p.frames(10);
    auto* preview = dynamic_cast<app::TrickplayPreview*>(anyNamed(*p.shell.application->top(), "trickplay preview"));
    REQUIRE(preview != nullptr);
    p.shell.press(Action::Right);
    p.frames(1);
    CHECK_FALSE(preview->visible);
    CHECK(preview->wantedUrl().empty());
    p.shell.press(Action::Back);
}

TEST_CASE("trickplay: the picture keeps the video's shape (a scope film's tiles are 320 x 134)") {
    app::TrickplayPreview preview;
    jellyfin::TrickplayInfo scope;
    scope.width = 320;
    scope.height = 134;
    scope.tileWidth = 10;
    scope.tileHeight = 10;
    scope.thumbnailCount = 50;
    scope.intervalMs = 10000;
    preview.setPictures(scope, [](int sheet) { return "sheet-" + std::to_string(sheet); });
    preview.update(true, 30, 600, 1, "0:30");
    CHECK(preview.pictureSize().width == doctest::Approx(320));
    CHECK(preview.pictureSize().height == doctest::Approx(134));
    jellyfin::TrickplayInfo old = scope;
    old.height = 240;  // 4:3
    preview.setPictures(old, [](int sheet) { return "sheet-" + std::to_string(sheet); });
    preview.update(true, 30, 600, 1, "0:30");
    CHECK(preview.pictureSize().height == doctest::Approx(240));
}

TEST_CASE("Ultrachromic: a new backdrop comes over the last one, which stays under it meanwhile") {
    ThemeReset reset;
    ui::applyTheme(ui::themeById("chroma"));
    test::FakeJellyfin server;
    Shell shell;
    signIn(shell, server);
    shell.application->replace(app::makeHome(shell.session));
    shell.frames(10);
    app::ThemeBackdrop* backdrop = themeBackdrop(*shell.application);
    REQUIRE(backdrop != nullptr);
    jellyfin::Item first;
    first.id = "m-1";
    first.images.backdrops = {"b-m1"};
    jellyfin::Item second;
    second.id = "m-2";
    second.images.backdrops = {"b-m2"};
    backdrop->follow(first);
    shell.frames(30);
    backdrop->follow(second);
    shell.frames(30);
    const std::vector<std::string> layers = backdrop->layerUrls();  // bottom first
    REQUIRE(layers.size() == 2);
    CHECK(layers[0].find("m-1") != std::string::npos);
    CHECK(layers[1].find("m-2") != std::string::npos);
}

TEST_CASE("the Theme row: choosing the theme already used keeps the accent chosen") {
    ThemeReset reset;
    SettingsShell s;
    pressAnywhere(s.shell, "Accent colour");
    pressAnywhere(s.shell, "Red");
    s.shell.frames(5);
    REQUIRE(s.shell.session.settings().accent == "red");
    pressAnywhere(s.shell, "Theme");
    REQUIRE(s.shell.application->hasModal());
    pressAnywhere(s.shell, "Emby");
    s.shell.frames(10);
    CHECK(s.shell.session.settings().accent == "red");
    CHECK(ui::theme().accent.r == 0xE5);
}

TEST_CASE("theme tabs: a pill's ends are half circles (its radius is half its height), not an ellipse") {
    ThemeReset reset;
    ui::applyTheme(ui::themeById("slate"));
    test::FixedMetrics metrics;
    app::NavTab tab("Settings", true, {});
    tab.place(ui::Rect{0, 0, 220, 52}, metrics);
    CHECK(tab.cornerRadius == doctest::Approx(26));
    ui::applyTheme(ui::themeById("projecteur"));
    app::NavTab plain("Settings", true, {});
    plain.place(ui::Rect{0, 0, 220, 52}, metrics);
    CHECK(plain.cornerRadius == doctest::Approx(ui::theme().radius));
}

TEST_CASE("Ultrachromic: the backdrop's layers come without a fade (no full-screen blend on the console)") {
    ThemeReset reset;
    ui::applyTheme(ui::themeById("chroma"));
    test::FakeJellyfin server;
    Shell shell;
    signIn(shell, server);
    shell.application->replace(app::makeHome(shell.session));
    shell.frames(10);
    app::ThemeBackdrop* backdrop = themeBackdrop(*shell.application);
    REQUIRE(backdrop != nullptr);
    jellyfin::Item first;
    first.id = "m-1";
    first.images.backdrops = {"b-m1"};
    jellyfin::Item second;
    second.id = "m-2";
    second.images.backdrops = {"b-m2"};
    backdrop->follow(first);
    shell.frames(30);
    backdrop->follow(second);
    shell.frames(30);
    REQUIRE(backdrop->children().size() == 2);
    for (const auto& child : backdrop->children()) {
        auto* layer = dynamic_cast<ui::ImageView*>(child.get());
        REQUIRE(layer != nullptr);
        CHECK_FALSE(layer->fadeIn);
    }
    CHECK_FALSE(backdrop->coversScreen());  // no picture arrived (no image loader in tests)
    CHECK_FALSE(shell.application->top()->coversBackground());
}

TEST_CASE("trickplay: the sheet of the playing position is asked for at once, before any seek") {
    Playing p;
    jellyfin::Item film = episode();
    film.id = "m-trick";
    film.type = jellyfin::ItemType::Movie;
    p.shell.application->push(app::makePlayer(p.shell.session, film, 0));
    p.frames(10);
    auto* preview = dynamic_cast<app::TrickplayPreview*>(anyNamed(*p.shell.application->top(), "trickplay preview"));
    REQUIRE(preview != nullptr);
    CHECK_FALSE(preview->visible);
    const std::vector<int> sheets = preview->sheetsWanted();
    CHECK(std::find(sheets.begin(), sheets.end(), 0) != sheets.end());
    p.shell.press(Action::Back);
}

TEST_CASE("player: sped up then stopped, the stop report keeps the position played, not the end") {
    Playing p;
    jellyfin::Item film = episode();
    film.id = "m-1";
    film.type = jellyfin::ItemType::Movie;
    p.shell.application->push(app::makePlayer(p.shell.session, film, 10000000));  // resume at 1 s of the 4 s clip
    p.frames(10);
    p.shell.press(Action::Options);
    p.frames(2);
    pressAnywhere(p.shell, "Speed: Normal");
    p.frames(2);
    pressAnywhere(p.shell, "1.5\xC3\x97");
    p.frames(2);
    p.shell.press(Action::Back);  // stop
    p.frames(5);
    std::string stopped;
    for (const auto& report : p.server.reports()) {
        if (report.path == "/Sessions/Playing/Stopped") {
            stopped = report.body;
        }
    }
    REQUIRE_FALSE(stopped.empty());
    const auto at = stopped.find("\"PositionTicks\":");
    REQUIRE(at != std::string::npos);
    const long long ticks = std::stoll(stopped.substr(at + 16));
    CHECK(ticks >= 10000000);
    CHECK(ticks < 30000000);  // well before the end of the 4 s clip
}

TEST_CASE("downloads: a running download removed from the Downloads tab stops cleanly, without an error") {
    Playing p;
    core::setDataRoot(p.shell.dir.path);
    p.shell.session.synchronous = false;
    jellyfin::Item movie;
    movie.id = "m-slow";
    movie.name = "Slow film";
    movie.type = jellyfin::ItemType::Movie;
    p.shell.session.downloads().add(movie);
    const auto* entry = p.shell.session.downloads().find("m-slow");
    REQUIRE(entry != nullptr);
    const auto later = std::chrono::steady_clock::now() + std::chrono::seconds(5);
    while (entry->received == 0 && std::chrono::steady_clock::now() < later) {
        std::this_thread::sleep_for(std::chrono::milliseconds(50));
        p.frames(1);
    }
    REQUIRE(entry->received > 0);
    p.shell.application->push(app::makeDownloads(p.shell.session));
    p.frames(5);
    // as on the console: the running row focused, OPTIONS, then "Remove" in the dialog
    pressAnywhere(p.shell, "Slow film");  // focuses the row (✕ on a running one does nothing)
    p.shell.press(Action::Options);
    p.frames(3);
    REQUIRE(p.shell.application->hasModal());
    pressAnywhere(p.shell, "Delete");
    for (int i = 0; i < 100; ++i) {  // the transfer ends on its thread; its end comes back to the main thread
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
        p.frames(1);
    }
    CHECK(p.shell.session.downloads().find("m-slow") == nullptr);
    CHECK(p.shell.application->toastText().empty());
    CHECK(p.shell.session.downloads().entries().empty());
    p.shell.session.stopTransfers();
    core::setDataRoot({});
}

TEST_CASE("downloads: the download button of a film downloading opens the Downloads tab, safely") {
    Playing p;
    core::setDataRoot(p.shell.dir.path);
    p.shell.session.synchronous = false;
    jellyfin::Item movie;
    movie.id = "m-slow";
    movie.name = "Slow film";
    movie.type = jellyfin::ItemType::Movie;
    p.shell.session.downloads().add(movie);
    p.shell.session.synchronous = true;  // the details page loads inline
    p.shell.application->push(app::makeDetails(p.shell.session, movie));
    p.frames(10);
    const auto later = std::chrono::steady_clock::now() + std::chrono::seconds(5);
    const auto* entry = p.shell.session.downloads().find("m-slow");
    REQUIRE(entry != nullptr);
    while (entry->received == 0 && std::chrono::steady_clock::now() < later) {
        std::this_thread::sleep_for(std::chrono::milliseconds(50));
        p.frames(1);
    }
    // the details' download button shows the progress; pressing it goes to the Downloads tab
    std::function<ui::View*(ui::View&)> button = [&](ui::View& view) -> ui::View* {
        if (view.focusable) {
            for (const auto& child : view.children()) {
                const auto* label = dynamic_cast<const ui::Label*>(child.get());
                // its length unknown, a running download shows as on its way ("Waiting") rather than a percent
                if (label != nullptr && (label->text().rfind("Downloading", 0) == 0 || label->text() == "Waiting")) {
                    return &view;
                }
            }
        }
        for (const auto& child : view.children()) {
            if (ui::View* found = button(*child)) {
                return found;
            }
        }
        return nullptr;
    };
    ui::View* progress = button(p.shell.application->root());
    REQUIRE(progress != nullptr);
    REQUIRE(p.shell.application->focus().focus(progress));
    p.shell.press(Action::Confirm);
    p.frames(5);
    CHECK(shows(*p.shell.application, "In progress"));  // the Downloads tab
    p.shell.session.stopTransfers();
    core::setDataRoot({});
}

TEST_CASE("download rate: measured over the last seconds, with the time left") {
    app::TransferRate rate;
    CHECK(rate.bytesPerSecond() == doctest::Approx(0));  // nothing yet
    rate.sample(0, 0);
    rate.sample(4500000, 1000);
    CHECK(rate.bytesPerSecond() == doctest::Approx(0));  // under 2 s: not known yet
    for (int s = 2; s <= 30; ++s) {
        rate.sample(static_cast<std::int64_t>(s) * 4500000, s * 1000);
    }
    CHECK(rate.bytesPerSecond() == doctest::Approx(4500000).epsilon(0.01));
    // 6 GB film, 30 s in: (6e9 - 135e6) / 4.5e6 = 1303.3 s, rounded up
    CHECK(rate.secondsLeft(30 * 4500000, 6000000000LL) == 1304);
    CHECK(rate.secondsLeft(30 * 4500000, 0) == -1);  // the length unknown
    // the network slows down: the rate follows the last seconds, not the whole download
    for (int s = 31; s <= 60; ++s) {
        rate.sample(30LL * 4500000 + static_cast<std::int64_t>(s - 30) * 1000000, s * 1000);
    }
    CHECK(rate.bytesPerSecond() == doctest::Approx(1000000).epsilon(0.02));
}

TEST_CASE("download times and speeds as shown") {
    ui::translator().load(std::string(PLAYFIN_SOURCE_DIR) + "/resources/i18n", "en");
    CHECK(app::durationText(30) == "< 1 min");
    CHECK(app::durationText(18 * 60 + 20) == "19 min");  // rounded up: never shorter than it is
    CHECK(app::durationText(65 * 60) == "1 h 05");
    CHECK(app::durationText(3 * 3600 + 59 * 60 + 30) == "4 h 00");
    CHECK(app::speedText(4500000) == "4.5 MB/s");
    CHECK(app::speedText(870000) == "0.9 MB/s");
    CHECK(app::speedText(12000000) == "12 MB/s");
}

TEST_CASE("downloads: the speed and the time left on the Downloads tab and on the film's button") {
    Playing p;
    core::setDataRoot(p.shell.dir.path);
    p.shell.session.synchronous = false;
    jellyfin::Item movie;
    movie.id = "m-sized";
    movie.name = "Long film";
    movie.type = jellyfin::ItemType::Movie;
    p.shell.session.downloads().add(movie);
    p.shell.application->push(app::makeDownloads(p.shell.session));
    p.frames(5);
    const auto later = std::chrono::steady_clock::now() + std::chrono::seconds(8);
    while (!showsSomewhere(*p.shell.application, "MB/s") && std::chrono::steady_clock::now() < later) {
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
        p.frames(1);
    }
    CHECK(showsSomewhere(*p.shell.application, "MB/s"));
    CHECK(showsSomewhere(*p.shell.application, " left"));
    p.shell.session.synchronous = true;
    p.shell.application->push(app::makeDetails(p.shell.session, movie));
    p.frames(5);
    CHECK(showsSomewhere(*p.shell.application, " left"));
    p.shell.session.synchronous = false;
    p.shell.session.stopTransfers();
    core::setDataRoot({});
}

namespace {
// waits (frames with time passing) until `done`
bool waitFor(Playing& p, const std::function<bool()>& done, int seconds = 10) {
    const auto end = std::chrono::steady_clock::now() + std::chrono::seconds(seconds);
    while (!done() && std::chrono::steady_clock::now() < end) {
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
        p.frames(1);
    }
    return done();
}

std::string readAll(const std::string& path) {
    std::ifstream in(path, std::ios::binary);
    return std::string(std::istreambuf_iterator<char>(in), {});
}
}  // namespace

TEST_CASE("downloads: paused, it keeps what it got; resumed, it asks the server for the rest; the file is whole") {
    Playing p;
    core::setDataRoot(p.shell.dir.path);
    p.shell.session.synchronous = false;
    jellyfin::Item movie;
    movie.id = "m-resume";
    movie.name = "Resumed film";
    movie.type = jellyfin::ItemType::Movie;
    app::Downloads& downloads = p.shell.session.downloads();
    downloads.add(movie);
    const auto* entry = downloads.find("m-resume");
    REQUIRE(entry != nullptr);
    REQUIRE(waitFor(p, [&] { return entry->received > 256 * 1024; }));
    downloads.pause("m-resume");
    CHECK(entry->state == app::Downloads::State::Paused);
    const std::string part = p.shell.dir.path + "/downloads/m-resume.mkv.part";
    REQUIRE(waitFor(p, [&] { return std::filesystem::exists(part) && downloads.runningId().empty(); }));
    const auto kept = static_cast<std::int64_t>(std::filesystem::file_size(part));
    CHECK(kept > 0);
    p.frames(20);
    CHECK(entry->state == app::Downloads::State::Paused);  // nothing starts it again by itself
    downloads.resume("m-resume");
    REQUIRE(waitFor(p, [&] { return entry->state == app::Downloads::State::Done; }));
    std::string range;
    for (const auto& seen : p.server.requests()) {
        if (seen.path == "/Items/m-resume/Download") {
            range = seen.range;
        }
    }
    CHECK(range == "bytes=" + std::to_string(kept) + "-");
    const std::string film = readAll(p.shell.dir.path + "/downloads/m-resume.mkv");
    REQUIRE(film.size() == 4u * 1024u * 1024u);
    bool same = true;
    for (std::size_t i = 0; i < film.size() && same; ++i) {
        same = static_cast<unsigned char>(film[i]) == i % 251;
    }
    CHECK(same);
    p.shell.session.stopTransfers();
    core::setDataRoot({});
}

TEST_CASE("downloads: one stopped by the app's closing keeps its part and starts from there next time") {
    Shell shell;
    core::setDataRoot(shell.dir.path);
    std::filesystem::create_directories(shell.dir.path + "/downloads");
    std::ofstream(shell.dir.path + "/downloads/m-9.mkv.part") << std::string(1000, 'x');
    std::ofstream(shell.dir.path + "/downloads.json")
        << R"({"version":1,"items":[{"id":"m-9","name":"Half film","type":"Movie","file":"m-9.mkv","size":5000,)"
           R"("state":"paused"}]})";
    const auto* entry = shell.session.downloads().find("m-9");
    REQUIRE(entry != nullptr);
    CHECK(entry->state == app::Downloads::State::Paused);
    CHECK(entry->received == 1000);
    CHECK(std::filesystem::exists(shell.dir.path + "/downloads/m-9.mkv.part"));
    core::setDataRoot({});
}

TEST_CASE("downloads: the queue's order can be changed; a finished download says so") {
    Playing p;
    core::setDataRoot(p.shell.dir.path);
    app::Downloads& downloads = p.shell.session.downloads();
    p.shell.session.synchronous = false;
    jellyfin::Item running;
    running.id = "m-slow";
    running.name = "Slow film";
    running.type = jellyfin::ItemType::Movie;
    downloads.add(running);
    jellyfin::Item a = running;
    a.id = "m-a";
    jellyfin::Item b = running;
    b.id = "m-b";
    downloads.add(a);
    downloads.add(b);
    const auto order = [&] {
        std::vector<std::string> ids;
        for (const auto& e : downloads.entries()) {
            ids.push_back(e.item.id);
        }
        return ids;
    };
    CHECK(order() == std::vector<std::string>{"m-slow", "m-a", "m-b"});
    downloads.move("m-b", -1);
    CHECK(order() == std::vector<std::string>{"m-slow", "m-b", "m-a"});
    downloads.move("m-b", -1);  // not above the one running
    CHECK(order() == std::vector<std::string>{"m-slow", "m-b", "m-a"});
    downloads.move("m-b", 1);
    CHECK(order() == std::vector<std::string>{"m-slow", "m-a", "m-b"});
    downloads.remove("m-slow");
    downloads.remove("m-a");
    downloads.remove("m-b");
    REQUIRE(waitFor(p, [&] { return downloads.runningId().empty(); }));
    // a short one, to its end: a message says it is there
    p.shell.session.synchronous = true;
    jellyfin::Item film;
    film.id = "m-1";
    film.name = "Big Buck Bunny";
    film.type = jellyfin::ItemType::Movie;
    downloads.add(film);
    p.frames(2);
    CHECK(p.shell.application->toastText() == "\xE2\x80\x9C" "Big Buck Bunny" "\xE2\x80\x9D is downloaded.");
    // an episode: its series, season and number, as in the Downloads tab
    jellyfin::Item episode;
    episode.id = "e-1";
    episode.name = "Pilot";
    episode.type = jellyfin::ItemType::Episode;
    episode.seriesName = "Test Show";
    episode.parentIndexNumber = 1;
    episode.indexNumber = 1;
    downloads.add(episode);
    p.frames(2);
    const std::string title = app::Downloads::title(episode);
    CHECK(title.rfind("Test Show \xC2\xB7 ", 0) == 0);
    CHECK(title.find("Pilot") != std::string::npos);
    CHECK(p.shell.application->toastText() == "\xE2\x80\x9C" + title + "\xE2\x80\x9D is downloaded.");
    core::setDataRoot({});
}

TEST_CASE("downloads: on the Downloads tab, X pauses the running download and resumes it") {
    Playing p;
    core::setDataRoot(p.shell.dir.path);
    p.shell.session.synchronous = false;
    jellyfin::Item movie;
    movie.id = "m-slow";
    movie.name = "Slow film";
    movie.type = jellyfin::ItemType::Movie;
    app::Downloads& downloads = p.shell.session.downloads();
    downloads.add(movie);
    p.shell.application->push(app::makeDownloads(p.shell.session));
    p.frames(5);
    ui::View* row = findPressable(p.shell.application->root(), "Slow film");
    REQUIRE(row != nullptr);
    REQUIRE(p.shell.application->focus().focus(row));
    // running: X pauses it, and the order cannot change (nothing goes above the running one)
    CHECK(hasHint(p.shell, "Pause"));
    CHECK_FALSE(hasHint(p.shell, "Select"));
    CHECK_FALSE(hasHint(p.shell, "Move up"));
    pressAnywhere(p.shell, "Slow film");
    CHECK(downloads.find("m-slow")->state == app::Downloads::State::Paused);
    REQUIRE(waitFor(p, [&] { return downloads.runningId().empty(); }));
    CHECK(showsSomewhere(*p.shell.application, "Paused"));
    CHECK(hasHint(p.shell, "Resume"));
    CHECK_FALSE(hasHint(p.shell, "Pause"));
    CHECK(hasHint(p.shell, "Move up"));
    pressAnywhere(p.shell, "Slow film");
    CHECK(downloads.find("m-slow")->state == app::Downloads::State::Running);
    CHECK(hasHint(p.shell, "Pause"));
    p.shell.session.stopTransfers();
    core::setDataRoot({});
}

TEST_CASE("downloads: paused on a USB drive, it goes on there and the file on the drive is whole") {
    UsbDrive drive;
    Playing p;
    core::setDataRoot(p.shell.dir.path);
    p.shell.session.usbFtp = drive.client();
    p.shell.session.settings().downloadTarget = "usb";
    p.shell.session.synchronous = false;
    jellyfin::Item movie;
    movie.id = "m-resume";
    movie.name = "Resumed film";
    movie.type = jellyfin::ItemType::Movie;
    app::Downloads& downloads = p.shell.session.downloads();
    downloads.add(movie);
    const auto* entry = downloads.find("m-resume");
    REQUIRE(entry != nullptr);
    REQUIRE(waitFor(p, [&] { return entry->received > 256 * 1024; }));
    downloads.pause("m-resume");
    REQUIRE(waitFor(p, [&] { return downloads.runningId().empty(); }));
    const std::string part = drive.root.path + "/mnt/usb0/Emberly/m-resume.mkv.part";
    REQUIRE(std::filesystem::exists(part));
    const auto kept = static_cast<std::int64_t>(std::filesystem::file_size(part));
    CHECK(kept > 0);
    downloads.resume("m-resume");
    REQUIRE(waitFor(p, [&] { return entry->state == app::Downloads::State::Done; }));
    std::string range;
    for (const auto& seen : p.server.requests()) {
        if (seen.path == "/Items/m-resume/Download") {
            range = seen.range;
        }
    }
    CHECK(range == "bytes=" + std::to_string(kept) + "-");
    const std::string film = readAll(drive.root.path + "/mnt/usb0/Emberly/m-resume.mkv");
    REQUIRE(film.size() == 4u * 1024u * 1024u);
    bool same = true;
    for (std::size_t i = 0; i < film.size() && same; ++i) {
        same = static_cast<unsigned char>(film[i]) == i % 251;
    }
    CHECK(same);
    p.shell.session.stopTransfers();
    core::setDataRoot({});
}

TEST_CASE("settings: the subtitles' size and background are chosen and saved") {
    SettingsShell s;
    CHECK(shows(*s.shell.application, "Subtitle size"));
    pressAnywhere(s.shell, "Subtitle size");
    REQUIRE(s.shell.application->hasModal());
    pressAnywhere(s.shell, "Large");
    CHECK(s.shell.session.settings().subtitleSize == "large");
    pressAnywhere(s.shell, "Subtitle background");
    CHECK(s.shell.session.settings().subtitleBackground);
    CHECK(app::loadSettings(s.shell.dir.path + "/settings.json").subtitleSize == "large");
    CHECK(app::loadSettings(s.shell.dir.path + "/settings.json").subtitleBackground);
}
