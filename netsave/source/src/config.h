// PS4 NetSave - saved servers (stored in /data/netsave/servers.ini, passwords in plain text)
#pragma once

#include "remote.h"

struct AppConfig {
    std::vector<ServerConfig> servers;
    int active = -1;   // index into servers
};

bool config_load(AppConfig& cfg);
bool config_save(const AppConfig& cfg);
