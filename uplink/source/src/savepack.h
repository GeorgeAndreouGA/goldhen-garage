// Uplink - save backups laid out the way Apollo Save Tool reads them from a USB stick:
//   PS4/SAVEDATA/<folder>/<TITLEID>/<NAME>       the encrypted image (the console's own name for it is sdimg_<NAME>)
//   PS4/SAVEDATA/<folder>/<TITLEID>/<NAME>.bin   its sealed key
// Apollo looks for <NAME>.bin next to <NAME>, so an image that keeps its sdimg_ prefix has no key as far as it is
// concerned ("Encrypted save requires firmware ???").
#pragma once
#include "common.h"
#include <functional>

// The <folder> under PS4/SAVEDATA for a console user ("1eb71bbd" -> "000000001eb71bbd"). Apollo takes any name.
std::string save_account_folder(const std::string& user_hex);

struct SaveUnpack {
    bool is_save = false;    // the zip is a save backup (false: any other zip, nothing was done)
    int saves = 0;           // saves that are now on the stick, ready for Apollo
    std::string folder;      // where, from the stick's root: "PS4/SAVEDATA/000000001eb71bbd/CUSA05571"
};

// True when zip_path is a save backup of Uplink's, old layout ("CUSA05571 ... save <date>/sdimg_X") or new.
bool save_zip_probe(const std::string& zip_path);

// Unpacks a save backup under usb_root. Never replaces a file: saves that are already there byte for byte are left alone,
// and a different save of the same name anywhere for that game stops the whole zip (two copies would look alike in Apollo).
// False with err when it is a save backup that could not be unpacked; out.is_save = false (and true) for any other zip.
bool save_unpack(const std::string& zip_path, const std::string& usb_root, const std::string& account_folder, SaveUnpack& out,
                 const std::function<bool()>& cancel, std::string& err);
