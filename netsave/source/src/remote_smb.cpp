// SMB2/3 backend (Windows shares, Samba, most NAS boxes) using libsmb2.
#include "remote.h"

#include <string.h>
#include <fcntl.h>
#include <poll.h>

extern "C" {
#include <smb2/smb2.h>
#include <smb2/libsmb2.h>
#include <smb2/libsmb2-raw.h>
#include <smb2/libsmb2-share-enum.h>
}

// libsmb2 wants share-relative paths without a leading slash.
static std::string smb_path(const std::string& p)
{
    size_t i = 0;
    while (i < p.size() && p[i] == '/') i++;
    return p.substr(i);
}

static smb2_context* smb_new(const ServerConfig& cfg)
{
    smb2_context* s = smb2_init_context();
    if (!s) return nullptr;
    // Guest sessions cannot be signed (no shared key), so only offer signing when logging in for real.
    smb2_set_security_mode(s, cfg.user.empty() ? 0 : SMB2_NEGOTIATE_SIGNING_ENABLED);
    smb2_set_timeout(s, 20);
    // Empty user = guest/anonymous. Many NAS boxes map "guest" with any password.
    smb2_set_user(s, cfg.user.empty() ? "guest" : cfg.user.c_str());
    smb2_set_password(s, cfg.pass.c_str());
    // A "DOMAIN\user" login is split for NTLM.
    size_t bs = cfg.user.find('\\');
    if (bs != std::string::npos) {
        smb2_set_domain(s, cfg.user.substr(0, bs).c_str());
        smb2_set_user(s, cfg.user.substr(bs + 1).c_str());
    }
    return s;
}

class SmbRemote : public Remote {
public:
    ~SmbRemote() override { disconnect(); }

    bool connect(const ServerConfig& cfg) override
    {
        disconnect();
        smb_ = smb_new(cfg);
        if (!smb_) { err_ = "SMB: out of memory"; return false; }
        std::string server = cfg.host;
        if (cfg.port && cfg.port != 445) server += strf(":%d", cfg.port);
        std::string user = cfg.user.empty() ? "guest" : cfg.user;
        size_t bs = user.find('\\');
        if (bs != std::string::npos) user = user.substr(bs + 1);
        if (smb2_connect_share(smb_, server.c_str(), cfg.share.c_str(), user.c_str()) < 0) {
            err_ = std::string("SMB connect to \\\\") + cfg.host + "\\" + cfg.share + ": " + smb2_get_error(smb_);
            smb2_destroy_context(smb_);
            smb_ = nullptr;
            return false;
        }
        connected_ = true;
        uint32_t mw = smb2_get_max_write_size(smb_);
        max_write_ = mw ? (mw > (1u << 20) ? (1u << 20) : mw) : 65536;
        uint32_t mr = smb2_get_max_read_size(smb_);
        max_read_ = mr ? (mr > (1u << 20) ? (1u << 20) : mr) : 65536;
        return true;
    }

    void disconnect() override
    {
        if (!smb_) return;
        if (fh_) { smb2_close(smb_, fh_); fh_ = nullptr; }
        if (connected_) smb2_disconnect_share(smb_);
        smb2_destroy_context(smb_);
        smb_ = nullptr;
        connected_ = false;
    }

    bool mkdir(const std::string& path) override
    {
        std::string p = smb_path(path);
        if (smb2_mkdir(smb_, p.c_str()) == 0) return true;
        struct smb2_stat_64 st;
        if (smb2_stat(smb_, p.c_str(), &st) == 0 && st.smb2_type == SMB2_TYPE_DIRECTORY) return true;
        err_ = "SMB mkdir " + path + ": " + smb2_get_error(smb_);
        return false;
    }

    bool list(const std::string& path, std::vector<RemoteEntry>& out) override
    {
        out.clear();
        std::string p = smb_path(path);
        struct smb2dir* d = smb2_opendir(smb_, p.c_str());
        if (!d) { err_ = "SMB list " + path + ": " + smb2_get_error(smb_); return false; }
        while (struct smb2dirent* e = smb2_readdir(smb_, d)) {
            if (!strcmp(e->name, ".") || !strcmp(e->name, "..")) continue;
            RemoteEntry re;
            re.name = e->name;
            re.dir = e->st.smb2_type == SMB2_TYPE_DIRECTORY;
            re.size = e->st.smb2_size;
            out.push_back(re);
        }
        smb2_closedir(smb_, d);
        return true;
    }

    bool open_write(const std::string& path) override
    {
        fh_ = smb2_open(smb_, smb_path(path).c_str(), O_WRONLY | O_CREAT | O_TRUNC);
        if (!fh_) { err_ = "SMB create " + path + ": " + smb2_get_error(smb_); return false; }
        return true;
    }

    bool write(const void* buf, size_t len) override
    {
        const uint8_t* p = (const uint8_t*)buf;
        while (len > 0) {
            uint32_t chunk = len > max_write_ ? max_write_ : (uint32_t)len;
            int n = smb2_write(smb_, fh_, p, chunk);
            if (n <= 0) { err_ = std::string("SMB write: ") + smb2_get_error(smb_); return false; }
            p += n;
            len -= (size_t)n;
        }
        return true;
    }

    bool close_write() override
    {
        if (!fh_) return true;
        int rc = smb2_close(smb_, fh_);
        fh_ = nullptr;
        if (rc < 0) { err_ = std::string("SMB close: ") + smb2_get_error(smb_); return false; }
        return true;
    }

    bool open_read(const std::string& path) override
    {
        fh_ = smb2_open(smb_, smb_path(path).c_str(), O_RDONLY);
        if (!fh_) { err_ = "SMB open " + path + ": " + smb2_get_error(smb_); return false; }
        return true;
    }

    long read(void* buf, size_t len) override
    {
        uint32_t chunk = len > max_read_ ? max_read_ : (uint32_t)len;
        int n = smb2_read(smb_, fh_, (uint8_t*)buf, chunk);
        if (n < 0) { err_ = std::string("SMB read: ") + smb2_get_error(smb_); return -1; }
        return n;
    }

    bool close_read() override { return close_write(); }

private:
    smb2_context* smb_ = nullptr;
    smb2fh* fh_ = nullptr;
    bool connected_ = false;
    uint32_t max_write_ = 65536, max_read_ = 65536;
};

Remote* remote_create_smb() { return new SmbRemote(); }

// ---- share enumeration over IPC$ / srvsvc

struct EnumState {
    bool done = false;
    int status = 0;
    std::vector<std::string>* out;
};

static void enum_cb(struct smb2_context* smb2, int status, void* command_data, void* private_data)
{
    EnumState* st = (EnumState*)private_data;
    st->status = status;
    st->done = true;
    if (status != 0) return;
    struct smb2_share_enum_reply* rep = (struct smb2_share_enum_reply*)command_data;
    for (uint32_t i = 0; i < rep->entries_read; i++) {
        uint32_t type = rep->share_info.info_1[i].type;
        if ((type & 3) != SMB2_SHARE_TYPE_DISKTREE) continue;   // skip printers, IPC$
        if (type & SMB2_SHARE_TYPE_HIDDEN) continue;            // skip C$, ADMIN$
        st->out->push_back(rep->share_info.info_1[i].netname);
    }
    smb2_free_data(smb2, rep);
}

bool smb_list_shares(const ServerConfig& cfg, std::vector<std::string>& out, std::string& err)
{
    out.clear();
    smb2_context* s = smb_new(cfg);
    if (!s) { err = "SMB: out of memory"; return false; }
    std::string server = cfg.host;
    if (cfg.port && cfg.port != 445) server += strf(":%d", cfg.port);
    std::string user = cfg.user.empty() ? "guest" : cfg.user;
    size_t bs = user.find('\\');
    if (bs != std::string::npos) user = user.substr(bs + 1);
    if (smb2_connect_share(s, server.c_str(), "IPC$", user.c_str()) < 0) {
        err = std::string("SMB login: ") + smb2_get_error(s);
        smb2_destroy_context(s);
        return false;
    }
    EnumState st;
    st.out = &out;
    if (smb2_share_enum_async(s, SMB2_SHARE_INFO_1, enum_cb, &st) != 0) {
        err = std::string("SMB share list: ") + smb2_get_error(s);
        smb2_disconnect_share(s);
        smb2_destroy_context(s);
        return false;
    }
    int idle = 0;
    while (!st.done && idle < 20) {
        struct pollfd pfd;
        pfd.fd = smb2_get_fd(s);
        pfd.events = (short)smb2_which_events(s);
        pfd.revents = 0;
        int rc = poll(&pfd, 1, 1000);
        if (rc < 0) break;
        if (rc == 0) { idle++; smb2_service(s, 0); continue; }
        if (smb2_service(s, pfd.revents) < 0) break;
    }
    bool ok = st.done && st.status == 0;
    if (!ok) err = st.done ? strf("Server refused share list (status %d). Type the share name instead.", st.status)
                           : std::string("SMB share list timed out: ") + smb2_get_error(s);
    smb2_disconnect_share(s);
    smb2_destroy_context(s);
    return ok;
}
