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
}
