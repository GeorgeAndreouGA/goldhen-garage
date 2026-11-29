#include "app/shell/music_player.hpp"

#include "app/shell/usb.hpp"

#include <algorithm>
#include <chrono>
#include <thread>

#include <sys/stat.h>

#include <map>
#include <mutex>

#include "app/shell/engine_options.hpp"
#include "app/shell/session.hpp"
#include "core/data_dir.hpp"
#include "core/file_io.hpp"
#include "core/log.hpp"
#include "platform/platform.hpp"
#include "player/game_music.hpp"
#include "player/profile.hpp"
#include "ui/application.hpp"

namespace playfin::app {

namespace {

struct Loaded {
    core::Result<player::StreamChoice> choice = player::StreamChoice{};
};

}  // namespace

MusicPlayer::MusicPlayer(AppSession& session) : session_(session) {}

MusicPlayer::~MusicPlayer() { token_.cancel(); }

std::int64_t MusicPlayer::now() const {
    return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch())
        .count();
}

void MusicPlayer::play(std::vector<jellyfin::Item> tracks, int start, bool shuffle) {
    stop();
    queue_.set(std::move(tracks), start, shuffle);
    failures_ = 0;
    startCurrent();
}

void MusicPlayer::enqueue(std::vector<jellyfin::Item> tracks, bool next) {
    if (tracks.empty()) {
        return;
    }
    if (!active()) {
        play(std::move(tracks), 0, false);
        return;
    }
    queue_.insert(std::move(tracks), next);
    ++changes_;
}

jellyfin::PlaybackState MusicPlayer::playbackState() const {
    jellyfin::PlaybackState state;
    state.itemId = itemId_;
    state.mediaSourceId = stream_.mediaSourceId;
    state.playSessionId = stream_.playSessionId;
    state.transcoding = stream_.transcoding;
    if (engine_) {
        const player::Engine::State engine = engine_->state();
        state.positionTicks = static_cast<std::int64_t>(engine.position * player::kTicksPerSecond);
        state.paused = engine.paused;
    }
    return state;
}

void MusicPlayer::send(player::ReportKind kind, const jellyfin::PlaybackState& state) {
    const auto client = session_.client();
    if (!client) {
        return;
    }
    session_.submit([client, kind, state] { player::sendReport(*client, kind, state); });
}

// the current track: PlaybackInfo (on a worker), then the engine loads its stream
void MusicPlayer::startCurrent() {
    token_.cancel();
    token_ = core::CancelToken();
    if (reporter_) {
        reporter_->stop(playbackState());
        reporter_.reset();
    }
    const jellyfin::Item* track = queue_.current();
    const auto client = session_.client();
    const bool local = track != nullptr && !track->localUrl.empty();  // a file on a USB drive, no server
    if (track == nullptr || (!local && !client)) {
        stop();
        return;
    }
    if (engine_ && engineLocal_ != local) {
        engine_.reset();  // a server's engine sends its header; a local one reads USB files
    }
    if (!engine_) {
        player::EngineOptions options = local ? engineOptionsLocal(session_.synchronous, usbOpener(session_.usbFtp))
                                              : engineOptionsFor(*client, session_.synchronous);
        options.audioOnly = true;
        engineLocal_ = local;
        engine_ = player::Engine::create(options, [] {});  // update() polls it every frame
        if (engine_) {
            engine_->setVolume(session_.settings().volume);
        }
        if (!engine_) {
            PF_LOG_ERROR("music: no engine");
            stop();
            return;
        }
    }
    engine_->setPaused(true);  // the previous track stays silent (and cannot end) while the next one loads
    itemId_ = track->id;
    stream_ = player::StreamChoice{};
    analysis_.reset();  // the previous track's visualizer decoding stops
    analysisFor_.clear();
    loading_ = true;
    ++changes_;
    if (local) {  // nothing to ask a server, nothing to report to it
        engine_->load(track->localUrl, 0);
        engine_->setPaused(false);
        return;
    }
    reporter_ = std::make_unique<player::Reporter>(
        [this](player::ReportKind kind, const jellyfin::PlaybackState& state) { send(kind, state); });
    jellyfin::PlaybackRequest request;
    request.maxBitrate = session_.settings().maxBitrate;
    player::DirectPlayLimits limits;
    limits.maxBitrate = request.maxBitrate;
    request.deviceProfileJson = player::deviceProfileJson(limits);
    const std::string id = track->id;
    const core::CancelToken token = token_;
    std::function<Loaded()> job = [client, id, request, token] {
        Loaded loaded;
        const auto info = client->playbackInfo(id, request, token);
        if (!info.ok()) {
            loaded.choice = info.error();
        } else {
            loaded.choice = player::chooseStream(client->session(), id, info.value(), player::MediaKind::Audio);
        }
        return loaded;
    };
    std::function<void(Loaded)> done = [this](Loaded loaded) {
        if (!loaded.choice.ok()) {
            failed(loaded.choice.error().message.c_str());
            return;
        }
        stream_ = loaded.choice.value();
        engine_->load(stream_.url, 0);
        engine_->setPaused(false);
    };
    ui::Application* app = ui::Application::current();
    if (session_.synchronous || app == nullptr) {
        done(job());
    } else {
        core::runAsync<Loaded>(app->pool(), app->mainQueue(), std::move(job), std::move(done), token);
    }
}

void MusicPlayer::failed(const char* why) {
    PF_LOG_WARN("music: track %s cannot play: %s", itemId_.c_str(), why);
    loading_ = false;
    ++failures_;
    if (failures_ >= static_cast<int>(queue_.items().size())) {
        stop();  // nothing in the queue plays
        return;
    }
    advance(true);
}

void MusicPlayer::advance(bool userAction) {
    if (queue_.next(userAction)) {
        startCurrent();
    } else {
        stop();
    }
}

void MusicPlayer::togglePause() {
    if (!engine_ || loading_) {
        return;
    }
    const bool paused = !engine_->state().paused;
    engine_->setPaused(paused);
    if (reporter_) {
        jellyfin::PlaybackState state = playbackState();
        state.paused = paused;
        reporter_->onPause(now(), state);
    }
    ++changes_;
}

void MusicPlayer::next() {
    if (active()) {
        advance(true);
    }
}

void MusicPlayer::previous() {
    if (!active()) {
        return;
    }
    const double position = engine_ ? engine_->state().position : 0;
    if (queue_.previous(position) == player::Queue::Back::Restart) {
        seekTo(0);
    } else {
        startCurrent();
    }
}

void MusicPlayer::seekTo(double seconds) {
    if (!engine_ || loading_) {
        return;
    }
    engine_->seekTo(seconds < 0 ? 0 : seconds);
    if (reporter_) {
        reporter_->onSeek(now(), playbackState());
    }
    ++changes_;
}

void MusicPlayer::jump(int offset) {
    const jellyfin::Item* before = queue_.current();
    queue_.jump(offset);
    if (queue_.current() != before) {
        startCurrent();
    }
}

void MusicPlayer::setShuffle(bool on) {
    queue_.setShuffle(on);
    ++changes_;
}

void MusicPlayer::setRepeat(player::Repeat repeat) {
    queue_.setRepeat(repeat);
    ++changes_;
}

void MusicPlayer::stop() {
    token_.cancel();
    if (reporter_) {
        reporter_->stop(playbackState());
        reporter_.reset();
    }
    engine_.reset();
    analysis_.reset();
    analysisFor_.clear();
    queue_.set({}, 0, false);
    loading_ = false;
    itemId_.clear();
    ++changes_;
}

void MusicPlayer::listen(const void* owner, std::function<void()> changed) {
    unlisten(owner);
    listeners_.emplace_back(owner, std::move(changed));
}

void MusicPlayer::unlisten(const void* owner) {
    listeners_.erase(std::remove_if(listeners_.begin(), listeners_.end(),
                                    [owner](const auto& entry) { return entry.first == owner; }),
                     listeners_.end());
}

void MusicPlayer::update() {
    updateEngine();
    followGame();
    handOff();
    if (notified_ != changes_) {
        notified_ = changes_;
        const auto listeners = listeners_;  // a listener may stop listening (its view goes away)
        for (const auto& entry : listeners) {
            const bool still = std::any_of(listeners_.begin(), listeners_.end(),
                                           [&](const auto& current) { return current.first == entry.first; });
            if (still) {
                entry.second();
            }
        }
    }
}

void MusicPlayer::updateEngine() {
    if (!engine_) {
        return;
    }
    for (const player::EngineEvent event : engine_->drainEvents()) {
        switch (event) {
        case player::EngineEvent::FileLoaded:
            loading_ = false;
            failures_ = 0;
            if (session_.frozenPlayback) {  // at 0:00 exactly: a few milliseconds may have played
                engine_->setPaused(true);
                engine_->seekTo(0);
            }
            if (reporter_) {
                reporter_->onFirstFrame(now(), playbackState());
            }
            tagsPending_ = queue_.current() != nullptr && !queue_.current()->localUrl.empty();
            if (pendingSeek_ >= 0) {  // where the game music was in this track
                engine_->seekTo(pendingSeek_);
                engine_->setPaused(pendingPause_);
                pendingSeek_ = -1;
            }
            ++changes_;
            break;
        case player::EngineEvent::EndOfFile:
            advance(false);
            break;
        case player::EngineEvent::Error:
            failed(engine_ ? engine_->state().error.c_str() : "error");
            break;
        case player::EngineEvent::FirstFrame:
        case player::EngineEvent::Seeked:
            break;
        }
        if (!engine_) {
            return;  // stopped by the event
        }
    }
    if (tagsPending_ && !loading_) {
        // a file of a USB drive: its own tags rather than its file name (mpv may read them after the file is loaded)
        const std::string title = engine_->tag("title");
        if (!title.empty() || engine_->state().position > 3) {
            tagsPending_ = false;
            queue_.describeCurrent(title, engine_->tag("artist"), engine_->tag("album"));
            ++changes_;
        }
    }
    const player::Engine::State state = engine_->state();
    if (reporter_ && !loading_) {
        reporter_->tick(now(), playbackState());
    }
    const long second = static_cast<long>(state.position);
    if (second != lastSecond_ || state.paused != lastPaused_) {
        lastSecond_ = second;
        lastPaused_ = state.paused;
        ++changes_;
    }
}

void MusicPlayer::handOff() {
    if (!active() && !handedOff_) {
        return;  // nothing played since the app started: the plugin keeps what it has
    }
    const Status now = status();
    if (now.loading) {
        return;
    }
    const int volume = session_.settings().volume;
    std::string signature;
    if (now.track != nullptr) {
        signature = now.track->id + (now.paused ? "|p|" : "|r|") + std::to_string(volume) + "|" +
                    std::to_string(static_cast<int>(queue_.repeat())) + (queue_.shuffle() ? "s" : "o") +
                    std::to_string(queue_.items().size()) + "|" + std::to_string(static_cast<long>(now.position / 10));
    }
    if (signature == handOffSignature_ && handedOff_) {
        return;
    }
    const auto client = session_.client();
    const auto path = core::dataPath(player::kGameMusicFile);
    if (!path) {
        return;
    }
    handOffSignature_ = signature;
    handedOff_ = true;
    player::GameMusicSnapshot snapshot;
    snapshot.stamp = static_cast<std::uint64_t>(
        std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::system_clock::now().time_since_epoch())
            .count());
    snapshot.playing = now.track != nullptr && !now.paused;
    snapshot.volume = volume;
    snapshot.positionSeconds = now.position;
    const std::string text =
        client ? player::gameMusicText(client->session(), queue_, snapshot)
               : player::gameMusicText(jellyfin::Session{}, player::Queue{}, snapshot);  // signed out: nothing
    const std::uint64_t stamp = snapshot.stamp;
    if (client) {
        handOffStamp_ = stamp;
        handOffOffsets_ = player::gameMusicOffsets(client->session(), queue_);
        handOffAt_ = static_cast<long long>(stamp / 1000);
    }
    // the plugin checks the server's certificate against what Emberly trusts: written once per server
    const auto caPath = core::dataPath(player::kGameMusicCaFile);
    std::shared_ptr<const jellyfin::Client> caClient;
    if (client && caPath && client->session().baseUrl.rfind("https://", 0) == 0 && now.track != nullptr) {
        caClient = client;
    }
    std::function<void()> write = [file = *path, text, stamp, caClient, sourceClient = client,
                                   caFile = caPath.value_or("")] {
        if (caClient) {
            const std::string baseUrl = caClient->session().baseUrl;
            std::string current;
            core::readSmallFile(caFile, 2 * 1024 * 1024, current);
            // once per start of Emberly too: a renewed certificate (a self-signed one above all) is picked up
            static std::string readThisRun;
            if (current.rfind(player::gameMusicCaHeader(baseUrl), 0) != 0 || readThisRun != baseUrl) {
                const auto chain = caClient->certificateChain();
                std::string authorities;
                core::readSmallFile(platform::resourceDir() + "/certs/cacert.pem", 2 * 1024 * 1024, authorities);
                if (chain.ok()) {
                    if (core::writeFileAtomic(caFile, player::gameMusicCaText(baseUrl, chain.value(), authorities))) {
                        ::chmod(caFile.c_str(), 0644);
                        readThisRun = baseUrl;
                    }
                } else {
                    PF_LOG_WARN("game music: no certificate chain: %s", chain.error().message.c_str());
                }
            }
        }
        // each track's media source: asked once per track (a few at a time), kept for the next hand-offs
        std::string out = text;
        if (sourceClient) {
            static std::mutex sourcesLock;
            static std::map<std::string, std::string> sources;
            const std::vector<std::string> ids = player::gameMusicTrackIds(text);
            std::vector<std::string> missing;
            {
                const std::lock_guard<std::mutex> guard(sourcesLock);
                for (const std::string& id : ids) {
                    if (sources.find(id) == sources.end()) {
                        missing.push_back(id);
                    }
                }
            }
            for (std::size_t i = 0; i < missing.size(); i += 50) {
                const std::vector<std::string> chunk(missing.begin() + static_cast<std::ptrdiff_t>(i),
                                                     missing.begin() +
                                                         static_cast<std::ptrdiff_t>(std::min(missing.size(), i + 50)));
                const auto found = sourceClient->mediaSourceIds(chunk);
                if (!found.ok()) {
                    PF_LOG_WARN("game music: no media sources: %s", found.error().message.c_str());
                    break;
                }
                const std::lock_guard<std::mutex> guard(sourcesLock);
                if (sources.size() > 20000) {
                    sources.clear();
                }
                for (const auto& [item, source] : found.value()) {
                    sources[item] = source;
                }
            }
            std::map<std::string, std::string> known;
            {
                const std::lock_guard<std::mutex> guard(sourcesLock);
                for (const std::string& id : ids) {
                    const auto at = sources.find(id);
                    if (at != sources.end()) {
                        known.emplace(id, at->second);
                    }
                }
            }
            out = player::gameMusicWithSources(text, known);
        }
        static std::mutex lock;
        static std::uint64_t written = 0;
        const std::lock_guard<std::mutex> guard(lock);
        if (stamp < written) {
            return;  // a newer one went first
        }
        written = stamp;
        if (core::writeFileAtomic(file, out)) {
            ::chmod(file.c_str(), 0644);  // the plugin reads it from inside a game
        }
    };
    if (session_.synchronous) {
        write();
    } else {
        session_.submit(std::move(write));
    }
}

void MusicPlayer::followGame() {
    const long long nowMs = static_cast<long long>(
        std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::system_clock::now().time_since_epoch())
            .count());
    if (nowMs - gameCheckedAt_ < 2000 || handOffStamp_ == 0 || !active() || loading_) {
        return;
    }
    gameCheckedAt_ = nowMs;
    const auto path = core::dataPath(player::kGameMusicStateFile);
    struct stat info {};
    if (!path || ::stat(path->c_str(), &info) != 0) {
        return;
    }
    const long long written = static_cast<long long>(info.st_mtime);
    if (written == gamePlaceTime_ || written < handOffAt_) {
        return;  // nothing new, or older than the queue Emberly handed over
    }
    gamePlaceTime_ = written;
    std::string text;
    if (core::readSmallFile(*path, 4096, text) != core::ReadStatus::Ok) {
        return;
    }
    const auto place = player::parseGameMusicState(text);
    if (!place || place->stamp != handOffStamp_ || place->index >= static_cast<int>(handOffOffsets_.size())) {
        return;  // another queue's place (an older one, or one Emberly has replaced since)
    }
    const int offset = handOffOffsets_[static_cast<std::size_t>(place->index)];
    const double seconds = static_cast<double>(place->positionMs) / 1000.0;
    PF_LOG_INFO("game music: going on from the game (track +%d at %.0f s, %s)", offset, seconds,
                place->playing ? "playing" : "paused");
    if (place->volume != session_.settings().volume) {
        setVolume(place->volume);
    }
    if (offset > 0) {
        queue_.jumpAround(offset);
        pendingSeek_ = seconds;
        pendingPause_ = !place->playing;
        startCurrent();
        return;
    }
    if (engine_) {
        engine_->seekTo(seconds);
        engine_->setPaused(!place->playing);
        ++changes_;
    }
}

MusicPlayer::Status MusicPlayer::status() const {
    Status status;
    status.track = queue_.current();
    status.loading = loading_;
    if (engine_) {
        const player::Engine::State state = engine_->state();
        status.position = state.position;
        status.duration = state.duration;
        status.paused = state.paused;
    }
    if (status.duration <= 0 && status.track != nullptr) {
        status.duration = static_cast<double>(status.track->runTimeTicks) / player::kTicksPerSecond;
    }
    return status;
}

void MusicPlayer::setVolume(int percent) {
    percent = percent < 0 ? 0 : percent > 100 ? 100 : percent;
    session_.settings().volume = percent;
    session_.saveSettings();
    if (engine_) {
        engine_->setVolume(percent);
    }
    ++changes_;
}

std::optional<player::SpectrumFrame> MusicPlayer::spectrum(double seconds) {
    if (stream_.url.empty() || itemId_.empty()) {
        return std::nullopt;
    }
    if (analysisFor_ != itemId_) {
        analysis_.reset();  // the previous track's decoding stops
        analysisFor_ = itemId_;
        const auto client = session_.client();
        if (!client) {
            return std::nullopt;
        }
        // the same header and TLS settings as the player's stream of this track
        const player::EngineOptions options = engineOptionsFor(*client, session_.synchronous);
        player::AudioAnalysis::Source source;
        source.url = stream_.url;
        source.authorization = options.authorization;
        source.verifyTls = options.verifyTls;
        source.caFile = options.caFile;
        analysis_ = std::make_unique<player::AudioAnalysis>(std::move(source));
        // test mode: the whole (short) track first, so that screenshots are the same on every run
        for (int i = 0; session_.synchronous && i < 500 && !analysis_->finished() && !analysis_->failed(); ++i) {
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
        }
    }
    return analysis_ ? analysis_->at(seconds) : std::nullopt;
}

}  // namespace playfin::app
