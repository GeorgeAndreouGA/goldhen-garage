#include "upload.h"
#include "zipw.h"
#include "platform.h"

#include <sys/time.h>
#include <sys/stat.h>
#include <unistd.h>
#include <stdio.h>

namespace {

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
    std::vector<SendItem> items;
    UploadStatus* st;
};

void set(UploadStatus* st, const char* stage, const std::string& cur)
{
    pthread_mutex_lock(&st->lock);
    st->stage = stage;
    st->current = cur;
    pthread_mutex_unlock(&st->lock);
}

// Smoothed bytes/second from the running total.
struct Meter {
    int64_t t0 = 0, last_ms = 0;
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

bool transient_failure(const std::string& e) { return cloud_error_is_transient(e); }

// Moves the overall bar past an item that was skipped, so it does not stay behind for the rest of the batch.
void skip_item(UploadStatus* st, uint64_t finished_bytes)
{
    pthread_mutex_lock(&st->lock);
    st->done = finished_bytes;
    pthread_mutex_unlock(&st->lock);
}

void* run(void* arg)
{
    Job* j = (Job*)arg;
    UploadStatus* st = j->st;
    Provider* p = j->p;
    Meter meter;
    uint64_t finished_bytes = 0;   // bytes of items already completed

    UploadControl uc;
    uc.cancel = [st]() { return st->cancel; };
    uc.status = [st](const std::string& s) {
        pthread_mutex_lock(&st->lock);
        st->note = s;
        pthread_mutex_unlock(&st->lock);
    };

    set(st, "connecting", p->title());
    std::string err;
    bool prepared = false;
    for (int attempt = 0; attempt < 3 && !st->cancel; attempt++) {
        if (attempt > 0) {
            logf("could not connect (%s), trying again", err.c_str());
            for (int w = 0; w < 12 && !st->cancel; w++) usleep(250000);
        }
        err.clear();
        prepared = p->prepare(uc, err);
        if (prepared || !transient_failure(err)) break;
    }
    if (!prepared && !st->cancel) {
        pthread_mutex_lock(&st->lock);
        st->errors.push_back(err.empty() ? "could not connect" : err);
        st->note.clear();
        pthread_mutex_unlock(&st->lock);
    }

    BatchGuard guard;
    bool gave_up = false;
    int not_tried = 0;
    auto failed = [&](const std::string& line, const std::string& why) {
        logf("not sent: %s", line.c_str());
        pthread_mutex_lock(&st->lock);
        st->errors.push_back(line);
        pthread_mutex_unlock(&st->lock);
        if (guard.give_up(why)) gave_up = true;
    };
    for (size_t i = 0; prepared && i < j->items.size() && !st->cancel; i++) {
        if (gave_up) { not_tried = (int)(j->items.size() - i); break; }
        SendItem& it = j->items[i];
        pthread_mutex_lock(&st->lock);
        st->index = (int)i + 1;
        st->file_done = 0;
        st->file_size = it.size;
        st->note.clear();
        pthread_mutex_unlock(&st->lock);

        std::string local = it.path, remote = it.name;
        std::string tmp_zip;
        if (it.dir) {
            set(st, "zipping", it.name);
            std::string dir = platform_data_dir() + "/tmp";
            local_mkdirs(dir);
            // make room: a zip as big as the folder lands next to our data
            uint64_t freeb = 0;
            if (platform_free_space(dir, freeb)) {   // when the console cannot say, the write itself fails if it must
                if (freeb < it.size + (64u << 20)) {
                    pthread_mutex_lock(&st->lock);
                    st->errors.push_back(strf("%s: not enough free space for the temporary zip (%s needed, %s free)", it.name.c_str(),
                                              human_size(it.size).c_str(), human_size(freeb).c_str()));
                    pthread_mutex_unlock(&st->lock);
                    finished_bytes += it.size;
                    skip_item(st, finished_bytes);
                    continue;
                }
            }
            tmp_zip = dir + "/" + safe_local_name(it.name + ".zip");   // shortened if the name is too long for the console
            std::string zerr;
            bool zok = zip_folder(it.path, tmp_zip, it.save_root.empty() ? it.name : it.save_root, [&](uint64_t d, uint64_t) {
                pthread_mutex_lock(&st->lock);
                st->file_done = d;
                pthread_mutex_unlock(&st->lock);
            }, [st]() { return st->cancel; }, zerr, !it.save_root.empty());
            if (!zok) {
                if (!st->cancel) {
                    pthread_mutex_lock(&st->lock);
                    st->errors.push_back(it.name + ": " + zerr);
                    pthread_mutex_unlock(&st->lock);
                }
                finished_bytes += it.size;
                skip_item(st, finished_bytes);
                continue;
            }
            local = tmp_zip;
            remote = it.name + ".zip";
            struct stat zs;
            uint64_t zsize = stat(tmp_zip.c_str(), &zs) == 0 ? (uint64_t)zs.st_size : it.size;
            pthread_mutex_lock(&st->lock);
            st->file_size = zsize;
            st->file_done = 0;
            // the zip is not exactly the size of the folder: keep the overall bar honest
            st->all = st->all - it.size + zsize;
            pthread_mutex_unlock(&st->lock);
            it.size = zsize;
        }

        // into its sub-folder, and not at all if the very same file is already there
        if (p->keeps_folders()) {
            std::string ferr;
            if (!p->enter_folder(it.folder, uc, ferr)) {
                if (!tmp_zip.empty()) unlink(tmp_zip.c_str());
                if (!st->cancel) failed(remote + ": " + (ferr.empty() ? "could not make its folder" : ferr), ferr);
                finished_bytes += it.size;
                skip_item(st, finished_bytes);
                continue;
            }
            set(st, "comparing", it.folder.empty() ? remote : it.folder + "/" + remote);
            if (p->already_there(local, remote, uc) && !st->cancel) {
                if (!tmp_zip.empty()) unlink(tmp_zip.c_str());
                pthread_mutex_lock(&st->lock);
                st->skipped++;
                pthread_mutex_unlock(&st->lock);
                guard.worked();
                finished_bytes += it.size;
                skip_item(st, finished_bytes);
                continue;
            }
            if (st->cancel) { if (!tmp_zip.empty()) unlink(tmp_zip.c_str()); break; }
        }

        set(st, "uploading", it.folder.empty() ? remote : it.folder + "/" + remote);
        uc.progress = [&](uint64_t d, uint64_t t) {
            pthread_mutex_lock(&st->lock);
            st->file_done = d;
            st->file_size = t;
            st->done = finished_bytes + d;
            meter.sample(st, st->done);
            pthread_mutex_unlock(&st->lock);
        };
        bool ok = false;
        std::string e2;
        for (int attempt = 0; attempt < 3 && !st->cancel; attempt++) {
            e2.clear();
            ok = p->upload(local, remote, uc, e2);
            if (ok || st->cancel || !transient_failure(e2)) break;
            logf("upload of %s failed (%s), trying again", remote.c_str(), e2.c_str());
            for (int w = 0; w < 12 && !st->cancel; w++) usleep(250000);
        }
        if (!tmp_zip.empty()) unlink(tmp_zip.c_str());
        if (ok) {
            guard.worked();
            pthread_mutex_lock(&st->lock);
            st->ok_count++;
            pthread_mutex_unlock(&st->lock);
        } else if (!st->cancel) {
            failed(remote + ": " + (e2.empty() ? "failed" : e2), e2);
        }
        finished_bytes += it.size;
        pthread_mutex_lock(&st->lock);
        st->done = finished_bytes;
        pthread_mutex_unlock(&st->lock);
    }

    pthread_mutex_lock(&st->lock);
    st->note.clear();
    st->total = (int)j->items.size();
    st->ok = !st->cancel && st->ok_count + st->skipped == st->total;
    st->summary = batch_summary(*st, "sent", "to", p->title(), not_tried);
    st->finished = true;
    pthread_mutex_unlock(&st->lock);
    delete j;
    return nullptr;
}

} // namespace

bool BatchGuard::give_up(const std::string& why)
{
    if (cloud_error_needs_the_user(why)) return true;
    in_a_row = cloud_error_hits_everything(why) ? in_a_row + 1 : 0;
    return in_a_row >= 3;
}

std::string batch_summary(const UploadStatus& st, const char* verb, const char* preposition, const std::string& service, int not_tried)
{
    const int total = st.total;
    std::string out;
    if (st.cancel) out = strf("Stopped. %d of %d %s %s %s.", st.ok_count, total, verb, preposition, service.c_str());
    else if (st.ok && st.skipped == total && total > 0)
        out = strf("Nothing to do: %s already there.", total == 1 ? "it is" : strf("all %d are", total).c_str());
    else if (st.ok) out = strf("%d file%s %s %s %s.", st.ok_count, st.ok_count == 1 ? "" : "s", verb, preposition, service.c_str());
    else out = strf("%d of %d %s %s %s.", st.ok_count, total, verb, preposition, service.c_str());
    if (st.skipped > 0 && !(st.ok && st.skipped == total))
        out += strf(" %d %s already there.", st.skipped, st.skipped == 1 ? "was" : "were");
    if (not_tried > 0 && !st.cancel) out += strf(" %d not tried: it kept failing.", not_tried);
    return out;
}

void upload_start(Provider* p, const std::vector<SendItem>& items, UploadStatus* st)
{
    Job* j = new Job{p, items, st};
    st->all = 0;
    for (auto& it : items) st->all += it.size;
    st->total = (int)items.size();
    st->started_ms = now_ms();
    pthread_attr_t at;
    pthread_attr_init(&at);
    pthread_attr_setstacksize(&at, 4 * 1024 * 1024);   // the console's default stack is small
    g_running = pthread_create(&g_thread, &at, run, j) == 0;
    pthread_attr_destroy(&at);
    if (!g_running) { st->finished = true; st->summary = "Could not start the upload thread."; delete j; }
}

void upload_clean_temp()
{
    std::string dir = platform_data_dir() + "/tmp";
    std::vector<LocalEntry> ents;
    if (!local_list(dir, ents)) return;
    for (auto& e : ents) {
        // only our own leftovers: a zip that a crash or a power cut left behind can be several GB
        if (e.dir || e.name.size() < 5 || e.name.compare(e.name.size() - 4, 4, ".zip") != 0) continue;
        if (unlink(path_join(dir, e.name).c_str()) == 0) logf("removed a leftover temporary zip: %s", e.name.c_str());
    }
}

void upload_wait()
{
    if (g_running) { pthread_join(g_thread, nullptr); g_running = false; }
}
