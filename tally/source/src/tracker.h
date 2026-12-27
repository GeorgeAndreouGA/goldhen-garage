// Tally - installing and removing the tracker plugin (tally_tracker.prx) for GoldHEN.
#pragma once

#include "common.h"

struct TrackerStatus {
    bool prx_present = false;    // /data/GoldHEN/plugins/tally_tracker.prx exists
    bool ini_enabled = false;    // plugins.ini lists it
    bool goldhen_dir = false;    // /data/GoldHEN exists at all
    bool outdated = false;       // installed, but not the plugin this package carries
    bool installed() const { return prx_present && ini_enabled; }
};

// `bundled`: the plugin in this package; an installed one that differs from it is marked outdated.
TrackerStatus tracker_status(const std::string& bundled = std::string());
// Copies the plugin (the bytes bundled in the package) to GoldHEN's plugin folder and lists it under [default] in plugins.ini.
bool tracker_install(const std::string& prx_bytes, std::string& message);
// Takes the line out of plugins.ini and deletes the plugin file. Recorded history is kept.
bool tracker_remove(std::string& message);

// Text helpers, exposed for the tests.
std::string ini_with_plugin(const std::string& ini, const std::string& line, bool& changed);
std::string ini_without_plugin(const std::string& ini, const std::string& needle, bool& changed);
bool ini_has_plugin(const std::string& ini, const std::string& needle);
