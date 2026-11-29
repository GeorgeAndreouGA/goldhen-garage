#pragma once

#include <functional>
#include <memory>
#include <optional>
#include <utility>
#include <vector>

#include "core/task.hpp"
#include "jellyfin/models.hpp"
#include "player/audio_analysis.hpp"
#include "player/engine.hpp"
#include "player/queue.hpp"
#include "player/session.hpp"

namespace playfin::app {

class AppSession;

// The music that keeps playing while the user browses: a queue of tracks, an engine without video, the reports
// to the server (one playback session per track). Owned by the AppSession; main thread; update() every frame.
class MusicPlayer {
public:
    explicit MusicPlayer(AppSession& session);
    ~MusicPlayer();
    MusicPlayer(const MusicPlayer&) = delete;
    MusicPlayer& operator=(const MusicPlayer&) = delete;

    void play(std::vector<jellyfin::Item> tracks, int start, bool shuffle);
    // Plays tracks after the current one (`next`) or at the end of the queue; with nothing playing, plays them.
    void enqueue(std::vector<jellyfin::Item> tracks, bool next);
    void togglePause();
    void next();
    // Restarts the track after its first 3 s, else the previous track.
    void previous();
    void seekTo(double seconds);
    void jump(int offset);  // the offset-th upcoming track
    void setShuffle(bool on);
    void setRepeat(player::Repeat repeat);
    // 0 to 100, kept in the settings (the video player's too)
    void setVolume(int percent);
    // Reports the track stopped, forgets the queue and closes the engine.
    void stop();
    // Engine events, reports, the next track when one ends.
    void update();

    bool active() const { return !queue_.empty(); }
    struct Status {
        const jellyfin::Item* track = nullptr;
        double position = 0;  // seconds
        double duration = 0;
        bool paused = false;
        bool loading = false;
    };
    Status status() const;
    const player::Queue& queue() const { return queue_; }
    // Grows whenever what Status shows changes (a track, pause, each second of the position): screens redraw then.
    unsigned changes() const { return changes_; }
    // `changed` runs after update() when something changed (once per frame at most); views listening are owners.
    void listen(const void* owner, std::function<void()> changed);
    void unlisten(const void* owner);

    // The visualizer's picture of the current track at `seconds` (its decoding starts on the first call), nullopt
    // until there.
    std::optional<player::SpectrumFrame> spectrum(double seconds);

private:
    void startCurrent();
    void updateEngine();
    void advance(bool userAction);
    void failed(const char* why);
    jellyfin::PlaybackState playbackState() const;
    void send(player::ReportKind kind, const jellyfin::PlaybackState& state);
    // The queue for the in-game music plugin (player/game_music.hpp), written when it changes and every 10 s.
    void handOff();
    // Back from a game: goes on where the plugin was (its track, place, pause and volume), when it played the queue
    // handed to it last.
    void followGame();
    std::int64_t now() const;

    AppSession& session_;
    std::unique_ptr<player::Engine> engine_;
    bool engineLocal_ = false;  // engine_ plays USB files (no server header)
    bool tagsPending_ = false;  // a USB file's tags not read yet
    std::unique_ptr<player::AudioAnalysis> analysis_;  // the current track's, for the visualizer
    std::string analysisFor_;
    player::Queue queue_;
    std::unique_ptr<player::Reporter> reporter_;
    player::StreamChoice stream_;
    std::string itemId_;
    core::CancelToken token_;  // the track being loaded: cancelled when another one starts
    int failures_ = 0;         // tracks in a row that could not play
    bool loading_ = false;
    unsigned changes_ = 0;
    unsigned notified_ = 0;
    std::vector<std::pair<const void*, std::function<void()>>> listeners_;
    std::string handOffSignature_;
    bool handedOff_ = false;
    std::uint64_t handOffStamp_ = 0;   // the queue file written last
    std::vector<int> handOffOffsets_;  // its tracks' offsets from the current one
    long long handOffAt_ = 0;          // when (seconds since 1970)
    long long gameCheckedAt_ = 0;      // milliseconds since 1970
    long long gamePlaceTime_ = 0;      // the plugin's place last followed (its file's time)
    double pendingSeek_ = -1;          // the plugin's place in the track that is loading
    bool pendingPause_ = false;
    long lastSecond_ = -1;
    bool lastPaused_ = false;
};

}  // namespace playfin::app
