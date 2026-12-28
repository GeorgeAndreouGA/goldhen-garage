// Uplink - MEGA client (login, folders, chunked encrypted upload). Written from MEGA's public API behaviour
// (meganz/sdk, BSD-2-Clause, and the community clients megatools / mega.py) - not a port of the SDK.
#pragma once

#include "common.h"
#include <functional>
#include <unordered_map>

struct cJSON;
struct HttpResponse;

struct MegaSession {
    std::string email;
    std::string sid;                 // session id (base64url)
    std::vector<uint8_t> master;     // 16-byte master key
    bool valid() const { return !sid.empty() && master.size() == 16; }
};

// Everything needed to carry on an interrupted upload later.
struct MegaUploadState {
    std::string url;                 // storage server URL for this upload
    std::vector<uint8_t> key;        // 16-byte file key
    std::vector<uint8_t> nonce;      // 8-byte CTR nonce
    std::vector<uint8_t> file_mac;   // running file MAC (16 bytes)
    uint64_t offset = 0;             // bytes the server has accepted so far (always at a MAC chunk boundary)
    uint64_t size = 0;
    int64_t mtime = 0;
    std::string completion;          // MEGA's receipt for the last chunk: with it, only the final step is left to do
    bool valid() const { return !url.empty() && key.size() == 16 && nonce.size() == 8 && file_mac.size() == 16; }
    std::string to_json() const;
    static bool from_json(const std::string& s, MegaUploadState& out);
};

// A file or folder in the Cloud Drive (Receive and Files).
struct MegaNodeInfo {
    std::string handle;
    std::string name;
    bool dir = false;
    uint64_t size = 0;
    int64_t mtime = 0;
    int items = 0;                   // folders only: how many things are directly inside
};

// Everything under one node, itself included.
struct MegaTotals {
    uint64_t bytes = 0;
    int files = 0, folders = 0;
};

struct MegaUploadResult {
    std::string handle;              // node handle of the new file
    std::vector<uint8_t> node_key;   // 32-byte node key (for links)
};

enum class MegaLogin { Ok, Need2FA, BadCredentials, Blocked, Error };

class Mega {
public:
    // Optional UI hooks.
    std::function<void(const std::string&)> on_status;   // "Solving MEGA's sign-in challenge..." etc.
    std::function<bool()> cancel;                         // return true to abort
    std::string app_key;                                  // optional MEGA app key ("ak" parameter)
    int pow_threads = 4;

    MegaLogin login(const std::string& email, const std::string& password, const std::string& mfa, std::string& err);
    // After login() returned Need2FA: asks again with the code, without repeating the password work and the challenge.
    bool has_pending_2fa(const std::string& email) const;
    MegaLogin login_2fa(const std::string& mfa, std::string& err);
    bool resume(const MegaSession& s, std::string& err);  // checks that the stored session still works
    const MegaSession& session() const { return sess_; }
    // True after resume() failed because MEGA no longer accepts the session (not for network or certificate trouble).
    bool session_lost() const { return session_lost_; }

    // The upload folder. handle may hold the one used last time: it is kept while that folder is still somewhere in the Cloud
    // Drive (renamed or moved is fine; deleted to the Rubbish Bin is not). Otherwise a folder of this name directly under the
    // Cloud Drive is found, or made.
    bool find_or_create_folder(const std::string& name, std::string& handle, std::string& err);

    // Uploads one file as <parent>/<name>. progress(bytes_done, bytes_total).
    // state: pass a previous state to resume; it is updated after every accepted request so the caller can persist it.
    // checkpoint is called with the state after each accepted request (may be empty).
    bool upload_file(const std::string& local_path, const std::string& parent, const std::string& name,
                     const std::function<void(uint64_t, uint64_t)>& progress, MegaUploadState* state,
                     const std::function<void(const MegaUploadState&)>& checkpoint, MegaUploadResult* result, std::string& err);

    // Receive. load_tree() reads the whole file tree once (streamed; it can be big), then list_children() answers from memory.
    bool load_tree(std::string& err);
    // Contents of a folder ("" = the Cloud Drive itself): folders first, then files, each by name.
    bool list_children(const std::string& folder_handle, std::vector<MegaNodeInfo>& out, std::string& err);
    // Downloads a file node to local_path (replacing it), decrypts it on the way and checks MEGA's checksum. Carries on after
    // a dropped connection from the last whole chunk. progress(bytes_done, bytes_total).
    bool download_file(const std::string& handle, const std::string& local_path, const std::function<void(uint64_t, uint64_t)>& progress,
                       std::string& err);

    // True when the local file has exactly the contents of this file node (same size and same MEGA checksum).
    bool file_matches(const std::string& handle, const std::string& local_path) const;

    // ---- Looking after the Cloud Drive (the Files screen). All of these need load_tree() first. The ones that change
    // something only change it on MEGA: call load_tree() again to see the result. None of them can touch the Cloud Drive
    // or the Rubbish Bin themselves.
    const std::string& root_handle() const { return tree_root_; }
    const std::string& bin_handle() const { return tree_bin_; }
    bool node_info(const std::string& handle, MegaNodeInfo& out) const;
    std::string parent_of(const std::string& handle) const;
    bool is_inside(const std::string& handle, const std::string& folder) const;   // handle is folder, or somewhere under it
    MegaTotals totals(const std::string& handle) const;
    std::string find_child(const std::string& folder, const std::string& name, bool dir) const;   // "" when there is none
    std::vector<std::string> child_handles(const std::string& folder) const;   // everything directly inside, readable or not
    static bool valid_name(const std::string& name, std::string& why);
    bool make_folder(const std::string& parent, const std::string& name, std::string& handle, std::string& err);
    bool rename(const std::string& handle, const std::string& name, std::string& err);
    bool move(const std::string& handle, const std::string& folder, std::string& err);
    bool copy(const std::string& handle, const std::string& folder, std::string& err);   // folders with everything inside
    bool move_to_bin(const std::string& handle, std::string& err);
    std::string restore_target(const std::string& handle) const;   // where it was deleted from, else the Cloud Drive
    bool restore(const std::string& handle, std::string& err);
    bool remove_for_ever(const std::string& handle, std::string& err);   // only what is already in the Rubbish Bin

    // Pieces of the sign-in, public so tests can check them against other MEGA clients.
    static bool derive_login_keys(int version, const std::string& email, const std::string& password, const std::string& salt_b64,
                                  std::vector<uint8_t>& pw_key, std::string& uh, std::string& err);
    bool login_from_reply(const std::string& reply_json, const std::vector<uint8_t>& pw_key, std::string& err);

    // Test helper: creates a throwaway account without an e-mail address and signs in to it.
    bool create_anonymous(std::string& err);

    // Public link for a node you own (https://mega.nz/file/<handle>#<key>).
    bool export_link(const std::string& handle, const std::vector<uint8_t>& node_key, std::string& link, std::string& err);

    // Account usage in bytes (0 on failure).
    bool quota(uint64_t& used, uint64_t& total, std::string& err);

    // Maps a MEGA error number (-1..-30) to text.
    static std::string error_text(int code);

private:
    MegaSession sess_;
    std::string user_;               // our own user handle, to pick our key on shared folders
    bool session_lost_ = false;
    uint32_t seq_ = 0;
    int last_api_code_ = 0;

    // Sends one command. Returns 0 and the first element of the reply in *out (caller deletes with cJSON_Delete),
    // or a negative MEGA error number, or kLocalError with err set.
    int api(const std::string& command_json, cJSON** out, std::string& err, bool solve_pow = true);
    bool solve_hashcash(const HttpResponse& rs, std::string& header_out, std::string& err);
    MegaLogin finish_password_login(const std::string& mfa, std::string& err);
    std::vector<uint8_t> pend_pw_key_;
    std::string pend_uh_;
    bool finish_login(cJSON* reply, const std::vector<uint8_t>& pw_key, std::string& err);
    struct Folder { std::string h, p, k, a, u; int t; };
    bool list_folders(std::vector<Folder>& out, std::string& err);
    // Streams the "f" node listing and hands every node object (as JSON text) to on_object.
    bool fetch_nodes(const std::function<void(const std::string&)>& on_object, std::string& err);
    struct TreeNode {
        std::string h, p, k, a, u;   // handle, parent, key as sent (owner:key), attributes as sent, owner
        int t = 0;                // 0 file, 1 folder, 2 Cloud Drive, 3 inbox, 4 rubbish
        uint64_t s = 0;
        int64_t ts = 0;
    };
    std::vector<TreeNode> tree_;
    std::unordered_map<std::string, size_t> at_;   // node handle -> place in tree_
    std::string tree_root_, tree_bin_;
    bool tree_loaded_ = false;
    const TreeNode* find_node(const std::string& handle) const;
    bool node_key(const TreeNode& n, std::vector<uint8_t>& key, uint8_t k16[16]) const;
    std::string node_attrs(const TreeNode& n) const;   // the decrypted attribute JSON, "" when unreadable
    bool set_attrs(const TreeNode& n, const std::string& json, std::string& err);
    bool simple_command(cJSON* command, std::string& err);   // sends (and deletes) a command whose reply carries nothing
    void status(const std::string& s) { if (on_status) on_status(s); }
};

constexpr int kMegaLocalError = -1000;

// Where the API lives. Only the tests change it (tests/mock_mega.py).
std::string& mega_api_url();
