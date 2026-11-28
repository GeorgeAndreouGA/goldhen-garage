// SFTP backend using libssh2 + mbedTLS. Password or keyboard-interactive login.
// Paths are absolute; home() is the login's home folder.
#include "remote.h"

#include <string.h>
#include <unistd.h>

#include <libssh2.h>
#include <libssh2_sftp.h>

static bool g_ssh_inited = false;
static std::string g_kbd_pass;

static void kbd_cb(const char* name, int name_len, const char* instruction, int instruction_len, int num_prompts,
                   const LIBSSH2_USERAUTH_KBDINT_PROMPT* prompts, LIBSSH2_USERAUTH_KBDINT_RESPONSE* responses,
                   void** abstract)
{
    (void)name; (void)name_len; (void)instruction; (void)instruction_len; (void)prompts; (void)abstract;
    for (int i = 0; i < num_prompts; i++) {
        responses[i].text = (char*)malloc(g_kbd_pass.size() + 1);
        memcpy(responses[i].text, g_kbd_pass.c_str(), g_kbd_pass.size() + 1);
        responses[i].length = (unsigned int)g_kbd_pass.size();
    }
}

class SftpRemote : public Remote {
public:
    ~SftpRemote() override { disconnect(); }

    bool connect(const ServerConfig& cfg) override
    {
        disconnect();
        if (!g_ssh_inited) {
            if (libssh2_init(0) != 0) { err_ = "libssh2 init failed"; return false; }
            g_ssh_inited = true;
        }
        sock_ = tcp_connect(cfg.host, cfg.effective_port(), 5000, err_);
        if (sock_ < 0) return false;
        sess_ = libssh2_session_init();
        if (!sess_) { err_ = "SSH: out of memory"; disconnect(); return false; }
        libssh2_session_set_blocking(sess_, 1);
        libssh2_session_set_timeout(sess_, 30000);
        if (libssh2_session_handshake(sess_, sock_) != 0) return fail("SSH handshake");
        // TODO(v2): remember the host key fingerprint and warn if it changes. v1 accepts any key.
        const char* auths = libssh2_userauth_list(sess_, cfg.user.c_str(), (unsigned int)cfg.user.size());
        bool ok = false;
        if (auths && strstr(auths, "password"))
            ok = libssh2_userauth_password(sess_, cfg.user.c_str(), cfg.pass.c_str()) == 0;
        if (!ok && auths && strstr(auths, "keyboard-interactive")) {
            g_kbd_pass = cfg.pass;
            ok = libssh2_userauth_keyboard_interactive(sess_, cfg.user.c_str(), kbd_cb) == 0;
            g_kbd_pass.clear();
        }
        if (!ok && libssh2_userauth_authenticated(sess_)) ok = true;
        if (!ok) return fail(std::string("SSH login (server allows: ") + (auths ? auths : "?") + ")");
        sftp_ = libssh2_sftp_init(sess_);
        if (!sftp_) return fail("SFTP start");
        // Paths are absolute. Remember the home folder so browsing starts there.
        prefix_.clear();
        home_ = "/";
        {
            char buf[1024];
            int n = libssh2_sftp_realpath(sftp_, ".", buf, sizeof(buf) - 1);
            if (n > 0) {
                buf[n] = 0;
                if (buf[0] == '/') home_ = buf;
            }
        }
        return true;
    }

    void disconnect() override
    {
        if (fh_) { libssh2_sftp_close(fh_); fh_ = nullptr; }
        if (sftp_) { libssh2_sftp_shutdown(sftp_); sftp_ = nullptr; }
        if (sess_) {
            libssh2_session_disconnect(sess_, "bye");
            libssh2_session_free(sess_);
            sess_ = nullptr;
        }
        if (sock_ >= 0) { close(sock_); sock_ = -1; }
    }

    bool mkdir(const std::string& path) override
    {
        std::string p = full(path);
        if (libssh2_sftp_mkdir(sftp_, p.c_str(), 0755) == 0) return true;
        LIBSSH2_SFTP_ATTRIBUTES a;
        if (libssh2_sftp_stat(sftp_, p.c_str(), &a) == 0 && LIBSSH2_SFTP_S_ISDIR(a.permissions)) return true;
        return fail("SFTP mkdir " + p);
    }

    bool list(const std::string& path, std::vector<RemoteEntry>& out) override
    {
        out.clear();
        std::string p = full(path);
        LIBSSH2_SFTP_HANDLE* d = libssh2_sftp_opendir(sftp_, p.c_str());
        if (!d) return fail("SFTP list " + p);
        char name[512];
        LIBSSH2_SFTP_ATTRIBUTES a;
        for (;;) {
            int n = libssh2_sftp_readdir(d, name, sizeof(name) - 1, &a);
            if (n <= 0) break;
            name[n] = 0;
            if (!strcmp(name, ".") || !strcmp(name, "..")) continue;
            RemoteEntry re;
            re.name = name;
            re.dir = (a.flags & LIBSSH2_SFTP_ATTR_PERMISSIONS) && LIBSSH2_SFTP_S_ISDIR(a.permissions);
            re.size = (a.flags & LIBSSH2_SFTP_ATTR_SIZE) ? a.filesize : 0;
            out.push_back(re);
        }
        libssh2_sftp_closedir(d);
        return true;
    }

    bool open_write(const std::string& path) override
    {
        std::string p = full(path);
        fh_ = libssh2_sftp_open(sftp_, p.c_str(), LIBSSH2_FXF_WRITE | LIBSSH2_FXF_CREAT | LIBSSH2_FXF_TRUNC, 0644);
        if (!fh_) return fail("SFTP create " + p);
        return true;
    }

    bool write(const void* buf, size_t len) override
    {
        const char* p = (const char*)buf;
        while (len > 0) {
            ssize_t n = libssh2_sftp_write(fh_, p, len);
            if (n < 0) return fail("SFTP write");
            p += n;
            len -= (size_t)n;
        }
        return true;
    }

    bool close_write() override
    {
        if (!fh_) return true;
        int rc = libssh2_sftp_close(fh_);
        fh_ = nullptr;
        if (rc != 0) return fail("SFTP close");
        return true;
    }

    bool open_read(const std::string& path) override
    {
        std::string p = full(path);
        fh_ = libssh2_sftp_open(sftp_, p.c_str(), LIBSSH2_FXF_READ, 0);
        if (!fh_) return fail("SFTP open " + p);
        return true;
    }

    long read(void* buf, size_t len) override
    {
        ssize_t n = libssh2_sftp_read(fh_, (char*)buf, len);
        if (n < 0) { fail("SFTP read"); return -1; }
        return (long)n;
    }

    bool close_read() override { return close_write(); }

private:
    int sock_ = -1;
    LIBSSH2_SESSION* sess_ = nullptr;
    LIBSSH2_SFTP* sftp_ = nullptr;
    LIBSSH2_SFTP_HANDLE* fh_ = nullptr;
    std::string prefix_;

    std::string full(const std::string& p) const { return prefix_ + (p.empty() ? "/" : p); }

    bool fail(const std::string& what)
    {
        char* msg = nullptr;
        if (sess_) libssh2_session_last_error(sess_, &msg, nullptr, 0);
        err_ = what + " failed";
        if (msg && *msg) err_ += std::string(": ") + msg;
        if (sftp_ && libssh2_session_last_errno(sess_) == LIBSSH2_ERROR_SFTP_PROTOCOL)
            err_ += strf(" (SFTP code %lu)", libssh2_sftp_last_error(sftp_));
        return false;
    }
};

Remote* remote_create_sftp() { return new SftpRemote(); }
