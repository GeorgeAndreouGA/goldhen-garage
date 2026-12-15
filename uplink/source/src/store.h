// Uplink - small persistent key/value store (accounts, tokens, settings) kept as one flat JSON file.
#pragma once
#include "common.h"

// Loads (or creates) the store file. Safe to call again with another path (tests).
void store_open(const std::string& path);
std::string store_get(const std::string& key, const std::string& fallback = "");
void store_set(const std::string& key, const std::string& value);
void store_remove_prefix(const std::string& prefix);   // store_remove_prefix("gdrive.") signs a provider out
bool store_save();

// Developer-app IDs (OAuth client ids, MEGA app key). Looked up in this order:
//   1. <data dir>/clients.json  (flat JSON, keys like "google.client_id")
//   2. IDs compiled in from src/clients.local.h (kept out of git)
std::string client_id(const std::string& key);
void clients_open(const std::string& json_path);
// Saves one ID into <data dir>/clients.json (typed in on the console) and uses it straight away.
bool client_set(const std::string& key, const std::string& value);
