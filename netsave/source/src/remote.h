// PS4 NetSave - network share backends (SMB, FTP, SFTP, NFS)
#pragma once

#include "common.h"

enum class Proto { SMB = 0, FTP = 1, SFTP = 2, NFS = 3 };

const char* proto_name(Proto p);
int proto_default_port(Proto p);
bool proto_from_name(const std::string& s, Proto& out);

struct ServerConfig {
    std::string label;       // shown in the UI, e.g. "NAS (SMB)"
    Proto proto = Proto::SMB;
    std::string host;        // IP address
    int port = 0;            // 0 = default for protocol
    std::string share;       // SMB share name, or NFS export path (e.g. /volume1/backup)
    std::string base;        // last folder browsed to (absolute path on the server; "" = the login's start folder)
    std::string user;
    std::string pass;
    int effective_port() const { return port ? port : proto_default_port(proto); }
};

struct RemoteEntry {
    std::string name;
    bool dir = false;
    uint64_t size = 0;
};

// All paths given to a Remote are absolute within the share/server, '/' separated, e.g. "/PS4Saves/user".
class Remote {
public:
    virtual ~Remote() {}
    virtual bool connect(const ServerConfig& cfg) = 0;
    virtual void disconnect() = 0;

    // Create a single directory. Succeeds if it already exists.
    virtual bool mkdir(const std::string& path) = 0;
    virtual bool list(const std::string& path, std::vector<RemoteEntry>& out) = 0;

    // Streaming upload / download of one file at a time.
    virtual bool open_write(const std::string& path) = 0;
    virtual bool write(const void* buf, size_t len) = 0;
    virtual bool close_write() = 0;
    virtual bool open_read(const std::string& path) = 0;
    virtual long read(void* buf, size_t len) = 0;  // bytes read, 0 at end, -1 on error
    virtual bool close_read() = 0;

    const std::string& error() const { return err_; }
    // Folder the login starts in (FTP/SFTP home folder), as an absolute path. "/" for SMB and NFS.
    const std::string& home() const { return home_; }

protected:
    std::string err_;
    std::string home_ = "/";
};

Remote* remote_create(Proto p);

// mkdir -p on the remote.
bool remote_mkdirs(Remote& r, const std::string& path);

// Discovery helpers that need a login before the full config is known.
// SMB: list share names on a server. NFS: list exports.
bool smb_list_shares(const ServerConfig& cfg, std::vector<std::string>& out, std::string& err);
bool nfs_list_exports(const std::string& host, std::vector<std::string>& out, std::string& err);

// Socket helper: TCP connect with timeout. Returns fd or -1.
int tcp_connect(const std::string& host, int port, int timeout_ms, std::string& err);
