// ---- Lumen: saved chats -------------------------------------------------------------------------------------------
// Every chat is saved as it goes (after each reply) in /data/lumen/chats/<model id>/<start time>.chat, one list per
// model. Format: "LUMC1\n", then per message "<who> <bytes>\n<text>\n" (who: 0 AI, 1 user, 2 note). △ opens the list
// (chats_screen): a new chat, or an old one to read and go on with. An opened chat has no context in the model yet:
// the next prompt reads its turns first (chat_restore, restore_ids), as many of the newest as fit in half the context.
#include <dirent.h>
#include <time.h>

static long long chat_id;   // the open chat's file name (its start time); 0 = not saved yet
static int chat_restore;    // the messages came from a file: the next prompt reads them first

static void chat_dir(char* out, int max) {
    snprintf(out, max, LUMEN_DIR "/chats/%s", cur_card >= 0 ? cards[cur_card].id : "model");
}

static void chat_save(void) {
    int any = 0;
    for (int i = 0; i < n_msgs; i++) any |= msgs[i].who == MSG_USER;
    if (!any) return;
    char dir[192], path[256], tmp[260];
    mkdir(LUMEN_DIR, 0777);
    mkdir(LUMEN_DIR "/chats", 0777);
    chat_dir(dir, sizeof(dir));
    mkdir(dir, 0777);
    if (!chat_id) chat_id = (long long)time(NULL);
    snprintf(path, sizeof(path), "%s/%lld.chat", dir, chat_id);
    snprintf(tmp, sizeof(tmp), "%s.tmp", path);
    FILE* f = fopen(tmp, "wb");
    if (!f) return say("chats: cannot write %s", tmp);
    fputs("LUMC1\n", f);
    for (int i = 0; i < n_msgs; i++) {
        fprintf(f, "%d %u\n", msgs[i].who, (unsigned)msgs[i].len);
        fwrite(msgs[i].text, 1, msgs[i].len, f);
        fputc('\n', f);
    }
    int bad = ferror(f);
    fclose(f);
    if (bad || rename(tmp, path)) unlink(tmp), say("chats: saving %s failed", path);
}

// Reads a chat file into msgs (load) or just its title, message count and first-message time (load = 0).
static int chat_read(const char* path, int load, ChatItem* it) {
    size_t sz = 0;
    char* d = (char*)read_all(path, &sz);
    if (!d) return -1;
    if (sz < 6 || memcmp(d, "LUMC1\n", 6)) return free(d), -1;
    if (load) msgs_clear();
    size_t p = 6;
    int count = 0;
    while (p < sz && n_msgs < MAX_MSGS - 2) {
        int who = 0;
        unsigned len = 0;
        char* nl = memchr(d + p, '\n', sz - p);
        if (!nl || sscanf(d + p, "%d %u", &who, &len) != 2) break;
        p = nl - d + 1;
        if (p + len > sz) break;
        if (it && who == MSG_USER && !it->title[0]) {
            int n = 0;
            for (unsigned k = 0; k < len && n < (int)sizeof(it->title) - 4; k++) {
                char c = d[p + k];
                it->title[n++] = c == '\n' ? ' ' : c;
            }
            while (n > 0 && ((unsigned char)it->title[n - 1] & 0xC0) == 0x80) n--;   // (whole UTF-8 characters)
            if (n > 0 && ((unsigned char)it->title[n - 1] & 0xC0) == 0xC0) n--;
            it->title[n] = 0;
        }
        if (who != MSG_NOTE) count++;
        if (load) {
            Msg* m = msg_new(who == MSG_USER ? MSG_USER : who == MSG_NOTE ? MSG_NOTE : MSG_AI);
            msg_append(m, d + p, len);
        }
        p += len + 1;
    }
    free(d);
    if (it) it->n_msgs = count;
    return 0;
}

static int chat_cmp(const void* a, const void* b) {
    long long x = ((const ChatItem*)a)->id, y = ((const ChatItem*)b)->id;
    return x < y ? 1 : x > y ? -1 : 0;
}

static ChatItem chat_items[MAX_CHATS];

static int chats_list(void) {
    char dir[192], path[300];
    chat_dir(dir, sizeof(dir));
    int n = 0;
    DIR* dd = opendir(dir);
    if (!dd) return 0;
    struct dirent* e;
    while ((e = readdir(dd)) && n < MAX_CHATS) {
        size_t l = strlen(e->d_name);
        if (l < 6 || strcmp(e->d_name + l - 5, ".chat")) continue;
        ChatItem* it = &chat_items[n];
        memset(it, 0, sizeof(*it));
        it->id = atoll(e->d_name);
        snprintf(path, sizeof(path), "%s/%s", dir, e->d_name);
        if (chat_read(path, 0, it) || !it->title[0]) continue;
        time_t t = (time_t)it->id;
        struct tm tmv;
        if (gmtime_r(&t, &tmv)) strftime(it->when, sizeof(it->when), "%d %b %Y", &tmv);
        n++;
    }
    closedir(dd);
    qsort(chat_items, n, sizeof(ChatItem), chat_cmp);
    return n;
}

static void chat_new(void) {
    tts_stop();
    msgs_clear();
    pos = 0, need_close = 0, view.scroll = 0;
    chat_id = 0, chat_restore = 0;
}

// The opened chat's turns for the model, newest first until half the context is used (then in order).
static int restore_ids(uint32_t* ids, int n, int max) {
    if (!chat_restore) return n;
    chat_restore = 0;
    int budget = (int)eng.ctx_limit / 2 < 6000 ? (int)eng.ctx_limit / 2 : 6000, first = n_msgs;
    static uint32_t tmp[4096];
    for (int i = n_msgs - 1; i >= 0; i--) {   // how many of the newest messages fit
        if (msgs[i].who == MSG_NOTE) continue;
        int k = tok_encode(&tok, msgs[i].text, tmp, 4096);
        if (k + 8 > budget) break;
        budget -= k + 8;
        first = i;
    }
    for (int i = first; i < n_msgs; i++) {
        if (msgs[i].who == MSG_NOTE) continue;
        const char* role = msgs[i].who == MSG_USER ? "user" : "assistant";
        n = tpl_open(ids, n, max - 16, role);
        if (msgs[i].who != MSG_USER) n = think_skip(ids, n, max - 16);   // (as the answer was given: no reasoning)
        n = encode_into(ids, n, max - 16, msgs[i].text);
        n = tpl_close(ids, n, max, role);
    }
    say("chats: %d earlier messages read into the context (%d tokens so far)", n_msgs - first, n);
    return n;
}

static void chats_screen(void) {
    int n = chats_list(), sel = 0;   // row 0 is "New chat"
    uint32_t prev = read_buttons();
    for (;;) {
        uint32_t b = read_buttons(), pr = b & ~prev;
        prev = b;
        if ((pr & ORBIS_PAD_BUTTON_UP) && sel > 0) sel--;
        if ((pr & ORBIS_PAD_BUTTON_DOWN) && sel < n) sel++;
        if (pr & (ORBIS_PAD_BUTTON_CIRCLE | ORBIS_PAD_BUTTON_TRIANGLE)) return;
        if (pr & ORBIS_PAD_BUTTON_CROSS) {
            if (sel == 0) {
                chat_new();
                toast(S_NEW_CHAT_TOAST);
                return;
            }
            char dir[192], path[300];
            chat_dir(dir, sizeof(dir));
            snprintf(path, sizeof(path), "%s/%lld.chat", dir, chat_items[sel - 1].id);
            chat_new();
            if (!chat_read(path, 1, NULL)) {
                chat_id = chat_items[sel - 1].id;
                chat_restore = 1;
                say("chats: opened %s (%d messages)", path, n_msgs);
            }
            return;
        }
        if ((pr & ORBIS_PAD_BUTTON_SQUARE) && sel > 0) {
            char dir[192], path[300];
            chat_dir(dir, sizeof(dir));
            snprintf(path, sizeof(path), "%s/%lld.chat", dir, chat_items[sel - 1].id);
            unlink(path);
            if (chat_items[sel - 1].id == chat_id) chat_id = 0;   // (the open one stays on screen, saved anew)
            say("chats: deleted %s", path);
            n = chats_list();
            if (sel > n) sel = n;
        }
        draw_chats(chat_items, n, sel, MODEL_NAME, now());
        present();
    }
}
