#include "jellyfin/client.hpp"

#include <algorithm>

#include <utility>

#include "core/version.hpp"
#include "jellyfin/json.hpp"

namespace playfin::jellyfin {

namespace {

constexpr const char* kFields = "Overview,PrimaryImageAspectRatio,ParentId,Genres,DateCreated,ChildCount";
constexpr const char* kImageTypes = "Primary,Backdrop,Thumb,Logo";

std::string clean(std::string_view value) {
    std::string out;
    for (char c : value) {
        if (c != '"' && c != ',' && c != '\r' && c != '\n') {
            out += c;
        }
    }
    return out;
}

std::string join(const std::vector<std::string>& values) {
    std::string out;
    for (const auto& value : values) {
        if (!out.empty()) {
            out += ',';
        }
        out += value;
    }
    return out;
}

template <typename T, typename Parse>
core::Result<T> parsed(const core::Result<net::HttpResponse>& response, Parse parse) {
    if (!response.ok()) {
        return response.error();
    }
    return parse(response.value().body);
}

core::Result<core::Unit> unit(const core::Result<net::HttpResponse>& response) {
    if (!response.ok()) {
        return response.error();
    }
    return core::Unit{};
}

// Error reported when no candidate answers: the most useful to the user wins. An untrusted certificate comes first
// (the UI can ask to trust it), but only once every other candidate has been tried.
int rank(core::ErrorKind kind) {
    switch (kind) {
    case core::ErrorKind::CertificateUntrusted:
        return 5;
    case core::ErrorKind::BadResponse:
        return 4;
    case core::ErrorKind::Unauthorized:
    case core::ErrorKind::NotFound:
    case core::ErrorKind::Server:
        return 3;
    case core::ErrorKind::Tls:
        return 2;
    case core::ErrorKind::Timeout:
        return 1;
    default:
        return 0;
    }
}

}  // namespace

const char* imageTypeName(ImageType type) {
    switch (type) {
    case ImageType::Primary:
        return "Primary";
    case ImageType::Thumb:
        return "Thumb";
    case ImageType::Backdrop:
        return "Backdrop";
    case ImageType::Logo:
        return "Logo";
    }
    return "Primary";
}

std::string authorizationHeader(const Session& session) {
    std::string header = "MediaBrowser Client=\"Emberly\", Device=\"" + clean(session.deviceName) + "\", DeviceId=\"" +
                         clean(session.deviceId) + "\", Version=\"" + core::version() + "\"";
    if (!session.token.empty()) {
        header += ", Token=\"" + clean(session.token) + "\"";
    }
    return header;
}

std::vector<std::pair<std::string, std::string>> authHeaders(const Session& session) {
    std::vector<std::pair<std::string, std::string>> headers;
    const std::string value = authorizationHeader(session);
    headers.emplace_back("Authorization", value);
    if (session.emby) {
        headers.emplace_back("X-Emby-Authorization", value);
        if (!session.token.empty()) {
            headers.emplace_back("X-Emby-Token", clean(session.token));
        }
    }
    return headers;
}

std::string withToken(const Session& session, const std::string& url) {
    if (!session.emby || session.token.empty() || url.empty()) {
        return url;
    }
    if (url.find("api_key=") != std::string::npos) {
        return url;
    }
    return url + (url.find('?') == std::string::npos ? "?" : "&") + "api_key=" + net::urlEncode(session.token);
}

std::string defaultDeviceName() {
#ifdef PLAYFIN_PS4
    return "PlayStation 4";
#else
    return "Linux";
#endif
}

core::Result<Connection> connect(const net::HttpClient& http, std::string_view address, const std::string& pin,
                                 const core::CancelToken& token) {
    const auto candidates = net::candidateUrls(address);
    if (candidates.empty()) {
        return core::makeError(core::ErrorKind::InvalidAddress, "this is not a server address");
    }
    return connectCandidates(http, candidates, pin, token);
}

core::Result<Connection> connectCandidates(const net::HttpClient& http, const std::vector<std::string>& candidates,
                                           const std::string& pin, const core::CancelToken& token) {
    core::Error best = core::makeError(core::ErrorKind::Network, "cannot reach the server");
    int bestRank = -1;
    for (const std::string& url : candidates) {
        if (token.cancelled()) {
            return core::makeError(core::ErrorKind::Cancelled, "cancelled");
        }
        Session session;
        session.baseUrl = url;
        session.pin = pin;
        session.connectTimeoutMs = 3000;
        const auto info = Client(http, session).publicInfo(token);
        if (info.ok()) {
            const auto version = parseVersion(info.value().version);
            // Emby 4.x (every release since 2019 speaks this API), Jellyfin 10.10 and later
            const bool supported = version && (info.value().emby ? versionAtLeast(*version, 4, 0)
                                                                 : versionAtLeast(*version, 10, 10));
            if (!supported) {
                return core::makeError(core::ErrorKind::UnsupportedServer,
                                       std::string(info.value().emby ? "Emby " : "Jellyfin ") + info.value().version);
            }
            return Connection{url, info.value()};
        }
        const core::Error& error = info.error();
        if (error.kind == core::ErrorKind::Cancelled) {
            return error;
        }
        if (rank(error.kind) > bestRank) {
            best = error;
            bestRank = rank(error.kind);
        }
    }
    return best;
}

Client::Client(const net::HttpClient& http, Session session) : http_(http), session_(std::move(session)) {}

void Client::setToken(std::string token, std::string userId) {
    session_.token = std::move(token);
    session_.userId = std::move(userId);
}

std::string Client::userPath(const char* emby, const char* jellyfin) const {
    if (session_.emby) {
        return "/Users/" + net::urlEncode(session_.userId) + emby;
    }
    return jellyfin;
}

net::Query Client::userQuery() const {
    net::Query query;
    query.add("userId", session_.userId);
    return query;
}

core::Result<net::HttpResponse> Client::request(const char* method, const std::string& pathAndQuery,
                                                const std::string& body, const core::CancelToken& token,
                                                std::size_t maxBodyBytes) const {
    net::HttpRequest req;
    req.maxBodyBytes = maxBodyBytes;
    req.method = method;
    req.url = session_.baseUrl + pathAndQuery;
    req.connectTimeoutMs = session_.connectTimeoutMs;
    req.headers = authHeaders(session_);
    req.headers.emplace_back("Accept", "application/json");
    if (!body.empty()) {
        req.headers.emplace_back("Content-Type", "application/json");
    }
    req.body = body;
    const bool secure = session_.baseUrl.rfind("https://", 0) == 0;
    auto response = http_.send(req, secure ? session_.pin : std::string(), token);
    if (!response.ok()) {
        return response;
    }
    const long status = response.value().status;
    if (status >= 200 && status < 300) {
        return response;
    }
    const int code = static_cast<int>(status);
    if (status == 401 || status == 403) {
        return core::makeError(core::ErrorKind::Unauthorized, "not authorized", code);
    }
    if (status == 404) {
        return core::makeError(core::ErrorKind::NotFound, "not found", code);
    }
    return core::makeError(core::ErrorKind::Server, "HTTP " + std::to_string(code), code);
}

core::Result<ServerInfo> Client::publicInfo(const core::CancelToken& token) const {
    const auto response = request("GET", "/System/Info/Public", {}, token);
    if (!response.ok() && response.error().kind == core::ErrorKind::NotFound) {
        return core::makeError(core::ErrorKind::BadResponse, "not an Emby or Jellyfin server", 404);
    }
    return parsed<ServerInfo>(response, parseServerInfo);
}

core::Result<std::vector<PublicUser>> Client::publicUsers(const core::CancelToken& token) const {
    return parsed<std::vector<PublicUser>>(request("GET", "/Users/Public", {}, token), parsePublicUsers);
}

core::Result<AuthResult> Client::signIn(const std::string& user, const std::string& password,
                                        const core::CancelToken& token) const {
    const std::string body = json::writeObject({{"Username", user}, {"Pw", password}});
    return parsed<AuthResult>(request("POST", "/Users/AuthenticateByName", body, token), parseAuth);
}

core::Result<bool> Client::quickConnectEnabled(const core::CancelToken& token) const {
    if (session_.emby) {  // a Jellyfin feature: Emby signs in with a password only
        return false;
    }
    return parsed<bool>(request("GET", "/QuickConnect/Enabled", {}, token), parseBool);
}

core::Result<QuickConnectState> Client::quickConnectStart(const core::CancelToken& token) const {
    return parsed<QuickConnectState>(request("POST", "/QuickConnect/Initiate", {}, token), parseQuickConnect);
}

core::Result<QuickConnectState> Client::quickConnectPoll(const std::string& secret,
                                                         const core::CancelToken& token) const {
    const std::string path = "/QuickConnect/Connect" + net::Query().add("secret", secret).str();
    return parsed<QuickConnectState>(request("GET", path, {}, token), parseQuickConnect);
}

core::Result<AuthResult> Client::quickConnectFinish(const std::string& secret, const core::CancelToken& token) const {
    const std::string body = json::writeObject({{"Secret", secret}});
    return parsed<AuthResult>(request("POST", "/Users/AuthenticateWithQuickConnect", body, token), parseAuth);
}

core::Result<UserInfo> Client::currentUser(const core::CancelToken& token) const {
    // Emby has no /Users/Me
    const std::string path = session_.emby && !session_.userId.empty() ? userPath("", "") : "/Users/Me";
    return parsed<UserInfo>(request("GET", path, {}, token), parseUser);
}

core::Result<core::Unit> Client::signOut(const core::CancelToken& token) const {
    return unit(request("POST", "/Sessions/Logout", {}, token));
}

namespace {
Session gameMusicSession(const Session& session) {
    Session game = session;
    game.token.clear();
    game.gameToken.clear();
    game.deviceId = session.deviceId + "-game";
    game.deviceName = "Emberly game music";
    return game;
}
}  // namespace

core::Result<std::string> Client::signInGameMusic(const std::string& user, const std::string& password,
                                                  const core::CancelToken& token) const {
    const Client game(http_, gameMusicSession(session_));
    auto auth = game.signIn(user, password, token);
    if (!auth.ok()) {
        return auth.error();
    }
    return auth.value().token;
}

core::Result<std::vector<std::string>> Client::certificateChain(const core::CancelToken& token) const {
    return http_.fetchCertificateChain(session_.baseUrl + "/", session_.pin, token);
}

core::Result<core::Unit> Client::signOutGameMusic(const std::string& gameToken, const core::CancelToken& token) const {
    if (gameToken.empty()) {
        return core::Unit{};
    }
    Session game = gameMusicSession(session_);
    game.token = gameToken;
    game.userId = session_.userId;
    return Client(http_, game).signOut(token);
}

core::Result<ItemPage> Client::libraries(const core::CancelToken& token) const {
    return parsed<ItemPage>(request("GET", userPath("/Views", "/UserViews") + userQuery().str(), {}, token), parseItemPage);
}

core::Result<ItemPage> Client::latest(const std::string& libraryId, int limit, const core::CancelToken& token) const {
    net::Query query = userQuery();
    query.add("parentId", libraryId).add("limit", limit).add("fields", kFields).add("enableImageTypes", kImageTypes);
    return parsed<ItemPage>(request("GET", userPath("/Items/Latest", "/Items/Latest") + query.str(), {}, token), parseItemPage);
}

core::Result<ItemPage> Client::resume(int limit, const core::CancelToken& token) const {
    net::Query query = userQuery();
    query.add("limit", limit).add("mediaTypes", "Video").add("fields", kFields).add("enableImageTypes", kImageTypes);
    return parsed<ItemPage>(request("GET", userPath("/Items/Resume", "/UserItems/Resume") + query.str(), {}, token), parseItemPage);
}

core::Result<ItemPage> Client::nextUp(int limit, const core::CancelToken& token) const {
    net::Query query = userQuery();
    query.add("limit", limit).add("fields", kFields).add("enableImageTypes", kImageTypes);
    return parsed<ItemPage>(request("GET", "/Shows/NextUp" + query.str(), {}, token), parseItemPage);
}

core::Result<ItemPage> Client::items(const ItemQuery& itemQuery, const core::CancelToken& token) const {
    const auto artistType = std::find(itemQuery.includeTypes.begin(), itemQuery.includeTypes.end(), "MusicArtist");
    if (session_.emby && !itemQuery.searchTerm.empty() && artistType != itemQuery.includeTypes.end()) {
        // Emby keeps artists out of /Items: a search finds them on /Artists, the rest as usual
        net::Query artistQuery = userQuery();
        artistQuery.add("searchTerm", itemQuery.searchTerm)
            .add("limit", itemQuery.limit)
            .add("fields", kFields)
            .add("enableImageTypes", kImageTypes);
        auto artists = parsed<ItemPage>(request("GET", "/Artists" + artistQuery.str(), {}, token), parseItemPage);
        if (!artists.ok()) {
            return artists;
        }
        ItemQuery rest = itemQuery;
        rest.includeTypes.erase(rest.includeTypes.begin() + (artistType - itemQuery.includeTypes.begin()));
        if (rest.includeTypes.empty()) {
            return artists;
        }
        auto others = items(rest, token);
        if (!others.ok()) {
            return others;
        }
        ItemPage page = std::move(artists.value());
        for (auto& item : others.value().items) {
            page.items.push_back(std::move(item));
        }
        page.total += others.value().total;
        return page;
    }
    net::Query query = userQuery();
    if (!itemQuery.parentId.empty()) {
        query.add("parentId", itemQuery.parentId);
    }
    if (!itemQuery.includeTypes.empty()) {
        query.add("includeItemTypes", join(itemQuery.includeTypes));
    }
    query.add("sortBy", itemQuery.sortBy).add("sortOrder", itemQuery.descending ? "Descending" : "Ascending");
    if (!itemQuery.filters.empty()) {
        query.add("filters", join(itemQuery.filters));
    }
    if (!itemQuery.searchTerm.empty()) {
        query.add("searchTerm", itemQuery.searchTerm);
    }
    if (!itemQuery.albumArtistId.empty()) {
        query.add("albumArtistIds", itemQuery.albumArtistId);
    }
    if (!itemQuery.personId.empty()) {
        query.add("personIds", itemQuery.personId);
    }
    if (!itemQuery.genreId.empty()) {
        query.add("genreIds", itemQuery.genreId);
    }
    if (!itemQuery.nameLessThan.empty()) {
        query.add("nameLessThan", itemQuery.nameLessThan);
    }
    query.add("startIndex", itemQuery.startIndex)
        .add("limit", itemQuery.limit)
        .add("recursive", itemQuery.recursive ? "true" : "false")
        .add("fields", kFields)
        .add("enableImageTypes", kImageTypes);
    return parsed<ItemPage>(request("GET", userPath("/Items", "/Items") + query.str(), {}, token), parseItemPage);
}

core::Result<Item> Client::item(const std::string& id, const core::CancelToken& token) const {
    net::Query query = userQuery();
    query.add("fields", std::string(kFields) + ",Chapters,Trickplay");
    const std::string path = (session_.emby ? userPath("/Items/", "") : std::string("/Items/")) + net::urlEncode(id);
    return parsed<Item>(request("GET", path + query.str(), {}, token), parseItem);
}

core::Result<std::vector<std::pair<std::string, std::string>>> Client::mediaSourceIds(
    const std::vector<std::string>& ids, const core::CancelToken& token) const {
    std::vector<std::pair<std::string, std::string>> out;
    if (ids.empty()) {
        return out;
    }
    net::Query query = userQuery();
    query.add("ids", join(ids)).add("fields", "MediaSources").add("enableImages", "false");
    auto page = parsed<ItemPage>(request("GET", userPath("/Items", "/Items") + query.str(), {}, token), parseItemPage);
    if (!page.ok()) {
        return page.error();
    }
    for (const Item& item : page.value().items) {
        if (!item.id.empty() && !item.mediaSources.empty() && !item.mediaSources.front().id.empty()) {
            out.emplace_back(item.id, item.mediaSources.front().id);
        }
    }
    return out;
}

core::Result<ItemPage> Client::seasons(const std::string& seriesId, const core::CancelToken& token) const {
    net::Query query = userQuery();
    query.add("fields", kFields).add("enableImageTypes", kImageTypes);
    return parsed<ItemPage>(request("GET", "/Shows/" + net::urlEncode(seriesId) + "/Seasons" + query.str(), {}, token),
                            parseItemPage);
}

core::Result<ItemPage> Client::episodes(const std::string& seriesId, const std::string& seasonId,
                                        const core::CancelToken& token) const {
    net::Query query = userQuery();
    if (!seasonId.empty()) {  // else every season's
        query.add("seasonId", seasonId);
    }
    query.add("fields", kFields).add("enableImageTypes", kImageTypes);
    return parsed<ItemPage>(
        request("GET", "/Shows/" + net::urlEncode(seriesId) + "/Episodes" + query.str(), {}, token), parseItemPage);
}

core::Result<core::Unit> Client::setFavorite(const std::string& id, bool favorite,
                                             const core::CancelToken& token) const {
    return unit(request(favorite ? "POST" : "DELETE",
                        userPath("/FavoriteItems/", "/UserFavoriteItems/") + net::urlEncode(id) + userQuery().str(), {},
                        token));
}

core::Result<core::Unit> Client::setPlayed(const std::string& id, bool played, const core::CancelToken& token) const {
    return unit(
        request(played ? "POST" : "DELETE",
                userPath("/PlayedItems/", "/UserPlayedItems/") + net::urlEncode(id) + userQuery().str(), {}, token));
}

core::Result<ItemPage> Client::musicGenres(const std::string& libraryId, int startIndex, int limit,
                                           const core::CancelToken& token) const {
    net::Query query = userQuery();
    query.add("parentId", libraryId)
        .add("sortBy", "SortName")
        .add("startIndex", startIndex)
        .add("limit", limit)
        .add("enableImageTypes", kImageTypes);
    return parsed<ItemPage>(request("GET", "/MusicGenres" + query.str(), {}, token), parseItemPage);
}

core::Result<ItemPage> Client::artists(const std::string& libraryId, int startIndex, int limit,
                                       const core::CancelToken& token, const ItemQuery& order) const {
    net::Query query = userQuery();
    query.add("parentId", libraryId)
        .add("sortBy", order.sortBy.empty() ? std::string("SortName") : order.sortBy)
        .add("sortOrder", order.descending ? "Descending" : "Ascending");
    if (!order.filters.empty()) {
        query.add("filters", join(order.filters));
    }
    query.add("startIndex", startIndex)
        .add("limit", limit)
        .add("fields", kFields)
        .add("enableImageTypes", kImageTypes);
    return parsed<ItemPage>(request("GET", "/Artists/AlbumArtists" + query.str(), {}, token), parseItemPage);
}

core::Result<ItemPage> Client::playlistItems(const std::string& playlistId, const core::CancelToken& token) const {
    net::Query query = userQuery();
    query.add("fields", kFields).add("enableImageTypes", kImageTypes);
    return parsed<ItemPage>(
        request("GET", "/Playlists/" + net::urlEncode(playlistId) + "/Items" + query.str(), {}, token), parseItemPage);
}

core::Result<ItemPage> Client::liveTvChannels(const core::CancelToken& token) const {
    net::Query query = userQuery();
    query.add("addCurrentProgram", "true").add("enableImageTypes", "Primary").add("fields", "Overview");
    return parsed<ItemPage>(request("GET", "/LiveTv/Channels" + query.str(), {}, token), parseItemPage);
}

core::Result<ItemPage> Client::programs(const std::string& channelId, std::int64_t fromUtc, std::int64_t toUtc,
                                        const core::CancelToken& token) const {
    net::Query query = userQuery();
    query.add("channelIds", channelId)
        .add("minEndDate", utcText(fromUtc))
        .add("maxStartDate", utcText(toUtc))
        .add("sortBy", "StartDate")
        .add("fields", "Overview")
        .add("enableImageTypes", "Primary");
    return parsed<ItemPage>(request("GET", "/LiveTv/Programs" + query.str(), {}, token), parseItemPage);
}

core::Result<ItemPage> Client::airingNow(int limit, const core::CancelToken& token) const {
    net::Query query = userQuery();
    query.add("isAiring", "true").add("limit", limit).add("fields", "Overview").add("enableImageTypes", "Primary");
    return parsed<ItemPage>(request("GET", "/LiveTv/Programs/Recommended" + query.str(), {}, token), parseItemPage);
}

core::Result<ItemPage> Client::recordings(const core::CancelToken& token) const {
    net::Query query = userQuery();
    query.add("fields", kFields).add("enableImageTypes", kImageTypes);
    return parsed<ItemPage>(request("GET", "/LiveTv/Recordings" + query.str(), {}, token), parseItemPage);
}

core::Result<std::vector<Timer>> Client::timers(const core::CancelToken& token) const {
    return parsed<std::vector<Timer>>(request("GET", "/LiveTv/Timers", {}, token), parseTimers);
}

core::Result<core::Unit> Client::createTimer(const std::string& programId, const core::CancelToken& token) const {
    net::Query query;
    query.add("programId", programId);
    auto defaults = request("GET", "/LiveTv/Timers/Defaults" + query.str(), {}, token);
    if (!defaults.ok()) {
        return defaults.error();
    }
    return unit(request("POST", "/LiveTv/Timers", defaults.value().body, token));
}

core::Result<core::Unit> Client::cancelTimer(const std::string& timerId, const core::CancelToken& token) const {
    return unit(request("DELETE", "/LiveTv/Timers/" + net::urlEncode(timerId), {}, token));
}

core::Result<core::Unit> Client::closeLiveStream(const std::string& liveStreamId,
                                                 const core::CancelToken& token) const {
    net::Query query;
    query.add("liveStreamId", liveStreamId);
    return unit(request("POST", "/LiveStreams/Close" + query.str(), {}, token));
}

std::string Client::imageUrl(const std::string& itemId, ImageType type, const std::string& tag, int maxWidth,
                             int maxHeight) const {
    net::Query query;
    query.add("tag", tag).add("maxWidth", maxWidth).add("maxHeight", maxHeight).add("format", "Jpg").add("quality", 90);
    return session_.baseUrl + "/Items/" + net::urlEncode(itemId) + "/Images/" + imageTypeName(type) + query.str();
}

std::string Client::trickplayUrl(const std::string& itemId, const std::string& mediaSourceId, int width,
                                 int sheet) const {
    net::Query query;
    query.add("mediaSourceId", mediaSourceId);
    return session_.baseUrl + "/Videos/" + net::urlEncode(itemId) + "/Trickplay/" + std::to_string(width) + "/" +
           std::to_string(sheet) + ".jpg" + query.str();
}

std::string Client::userImageUrl(const std::string& userId, const std::string& tag, int size) const {
    net::Query query;
    query.add("tag", tag).add("maxWidth", size).add("maxHeight", size).add("format", "Jpg").add("quality", 90);
    return session_.baseUrl + "/Users/" + net::urlEncode(userId) + "/Images/Primary" + query.str();
}

core::Result<core::Unit> Client::downloadItem(const std::string& itemId, net::HttpClient::Sink sink,
                                              net::HttpClient::Progress progress, const core::CancelToken& token,
                                              std::int64_t from, net::HttpClient::Started started) const {
    net::HttpRequest req;
    req.url = session_.baseUrl + "/Items/" + net::urlEncode(itemId) + "/Download";
    req.connectTimeoutMs = session_.connectTimeoutMs;
    req.timeoutMs = 0;  // a film takes long: the low-speed limit stops a stalled transfer
    req.headers = authHeaders(session_);
    if (from > 0) {
        req.headers.emplace_back("Range", "bytes=" + std::to_string(from) + "-");
    }
    const bool secure = session_.baseUrl.rfind("https://", 0) == 0;
    auto response = http_.download(req, std::move(sink), std::move(progress), secure ? session_.pin : std::string(),
                                   token, std::move(started));
    if (!response.ok()) {
        return response.error();
    }
    const long status = response.value().status;
    if (status == 401 || status == 403) {
        return core::makeError(core::ErrorKind::Unauthorized, "downloading is not allowed", static_cast<int>(status));
    }
    if (status < 200 || status >= 300) {
        return core::makeError(status == 404 ? core::ErrorKind::NotFound : core::ErrorKind::Server,
                               "HTTP " + std::to_string(status), static_cast<int>(status));
    }
    return core::Unit{};
}

core::Result<std::string> Client::fetch(const std::string& url, const core::CancelToken& token) const {
    const std::string prefix = session_.baseUrl + "/";
    if (url.compare(0, prefix.size(), prefix) != 0) {
        return core::makeError(core::ErrorKind::BadResponse, "refusing to send credentials to another server");
    }
    auto response = request("GET", url.substr(session_.baseUrl.size()), {}, token, 0);
    if (!response.ok()) {
        return response.error();
    }
    return std::move(response.value().body);
}

core::Result<PlaybackInfo> Client::playbackInfo(const std::string& itemId, const PlaybackRequest& playback,
                                                const core::CancelToken& token) const {
    json::Writer body;
    body.object();
    body.key("UserId").value(session_.userId);
    body.key("MaxStreamingBitrate").value(playback.maxBitrate);
    body.key("StartTimeTicks").value(playback.startTicks);
    if (playback.audioIndex >= 0) {
        body.key("AudioStreamIndex").value(playback.audioIndex);
    }
    body.key("SubtitleStreamIndex").value(playback.subtitleIndex);
    if (!playback.mediaSourceId.empty()) {
        body.key("MediaSourceId").value(playback.mediaSourceId);
    }
    const bool transcodeOnly = playback.method == PlayMethod::TranscodeOnly;
    body.key("EnableDirectPlay").value(!playback.liveTv && !transcodeOnly);
    body.key("EnableDirectStream").value(!transcodeOnly);
    body.key("EnableTranscoding").value(playback.method != PlayMethod::DirectOnly);
    body.key("AllowVideoStreamCopy").value(!transcodeOnly);
    body.key("AllowAudioStreamCopy").value(!transcodeOnly);
    body.key("AutoOpenLiveStream").value(playback.liveTv);
    if (!playback.deviceProfileJson.empty()) {
        body.key("DeviceProfile").raw(playback.deviceProfileJson);
    }
    body.end();
    net::Query query = userQuery();
    if (playback.liveTv) {
        query.add("autoOpenLiveStream", "true");
    }
    const std::string path = "/Items/" + net::urlEncode(itemId) + "/PlaybackInfo" + query.str();
    return parsed<PlaybackInfo>(request("POST", path, body.str(), token), parsePlaybackInfo);
}

core::Result<std::vector<MediaSegment>> Client::mediaSegments(const std::string& itemId,
                                                              const core::CancelToken& token) const {
    if (session_.emby) {  // a Jellyfin 10.10 feature
        return std::vector<MediaSegment>{};
    }
    net::Query query;
    query.add("includeSegmentTypes", "Intro").add("includeSegmentTypes", "Outro");
    const auto response = request("GET", "/MediaSegments/" + net::urlEncode(itemId) + query.str(), {}, token);
    if (!response.ok() && response.error().kind == core::ErrorKind::NotFound) {
        return std::vector<MediaSegment>{};
    }
    return parsed<std::vector<MediaSegment>>(response, parseMediaSegments);
}

namespace {

std::string reportBody(const PlaybackState& state) {
    json::Writer body;
    body.object();
    body.key("ItemId").value(state.itemId);
    body.key("MediaSourceId").value(state.mediaSourceId);
    body.key("PlaySessionId").value(state.playSessionId);
    if (!state.liveStreamId.empty()) {
        body.key("LiveStreamId").value(state.liveStreamId);
    }
    body.key("PositionTicks").value(state.positionTicks);
    body.key("IsPaused").value(state.paused);
    body.key("PlayMethod").value(state.transcoding ? "Transcode" : "DirectPlay");
    body.key("AudioStreamIndex").value(state.audioIndex);
    body.key("SubtitleStreamIndex").value(state.subtitleIndex);
    body.key("CanSeek").value(state.liveStreamId.empty());
    body.end();
    return body.str();
}

}  // namespace

core::Result<core::Unit> Client::reportStart(const PlaybackState& state, const core::CancelToken& token) const {
    return unit(request("POST", "/Sessions/Playing", reportBody(state), token));
}

core::Result<core::Unit> Client::reportProgress(const PlaybackState& state, const core::CancelToken& token) const {
    return unit(request("POST", "/Sessions/Playing/Progress", reportBody(state), token));
}

core::Result<core::Unit> Client::reportStopped(const PlaybackState& state, const core::CancelToken& token) const {
    return unit(request("POST", "/Sessions/Playing/Stopped", reportBody(state), token));
}

}  // namespace playfin::jellyfin
