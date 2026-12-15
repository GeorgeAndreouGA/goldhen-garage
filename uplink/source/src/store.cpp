#include "store.h"

#include <map>
#include <pthread.h>
#include <stdio.h>
#include <unistd.h>
#include "../third_party/cJSON.h"

#if defined(__has_include)
#if __has_include("clients.local.h")
#include "clients.local.h"
#define HAVE_LOCAL_CLIENTS 1
#endif
#endif
#ifndef HAVE_LOCAL_CLIENTS
static const char* kBuiltinClients = "{}";
#endif

namespace {
pthread_mutex_t g_lock = PTHREAD_MUTEX_INITIALIZER;
std::map<std::string, std::string> g_kv;
std::map<std::string, std::string> g_clients;
std::string g_clients_path;
std::string g_path;

void parse_flat(const std::string& text, std::map<std::string, std::string>& out)
{
    cJSON* o = cJSON_Parse(text.c_str());
    if (!o) return;
    for (cJSON* c = o->child; c; c = c->next)
        if (cJSON_IsString(c) && c->string) out[c->string] = c->valuestring;
    cJSON_Delete(o);
}
}

void store_open(const std::string& path)
{
    pthread_mutex_lock(&g_lock);
    g_path = path;
    g_kv.clear();
    std::string text;
    if (read_text_file(path, text)) parse_flat(text, g_kv);
    pthread_mutex_unlock(&g_lock);
}

std::string store_get(const std::string& key, const std::string& fallback)
{
    pthread_mutex_lock(&g_lock);
    auto it = g_kv.find(key);
    std::string v = it == g_kv.end() ? fallback : it->second;
    pthread_mutex_unlock(&g_lock);
    return v;
}

void store_set(const std::string& key, const std::string& value)
{
    pthread_mutex_lock(&g_lock);
    g_kv[key] = value;
    pthread_mutex_unlock(&g_lock);
    store_save();
}

void store_remove_prefix(const std::string& prefix)
{
    pthread_mutex_lock(&g_lock);
    for (auto it = g_kv.begin(); it != g_kv.end();) {
        if (it->first.compare(0, prefix.size(), prefix) == 0) it = g_kv.erase(it); else ++it;
    }
    pthread_mutex_unlock(&g_lock);
    store_save();
}

bool store_save()
{
    pthread_mutex_lock(&g_lock);
    cJSON* o = cJSON_CreateObject();
    for (auto& kv : g_kv) cJSON_AddStringToObject(o, kv.first.c_str(), kv.second.c_str());
    char* s = cJSON_PrintUnformatted(o);
    std::string text = s ? s : "{}";
    if (s) cJSON_free(s);
    cJSON_Delete(o);
    std::string path = g_path;
    pthread_mutex_unlock(&g_lock);
    if (path.empty()) return false;
    return write_text_file(path, text);   // writes a temp file and renames it, so a power cut cannot leave half a file
}

void clients_open(const std::string& json_path)
{
    pthread_mutex_lock(&g_lock);
    g_clients.clear();
    g_clients_path = json_path;
    parse_flat(kBuiltinClients, g_clients);
    std::string text;
    if (read_text_file(json_path, text)) parse_flat(text, g_clients);   // the user's file wins
    pthread_mutex_unlock(&g_lock);
}

std::string client_id(const std::string& key)
{
    pthread_mutex_lock(&g_lock);
    auto it = g_clients.find(key);
    std::string v = it == g_clients.end() ? "" : it->second;
    pthread_mutex_unlock(&g_lock);
    return v;
}

bool client_set(const std::string& key, const std::string& value)
{
    pthread_mutex_lock(&g_lock);
    std::string path = g_clients_path;
    g_clients[key] = value;
    pthread_mutex_unlock(&g_lock);
    if (path.empty()) return false;
    // Only what the user typed goes in the file; IDs compiled into the build stay out of it.
    std::map<std::string, std::string> mine;
    std::string text;
    if (read_text_file(path, text)) parse_flat(text, mine);
    mine[key] = value;
    cJSON* o = cJSON_CreateObject();
    for (auto& kv : mine) cJSON_AddStringToObject(o, kv.first.c_str(), kv.second.c_str());
    char* out = cJSON_Print(o);
    std::string json = out ? out : "{}";
    if (out) cJSON_free(out);
    cJSON_Delete(o);
    return write_text_file(path, json + "\n");
}
