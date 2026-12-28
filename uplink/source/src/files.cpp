// Uplink - Files: looking after the MEGA Cloud Drive from the console, the way MEGA's own apps do it: new folders,
// renaming, moving, copying, the Rubbish Bin, and sending into or getting out of any folder.
#include <stdio.h>
#include <time.h>
#include <algorithm>
#include <set>

#include "screens.h"
#include "platform.h"
#include "store.h"
#include "upload.h"   // BatchGuard

namespace {

typedef std::function<bool(Mega&, const std::string&, std::string&)> Op;

// ---------------------------------------------------------------- small helpers

std::string plural(size_t n, const char* one, const char* many) { return strf("%zu %s", n, n == 1 ? one : many); }
std::string things(size_t n) { return plural(n, "item", "items"); }

std::string date_text(int64_t ts)
{
    static const char* months[12] = {"Jan", "Feb", "Mar", "Apr", "May", "Jun", "Jul", "Aug", "Sep", "Oct", "Nov", "Dec"};
    time_t t = (time_t)ts;
    struct tm tmv;
    if (ts <= 0 || !gmtime_r(&t, &tmv) || tmv.tm_mon < 0 || tmv.tm_mon > 11) return "";
    return strf("%d %s %d", tmv.tm_mday, months[tmv.tm_mon], tmv.tm_year + 1900);
}

std::string upper(std::string s)
{
    for (auto& c : s) if (c >= 'a' && c <= 'z') c = (char)(c - 32);
    return s;
}

std::string lower(std::string s)
{
    for (auto& c : s) if (c >= 'A' && c <= 'Z') c = (char)(c + 32);
    return s;
}

int file_icon(const std::string& name)
{
    size_t dot = name.rfind('.');
    std::string e = dot == std::string::npos ? "" : lower(name.substr(dot + 1));
    if (e == "jpg" || e == "jpeg" || e == "png" || e == "gif" || e == "bmp" || e == "webp" || e == "heic") return IC_CAMERA;
    if (e == "mp4" || e == "mkv" || e == "mov" || e == "avi" || e == "webm" || e == "m4v") return IC_FILM;
    return IC_FILE;
}

std::string name_of(Mega& d, const std::string& h)
{
    if (h == d.root_handle()) return "Cloud Drive";
    if (h == d.bin_handle()) return "Rubbish Bin";
    MegaNodeInfo n;
    return d.node_info(h, n) ? n.name : "(unreadable)";
}

// "Cloud Drive / Photos / 2026"
std::string path_of(Mega& d, std::string h)
{
    std::string out = name_of(d, h);
    for (int i = 0; i < 200 && h != d.root_handle() && h != d.bin_handle(); i++) {
        h = d.parent_of(h);
        if (h.empty()) break;
        out = name_of(d, h) + " / " + out;
    }
    return out;
}

// ---------------------------------------------------------------- talking to MEGA

struct Account { uint64_t used = 0, total = 0; };

void hook(Mega& d, UploadControl& uc)
{
    d.cancel = uc.cancel;
    d.on_status = uc.status;
    d.pow_threads = cloud_pow_threads();
}

// Reads the drive again (after a change, or on request). Never cancelled: the screens need a complete picture.
bool reread(Mega& d, UploadControl& uc, Account& acc, std::string& err)
{
    d.on_status = uc.status;
    d.cancel = nullptr;
    if (!d.load_tree(err)) return false;
    std::string ignored;
    d.quota(acc.used, acc.total, ignored);
    return true;
}

struct Outcome {
    int done = 0;
    bool cancelled = false;
    std::vector<std::string> problems;
};

// One operation per item, with the flying-plane screen, then the drive is read again. `doing` is "Moving" and so on.
Outcome apply(Mega& d, Account& acc, const std::string& doing, const std::vector<std::string>& handles, const Op& op)
{
    Outcome o;
    std::vector<std::string> names;
    for (auto& h : handles) names.push_back(name_of(d, h));
    std::string err;
    bool read_ok = true;
    bool finished = run_task("files", doing + " " + (handles.size() == 1 ? names[0] : things(handles.size())) + "...", [&](UploadControl& uc) {
        BatchGuard guard;
        for (size_t i = 0; i < handles.size(); i++) {
            if (uc.cancelled()) break;
            if (handles.size() > 1) uc.say(strf("%zu of %zu: ", i + 1, handles.size()) + names[i]);
            hook(d, uc);
            std::string e;
            if (op(d, handles[i], e)) { o.done++; guard.worked(); continue; }
            if (uc.cancelled()) break;
            logf("files: %s failed for %s (%s)", doing.c_str(), names[i].c_str(), e.c_str());
            o.problems.push_back(names[i] + ": " + (e.empty() ? "it did not work" : e));
            if (guard.give_up(e) && i + 1 < handles.size()) {
                o.problems.push_back(strf("%zu not tried: it kept failing", handles.size() - i - 1));
                break;
            }
        }
        read_ok = reread(d, uc, acc, err);
    });
    o.cancelled = !finished;
    if (!read_ok) o.problems.push_back("could not read your files again (" + err + "); use Look again in the OPTIONS menu");
    return o;
}

void report(const Outcome& o)
{
    if (o.problems.empty()) return;
    std::string text = o.done ? "Only part of that worked" : "That did not work";
    for (size_t i = 0; i < o.problems.size() && i < 12; i++) text += "\n! " + o.problems[i];
    if (o.problems.size() > 12) text += strf("\n! and %zu more, in the log", o.problems.size() - 12);
    message("files", text, false, C_OCHRE);
}

bool new_folder(Mega& d, Account& acc, const std::string& parent, std::string& made)
{
    std::string name, why;
    for (;;) {
        if (!ui_text_input("Name of the new folder", name, false, false, true)) return false;
        if (Mega::valid_name(name, why)) break;
        message("New folder", why, false, C_OCHRE);
    }
    if (!d.find_child(parent, name, true).empty()) {
        message("New folder", "There is already a folder called " + name + " here.", false, C_OCHRE);
        return false;
    }
    std::string handle, err, read_err;
    bool ok = false;
    run_task("files", "Making the folder " + name + "...", [&](UploadControl& uc) {
        hook(d, uc);
        ok = d.make_folder(parent, name, handle, err);
        reread(d, uc, acc, read_err);
    });
    if (!ok && err != "cancelled") message("New folder", "That did not work\n" + err, false, C_OCHRE);
    made = handle;
    return ok;
}

// ---------------------------------------------------------------- choosing where something goes

// Walks the folders of the Cloud Drive. What is being moved is left out, so it cannot be put inside itself.
bool pick_folder(Mega& d, Account& acc, const std::string& verb, const std::set<std::string>& moving, const std::string& start,
                 std::string& out)
{
    std::string at = d.is_inside(start, d.root_handle()) ? start : d.root_handle();
    int pos = 0, scroll = 0;
    std::vector<MegaNodeInfo> dirs;
    std::string listed;   // the folder `dirs` holds: a big drive is not gone through again on every frame
    auto folders_in = [&](const std::string& h) {
        std::vector<MegaNodeInfo> all, out_dirs;
        std::string err;
        d.list_children(h, all, err);
        for (auto& n : all) if (n.dir && !moving.count(n.handle)) out_dirs.push_back(n);
        return out_dirs;
    };
    for (;;) {
        if (listed != at) { dirs = folders_in(at); listed = at; }
        std::vector<Item> items;
        for (auto& n : dirs) {
            Item it;
            it.text = n.name + "/";
            it.mono_text = true;
            it.icon = IC_FOLDER;
            it.right = n.items ? things(n.items) : "empty";
            items.push_back(it);
        }
        pos = std::max(0, std::min(pos, (int)items.size() - 1));
        ui_begin_frame();
        draw_chrome(verb + " to", "x:open|t:" + verb + " here|s:new folder|o:back");
        ui_text(MX, BODY_Y + 2, clip_left(path_of(d, at), 26, F_MONO, CONTENT_W - 420), 26, C_INK2, F_MONO, CONTENT_W - 420);
        ui_stamp_text(RX - 180, BODY_Y + 22, upper(verb + " " + things(moving.size())), 34, F_LABEL, C_RED, -4);
        if (items.empty()) ui_text(MX, BODY_Y + 110, "No folders in here. Press triangle to " + verb + " into it.", 34, C_INK2, F_SERIF_IT, CONTENT_W);
        draw_list(items, pos, scroll, MX, BODY_Y + 56, CONTENT_W, FOOT_Y - BODY_Y - 56 - 20, 76);
        ui_end_frame();
        uint32_t b = ui_buttons();
        int n = (int)items.size();
        if (b & BTN_UP && n) pos = (pos + n - 1) % n;
        if (b & BTN_DOWN && n) pos = (pos + 1) % n;
        if (b & BTN_L1) pos = std::max(0, pos - 8);
        if (b & BTN_R1) pos = std::max(0, std::min(n - 1, pos + 8));
        if (b & BTN_CROSS && n) { at = dirs[pos].handle; pos = scroll = 0; continue; }
        if (b & BTN_SQUARE) {
            std::string made;
            if (new_folder(d, acc, at, made)) { at = made; pos = scroll = 0; }
            listed.clear();
            continue;
        }
        if (b & BTN_TRIANGLE) { out = at; return true; }
        if (b & BTN_CIRCLE) {
            if (at == d.root_handle()) return false;
            std::string old = at;
            at = d.parent_of(at);
            std::vector<MegaNodeInfo> up = folders_in(at);
            pos = scroll = 0;
            for (size_t i = 0; i < up.size(); i++) if (up[i].handle == old) pos = (int)i;
        }
    }
}

// ---------------------------------------------------------------- the browser

struct Level { std::string handle; int pos = 0, scroll = 0; };

struct Files {
    Provider* p;
    Mega& d;
    Account acc;
    std::string toast;
    float toast_until = 0;
    int sort = 0;                      // 0 name, 1 newest, 2 largest
    explicit Files(Provider* prov) : p(prov), d(mega_drive()) {}

    void say(const std::string& s) { toast = s; toast_until = ui_time() + 6.0f; }

    std::vector<MegaNodeInfo> list(const std::string& folder)
    {
        std::vector<MegaNodeInfo> v;
        std::string err;
        d.list_children(folder, v, err);   // folders first, then by name
        if (sort) std::stable_sort(v.begin(), v.end(), [&](const MegaNodeInfo& a, const MegaNodeInfo& b) {
            if (a.dir != b.dir) return a.dir;
            return sort == 1 ? a.mtime > b.mtime : a.size > b.size;
        });
        return v;
    }

    bool look_again()
    {
        std::string err;
        bool ok = false;
        run_task("files", "Looking at your MEGA again...", [&](UploadControl& uc) { ok = reread(d, uc, acc, err); });
        if (!ok) message("files", "Could not read your files\n" + err, false, C_RED);
        return ok;
    }

    void done_toast(const Outcome& o, const std::string& text)
    {
        report(o);
        if (o.done > 0 && o.problems.empty()) say(text);
        else if (o.cancelled) say(strf("Stopped after %d.", o.done));
    }

    // ---- actions on what is ticked (or highlighted)

    void get(const std::vector<MegaNodeInfo>& sel)
    {
        std::vector<CloudEntry> picked;
        for (auto& n : sel) {
            CloudEntry e;
            e.id = n.handle; e.name = n.name; e.dir = n.dir; e.size = n.size;
            picked.push_back(e);
        }
        receive_picked(p, picked);
    }

    void details(const std::vector<MegaNodeInfo>& sel, const std::string& folder)
    {
        MegaTotals sum;
        for (auto& n : sel) {
            MegaTotals t = d.totals(n.handle);
            sum.bytes += t.bytes; sum.files += t.files; sum.folders += t.folders;
        }
        std::string text = sel.size() == 1 ? sel[0].name : things(sel.size());
        text += "\n";
        if (sel.size() == 1 && !sel[0].dir) text += "Size: " + human_size(sum.bytes) + strf(" (%llu bytes)", (unsigned long long)sum.bytes);
        else {
            int inner = sum.folders - (sel.size() == 1 ? 1 : 0);   // a folder does not count itself
            text += "Holds " + plural(sum.files, "file", "files") + " and " + plural(std::max(0, inner), "folder", "folders") + ", "
                    + human_size(sum.bytes) + " in all.";
        }
        if (sel.size() == 1 && !date_text(sel[0].mtime).empty()) text += "\nAdded to MEGA on " + date_text(sel[0].mtime) + ".";
        text += "\nIn " + path_of(d, folder);
        message("details", text, false, C_GREEN);
    }

    std::string rename(const MegaNodeInfo& n, const std::string& folder)
    {
        std::string name = n.name, why;
        if (!ui_text_input(n.dir ? "New name for the folder" : "New name for the file", name, false, false, true)) return n.handle;
        if (name == n.name) return n.handle;
        if (!Mega::valid_name(name, why)) { message("rename", why, false, C_OCHRE); return n.handle; }
        std::string other = d.find_child(folder, name, n.dir);
        if (!other.empty() && other != n.handle && !message("rename", "There is already one called " + name + "\nMEGA can keep both under the same name. Rename anyway?", true, C_OCHRE))
            return n.handle;
        Outcome o = apply(d, acc, "Renaming", {n.handle}, [&](Mega& m, const std::string& h, std::string& e) { return m.rename(h, name, e); });
        done_toast(o, "Renamed to " + name + ".");
        return n.handle;
    }

    // Move or copy. False when the user backed out, so the ticks stay.
    bool relocate(bool copying, const std::vector<MegaNodeInfo>& sel, const std::string& folder)
    {
        std::set<std::string> moving;
        std::vector<std::string> handles;
        for (auto& n : sel) { moving.insert(n.handle); handles.push_back(n.handle); }
        const std::string verb = copying ? "copy" : "move";
        std::string to;
        if (!pick_folder(d, acc, verb, moving, folder, to)) return false;
        if (!copying && to == folder) { message(verb, "Already here\nPick a different folder to move to.", false, C_OCHRE); return false; }
        size_t clashes = 0;
        for (auto& n : sel) {
            std::string other = d.find_child(to, n.name, n.dir);
            if (!other.empty() && other != n.handle) clashes++;
        }
        std::string warn;
        if (clashes) warn += "\n! " + plural(clashes, "name is", "names are") + " already used there. MEGA keeps both.";
        if (copying) {
            uint64_t need = 0;
            for (auto& n : sel) need += d.totals(n.handle).bytes;
            if (acc.total && acc.used + need > acc.total) warn += "\n! The copy needs " + human_size(need) + " and your account has less than that left.";
        }
        std::string where = name_of(d, to);
        if (!warn.empty() && !message(verb, std::string(copying ? "Copy" : "Move") + " to " + where + "?\n" + warn.substr(1), true, C_OCHRE)) return false;
        Outcome o = apply(d, acc, copying ? "Copying" : "Moving", handles, [&](Mega& m, const std::string& h, std::string& e) {
            return copying ? m.copy(h, to, e) : m.move(h, to, e);
        });
        done_toast(o, std::string(copying ? "Copied " : "Moved ") + (sel.size() == 1 ? sel[0].name : things(sel.size())) + " to " + where + ".");
        return true;
    }

    static std::string name_list(const std::vector<MegaNodeInfo>& sel)
    {
        std::string out;
        for (size_t i = 0; i < sel.size() && i < 5; i++) out += "\n- " + sel[i].name + (sel[i].dir ? "/" : "");
        if (sel.size() > 5) out += strf("\n- and %zu more", sel.size() - 5);
        return out;
    }

    bool to_bin(const std::vector<MegaNodeInfo>& sel)
    {
        std::string q = "Move " + (sel.size() == 1 ? std::string(sel[0].dir ? "this folder" : "this file") : things(sel.size())) + " to the Rubbish Bin?";
        if (!message("delete", q + name_list(sel) + "\n\nNothing is lost yet: you can put it back from the Rubbish Bin (OPTIONS menu).", true, C_OCHRE)) return false;
        std::vector<std::string> handles;
        for (auto& n : sel) handles.push_back(n.handle);
        Outcome o = apply(d, acc, "Deleting", handles, [](Mega& m, const std::string& h, std::string& e) { return m.move_to_bin(h, e); });
        done_toast(o, (sel.size() == 1 ? sel[0].name : things(sel.size())) + " moved to the Rubbish Bin.");
        return true;
    }

    bool put_back(const std::vector<MegaNodeInfo>& sel)
    {
        std::vector<std::string> handles;
        std::set<std::string> targets;
        for (auto& n : sel) { handles.push_back(n.handle); targets.insert(d.restore_target(n.handle)); }
        std::string where = targets.size() == 1 ? "to " + name_of(d, *targets.begin()) : "where they were";
        Outcome o = apply(d, acc, "Putting back", handles, [](Mega& m, const std::string& h, std::string& e) { return m.restore(h, e); });
        done_toast(o, "Put back " + where + ".");
        return true;
    }

    bool destroy(const std::vector<MegaNodeInfo>& sel)
    {
        std::string q = "Delete " + (sel.size() == 1 ? std::string(sel[0].dir ? "this folder" : "this file") : things(sel.size())) + " for good?";
        if (!message("delete for ever", q + name_list(sel) + "\n\n! This cannot be undone. It is gone from your MEGA account on every device.", true, C_RED,
                     "delete for ever")) return false;
        std::vector<std::string> handles;
        for (auto& n : sel) handles.push_back(n.handle);
        Outcome o = apply(d, acc, "Deleting", handles, [](Mega& m, const std::string& h, std::string& e) { return m.remove_for_ever(h, e); });
        done_toast(o, "Deleted for good.");
        return true;
    }

    void empty_bin()
    {
        std::vector<std::string> handles = d.child_handles(d.bin_handle());
        if (handles.empty()) { say("The Rubbish Bin is already empty."); return; }
        uint64_t bytes = d.totals(d.bin_handle()).bytes;
        if (!message("empty the bin", "Empty the Rubbish Bin?\n" + things(handles.size()) + ", " + human_size(bytes) + ".\n\n! This cannot be undone. It is all gone from your MEGA account on every device.",
                     true, C_RED, "empty it")) return;
        Outcome o = apply(d, acc, "Emptying", handles, [](Mega& m, const std::string& h, std::string& e) { return m.remove_for_ever(h, e); });
        done_toast(o, "The Rubbish Bin is empty.");
    }

    // The menu for what is ticked. True when something changed, so the ticks should go.
    bool actions(const std::vector<MegaNodeInfo>& sel, const std::string& folder, bool bin)
    {
        enum { MOVE, COPY, RENAME, GET, BIN, RESTORE, DESTROY, INFO };
        std::vector<Item> items;
        std::vector<int> ids;
        auto add = [&](int id, int icon, const std::string& text, const std::string& sub) {
            Item it; it.text = text; it.sub = sub; it.icon = icon; items.push_back(it); ids.push_back(id);
        };
        if (bin) {
            add(RESTORE, IC_RESTORE, "Put back", "to where it was deleted from");
            add(DESTROY, IC_BIN, "Delete for ever", "cannot be undone");
        } else {
            add(MOVE, IC_MOVE, "Move to...", "another folder");
            add(COPY, IC_COPY, "Copy to...", "another folder, keeping this one");
            if (sel.size() == 1) add(RENAME, IC_RENAME, "Rename", "give it another name");
        }
        add(GET, IC_DISK, "Get to the console", "or to a USB drive");
        if (!bin) add(BIN, IC_BIN, "Move to the Rubbish Bin", "can be put back");
        add(INFO, IC_INFO, "Details", "size, what is inside, when it was added");
        std::string heading = sel.size() == 1 ? sel[0].name : things(sel.size()) + " ticked";
        int pick = 0;
        for (;;) {
            int c = menu("actions", heading, items, pick);
            if (c < 0) return false;
            pick = c;
            switch (ids[c]) {
            case MOVE: if (relocate(false, sel, folder)) return true; break;
            case COPY: if (relocate(true, sel, folder)) return true; break;
            case RENAME: rename(sel[0], folder); return true;
            case GET: get(sel); return false;
            case BIN: if (to_bin(sel)) return true; break;
            case RESTORE: return put_back(sel);
            case DESTROY: if (destroy(sel)) return true; break;
            case INFO: details(sel, folder); break;
            }
        }
    }

    // ---- the screen

    void browse(bool bin)
    {
        std::vector<Level> stack(1);
        stack[0].handle = bin ? d.bin_handle() : d.root_handle();
        std::set<std::string> ticked;   // only ever things in the folder on screen
        std::vector<MegaNodeInfo> ents;
        bool stale = true;
        std::string select;             // put the cursor on this one after reading the folder
        if (bin) toast.clear();         // what was said about the other screen does not belong here
        for (;;) {
            // a folder that went away (here or on another device) is left
            while (stack.size() > 1 && !d.is_inside(stack.back().handle, stack[0].handle)) { stack.pop_back(); ticked.clear(); stale = true; }
            if (stale) {
                ents = list(stack.back().handle);
                std::set<std::string> still;
                for (auto& n : ents) if (ticked.count(n.handle)) still.insert(n.handle);
                ticked.swap(still);
                for (size_t i = 0; i < ents.size(); i++) if (ents[i].handle == select) stack.back().pos = (int)i;
                select.clear();
                stale = false;
            }
            Level& at = stack.back();
            int n = (int)ents.size();
            at.pos = std::max(0, std::min(at.pos, n - 1));
            std::vector<Item> items;
            for (auto& e : ents) {
                Item it;
                it.text = e.dir ? e.name + "/" : e.name;
                it.mono_text = true;
                it.icon = e.dir ? IC_FOLDER : file_icon(e.name);
                it.checkable = true;
                it.checked = ticked.count(e.handle) > 0;
                it.right = e.dir ? (e.items ? things(e.items) : "empty") : human_size(e.size);
                it.right_mono = !e.dir;
                if (sort == 1 && !date_text(e.mtime).empty()) { it.right = date_text(e.mtime) + "   " + it.right; it.right_mono = true; }
                items.push_back(it);
            }
            std::string hints = !n ? "options: folder menu|o:back"
                                : ticked.empty() ? "x:open|s:tick|t:actions|options: folder menu|o:back"
                                                 : strf("x:open|s:tick|t:actions for %d|options: folder menu|o:back", (int)ticked.size());
            std::string where = path_of(d, at.handle);
            ui_begin_frame();
            draw_chrome(bin ? "rubbish bin" : "files", hints);
            ui_text(MX, BODY_Y + 2, clip_left(where, 26, F_MONO, CONTENT_W - 620), 26, C_INK2, F_MONO, CONTENT_W - 620);
            if (!ticked.empty()) ui_stamp_text(RX - 150, BODY_Y + 22, strf("%d TICKED", (int)ticked.size()), 36, F_LABEL, C_RED, -5);
            else if (ui_time() < toast_until) ui_text_right(RX, BODY_Y, clip_left(toast, 28, F_SERIF_IT, 590), 28, C_GREEN, F_SERIF_IT);
            else if (acc.total) ui_text_right(RX, BODY_Y, human_size(acc.used) + " of " + human_size(acc.total) + " used", 26, C_INK3, F_SERIF_IT);
            if (items.empty()) ui_text(MX, BODY_Y + 110, bin && stack.size() == 1 ? "The Rubbish Bin is empty." : "This folder is empty.", 34, C_INK2, F_SERIF_IT);
            draw_list(items, at.pos, at.scroll, MX, BODY_Y + 56, CONTENT_W, FOOT_Y - BODY_Y - 56 - 20, 76);
            ui_end_frame();

            uint32_t b = ui_buttons();
            if (b & BTN_UP && n) at.pos = (at.pos + n - 1) % n;
            if (b & BTN_DOWN && n) at.pos = (at.pos + 1) % n;
            if (b & BTN_L1) at.pos = std::max(0, at.pos - 8);
            if (b & BTN_R1) at.pos = std::max(0, std::min(n - 1, at.pos + 8));
            auto flip = [&](const std::string& h) { if (ticked.count(h)) ticked.erase(h); else ticked.insert(h); };
            if (b & BTN_SQUARE && n) flip(ents[at.pos].handle);
            else if (b & BTN_CROSS && n) {
                if (ents[at.pos].dir) {
                    Level down;
                    down.handle = ents[at.pos].handle;
                    stack.push_back(down);   // `at` is no longer valid
                    ticked.clear();
                    stale = true;
                } else flip(ents[at.pos].handle);
            } else if (b & BTN_TRIANGLE && n) {
                std::vector<MegaNodeInfo> sel;
                for (auto& e : ents) if (ticked.count(e.handle)) sel.push_back(e);
                if (sel.empty()) sel.push_back(ents[at.pos]);
                select = ents[at.pos].handle;
                std::string folder = at.handle;
                if (actions(sel, folder, bin)) ticked.clear();
                stale = true;
            } else if (b & BTN_OPTIONS) {
                if (n) select = ents[at.pos].handle;
                folder_menu(at.handle, bin, ents, ticked, select);
                stale = true;
            } else if (b & BTN_CIRCLE) {
                if (stack.size() == 1) return;
                stack.pop_back();
                ticked.clear();
                stale = true;
            }
        }
    }

    void folder_menu(const std::string& folder, bool bin, const std::vector<MegaNodeInfo>& ents, std::set<std::string>& ticked,
                     std::string& select)
    {
        enum { NEW, SEND, ALL, SORT, TRASH, EMPTY, AGAIN };
        static const char* sorts[3] = {"name", "newest first", "largest first"};
        std::vector<Item> items;
        std::vector<int> ids;
        auto add = [&](int id, int icon, const std::string& text, const std::string& sub) {
            Item it; it.text = text; it.sub = sub; it.icon = icon; items.push_back(it); ids.push_back(id);
        };
        bool all = !ents.empty() && ticked.size() == ents.size();
        if (!bin) {
            add(NEW, IC_PLUS, "New folder", "inside " + name_of(d, folder));
            add(SEND, IC_SEND, "Send files here", "from the console or a USB drive into " + name_of(d, folder));
        } else add(EMPTY, IC_BIN, "Empty the Rubbish Bin", "delete everything in it for good");
        if (!ents.empty()) add(ALL, IC_TICK, all ? "Untick everything" : "Tick everything", "all of this folder");
        add(SORT, IC_SORT, std::string("Sorted by ") + sorts[sort], std::string("press to sort by ") + sorts[(sort + 1) % 3]);
        if (!bin) {
            size_t n = d.child_handles(d.bin_handle()).size();
            add(TRASH, IC_BIN, "Rubbish Bin", n ? things(n) + " in it" : "empty");
        }
        add(AGAIN, IC_AGAIN, "Look again", "picks up changes made on your phone or computer");
        int c = menu("folder menu", path_of(d, folder), items);
        if (c < 0) return;
        switch (ids[c]) {
        case NEW: {
            std::string made;
            if (new_folder(d, acc, folder, made)) { select = made; say("New folder made."); }
            break;
        }
        case SEND: {
            mega_set_upload_folder(folder, path_of(d, folder));
            send_to(p);
            mega_set_upload_folder("", "");
            look_again();
            break;
        }
        case ALL:
            ticked.clear();
            if (!all) for (auto& e : ents) ticked.insert(e.handle);
            break;
        case SORT:
            sort = (sort + 1) % 3;
            store_set("settings.files_sort", strf("%d", sort));
            break;
        case TRASH: browse(true); break;
        case EMPTY: empty_bin(); break;
        case AGAIN: if (look_again()) say("Up to date."); break;
        }
    }
};

} // namespace

void files_screen()
{
    Provider* p = cloud_provider("mega");
    if (!p->signed_in()) {
        if (message("No MEGA account yet", "Files works with your MEGA account\nMove, rename, copy and delete what is in your Cloud Drive. Sign in to MEGA on the Accounts screen.\n\nPress X to open Accounts now.", true, C_OCHRE))
            accounts_screen();
        return;
    }
    Files f(p);
    f.sort = atoi(store_get("settings.files_sort", "0").c_str()) % 3;
    std::string err;
    bool ok = false;
    if (!run_task("files", "Opening your MEGA...", [&](UploadControl& uc) {
            ok = p->browse_open(uc, err);
            std::string ignored;
            if (ok) f.d.quota(f.acc.used, f.acc.total, ignored);
        })) return;
    if (!ok) { message("files", "Could not open MEGA\n" + (err.empty() ? "no answer" : err), false, C_RED); return; }
    f.browse(false);
}
