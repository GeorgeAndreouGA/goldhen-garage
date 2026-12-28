#include "download.h"
#include "platform.h"
#include "savepack.h"

#include <sys/time.h>
#include <sys/stat.h>
#include <unistd.h>
#include <stdio.h>
#include <errno.h>
#include <algorithm>

namespace {

const int kMaxDepth = 24;
const size_t kMaxFiles = 20000;
const char kPart[] = ".uplink-part";   // a name of our own: a received "something.part" is an ordinary file

pthread_t g_thread;
bool g_running = false;

int64_t now_ms()
{
    struct timeval tv;
    gettimeofday(&tv, nullptr);
    return (int64_t)tv.tv_sec * 1000 + tv.tv_usec / 1000;
}

struct Job {
    Provider* p;
    std::vector<RecvItem> items;
    std::string dest;
    UploadStatus* st;
    std::string usb_root;
};

// Smoothed bytes/second from the running total.
struct Meter {
    int64_t last_ms = 0;
    uint64_t last_bytes = 0;
    double speed = 0;
    void sample(UploadStatus* st, uint64_t total_now)
    {
        int64_t t = now_ms();
        if (last_ms == 0) { last_ms = t; last_bytes = total_now; return; }
        if (t - last_ms < 700) return;
        double inst = (double)(total_now - last_bytes) * 1000.0 / (double)(t - last_ms);
        speed = speed == 0 ? inst : speed * 0.7 + inst * 0.3;
        last_ms = t;
        last_bytes = total_now;
        st->speed = speed;
    }
};

void set_stage(UploadStatus* st, const char* stage, const std::string& cur)
{
    pthread_mutex_lock(&st->lock);
    st->stage = stage;
    st->current = cur;
    pthread_mutex_unlock(&st->lock);
}

void add_error(UploadStatus* st, const std::string& e)
{
    pthread_mutex_lock(&st->lock);
    st->errors.push_back(e);
    pthread_mutex_unlock(&st->lock);
}

// The date in the name of a save backup ("CUSA05571 Game save 2026-12-28.zip"), "" for any other file.
std::string save_date(const std::string& rel)
{
    size_t at = rel.rfind(" save ");
    if (at == std::string::npos || rel.size() < 4 || rel.compare(rel.size() - 4, 4, ".zip") != 0) return "";
    return rel.substr(at + 6);
}

// Only one backup of a game's saves can be unpacked on a stick, so when a batch holds several, the newest goes first and
// gets the place. Other files keep their order.
void newest_saves_first(std::vector<RecvItem>& items)
{
    std::vector<size_t> at;
    std::vector<RecvItem> saves;
    for (size_t i = 0; i < items.size(); i++)
        if (!save_date(items[i].rel).empty()) { at.push_back(i); saves.push_back(items[i]); }
    std::stable_sort(saves.begin(), saves.end(), [](const RecvItem& a, const RecvItem& b) { return save_date(a.rel) > save_date(b.rel); });
    for (size_t i = 0; i < at.size(); i++) items[at[i]] = saves[i];
}

// The file at `path`, or one of its numbered copies, that already holds exactly this; "" when none does.
std::string same_copy(Provider* p, const CloudEntry& e, const std::string& path, UploadControl& uc)
{
    std::string dir = path_dirname(path), base = path_basename(path), stem = base, ext;
    size_t dot = base.rfind('.');
    if (dot != std::string::npos && dot > 0 && base.size() - dot <= 12) { stem = base.substr(0, dot); ext = base.substr(dot); }
    for (int n = 1; n < 100; n++) {
        std::string cand = n == 1 ? path : path_join(dir, strf("%s (%d)%s", stem.c_str(), n, ext.c_str()));
        if (!local_exists(cand)) break;
        if (!local_is_dir(cand) && p->same_as_local(e, cand, uc)) return cand;
        if (uc.cancelled()) break;
    }
    return "";
}

// "photo.png" -> "photo (2).png" (the first free number), so an earlier download is never overwritten.
std::string free_name(const std::string& path)
{
    if (!local_exists(path)) return path;
    std::string dir = path_dirname(path), base = path_basename(path), stem = base, ext;
    size_t dot = base.rfind('.');
    if (dot != std::string::npos && dot > 0 && base.size() - dot <= 12) { stem = base.substr(0, dot); ext = base.substr(dot); }
    for (int n = 2; n < 10000; n++) {
        std::string cand = path_join(dir, strf("%s (%d)%s", stem.c_str(), n, ext.c_str()));
        if (!local_exists(cand)) return cand;
    }
    return path;
}

void expand_dir(Provider* p, const CloudEntry& dir, const std::string& rel, int depth, std::vector<RecvItem>& out, bool& cut, UploadControl& uc,
                std::string& err, bool& failed)
{
    if (failed) return;
    if (depth >= kMaxDepth) { cut = true; return; }
    std::vector<CloudEntry> kids;
    if (!p->list(dir.id, kids, uc, err)) { failed = true; return; }
    for (const CloudEntry& k : kids) {
        if (uc.cancelled()) { err = "cancelled"; failed = true; return; }
        std::string r = rel + "/" + safe_local_name(k.name);
        if (k.dir) { expand_dir(p, k, r, depth + 1, out, cut, uc, err, failed); if (failed) return; }
        else {
            if (out.size() >= kMaxFiles) { cut = true; return; }
            out.push_back(RecvItem{k, r});
        }
    }
}

void* run(void* arg)
{
    Job* j = (Job*)arg;
    UploadStatus* st = j->st;
    Provider* p = j->p;
    Meter meter;
    uint64_t finished_bytes = 0;

    UploadControl uc;
    uc.cancel = [st]() { return st->cancel; };
    uc.status = [st](const std::string& s) {
        pthread_mutex_lock(&st->lock);
        st->note = s;
        pthread_mutex_unlock(&st->lock);
    };

    set_stage(st, "connecting", p->title());
    std::string err;
    bool ready = false;
    for (int attempt = 0; attempt < 3 && !st->cancel; attempt++) {
        if (attempt > 0) {
            logf("could not connect (%s), trying again", err.c_str());
            for (int w = 0; w < 12 && !st->cancel; w++) usleep(250000);
        }
        err.clear();
        ready = p->browse_open(uc, err);
        if (ready || !cloud_error_is_transient(err)) break;
    }
    if (!ready && !st->cancel) add_error(st, err.empty() ? "could not connect" : err);
    // made once: if it disappears later (a USB drive pulled out) it is not made again on whatever is there instead
    if (ready && !local_mkdirs(j->dest)) {
        add_error(st, "cannot make the folder " + platform_display_path(j->dest) + " (" + sys_err(errno) + ")");
        ready = false;
    }

    BatchGuard guard;
    bool gave_up = false;
    int not_tried = 0;
    auto failed = [&](const std::string& line, const std::string& why) {
        logf("not received: %s", line.c_str());
        add_error(st, line);
        if (guard.give_up(why)) gave_up = true;
    };
    // a save backup is of use only unpacked on a stick, so do that as part of receiving it
    bool save_failed = false;
    auto save_step = [&](const std::string& path, const std::string& rel) {
        if (path.size() < 4 || path.compare(path.size() - 4, 4, ".zip") != 0) return;
        if (j->usb_root.empty()) {
            if (save_zip_probe(path)) { pthread_mutex_lock(&st->lock); st->save_zips_kept++; pthread_mutex_unlock(&st->lock); }
            return;
        }
        set_stage(st, "unpacking", rel);
        SaveUnpack u;
        std::string serr;
        std::string folder = save_account_folder(strf("%08x", (unsigned)platform_initial_user()));
        if (!save_unpack(path, j->usb_root, folder, u, uc.cancel, serr)) {
            if (st->cancel) return;
            logf("save not unpacked: %s: %s", rel.c_str(), serr.c_str());
            add_error(st, rel + ": " + serr);
            save_failed = true;
        } else if (u.is_save) {
            logf("%d save(s) from %s are ready in %s", u.saves, rel.c_str(), u.folder.c_str());
            pthread_mutex_lock(&st->lock);
            st->saves_ready += u.saves;
            pthread_mutex_unlock(&st->lock);
        }
    };
    for (size_t i = 0; ready && i < j->items.size() && !st->cancel; i++) {
        if (gave_up) { not_tried = (int)(j->items.size() - i); break; }
        RecvItem& it = j->items[i];
        pthread_mutex_lock(&st->lock);
        st->index = (int)i + 1;
        st->file_done = 0;
        st->file_size = it.e.size;
        st->note.clear();
        pthread_mutex_unlock(&st->lock);
        set_stage(st, "downloading", it.rel);
        if (!local_is_dir(j->dest)) {
            add_error(st, "The destination folder is gone (was the USB drive pulled out?), so the rest was not received.");
            break;
        }

        std::string target = path_join(j->dest, it.rel);
        std::string dir = path_dirname(target);
        if (!local_mkdirs(dir)) {
            add_error(st, it.rel + ": cannot make the folder " + dir + " (" + sys_err(errno) + ")");
            finished_bytes += it.e.size;
            pthread_mutex_lock(&st->lock); st->done = finished_bytes; pthread_mutex_unlock(&st->lock);
            continue;
        }
        // Already here, byte for byte (a batch that is run again)? Then there is nothing to fetch.
        if (local_exists(target)) {
            set_stage(st, "comparing", it.rel);
            std::string have = same_copy(p, it.e, target, uc);
            if (st->cancel) break;
            if (!have.empty()) {
                save_step(have, it.rel);
                finished_bytes += it.e.size;
                pthread_mutex_lock(&st->lock);
                st->skipped++;
                st->done = finished_bytes;
                pthread_mutex_unlock(&st->lock);
                continue;
            }
            set_stage(st, "downloading", it.rel);
        }
        // Room for it? When the console cannot say, the write itself fails if it must.
        uint64_t freeb = 0;
        if (it.e.size > 0 && platform_free_space(dir, freeb)) {
            if (freeb < it.e.size + (16u << 20)) {
                add_error(st, strf("%s: not enough free space (%s needed, %s free)", it.rel.c_str(), human_size(it.e.size).c_str(), human_size(freeb).c_str()));
                finished_bytes += it.e.size;
                pthread_mutex_lock(&st->lock); st->done = finished_bytes; pthread_mutex_unlock(&st->lock);
                continue;
            }
        }

        std::string part = target + kPart;
        unlink(part.c_str());   // a leftover from an earlier run is not trusted; retries inside this run do carry on from it
        uc.progress = [&](uint64_t d, uint64_t t) {
            pthread_mutex_lock(&st->lock);
            st->file_done = d;
            if (t > 0) st->file_size = t;
            st->done = finished_bytes + d;
            meter.sample(st, st->done);
            pthread_mutex_unlock(&st->lock);
        };
        bool ok = false;
        std::string e2;
        for (int attempt = 0; attempt < 3 && !st->cancel; attempt++) {
            e2.clear();
            ok = p->download(it.e, part, uc, e2);
            if (ok || st->cancel || !cloud_error_is_transient(e2)) break;
            logf("download of %s failed (%s), trying again", it.rel.c_str(), e2.c_str());
            for (int w = 0; w < 12 && !st->cancel; w++) usleep(250000);
        }
        if (ok) {
            std::string final_path = free_name(target);
            if (rename(part.c_str(), final_path.c_str()) != 0) {
                ok = false;
                e2 = strf("cannot move the finished file into place (%s)", sys_err(errno));
            } else {
                save_step(final_path, it.rel);
            }
        }
        if (!ok) unlink(part.c_str());
        if (ok) {
            guard.worked();
            pthread_mutex_lock(&st->lock);
            st->ok_count++;
            pthread_mutex_unlock(&st->lock);
        } else if (!st->cancel) {
            failed(it.rel + ": " + (e2.empty() ? "failed" : e2), e2);
        }
        finished_bytes += it.e.size;
        pthread_mutex_lock(&st->lock);
        st->done = finished_bytes;
        pthread_mutex_unlock(&st->lock);
    }

    pthread_mutex_lock(&st->lock);
    st->note.clear();
    st->total = (int)j->items.size();
    st->ok = !st->cancel && !save_failed && st->ok_count + st->skipped == st->total;
    st->summary = batch_summary(*st, "received", "from", p->title(), not_tried);
    st->finished = true;
    pthread_mutex_unlock(&st->lock);
    delete j;
    return nullptr;
}

} // namespace

bool download_expand(Provider* p, const std::vector<CloudEntry>& picked, std::vector<RecvItem>& out, std::string& note, UploadControl& uc, std::string& err)
{
    out.clear();
    note.clear();
    bool cut = false, failed = false;
    for (const CloudEntry& e : picked) {
        if (uc.cancelled()) { err = "cancelled"; return false; }
        std::string r = safe_local_name(e.name);
        if (e.dir) expand_dir(p, e, r, 1, out, cut, uc, err, failed);
        else if (out.size() < kMaxFiles) out.push_back(RecvItem{e, r});
        else cut = true;
        if (failed) return false;
    }
    if (cut) note = strf("Only the first %zu files (and %d folder levels) are taken; pick smaller folders for the rest.", kMaxFiles, kMaxDepth);
    return true;
}

void download_start(Provider* p, const std::vector<RecvItem>& items, const std::string& dest_dir, UploadStatus* st,
                    const std::string& usb_root)
{
    Job* j = new Job{p, items, dest_dir, st, usb_root};
    if (!usb_root.empty()) newest_saves_first(j->items);
    st->all = 0;
    for (auto& it : items) st->all += it.e.size;
    st->total = (int)items.size();
    st->started_ms = now_ms();
    pthread_attr_t at;
    pthread_attr_init(&at);
    pthread_attr_setstacksize(&at, 4 * 1024 * 1024);   // the console's default stack is small
    g_running = pthread_create(&g_thread, &at, run, j) == 0;
    pthread_attr_destroy(&at);
    if (!g_running) { st->finished = true; st->summary = "Could not start the download thread."; delete j; }
}

void download_wait()
{
    if (g_running) { pthread_join(g_thread, nullptr); g_running = false; }
}

static void clean_partials(const std::string& dir, int depth)
{
    std::vector<LocalEntry> ents;
    if (!local_list(dir, ents)) return;
    const size_t n = sizeof(kPart) - 1;
    for (auto& e : ents) {
        std::string full = path_join(dir, e.name);
        if (e.dir) { if (depth < kMaxDepth) clean_partials(full, depth + 1); continue; }
        if (e.name.size() <= n || e.name.compare(e.name.size() - n, n, kPart) != 0) continue;
        if (unlink(full.c_str()) == 0) logf("removed a half-finished download: %s", e.name.c_str());
    }
}

void download_clean_partials(const std::string& dest_dir) { clean_partials(dest_dir, 0); }
