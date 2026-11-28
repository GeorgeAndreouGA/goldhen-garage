// PS4 NetSave - local network scan for file servers
#pragma once

#include <pthread.h>
#include "common.h"
#include "remote.h"

struct FoundHost {
    uint32_t ip = 0;
    std::string ip_str;
    std::string name;          // NetBIOS name if the host answered, else ""
    bool svc[4] = {false, false, false, false};   // indexed by Proto
    int port[4] = {0, 0, 0, 0};                   // port that answered, per Proto
};

struct ScanState {
    pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
    int probed = 0, total = 0;
    std::string range;         // "192.168.1.1 - 192.168.1.254"
    std::vector<FoundHost> hosts;
    std::string error;
    volatile bool cancel = false;
    volatile bool finished = false;
};

// Blocking. Run from a worker thread.
void run_scan(ScanState& st);
