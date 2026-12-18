// Loupe - the worker: one background thread that proofs files and asks Sony about updates while the screen keeps drawing.
// The screens never touch a file or a socket. They queue work here and collect results; only the UI thread changes the library.
#pragma once

#include "common.h"
#include "pkgcheck.h"
#include "updates.h"

enum JobKind { JOB_PART = 0, JOB_LOOSE, JOB_EDITION };

struct JobItem {
    JobKind kind = JOB_PART;
    std::string key;        // title id (JOB_PART, JOB_EDITION) or the file's path (JOB_LOOSE)
    std::string path;       // file to check
    std::string label;      // what the darkroom says: "Game name - Update"
    Depth depth = D_LOOK;
    bool want_icon = false;
    uint64_t bytes = 0;     // how much reading this is expected to take (the file's size for a proof)
};

struct JobResult {
    JobItem item;
    FileProof proof;        // JOB_PART / JOB_LOOSE
    Edition ed;             // JOB_EDITION
    bool ok = true;
};

struct JobsView {
    bool busy = false;
    int queued = 0;               // items waiting (not counting the one running)
    int done = 0, total = 0;      // items finished / all items of this batch
    uint64_t bytes_done = 0, bytes_total = 0;   // batch progress in bytes (proofs only)
    uint64_t file_done = 0, file_total = 0;     // the file being read now
    JobItem current;
    double elapsed = 0;           // seconds since the batch began
    double rate = 0;              // bytes a second, over the batch so far
    double eta = -1;              // seconds left, -1 while unknown
    bool proving = false;         // the batch holds at least one full proof
    std::string note;             // "Sony's server could not be reached" and the like
    std::vector<JobItem> upcoming;   // the next few items
};

void jobs_start();
// front = jump the queue (what the person just asked for goes before the background work).
void jobs_add(const JobItem& item, bool front = false);
// Drops everything queued and stops the running proof as soon as it can.
void jobs_cancel();
JobsView jobs_view();
bool jobs_take(JobResult& out);
bool jobs_idle();
