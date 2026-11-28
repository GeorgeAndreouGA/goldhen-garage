#pragma once

#include <string>
#include <vector>

#include "core/result.hpp"

namespace playfin::jellyfin {

struct StoredUser {
    std::string id;
    std::string name;
    std::string token;  // never a password
    std::string gameToken;  // the in-game music plugin's own sign-in
};

struct StoredServer {
    std::string id;
    std::string name;
    std::vector<std::string> urls;  // most recent first, at most 5
    std::string lastUrl;
    std::string pin;  // "sha256//…" when the user trusted a certificate
    bool emby = false;  // an Emby server (decides the API paths)
    std::vector<StoredUser> users;
};

// The Jellyfin user a PS4 account starts on.
struct ConsoleProfile {
    std::string consoleUser;  // the console's user id
    std::string serverId;
    std::string userId;
};

struct StoreData {
    std::string deviceId;
    std::string lastServerId;
    std::string lastUserId;
    std::vector<StoredServer> servers;
    std::vector<ConsoleProfile> profiles;
    // a sign-in lent to the PS4 accounts that have none of their own (empty: none)
    std::string sharedServerId;
    std::string sharedUserId;
};

// Random UUID v4 (unique per installation, not a secret).
std::string newDeviceId();

StoredServer* findServer(StoreData& data, const std::string& id);
StoredServer& upsertServer(StoreData& data, const std::string& id);
StoredUser& upsertUser(StoredServer& server, const std::string& id);
// `url` becomes lastUrl and moves to the front of urls (no duplicates, at most 5)
void rememberUrl(StoredServer& server, const std::string& url);

// servers.json in the data folder: atomic writes (temp file + rename), mode 0600. A damaged file is renamed
// servers.json.bad and the store starts empty; a missing device id is created and saved.
class ServerStore {
public:
    explicit ServerStore(std::string path);

    core::Result<StoreData> load() const;
    core::Result<core::Unit> save(const StoreData& data) const;
    const std::string& path() const { return path_; }

private:
    std::string path_;
};

}  // namespace playfin::jellyfin
