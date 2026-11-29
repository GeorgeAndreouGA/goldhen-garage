// Host simulator of the PS4 GPU for chat/engine.c (tools/gpusim): the Sony calls the engine makes, a reader of the
// command buffers it builds (SET_SH_REG, DISPATCH_DIRECT, EVENT_WRITE_EOP) and the kernels compiled for the host by
// cl2c.py. A group's work items are fibers of one thread that switch at each barrier, so a group runs in order up to
// each barrier, as on the GPU; groups run on SIM_THREADS worker threads (default 4).
#define _GNU_SOURCE
#include <pthread.h>
#include <stdatomic.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <time.h>
#include <unistd.h>

typedef void (*sim_tramp)(const unsigned char*);
extern const struct { const char* name; sim_tramp f; unsigned size; } sim_kernels[];
extern const int sim_n_kernels;

__thread unsigned sim_lid, sim_gid;

// ---- fibers ------------------------------------------------------------------------------------------------------
__asm__(".text\n.globl sim_switch\nsim_switch:\n"
        "  pushq %rbp\n  pushq %rbx\n  pushq %r12\n  pushq %r13\n  pushq %r14\n  pushq %r15\n"
        "  movq %rsp, (%rdi)\n  movq %rsi, %rsp\n"
        "  popq %r15\n  popq %r14\n  popq %r13\n  popq %r12\n  popq %rbx\n  popq %rbp\n  ret\n");
void sim_switch(void** save_sp, void* new_sp);

#define MAX_FIB 1024
#define FIB_STACK (96 << 10)
typedef struct {
    void* sched_sp;
    void* sp[MAX_FIB];
    uint8_t* stacks;
    int n, cur;
    unsigned char done[MAX_FIB];
    sim_tramp f;
    const unsigned char* kargs;
} Worker;
static __thread Worker* W;

static void fiber_main(void) {
    Worker* w = W;
    w->f(w->kargs);
    w->done[w->cur] = 1;
    sim_switch(&w->sp[w->cur], w->sched_sp);
    abort();   // (never resumed)
}

static void* fiber_init(uint8_t* top) {
    uintptr_t* s = (uintptr_t*)(((uintptr_t)top & ~15ull) - 8);
    *--s = (uintptr_t)fiber_main;   // ret target
    for (int i = 0; i < 6; i++) *--s = 0;   // rbp rbx r12-r15
    return s;
}

void sim_barrier(void) {
    Worker* w = W;
    sim_switch(&w->sp[w->cur], w->sched_sp);
}

static int reverse_order;

static void run_group(Worker* w, unsigned gid, unsigned threads) {
    sim_gid = gid;
    w->n = threads;
    for (unsigned i = 0; i < threads; i++) {
        w->done[i] = 0;
        w->sp[i] = fiber_init(w->stacks + (size_t)(i + 1) * FIB_STACK);
    }
    for (;;) {
        int alive = 0;
        for (unsigned j = 0; j < threads; j++) {
            unsigned i = reverse_order ? threads - 1 - j : j;
            if (w->done[i]) continue;
            w->cur = i;
            sim_lid = i;
            sim_switch(&w->sched_sp, w->sp[i]);
            if (!w->done[i]) alive = 1;
        }
        if (!alive) break;
    }
}

// ---- workers -----------------------------------------------------------------------------------------------------
static int n_workers;
static pthread_t workers[64];
static pthread_mutex_t mu = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t cv_go = PTHREAD_COND_INITIALIZER, cv_done = PTHREAD_COND_INITIALIZER;
static int job_id, job_left;
static sim_tramp job_f;
static const unsigned char* job_kargs;
static unsigned job_groups, job_threads;
static atomic_uint job_next;

static void* worker_main(void* arg) {
    (void)arg;
    Worker w;
    memset(&w, 0, sizeof(w));
    w.stacks = mmap(NULL, (size_t)(MAX_FIB + 1) * FIB_STACK, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE, -1, 0);
    W = &w;
    int seen = 0;
    for (;;) {
        pthread_mutex_lock(&mu);
        while (job_id == seen) pthread_cond_wait(&cv_go, &mu);
        seen = job_id;
        pthread_mutex_unlock(&mu);
        w.f = job_f, w.kargs = job_kargs;
        for (unsigned g; (g = atomic_fetch_add(&job_next, 1)) < job_groups;) run_group(&w, g, job_threads);
        pthread_mutex_lock(&mu);
        if (--job_left == 0) pthread_cond_signal(&cv_done);
        pthread_mutex_unlock(&mu);
    }
    return NULL;
}

static uint64_t sim_dispatches;
static double sim_kernel_seconds[512];
static uint64_t sim_kernel_calls[512];

static double wall(void) {
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return t.tv_sec + t.tv_nsec * 1e-9;
}

static void sim_run(int ki, const unsigned char* kargs, unsigned groups, unsigned threads) {
    if (!n_workers) {
        const char* e = getenv("SIM_THREADS");
        n_workers = e ? atoi(e) : 4;
        if (n_workers < 1) n_workers = 1;
        reverse_order = getenv("SIM_REVERSE") != NULL;
        for (int i = 0; i < n_workers; i++) pthread_create(&workers[i], NULL, worker_main, NULL);
    }
    if (threads > MAX_FIB) {
        fprintf(stderr, "sim: %u threads per group\n", threads);
        abort();
    }
    if (threads != sim_kernels[ki].size) {
        fprintf(stderr, "sim: %s dispatched with %u threads, its group size is %u\n", sim_kernels[ki].name, threads,
                sim_kernels[ki].size);
        abort();
    }
    double t0 = wall();
    pthread_mutex_lock(&mu);
    job_f = sim_kernels[ki].f, job_kargs = kargs, job_groups = groups, job_threads = threads;
    atomic_store(&job_next, 0);
    job_left = n_workers;
    job_id++;
    pthread_cond_broadcast(&cv_go);
    while (job_left) pthread_cond_wait(&cv_done, &mu);
    pthread_mutex_unlock(&mu);
    sim_dispatches++;
    if (ki < 512) sim_kernel_seconds[ki] += wall() - t0, sim_kernel_calls[ki]++;
}

void sim_report(void) {
    fprintf(stderr, "sim: %llu dispatches\n", (unsigned long long)sim_dispatches);
    for (int i = 0; i < sim_n_kernels && i < 512; i++)
        if (sim_kernel_calls[i] && sim_kernel_seconds[i] > 0.5)
            fprintf(stderr, "  %-28s %8llu calls %8.2f s\n", sim_kernels[i].name, (unsigned long long)sim_kernel_calls[i],
                    sim_kernel_seconds[i]);
}

// ---- command buffer ----------------------------------------------------------------------------------------------
int sceGnmDrawInitDefaultHardwareState350(uint32_t* cmd, uint64_t dwords) {
    for (uint64_t i = 0; i < dwords; i++) cmd[i] = 0x80000000u;   // type-2 NOPs
    return (int)dwords;
}

int sceGnmSubmitDone(void) { return 0; }

int sceGnmSubmitCommandBuffers(uint32_t count, void** dcb, uint32_t* sizes, void** ccb, uint32_t* ccb_sizes) {
    (void)ccb, (void)ccb_sizes;
    for (uint32_t c = 0; c < count; c++) {
        uint32_t* p = dcb[c];
        uint32_t n = sizes[c] / 4, sh[0x400];
        memset(sh, 0, sizeof(sh));
        for (uint32_t i = 0; i < n;) {
            uint32_t h = p[i];
            if (h >> 30 == 2) {   // type 2: NOP
                i++;
                continue;
            }
            if (h >> 30 != 3) {
                fprintf(stderr, "sim: packet type %u at dword %u\n", h >> 30, i);
                abort();
            }
            uint32_t cnt = ((h >> 16) & 0x3FFF) + 1, op = (h >> 8) & 0xFF;
            uint32_t* b = p + i + 1;
            if (op == 0x76) {   // SET_SH_REG
                for (uint32_t k = 1; k < cnt; k++) sh[(b[0] + k - 1) & 0x3FF] = b[k];
            } else if (op == 0x15) {   // DISPATCH_DIRECT
                uint64_t pgm = ((uint64_t)sh[0x20C] << 8) | ((uint64_t)(sh[0x20D] & 0xFF) << 40);
                const uint32_t* prog = (const uint32_t*)(uintptr_t)pgm;
                if (prog[0] != 0x4B4D4953u || (int)prog[1] >= sim_n_kernels) {
                    fprintf(stderr, "sim: dispatch of a program that is not a simulated kernel (%llx)\n",
                            (unsigned long long)pgm);
                    abort();
                }
                uint64_t ka = sh[0x240 + 4] | (uint64_t)sh[0x240 + 5] << 32;
                if (b[0]) sim_run((int)prog[1], (const unsigned char*)(uintptr_t)ka, b[0], sh[0x207]);
            } else if (op == 0x47) {   // EVENT_WRITE_EOP: label (data_sel 1) or a timestamp (3)
                uint64_t addr = b[1] | (uint64_t)(b[2] & 0xFFFF) << 32;
                uint32_t sel = b[2] >> 29;
                if (sel == 1) *(volatile uint32_t*)(uintptr_t)addr = b[3];
                else if (sel == 3) *(volatile uint64_t*)(uintptr_t)addr = (uint64_t)(wall() * 100e6);
            }
            i += 1 + cnt;
        }
    }
    return 0;
}

// ---- the rest of the Sony calls ----------------------------------------------------------------------------------
int sceKernelDebugOutText(int ch, const char* text) {
    (void)ch;
    fputs(text, stderr);
    return 0;
}
uint64_t sceKernelGetTscFrequency(void) { return 1000000000ull; }
uint64_t sceKernelReadTsc(void) {
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (uint64_t)t.tv_sec * 1000000000ull + t.tv_nsec;
}
int sceKernelUsleep(unsigned us) { return usleep(us); }
int sceKernelIsNeoMode(void) { return 0; }
size_t sceKernelGetDirectMemorySize(void) { return 5056ull << 20; }
static size_t dm_next;
int sceKernelAllocateDirectMemory(off_t start, off_t end, size_t len, size_t align, int type, off_t* out) {
    (void)start, (void)end, (void)align, (void)type;
    const char* cap = getenv("SIM_GPU_MB");
    size_t max = (cap ? (size_t)atoll(cap) : 4608) << 20;
    if (len > max) return -1;
    *out = (off_t)dm_next;
    dm_next += len;
    return 0;
}
int sceKernelReleaseDirectMemory(off_t start, size_t len) {
    (void)start;
    dm_next -= len;
    return 0;
}
int sceKernelMapDirectMemory(void** addr, size_t len, int prot, int flags, off_t off, size_t align) {
    (void)prot, (void)flags, (void)off, (void)align;
    void* m = mmap(NULL, len + (2u << 20), PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE, -1, 0);
    if (m == MAP_FAILED) return -1;
    *addr = (void*)(((uintptr_t)m + (2u << 20) - 1) & ~(uintptr_t)((2u << 20) - 1));
    return 0;
}
int sceKernelMunmap(void* addr, size_t len) {
    (void)addr, (void)len;   // (the block is taken again right after; the first mapping just stays)
    return 0;
}
int sceKernelMapFlexibleMemory(void** addr, size_t len, int prot, int flags) {
    (void)prot, (void)flags;
    void* m = mmap(NULL, len, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    if (m == MAP_FAILED) return -1;
    *addr = m;
    return 0;
}
int sceKernelAvailableFlexibleMemorySize(size_t* size) {
    *size = 400ull << 20;
    return 0;
}
