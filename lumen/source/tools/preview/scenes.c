#include <stdio.h>
#include <string.h>
#include "ui.h"
void save(const char* path);
static void add(int who, const char* t) { Msg* m = msg_new(who); msg_append(m, t, strlen(t)); }
void scenes(const char* out) {
    char p[512];
    ChatView v = {0};
    v.model = "Qwen3.5 4B"; v.max_seq = 8192; v.temperature = 0.7f; v.time = 1.0;
    draw_chat(&v); snprintf(p, sizeof p, "%s/empty.png", out); save(p);
    add(MSG_USER, "Write a haiku about a PS4 running AI.");
    add(MSG_AI, "**Silent fans awake**\nA console dreams in tokens —\nno cloud, just its *mind*.\n\nWant another one, or a short story instead?");
    add(MSG_USER, "Show me Python that prints primes under 50.");
    add(MSG_AI, "Here you go:\n\n```python\nprimes = [n for n in range(2, 50)\n          if all(n % d for d in range(2, int(n ** 0.5) + 1))]\nprint(primes)\n```\n\nPress **R1** to run it on the console.");
    v.pos = 412; v.tok_per_s = 61.3; v.generating = 1; v.can_run = 1;
    draw_chat(&v); snprintf(p, sizeof p, "%s/chat.png", out); save(p);
    draw_loading(0.42f, "Loading the model"); snprintf(p, sizeof p, "%s/loading.png", out); save(p);
    void scenes2(const char*); scenes2(out);
}
void scenes2(const char* out) {
    char p[512];
    ModelCard c[4] = {
        {"qwen3.5-0.8b", "", "Qwen3.5 0.8B", "Tiny and instant. Quick answers and short chats.", 0.60, 800, 1, 1},
        {"qwen3.5-2b", "", "Qwen3.5 2B", "Fast all-rounder for everyday questions.", 1.42, 2000, 1, 1},
        {"qwen3.5-4b", "", "Qwen3.5 4B", "Smarter, still quick. Good for code and homework.", 2.9, 4000, 1, 1},
        {"qwen3.5-9b", "", "Qwen3.5 9B", "The big brain: best answers, writing and reasoning.", 4.85, 9000, 1, 0}};
    draw_model_picker(c, 4, 1, -1, 3.4f, 0, 2.0); snprintf(p, sizeof p, "%s/picker.png", out); save(p);
    draw_model_picker(c, 4, 3, 1, -1, 1, 2.0); snprintf(p, sizeof p, "%s/picker-chat.png", out); save(p);
    draw_voice_mode(VM_SPEAK, "Sure! The PS4 launched in **2013** with an 8-core AMD Jaguar CPU and a GCN GPU.", 0.6f, 3.0);
    snprintf(p, sizeof p, "%s/voice.png", out); save(p);
    void scenes3(const char*); scenes3(out);
}
void scenes3(const char* out) {
    char p[512];
    ui_voice = 1;
    draw_voice_mode(VM_SPEAK, "Mmm, good question. The PS4 Pro came out in **November 2016**.", 0.5f, 4.0);
    snprintf(p, sizeof p, "%s/voice-airy.png", out); save(p);
    ChatItem it[5] = {{1764400000, "Who won the 2022 World Cup and how did the final go?", "29 Nov 2026", 6},
                      {1764300000, "Write a haiku about a PS4 running AI.", "28 Nov 2026", 4},
                      {1764200000, "Help me plan a 3-day trip to Crete on a budget", "27 Nov 2026", 12},
                      {1764100000, "Explain how speculative decoding works, simply", "27 Nov 2026", 8},
                      {1764000000, "Python: sort a list of dicts by two keys", "26 Nov 2026", 2}};
    draw_chats(it, 5, 1, "Qwen3.5 9B", 5.0); snprintf(p, sizeof p, "%s/chats.png", out); save(p);
    draw_chats(it, 0, 0, "Qwen3.5 2B", 5.0); snprintf(p, sizeof p, "%s/chats-empty.png", out); save(p);
    msgs_clear();
    add(MSG_USER, "Who won the 2022 World Cup?");
    add(MSG_NOTE, "Sources: [1] fifa.com  ·  [2] en.wikipedia.org  ·  [3] bbc.com");
    add(MSG_AI, "**Argentina** won the 2022 FIFA World Cup in Qatar [1][2]. They beat **France** in the final on "
                "18 December 2022: 3-3 after extra time, then **4-2 on penalties** [2][3]. Lionel Messi scored twice "
                "and was named the tournament's best player [2].");
    ChatView v = {0};
    v.model = "Qwen3.5 9B"; v.max_seq = 16384; v.temperature = 0.7f; v.time = 6.0; v.web_on = 1; v.pos = 980;
    v.tok_per_s = 33.8; v.think_avail = 1;
    draw_chat(&v); snprintf(p, sizeof p, "%s/web.png", out); save(p);
}
