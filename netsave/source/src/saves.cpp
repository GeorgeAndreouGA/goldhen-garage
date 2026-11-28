#include "saves.h"
#include "savedb.h"

#include <stdio.h>
#include <string.h>
#include <errno.h>
#include <fcntl.h>
#include <unistd.h>
#include <algorithm>
#include <map>
#include <memory>

static const size_t CHUNK = 1 << 20;   // 1 MB transfer buffer
static const char* MANIFEST = "netsave.txt";
static const char* DBROWS = "savedata-db.txt";   // this game's rows from the system save database

// ---------------------------------------------------------------- param.sfo

static uint32_t rd32(const unsigned char* p) { return p[0] | (p[1] << 8) | (p[2] << 16) | ((uint32_t)p[3] << 24); }
static uint16_t rd16(const unsigned char* p) { return (uint16_t)(p[0] | (p[1] << 8)); }

bool parse_sfo_string(const std::string& sfo_path, const char* key, std::string& out)
{
    std::string d;
    if (!read_text_file(sfo_path, d) || d.size() < 20) return false;
    const unsigned char* b = (const unsigned char*)d.data();
    if (memcmp(b, "\0PSF", 4) != 0) return false;
    uint32_t keys = rd32(b + 8), data = rd32(b + 12), n = rd32(b + 16);
    for (uint32_t i = 0; i < n; i++) {
        size_t e = 20 + (size_t)i * 16;
        if (e + 16 > d.size()) return false;
        uint16_t koff = rd16(b + e);
        uint32_t len = rd32(b + e + 4), doff = rd32(b + e + 12);
        size_t kp = (size_t)keys + koff;
        if (kp >= d.size()) return false;
        if (strcmp((const char*)b + kp, key) != 0) continue;
        size_t dp = (size_t)data + doff;
        if (dp + len > d.size()) return false;
        out.assign((const char*)b + dp, len);
        while (!out.empty() && out.back() == 0) out.pop_back();
        return true;
    }
    return false;
}

std::string game_name(const std::string& title_id)
{
    static std::map<std::string, std::string> cache;
    auto it = cache.find(title_id);
    if (it != cache.end()) return it->second;
    std::string name;
    for (auto& root : platform_appmeta_roots()) {
        if (parse_sfo_string(path_join(path_join(root, title_id), "param.sfo"), "TITLE", name) && !name.empty()) break;
        name.clear();
    }
    // Replace newlines (some titles use two-line names)
    for (auto& c : name) if (c == '\n' || c == '\r') c = ' ';
    cache[title_id] = name;
    return name;
}

// ---------------------------------------------------------------- local scan

static void dir_totals(const std::string& dir, uint64_t& bytes, int& files)
{
    std::vector<LocalEntry> ents;
    if (!local_list(dir, ents)) return;
    for (auto& e : ents) {
        if (e.dir) dir_totals(path_join(dir, e.name), bytes, files);
        else { bytes += e.size; files++; }
    }
}

std::vector<SaveTitle> saves_for_user(const PsUser& u)
{
    std::vector<SaveTitle> out;
    std::string root = path_join(path_join(platform_home_root(), u.hex), "savedata");
    std::vector<LocalEntry> ents;
    local_list(root, ents);
    for (auto& e : ents) {
        if (!e.dir) continue;
        SaveTitle t;
        t.title_id = e.name;
        t.local_dir = path_join(root, e.name);
        dir_totals(t.local_dir, t.bytes, t.files);
        if (t.files == 0) continue;
        t.name = game_name(t.title_id);
        if (t.name.empty()) t.name = t.title_id;
        out.push_back(t);
    }
    std::sort(out.begin(), out.end(), [](const SaveTitle& a, const SaveTitle& b) { return a.name < b.name; });
    return out;
}

// ---------------------------------------------------------------- helpers



static bool upload_file(Remote& r, const std::string& local, const std::string& remote, JobProgress& prog,
                        std::vector<char>& buf, std::string& err)
{
    int fd = open(local.c_str(), O_RDONLY);
    if (fd < 0) { err = strf("Cannot read %s: %s", local.c_str(), sys_err(errno)); return false; }
    if (!r.open_write(remote)) { err = r.error(); close(fd); return false; }
    bool ok = true;
    for (;;) {
        if (prog.cancel) { err = "Cancelled"; ok = false; break; }
        ssize_t n = ::read(fd, buf.data(), buf.size());
        if (n < 0) { err = strf("Read error on %s: %s", local.c_str(), sys_err(errno)); ok = false; break; }
        if (n == 0) break;
        if (!r.write(buf.data(), (size_t)n)) { err = r.error(); ok = false; break; }
        pthread_mutex_lock(&prog.lock);
        prog.bytes_done += (uint64_t)n;
        pthread_mutex_unlock(&prog.lock);
    }
    close(fd);
    if (!r.close_write() && ok) { err = r.error(); ok = false; }
    return ok;
}

// Recursively upload a local folder. Returns false on the first error.
static bool upload_dir(Remote& r, const std::string& ldir, const std::string& rdir, JobProgress& prog,
                       std::vector<char>& buf, std::string& err, std::vector<std::pair<std::string, uint64_t>>& sent)
{
    std::vector<LocalEntry> ents;
    if (!local_list(ldir, ents)) { err = "Cannot list " + ldir; return false; }
    for (auto& e : ents) {
        std::string lp = path_join(ldir, e.name), rp = path_join(rdir, e.name);
        if (e.dir) {
            if (!r.mkdir(rp)) { err = r.error(); return false; }
            if (!upload_dir(r, lp, rp, prog, buf, err, sent)) return false;
        } else {
            prog.set("Uploading", e.name);
            if (!upload_file(r, lp, rp, prog, buf, err)) return false;
            sent.push_back({rp, e.size});
        }
    }
    return true;
}

static bool verify_sizes(Remote& r, const std::vector<std::pair<std::string, uint64_t>>& sent, std::string& err)
{
    std::map<std::string, std::vector<RemoteEntry>> dirs;
    for (auto& s : sent) {
        std::string d = path_dirname(s.first);
        if (!dirs.count(d)) {
            std::vector<RemoteEntry> l;
            if (!r.list(d, l)) { err = "Could not re-read " + d + " to check the upload: " + r.error(); return false; }
            dirs[d] = l;
        }
        std::string n = path_basename(s.first);
        bool found = false;
        for (auto& e : dirs[d]) {
            if (e.name != n) continue;
            found = true;
            if (e.size != s.second) {
                err = strf("Size mismatch for %s: %llu on PS4, %llu on server", n.c_str(),
                           (unsigned long long)s.second, (unsigned long long)e.size);
                return false;
            }
        }
        if (!found) { err = "File missing on server after upload: " + n; return false; }
    }
    return true;
}

// ---------------------------------------------------------------- backup

void run_backup(const ServerConfig& cfg, const PsUser& user, const std::vector<SaveTitle>& titles,
                const std::string& dest_dir, JobProgress& prog)
{
    pthread_mutex_lock(&prog.lock);
    prog.items_total = (int)titles.size();
    prog.bytes_total = 0;
    for (auto& t : titles) prog.bytes_total += t.bytes;
    pthread_mutex_unlock(&prog.lock);

    prog.set("Connecting", cfg.host);
    std::unique_ptr<Remote> r(remote_create(cfg.proto));
    if (!r->connect(cfg)) {
        prog.add_error(r->error());
        prog.summary = "Could not connect to the server.";
        prog.finished = true;
        return;
    }
    std::string ts = timestamp_now();
    std::string udir = dest_dir.empty() ? "/" : dest_dir;
    std::vector<char> buf(CHUNK);
    int ok_count = 0;

    for (auto& t : titles) {
        if (prog.cancel) break;
        std::string tdir = path_join(udir, t.name == t.title_id ? t.title_id : t.title_id + " - " + sanitize_name(t.name));
        std::string sdir = path_join(tdir, ts);
        std::string err;
        std::vector<std::pair<std::string, uint64_t>> sent;
        logf("Backup %s (%s) -> %s", t.title_id.c_str(), t.name.c_str(), sdir.c_str());
        bool ok = r->mkdir(tdir) && r->mkdir(sdir);
        if (!ok) err = "Could not create a folder in " + udir + " (does this login have write access there?): " + r->error();
        if (ok) ok = upload_dir(*r, t.local_dir, sdir, prog, buf, err, sent);
        // The system lists saves from its database, so keep this game's rows with the files.
        std::string dbtext, dberr;
        int dbrows = 0;
        if (ok) {
            logf("Reading the save list entry for %s...", t.title_id.c_str());
            if (savedb_export(user, t.title_id, dbtext, dbrows, dberr) && dbrows > 0) {
                ok = r->open_write(path_join(sdir, DBROWS)) && r->write(dbtext.data(), dbtext.size()) && r->close_write();
                if (!ok) err = r->error();
            } else logf("No save database rows for %s: %s", t.title_id.c_str(), dberr.empty() ? "none found" : dberr.c_str());
        }
        if (ok) {
            std::string m = strf("PS4 NetSave %s backup\ntitle_id=%s\ntitle=%s\nuser=%s\nuser_id=%s\ncreated=%s\nfiles=%d\nbytes=%llu\n"
                                 "savedb_rows=%d\nnote=Encrypted save files copied as-is. Restore on the same PS4 only.\n",
                                 APP_VERSION, t.title_id.c_str(), t.name.c_str(), user.name.c_str(), user.hex.c_str(),
                                 ts.c_str(), t.files, (unsigned long long)t.bytes, dbrows);
            ok = r->open_write(path_join(sdir, MANIFEST)) && r->write(m.data(), m.size()) && r->close_write();
            if (!ok) err = r->error();
        }
        if (ok) {
            prog.set("Checking", t.name);
            ok = verify_sizes(*r, sent, err);
        }
        if (ok) ok_count++;
        else {
            prog.add_error(t.name + ": " + err);
            logf("Backup of %s failed: %s", t.title_id.c_str(), err.c_str());
            if (prog.cancel) break;
        }
        pthread_mutex_lock(&prog.lock);
        prog.items_done++;
        pthread_mutex_unlock(&prog.lock);
    }
    r->disconnect();
    prog.ok = ok_count == (int)titles.size();
    prog.summary = prog.cancel ? strf("Cancelled. %d of %d games were backed up.", ok_count, (int)titles.size())
                               : strf("%d of %d games backed up to %s", ok_count, (int)titles.size(), udir.c_str());
    prog.finished = true;
}

// ---------------------------------------------------------------- restore

bool is_title_id(const std::string& s)
{
    if (s.size() < 9) return false;
    for (int i = 0; i < 4; i++) if (s[i] < 'A' || s[i] > 'Z') return false;
    for (int i = 4; i < 9; i++) if (s[i] < '0' || s[i] > '9') return false;
    return true;
}

bool list_snapshots(Remote& r, const std::string& title_path, std::vector<RemoteSnapshot>& out, std::string& err)
{
    std::vector<RemoteEntry> l;
    out.clear();
    if (!r.list(title_path, l)) { err = r.error(); return false; }
    for (auto& e : l) {
        if (!e.dir) continue;
        out.push_back({path_join(title_path, e.name), e.name});
    }
    // Newest first (timestamps sort as text)
    std::sort(out.begin(), out.end(), [](const RemoteSnapshot& a, const RemoteSnapshot& b) { return a.when > b.when; });
    return true;
}

void read_backup_manifest(Remote& r, const std::string& snapshot_path, BackupInfo& out)
{
    if (!r.open_read(path_join(snapshot_path, MANIFEST))) return;
    std::string text;
    char b[4096];
    for (;;) {
        long n = r.read(b, sizeof(b));
        if (n <= 0 || text.size() > 65536) break;
        text.append(b, (size_t)n);
    }
    r.close_read();
    size_t p = 0;
    while (p < text.size()) {
        size_t e = text.find('\n', p);
        if (e == std::string::npos) e = text.size();
        std::string line = trim(text.substr(p, e - p));
        p = e + 1;
        if (line.compare(0, 9, "title_id=") == 0) out.title_id = trim(line.substr(9));
        else if (line.compare(0, 8, "user_id=") == 0) out.user_hex = trim(line.substr(8));
    }
}

static bool is_snapshot_listing(const std::vector<RemoteEntry>& l)
{
    for (auto& e : l)
        if (!e.dir && (e.name == MANIFEST || e.name.compare(0, 6, "sdimg_") == 0)) return true;
    return false;
}

bool inspect_backup_folder(Remote& r, const std::string& path, BackupInfo& out, std::string& err)
{
    out = BackupInfo();
    std::vector<RemoteEntry> l;
    if (!r.list(path, l)) { err = r.error(); return false; }
    std::string base = path_basename(path), parent = path_basename(path_dirname(path));
    if (is_snapshot_listing(l)) {
        out.kind = BackupInfo::SNAPSHOT;
        read_backup_manifest(r, path, out);
        if (out.title_id.empty() && is_title_id(parent)) out.title_id = parent.substr(0, 9);
        if (out.title_id.empty() && is_title_id(base)) out.title_id = base.substr(0, 9);
        return true;
    }
    // A game folder: dated subfolders that hold save files.
    std::vector<RemoteSnapshot> snaps;
    if (!list_snapshots(r, path, snaps, err)) return false;
    for (auto& s : snaps) {
        std::vector<RemoteEntry> sl;
        if (r.list(s.path, sl) && is_snapshot_listing(sl)) out.snapshots.push_back(s);
    }
    if (out.snapshots.empty()) return true;   // NONE
    out.kind = BackupInfo::GAME;
    if (is_title_id(base)) out.title_id = base.substr(0, 9);
    BackupInfo m;
    read_backup_manifest(r, out.snapshots[0].path, m);
    if (out.title_id.empty()) out.title_id = m.title_id;
    out.user_hex = m.user_hex;
    return true;
}

static bool download_file(Remote& r, const std::string& remote, const std::string& local, JobProgress& prog,
                          std::vector<char>& buf, std::string& err)
{
    std::string tmp = local + ".netsave-tmp";
    if (!r.open_read(remote)) { err = r.error(); return false; }
    int fd = open(tmp.c_str(), O_WRONLY | O_CREAT | O_TRUNC, 0666);
    if (fd < 0) { err = strf("Cannot write %s: %s", tmp.c_str(), sys_err(errno)); r.close_read(); return false; }
    bool ok = true;
    for (;;) {
        if (prog.cancel) { err = "Cancelled"; ok = false; break; }
        long n = r.read(buf.data(), buf.size());
        if (n < 0) { err = r.error(); ok = false; break; }
        if (n == 0) break;
        if (::write(fd, buf.data(), (size_t)n) != n) { err = strf("Write error: %s", sys_err(errno)); ok = false; break; }
        pthread_mutex_lock(&prog.lock);
        prog.bytes_done += (uint64_t)n;
        pthread_mutex_unlock(&prog.lock);
    }
    if (close(fd) != 0 && ok) { err = strf("Write error: %s", sys_err(errno)); ok = false; }
    if (!r.close_read() && ok) { err = r.error(); ok = false; }
    if (!ok) unlink(tmp.c_str());
    return ok;
}

static bool copy_local_tree(const std::string& src, const std::string& dst, std::string& err)
{
    if (!local_mkdirs(dst)) { err = "Cannot create " + dst; return false; }
    std::vector<LocalEntry> ents;
    if (!local_list(src, ents)) return true;
    for (auto& e : ents) {
        std::string s = path_join(src, e.name), d = path_join(dst, e.name);
        if (e.dir) { if (!copy_local_tree(s, d, err)) return false; }
        else if (!local_copy_file(s, d, err)) return false;
    }
    return true;
}

void run_restore(const ServerConfig& cfg, const std::string& snapshot_path, const std::string& title_id,
                 const PsUser& target, JobProgress& prog)
{
    prog.set("Connecting", cfg.host);
    std::unique_ptr<Remote> r(remote_create(cfg.proto));
    if (!r->connect(cfg)) {
        prog.add_error(r->error());
        prog.summary = "Could not connect to the server.";
        prog.finished = true;
        return;
    }
    std::vector<RemoteEntry> files;
    if (!r->list(snapshot_path, files)) {
        prog.add_error(r->error());
        prog.summary = "Could not read the backup folder.";
        prog.finished = true;
        return;
    }
    bool has_dbrows = false;
    for (auto& f : files) if (!f.dir && f.name == DBROWS) has_dbrows = true;
    std::vector<RemoteEntry> todo;
    for (auto& f : files) {
        if (f.dir || f.name == MANIFEST || f.name == DBROWS) continue;  // save folders have no subfolders; skip anything odd
        todo.push_back(f);
        prog.bytes_total += f.size;
    }
    prog.items_total = (int)todo.size();
    if (todo.empty()) {
        prog.add_error("The backup folder has no save files in it.");
        prog.summary = "Nothing to restore.";
        prog.finished = true;
        return;
    }

    std::string ldir = path_join(path_join(path_join(platform_home_root(), target.hex), "savedata"), title_id);
    std::string err;
    std::string undo = path_join(platform_data_dir(), "undo/" + target.hex + "/" + title_id + "/" + timestamp_now());
    // Safety copy of what is there now.
    if (local_is_dir(ldir)) {
        prog.set("Saving a safety copy", ldir);
        if (!copy_local_tree(ldir, undo, err)) {
            prog.add_error("Safety copy failed, nothing was changed: " + err);
            prog.summary = "Restore stopped.";
            prog.finished = true;
            return;
        }
        logf("Safety copy of %s saved to %s", ldir.c_str(), undo.c_str());
    } else if (!local_mkdirs(ldir)) {
        prog.add_error("Cannot create " + ldir);
        prog.summary = "Restore stopped.";
        prog.finished = true;
        return;
    }

    // Download everything to temporary files first, then swap them in, so a failed download
    // never leaves a mix of old and new files.
    std::vector<char> buf(CHUNK);
    int ok_count = 0;
    bool all_ok = true;
    for (auto& f : todo) {
        if (prog.cancel) { all_ok = false; break; }
        prog.set("Downloading", f.name);
        if (download_file(*r, path_join(snapshot_path, f.name), path_join(ldir, f.name), prog, buf, err)) ok_count++;
        else { prog.add_error(f.name + ": " + err); all_ok = false; break; }
        pthread_mutex_lock(&prog.lock);
        prog.items_done++;
        pthread_mutex_unlock(&prog.lock);
    }
    if (all_ok) {
        prog.set("Replacing save files", ldir);
        for (auto& f : todo) {
            std::string dst = path_join(ldir, f.name);
            if (rename((dst + ".netsave-tmp").c_str(), dst.c_str()) != 0) {
                prog.add_error(strf("%s: rename failed: %s", f.name.c_str(), sys_err(errno)));
                all_ok = false;
            }
        }
    } else {
        for (auto& f : todo) unlink((path_join(ldir, f.name) + ".netsave-tmp").c_str());
        ok_count = 0;
    }
    // Register the save with the system, or the PS4 won't list it (see savedb.h).
    std::string dbnote;
    if (all_ok) {
        prog.set("Updating the save list", title_id);
        std::string dbtext;
        if (has_dbrows && r->open_read(path_join(snapshot_path, DBROWS))) {
            char b[8192];
            for (;;) { long n = r->read(b, sizeof(b)); if (n <= 0) break; dbtext.append(b, (size_t)n); }
            r->close_read();
        }
        std::vector<SaveDirInfo> dirs;
        for (auto& f : todo) {
            if (f.name.compare(0, 6, "sdimg_") != 0) continue;
            SaveDirInfo d;
            d.dir_name = f.name.substr(6);
            d.blocks = (uint32_t)(f.size >> 15);
            // Mount the restored image to read its own title, details and icon.
            std::string mnt = path_join(platform_data_dir(), "mount/" + d.dir_name);
            std::string merr;
            logf("Mounting %s to read its details...", f.name.c_str());
            if (platform_save_mount(path_join(ldir, f.name), path_join(ldir, d.dir_name + ".bin"), mnt, merr)) {
                std::string sfo = path_join(mnt, "sce_sys/param.sfo");
                d.has_details = parse_sfo_string(sfo, "MAINTITLE", d.main_title);
                parse_sfo_string(sfo, "SUBTITLE", d.sub_title);
                parse_sfo_string(sfo, "DETAIL", d.detail);
                std::string up;
                if (parse_sfo_string(sfo, "SAVEDATA_LIST_PARAM", up) && up.size() >= 4)
                    d.user_param = (uint8_t)up[0] | ((uint8_t)up[1] << 8) | ((uint8_t)up[2] << 16) | ((uint32_t)(uint8_t)up[3] << 24);
                std::string icon_dir = path_join(path_join(platform_home_root(), target.hex), "savedata_meta/user/" + title_id);
                std::string ierr;
                if (local_exists(path_join(mnt, "sce_sys/icon0.png")) && local_mkdirs(icon_dir))
                    local_copy_file(path_join(mnt, "sce_sys/icon0.png"), path_join(icon_dir, d.dir_name + "_icon0.png"), ierr);
                platform_save_umount(mnt);
                logf("Mounted %s: \"%s\" / \"%s\"", f.name.c_str(), d.main_title.c_str(), d.sub_title.c_str());
            } else logf("Could not mount %s to read its details: %s", f.name.c_str(), merr.c_str());
            dirs.push_back(d);
        }
        std::string report, dberr;
        if (dirs.empty()) logf("No sdimg_ files in the backup, save list not touched");
        else if (savedb_register(target, title_id, dirs, dbtext, undo, report, dberr)) {
            logf("Save list: %s", report.c_str());
            dbnote = " It is in the save list now. Start the game to check it.";
        } else {
            prog.add_error("Save files restored, but the save list could not be updated: " + dberr);
            logf("Save list update failed: %s", dberr.c_str());
        }
    }
    r->disconnect();
    prog.ok = all_ok && ok_count == (int)todo.size();
    prog.summary = prog.ok ? strf("Restored %d files for %s.", ok_count, title_id.c_str()) + dbnote
                           : strf("Restore failed; the save on the PS4 was not changed. A safety copy is in %s/undo.",
                                  platform_data_dir().c_str());
    prog.finished = true;
}
