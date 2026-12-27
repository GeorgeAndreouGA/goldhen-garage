#include "jobs.h"
#include "platform.h"

#include <deque>
#include <pthread.h>

namespace {

struct Lock {
    pthread_mutex_t m;
    Lock() { pthread_mutex_init(&m, nullptr); }
};
struct Guard {
    pthread_mutex_t* m;
    explicit Guard(Lock& l) : m(&l.m) { pthread_mutex_lock(m); }
    ~Guard() { pthread_mutex_unlock(m); }
};

Lock g_lock;
std::deque<JobItem> g_queue;
std::deque<JobResult> g_results;
bool g_running = false;       // an item is being worked on
JobItem g_current;
bool g_cancel = false;
bool g_started = false;
bool g_stop = false;
bool g_ended = false;
uint64_t g_file_done = 0, g_file_total = 0;
int g_batch_done = 0, g_batch_total = 0;
uint64_t g_bytes_done = 0, g_bytes_total = 0;
double g_batch_t0 = 0;
bool g_batch_proving = false;

void* worker_main(void*)
{
    for (;;) {
        JobItem it;
        {
            Guard g(g_lock);
            if (g_stop) { g_ended = true; return nullptr; }
            if (!g_queue.empty()) {
                it = g_queue.front();
                g_queue.pop_front();
                g_current = it;
                g_running = true;
                g_cancel = false;
                g_file_done = 0;
                g_file_total = it.bytes;
            }
        }
        if (!g_running) { sleep_ms(30); continue; }

        JobResult r;
        r.item = it;
        ProofCtl ctl;
        ctl.progress = [](uint64_t done, uint64_t total) { Guard g(g_lock); g_file_done = done; g_file_total = total; };
        ctl.cancel = [] { Guard g(g_lock); return g_cancel; };
        proof_file(it.path, it.depth, ctl, r.proof, it.want_icon);
        r.ok = !r.proof.cancelled;
        {
            Guard g(g_lock);
            g_running = false;
            if (r.ok) g_results.push_back(r);
            g_batch_done++;
            g_bytes_done += it.bytes;
        }
    }
    return nullptr;
}

} // namespace

void jobs_start()
{
    if (g_started) return;
    g_started = true;
    if (!thread_start(worker_main, nullptr, 512 * 1024, "loupe-work")) { g_ended = true; logf("the worker thread did not start"); }
}

void jobs_add(const JobItem& item, bool front)
{
    Guard g(g_lock);
    // a batch begins when work arrives and nothing is going on
    if (!g_running && g_queue.empty()) {
        g_batch_done = 0; g_batch_total = 0; g_bytes_done = 0; g_bytes_total = 0;
        g_batch_t0 = now_s();
        g_batch_proving = false;
    }
    // the same file twice is the same work; asked for now, it still moves to the head of the queue
    for (size_t i = 0; i < g_queue.size(); i++) {
        const JobItem& q = g_queue[i];
        if (q.kind == item.kind && q.path == item.path && q.key == item.key && q.depth >= item.depth) {
            if (front) { JobItem m = q; g_queue.erase(g_queue.begin() + (long)i); g_queue.push_front(m); }
            return;
        }
    }
    // (not when the running one has been told to stop: that one will not deliver)
    if (g_running && !g_cancel && g_current.kind == item.kind && g_current.path == item.path && g_current.key == item.key && g_current.depth >= item.depth) return;
    if (front) g_queue.push_front(item); else g_queue.push_back(item);
    g_batch_total++;
    g_bytes_total += item.bytes;
    if (item.depth == D_PROOF) g_batch_proving = true;
}

void jobs_cancel()
{
    Guard g(g_lock);
    g_queue.clear();
    g_cancel = true;
    g_batch_total = g_batch_done + (g_running ? 1 : 0);
    g_bytes_total = g_bytes_done + (g_running ? g_current.bytes : 0);
}

void jobs_shutdown()
{
    if (!g_started) return;
    {
        Guard g(g_lock);
        g_stop = true;
        g_cancel = true;
        g_queue.clear();
    }
    for (int i = 0; i < 600; i++) {   // a proof notices within one read; a drive that hangs is not waited on for ever
        {
            Guard g(g_lock);
            if (g_ended) return;
        }
        sleep_ms(5);
    }
}

JobsView jobs_view()
{
    Guard g(g_lock);
    JobsView v;
    v.busy = g_running || !g_queue.empty();
    v.queued = (int)g_queue.size();
    v.done = g_batch_done;
    v.total = g_batch_total;
    v.bytes_total = g_bytes_total;
    v.file_done = g_file_done;
    v.file_total = g_file_total;
    v.bytes_done = g_bytes_done + (g_running ? g_file_done : 0);
    if (v.bytes_done > v.bytes_total) v.bytes_done = v.bytes_total;
    v.current = g_current;
    v.proving = g_batch_proving;
    if (v.busy) {
        v.elapsed = now_s() - g_batch_t0;
        if (v.elapsed > 2.0 && v.bytes_done > 0) {
            v.rate = (double)v.bytes_done / v.elapsed;
            v.eta = (double)(v.bytes_total - v.bytes_done) / v.rate;
        }
    }
    int n = 0;
    for (auto& q : g_queue) { if (n++ >= 8) break; v.upcoming.push_back(q); }
    return v;
}

bool jobs_take(JobResult& out)
{
    Guard g(g_lock);
    if (g_results.empty()) return false;
    out = g_results.front();
    g_results.pop_front();
    return true;
}

bool jobs_idle()
{
    Guard g(g_lock);
    return !g_running && g_queue.empty() && g_results.empty();
}
