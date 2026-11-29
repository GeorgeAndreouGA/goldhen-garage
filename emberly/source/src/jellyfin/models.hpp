#pragma once

#include <cstdint>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "core/result.hpp"

namespace playfin::jellyfin {

enum class ItemType {
    Movie,
    Series,
    Season,
    Episode,
    BoxSet,
    Folder,
    CollectionFolder,
    UserView,
    MusicAlbum,
    MusicArtist,
    Audio,
    Playlist,
    TvChannel,
    Program,
    Person,
    MusicGenre,
    Video,
    Other,
};
ItemType itemTypeFromName(std::string_view name);

struct UserData {
    bool played = false;
    bool favorite = false;
    std::int64_t positionTicks = 0;
    double playedPercentage = 0;
    int unplayedCount = 0;
};

struct ImageTags {
    std::string primary;
    std::string thumb;
    std::string logo;
    std::vector<std::string> backdrops;
    std::string parentThumbItemId;
    std::string parentThumb;
    std::string parentBackdropItemId;
    std::vector<std::string> parentBackdrops;
    std::string seriesPrimary;
    std::string albumPrimary;  // music tracks: their album's cover
    // Emby: a picture the item borrows (an album's from its songs, a song's or a season's from its parent...)
    std::string primaryItemId;
    std::string primaryItemTag;
    std::string parentPrimaryItemId;
    std::string parentPrimary;
    std::string channelPrimary;
    double primaryAspectRatio = 0;
};

// Playback (PlaybackInfo, media segments)
enum class StreamType { Video, Audio, Subtitle, Other };

struct MediaStream {
    int index = -1;
    StreamType type = StreamType::Other;
    std::string codec;  // lower case
    std::string language;
    std::string title;
    std::string displayTitle;
    std::string deliveryMethod;  // subtitles: Embed, External, Encode, Hls
    std::string deliveryUrl;     // server path of an External subtitle
    bool isDefault = false;
    bool isForced = false;
    bool isExternal = false;
    int width = 0;
    int height = 0;
    int channels = 0;
    std::string videoRangeType;  // SDR, HDR10, HDR10Plus, HLG, DOVI, DOVIWithHDR10…
};

struct MediaSource {
    std::string id;
    std::string name;  // a version's name ("Film 4K")
    std::string container;
    std::string transcodingUrl;  // server path with query, when the server transcodes
    std::string liveStreamId;    // a live channel's stream opened by PlaybackInfo (closed by the client)
    std::string path;            // where the server reads it (a live channel: its tuner's stream address)
    std::string protocol;        // "File", "Http"…
    bool isInfiniteStream = false;
    bool supportsDirectPlay = false;
    bool supportsDirectStream = false;
    bool supportsTranscoding = false;
    int defaultAudioIndex = -1;
    int defaultSubtitleIndex = -1;
    std::int64_t runTimeTicks = 0;
    std::int64_t size = 0;  // bytes of the file, when the server knows it
    std::vector<MediaStream> streams;
};

// Someone in a film or series: an actor (with the role), a director, a writer…
struct Person {
    std::string id;
    std::string name;
    std::string role;
    std::string type;  // Actor, Director, Writer, Producer, GuestStar…
    std::string imageTag;
};

// A chapter of a video, as the file names it ("Intro", "Opening", "Générique de fin"…).
struct Chapter {
    std::string name;
    std::int64_t startTicks = 0;
};

constexpr std::size_t kMaxChapters = 256;

// The server's trickplay pictures of a version at one width (Jellyfin 10.9+): sheets of tileWidth x tileHeight
// pictures of width x height, one every intervalMs, thumbnailCount in all.
struct TrickplayInfo {
    int width = 0;
    int height = 0;
    int tileWidth = 0;
    int tileHeight = 0;
    int thumbnailCount = 0;
    std::int64_t intervalMs = 0;
};

struct Item {
    std::string id;
    std::string name;
    std::string serverId;
    ItemType type = ItemType::Other;
    std::string seriesId;
    std::string seriesName;
    std::string seasonId;
    std::string seasonName;
    std::string parentId;
    std::string collectionType;
    std::string mediaType;  // "Video", "Audio" (playlists)
    std::string overview;
    std::string officialRating;
    std::string premiereDate;
    int indexNumber = 0;
    int parentIndexNumber = 0;
    int productionYear = 0;
    int childCount = 0;
    std::int64_t runTimeTicks = 0;
    double communityRating = 0;
    std::vector<std::string> genres;
    std::string role;  // a person in a cast: their part ("Frank"), else their job
    ImageTags images;
    UserData userData;
    // music
    std::string album;
    std::string albumId;
    std::string albumArtist;
    std::string albumArtistId;  // the first of AlbumArtists
    std::vector<std::string> artists;
    // Live TV
    std::string channelId;
    std::string channelName;
    std::string channelNumber;
    std::int64_t startUtc = 0;  // programmes: seconds since 1970 (UTC), 0 when unknown
    std::int64_t endUtc = 0;
    std::string timerId;  // a programme scheduled to be recorded
    std::string channelType;  // a channel: "TV" or "Radio"
    // a programme's kind, as the guide gives it
    bool isMovie = false;
    bool isSports = false;
    bool isNews = false;
    bool isKids = false;
    std::shared_ptr<const Item> currentProgram;  // channels listed with their programme on now
    // a single item's details (/Items/{id}): its people and versions
    std::vector<Person> people;
    std::vector<MediaSource> mediaSources;
    std::vector<Chapter> chapters;  // in the order of the file
    std::map<std::string, std::vector<TrickplayInfo>> trickplay;  // media source id -> one per width
    // a file played without the server: a USB drive's ("pfusb:///mnt/usb0/Films/x.mkv"); never from a server
    std::string localUrl;
};

// A scheduled recording.
struct Timer {
    std::string id;
    std::string programId;
    std::string channelId;
    std::string name;
    std::int64_t startUtc = 0;
    std::int64_t endUtc = 0;
    std::string status;  // New, InProgress, Completed, Cancelled…
};

// "2026-10-16T19:30:00.0000000Z" → seconds since 1970 (UTC); 0 when it is not such a date.
std::int64_t parseUtc(std::string_view text);
// seconds since 1970 → "2026-10-16T19:30:00Z"
std::string utcText(std::int64_t seconds);

struct ItemPage {
    std::vector<Item> items;
    int total = 0;
    int start = 0;
};

struct ServerInfo {
    std::string id;
    std::string name;
    std::string version;
    std::string localAddress;
    std::string productName;  // "Jellyfin Server"; Emby leaves it out or names itself
    bool startupCompleted = false;
    bool emby = false;  // an Emby server (4.x API), else Jellyfin
};

struct PublicUser {
    std::string id;
    std::string name;
    std::string primaryImageTag;
    bool hasPassword = true;
};

struct UserInfo {
    std::string id;
    std::string name;
    std::string serverId;
};

struct AuthResult {
    std::string token;
    std::string gameToken;  // the in-game music plugin's sign-in (Client::signInGameMusic), empty without one
    std::string serverId;
    UserInfo user;
};

struct QuickConnectState {
    std::string code;
    std::string secret;
    bool authenticated = false;
};

struct PlaybackInfo {
    std::string playSessionId;
    std::string errorCode;  // set by the server when nothing can be played
    std::vector<MediaSource> sources;
};

enum class SegmentType { Intro, Outro, Other };

struct MediaSegment {
    SegmentType type = SegmentType::Other;
    std::int64_t startTicks = 0;
    std::int64_t endTicks = 0;
};

constexpr std::size_t kMaxMediaSources = 64;
constexpr std::size_t kMaxMediaStreams = 512;
constexpr std::size_t kMaxSegments = 256;
constexpr std::size_t kMaxTimers = 1000;
constexpr std::size_t kMaxPeople = 200;

// x.y.z (missing parts are 0)
struct Version {
    int x = 0;
    int y = 0;
    int z = 0;
};
std::optional<Version> parseVersion(std::string_view text);
bool versionAtLeast(const Version& version, int x, int y);

// Parsers never throw or crash; anything unusable is BadResponse.
core::Result<ServerInfo> parseServerInfo(std::string_view text);
core::Result<std::vector<PublicUser>> parsePublicUsers(std::string_view text);
core::Result<UserInfo> parseUser(std::string_view text);
core::Result<AuthResult> parseAuth(std::string_view text);
core::Result<QuickConnectState> parseQuickConnect(std::string_view text);
core::Result<bool> parseBool(std::string_view text);
// {"Items":[...],"TotalRecordCount":n,"StartIndex":n} or a bare array; items without Id are dropped
core::Result<ItemPage> parseItemPage(std::string_view text);

// The episodes before and after `id` in a series' list (in order, every season): specials (season 0) are skipped
// unless `id` is one.
struct AdjacentEpisodes {
    std::optional<Item> previous;
    std::optional<Item> next;
};
AdjacentEpisodes adjacentEpisodes(const std::vector<Item>& episodes, const std::string& id);
core::Result<Item> parseItem(std::string_view text);
core::Result<PlaybackInfo> parsePlaybackInfo(std::string_view text);
core::Result<std::vector<Timer>> parseTimers(std::string_view text);
// {"Items":[...]} of /MediaSegments
core::Result<std::vector<MediaSegment>> parseMediaSegments(std::string_view text);

}  // namespace playfin::jellyfin
