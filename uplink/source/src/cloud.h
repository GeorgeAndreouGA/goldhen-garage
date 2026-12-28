// Uplink - cloud providers: Google Drive, Dropbox, OneDrive, MEGA.
#pragma once

#include "common.h"
#include "mega.h"
#include <functional>

struct UploadControl {
    std::function<void(uint64_t, uint64_t)> progress;   // bytes of this file sent, file size
    std::function<bool()> cancel;                         // true = stop
    std::function<void(const std::string&)> status;       // short text for the screen ("Solving MEGA's sign-in challenge...")
    bool cancelled() const { return cancel && cancel(); }
    void say(const std::string& s) const { if (status) status(s); }
};

// How the user signs in to a provider.
enum class SignInKind {
    DeviceCode,   // the screen shows a short code and a web address; the user approves on a phone
    PasteCode,    // the user opens a web address on a phone, approves, and types the code the site shows
    Password,     // e-mail + password typed with the on-screen keyboard (MEGA)
};

struct DevicePrompt {
    std::string url;        // address to open on the phone
    std::string code;       // code to type there (DeviceCode only)
    int expires_s = 900;
    int interval_s = 5;
};

// One file or folder seen in the cloud (Receive).
struct CloudEntry {
    std::string id;          // what the service calls it: Drive file id, Dropbox id, OneDrive item id, MEGA node handle
    std::string name;
    bool dir = false;
    uint64_t size = 0;       // files only
    std::string hash;        // "md5:...", "sha1:...", "dbx:..." when the service tells us, else empty
};

class Provider {
public:
    virtual ~Provider() {}
    virtual const char* id() const = 0;                       // "gdrive"
    virtual std::string title() const = 0;                    // "Google Drive"
    virtual SignInKind kind() const = 0;
    // false (with the reason for the user) when this build has no developer-app ID for the service
    virtual bool configured(std::string& why) const = 0;
    // The developer-app IDs this service needs: {clients.json key, what to call it on screen}
    virtual std::vector<std::pair<std::string, std::string>> setup_keys() const { return {}; }
    virtual bool signed_in() const = 0;
    virtual std::string account() const = 0;                  // what to show next to "signed in"
    virtual void sign_out() = 0;
    virtual std::string destination() const = 0;              // "Drive folder: PS4 Uplink"

    // sign-in: DeviceCode
    enum class Poll { Pending, SlowDown, Done, Failed };
    virtual bool begin_device(DevicePrompt&, std::string& err) { err = "not supported"; return false; }
    virtual Poll poll_device(std::string& err) { err = "not supported"; return Poll::Failed; }
    // sign-in: PasteCode
    virtual bool begin_paste(DevicePrompt&, std::string& err) { err = "not supported"; return false; }
    virtual bool finish_paste(const std::string&, std::string& err) { err = "not supported"; return false; }
    // sign-in: Password
    virtual MegaLogin password_signin(const std::string&, const std::string&, const std::string&, UploadControl&, std::string& err)
    { err = "not supported"; return MegaLogin::Error; }

    // ---- Receive: browse the cloud and copy files to the console.
    // Where Receive starts and what it can see: Drive/Dropbox/OneDrive show the folder Uplink uses (Drive only ever shows
    // files Uplink itself uploaded), MEGA shows the whole Cloud Drive.
    virtual std::string receive_root() const { return ""; }
    // Getting ready to browse (refreshing tokens, reading MEGA's file tree). Call before list().
    virtual bool browse_open(UploadControl&, std::string& err) { err = "not supported"; return false; }
    // Contents of a folder; folder_id "" is the top. Folders first, then files, each by name.
    virtual bool list(const std::string& /*folder_id*/, std::vector<CloudEntry>& /*out*/, UploadControl&, std::string& err) { err = "not supported"; return false; }
    // Copies one file to local_path (the caller gives a temporary name and renames it when this returns true). The file is
    // checked against the size / checksum the service reports. Carries on after a dropped connection.
    virtual bool download(const CloudEntry&, const std::string& /*local_path*/, UploadControl&, std::string& err) { err = "not supported"; return false; }

    // ---- Sending folders as folders, and not moving the same thing twice.
    virtual bool keeps_folders() const { return false; }   // can files be sent into sub-folders of the destination?
    // Files uploaded from now on go into this sub-folder of the destination ('/' separated, "" = the destination itself),
    // which is made if need be.
    virtual bool enter_folder(const std::string& /*rel*/, UploadControl&, std::string& err) { err = "not supported"; return false; }
    // True when upload() would put `name` next to a file of that name with exactly these contents.
    virtual bool already_there(const std::string& /*local_path*/, const std::string& /*name*/, UploadControl&) { return false; }
    // True when the local file has exactly the contents of this cloud file. Unless overridden: by the size and the checksum
    // the service reports.
    virtual bool same_as_local(const CloudEntry& e, const std::string& local_path, UploadControl& uc);

    // Called once before a batch: refreshes tokens, finds or creates the destination folder.
    virtual bool prepare(UploadControl& uc, std::string& err) = 0;
    // Uploads one local file as `name` in the destination folder. Resumes after network hiccups.
    virtual bool upload(const std::string& local_path, const std::string& name, UploadControl& uc, std::string& err) = 0;
};

// All providers, in display order. Owned by the module.
std::vector<Provider*>& cloud_providers();
Provider* cloud_provider(const std::string& id);

// Service addresses. Tests point these at a local mock server.
struct CloudEndpoints {
    std::string google_device = "https://oauth2.googleapis.com/device/code";
    std::string google_token = "https://oauth2.googleapis.com/token";
    std::string google_api = "https://www.googleapis.com";
    std::string ms_oauth = "https://login.microsoftonline.com/common/oauth2/v2.0";
    std::string ms_graph = "https://graph.microsoft.com/v1.0";
    std::string dropbox_authorize = "https://www.dropbox.com/oauth2/authorize";
    std::string dropbox_api = "https://api.dropboxapi.com";
    std::string dropbox_content = "https://content.dropboxapi.com";
};
CloudEndpoints& cloud_endpoints();

// The signed-in MEGA account's Cloud Drive, for the Files screen. Call cloud_provider("mega")->browse_open() first.
Mega& mega_drive();
// Where MEGA uploads go: a folder handle and its path to show, or "" for the usual "PS4 Uplink" folder.
void mega_set_upload_folder(const std::string& handle, const std::string& label);

// True for failures that are about the connection or the account, not about one file.
bool cloud_error_hits_everything(const std::string& error_text);
// True when nothing else can work until the user does something (signs in again).
bool cloud_error_needs_the_user(const std::string& error_text);

// True for failures worth another try after a pause (dropped connection, timeout, server busy, rate limit).
bool cloud_error_is_transient(const std::string& error_text);

// Characters that are not allowed in file names on most services are replaced.
std::string safe_remote_name(const std::string& name);
// A name from the cloud made safe to use as one component of a path on the console: no slashes, no "..", not too long.
std::string safe_local_name(const std::string& name);

// Worker threads MEGA's sign-in puzzle may use. The app lowers it while the background music plays, so the audio thread
// never has to fight the puzzle for a core.
int& cloud_pow_threads();
