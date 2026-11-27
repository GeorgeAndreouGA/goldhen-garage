// NFS v3 backend using libnfs.
// Note: many NFS servers only accept clients from "privileged" ports (<1024). Either the PS4 runs as
// root after the jailbreak (libnfs then binds a low port), or the export needs the "insecure" option.
#include "remote.h"

#include <string.h>
#include <fcntl.h>
#include <sys/stat.h>

extern "C" {
#include <nfsc/libnfs.h>
#include <nfsc/libnfs-raw.h>
#include <nfsc/libnfs-raw-mount.h>
#include <nfsc/libnfs-raw-nfs.h>
}

static std::string nfs_p(const std::string& p) { return p.empty() || p[0] != '/' ? "/" + p : p; }

class NfsRemote : public Remote {
public:
    ~NfsRemote() override { disconnect(); }

    bool connect(const ServerConfig& cfg) override
    {
        disconnect();
        nfs_ = nfs_init_context();
        if (!nfs_) { err_ = "NFS: out of memory"; return false; }
        nfs_set_timeout(nfs_, 20000);
        // Write files as uid/gid 0 unless the export squashes root; NAS boxes usually map this.
        if (nfs_mount(nfs_, cfg.host.c_str(), cfg.share.c_str()) != 0) {
            err_ = "NFS mount " + cfg.host + ":" + cfg.share + ": " + nfs_get_error(nfs_);
            nfs_destroy_context(nfs_);
            nfs_ = nullptr;
            return false;
        }
        size_t wm = nfs_get_writemax(nfs_);
        write_max_ = wm ? (wm > (1u << 20) ? (1u << 20) : wm) : 65536;
        size_t rm = nfs_get_readmax(nfs_);
        read_max_ = rm ? (rm > (1u << 20) ? (1u << 20) : rm) : 65536;
        return true;
    }

    void disconnect() override
    {
        if (!nfs_) return;
        if (fh_) { nfs_close(nfs_, fh_); fh_ = nullptr; }
        nfs_destroy_context(nfs_);
        nfs_ = nullptr;
    }

    bool mkdir(const std::string& path) override
    {
        std::string p = nfs_p(path);
        if (nfs_mkdir(nfs_, p.c_str()) == 0) return true;
        struct nfs_stat_64 st;
        if (nfs_stat64(nfs_, p.c_str(), &st) == 0 && S_ISDIR(st.nfs_mode)) return true;
        err_ = "NFS mkdir " + path + ": " + nfs_get_error(nfs_);
        return false;
    }

    bool list(const std::string& path, std::vector<RemoteEntry>& out) override
    {
        out.clear();
        struct nfsdir* d = nullptr;
        if (nfs_opendir(nfs_, nfs_p(path).c_str(), &d) != 0) {
            err_ = "NFS list " + path + ": " + nfs_get_error(nfs_);
            return false;
        }
        while (struct nfsdirent* e = nfs_readdir(nfs_, d)) {
            if (!strcmp(e->name, ".") || !strcmp(e->name, "..")) continue;
            RemoteEntry re;
            re.name = e->name;
            re.dir = e->type == NF3DIR;
            re.size = e->size;
            out.push_back(re);
        }
        nfs_closedir(nfs_, d);
        return true;
    }

    bool open_write(const std::string& path) override
    {
        if (nfs_open2(nfs_, nfs_p(path).c_str(), O_WRONLY | O_CREAT | O_TRUNC, 0666, &fh_) != 0) {
            fh_ = nullptr;
            err_ = "NFS create " + path + ": " + nfs_get_error(nfs_);
            return false;
        }
        return true;
    }

    bool write(const void* buf, size_t len) override
    {
        const char* p = (const char*)buf;
        while (len > 0) {
            size_t chunk = len > write_max_ ? write_max_ : len;
            int n = nfs_write(nfs_, fh_, p, chunk);
            if (n <= 0) { err_ = std::string("NFS write: ") + nfs_get_error(nfs_); return false; }
            p += n;
            len -= (size_t)n;
        }
        return true;
    }

    bool close_write() override
    {
        if (!fh_) return true;
        int rc = nfs_close(nfs_, fh_);
        fh_ = nullptr;
        if (rc != 0) { err_ = std::string("NFS close: ") + nfs_get_error(nfs_); return false; }
        return true;
    }

    bool open_read(const std::string& path) override
    {
        if (nfs_open(nfs_, nfs_p(path).c_str(), O_RDONLY, &fh_) != 0) {
            fh_ = nullptr;
            err_ = "NFS open " + path + ": " + nfs_get_error(nfs_);
            return false;
        }
        return true;
    }

    long read(void* buf, size_t len) override
    {
        size_t chunk = len > read_max_ ? read_max_ : len;
        int n = nfs_read(nfs_, fh_, buf, chunk);
        if (n < 0) { err_ = std::string("NFS read: ") + nfs_get_error(nfs_); return -1; }
        return n;
    }

    bool close_read() override { return close_write(); }

private:
    struct nfs_context* nfs_ = nullptr;
    struct nfsfh* fh_ = nullptr;
    size_t write_max_ = 65536, read_max_ = 65536;
};

Remote* remote_create_nfs() { return new NfsRemote(); }

bool nfs_list_exports(const std::string& host, std::vector<std::string>& out, std::string& err)
{
    out.clear();
    struct exportnode* ex = mount_getexports_timeout(host.c_str(), 5000);
    if (!ex) {
        err = "Could not read the export list from " + host + ". Type the export path instead.";
        return false;
    }
    for (struct exportnode* e = ex; e; e = e->ex_next) out.push_back(e->ex_dir);
    mount_free_export_list(ex);
    return true;
}
