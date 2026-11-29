// Lumen 1.20: getting and removing models from inside the app (addons.c).
// A model to get is an add-on of Lumen (an additional-content PKG, IV0000-LUMN00001_00-<label>) on Hugging Face.
// "Get" hands its address to the PS4's own download queue (libSceBgft), so it keeps downloading while a game runs
// and installs by itself; the app mounts installed add-ons (libSceAppContent) and lists their models. If the system
// will not take the download, Lumen fetches the model's files itself into /data/lumen/models/<id>/ (only while it is
// open; it carries on where it stopped next time). Remove uninstalls the add-on (libSceAppInstUtil) or deletes the
// folder. The system libraries are loaded when needed, so a console without them still starts the app.
#pragma once
#include <stdint.h>
#include "ui.h"

#define STORE_MAX 16
enum { ST_GET, ST_QUEUED, ST_DOWNLOADING, ST_INSTALLED, ST_FAILED };
typedef struct {
    char id[48], name[48], family[12], blurb[128];
    int params_m, gpu_mib;
    double gb;                  // size on the disk
    char label[17];             // the add-on's entitlement label
    uint64_t pkg_bytes;
    char files[384];            // "name:bytes,name:bytes" (the direct download)
    // state (store_poll)
    int state;
    float progress;             // 0..1 while downloading
    int direct;                 // downloading by the app itself (not the system queue)
    int task;                   // the system queue's task (-1 = none)
    char note[96];              // error or "pauses while a game runs"
} StoreItem;

extern StoreItem store[STORE_MAX];
extern int store_n;
extern int addons_user;   // the user who gets the add-ons (main.c's user)

int addons_mount(char roots[][32], int max);   // mounts the installed model add-ons; their folders hold models/<id>
void store_load(void);                          // the catalog: built in, then /data/lumen/catalog.json, refreshed online
void store_poll(const ModelCard* installed, int n);   // states and progress
int store_get(int i);                           // starts getting store[i]; 0 = started
void store_cancel(int i);
// Removes an installed model (an add-on or a folder in /data); 0 = done, 1 = it is inside the app's package,
// < 0 = error.
int model_remove(const ModelCard* c);
const char* model_label(const char* id, char out[17]);
