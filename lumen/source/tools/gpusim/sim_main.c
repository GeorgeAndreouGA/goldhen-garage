// tools/gpusim: chat/engine.c on the host simulator.
//   sim <kernels dir> <model dir> <token ids, comma separated> [new tokens] [logits.f32]
// Reads the prompt, prints the top tokens after it and the greedy continuation (token ids); writes the logits after
// the prompt to logits.f32 if given.
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../../chat/engine.h"

void say(const char* fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    vfprintf(stderr, fmt, ap);
    va_end(ap);
    fputc('\n', stderr);
}
void sim_report(void);

static Engine eng;

int main(int argc, char** argv) {
    if (argc < 4) {
        fprintf(stderr, "usage: sim <kernels dir> <model dir> <ids> [new] [logits.f32]\n");
        return 2;
    }
    engine_model_dir = argv[2];
    if (engine_init(&eng, argv[1], NULL, NULL)) {
        fprintf(stderr, "engine_init: %s\n", eng.error);
        return 1;
    }
    uint32_t ids[8192];
    int n = 0;
    for (char* s = argv[3]; *s && n < 8192;) {
        ids[n++] = (uint32_t)strtoul(s, &s, 10);
        if (*s == ',') s++;
    }
    int gen = argc > 4 ? atoi(argv[4]) : 8;
    uint32_t next = 0;
    if (engine_run(&eng, ids, n, 0, 0.0f, 1, &next)) {
        fprintf(stderr, "engine_run: %s\n", eng.error);
        return 1;
    }
    const float* lg = (const float*)(uintptr_t)eng.logits;
    uint32_t nl = eng.head_idx ? eng.t[eng.head_idx].rows : eng.vocab;
    if (argc > 5) {
        // by token id (a trimmed head has rows for some ids only; the others are -1e30)
        uint32_t maxid = 0;
        for (uint32_t i = 0; i < nl; i++) if (engine_token_of(&eng, i) > maxid) maxid = engine_token_of(&eng, i);
        float* byid = malloc((maxid + 1) * 4);
        for (uint32_t i = 0; i <= maxid; i++) byid[i] = -1e30f;
        for (uint32_t i = 0; i < nl; i++) byid[engine_token_of(&eng, i)] = lg[i];
        FILE* f = fopen(argv[5], "wb");
        fwrite(byid, 4, maxid + 1, f);
        fclose(f);
    }
    int top[5] = {-1, -1, -1, -1, -1};
    for (int k = 0; k < 5; k++)
        for (uint32_t i = 0; i < nl; i++) {
            int used = 0;
            for (int j = 0; j < k; j++) used |= top[j] == (int)i;
            if (!used && (top[k] < 0 || lg[i] > lg[top[k]])) top[k] = i;
        }
    printf("top:");
    for (int k = 0; k < 5; k++) printf(" %u(%.3f)", engine_token_of(&eng, top[k]), lg[top[k]]);
    printf("\ngen: %u", next);
    int pos = n;
    for (int i = 1; i < gen; i++) {
        uint32_t t = next;
        if (engine_run(&eng, &t, 1, pos++, 0.0f, 1, &next)) {
            fprintf(stderr, "engine_run: %s\n", eng.error);
            return 1;
        }
        printf(",%u", next);
        fflush(stdout);
    }
    printf("\n");
    sim_report();
    return 0;
}
