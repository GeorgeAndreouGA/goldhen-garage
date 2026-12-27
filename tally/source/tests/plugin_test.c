// Host test of the tracker plugin's logic (plugin/source/main.c), with a simulated clock.
//   cc -O1 -g -Wall -DTALLY_DATA_DIR='"/tmp/tally-plugin-test"' -DTALLY_START_DELAY_S=10 -Itests/plugin_shim tests/plugin_test.c -lpthread -o bin/plugin_test
#include "../plugin/source/main.c"

#include <assert.h>
#include <unistd.h>

const char* sim_titleid = "CUSA12345";
long long sim_clock_us = 0, sim_epoch_base = 1800000000LL, sim_jump_at_us = -1, sim_jump_us = 0;
static pthread_mutex_t clk = PTHREAD_MUTEX_INITIALIZER;
static long long sim_wall_jump_at_us = -1, sim_wall_jump_s = 0, sim_wall_extra_s = 0;  // only the wall clock moves
static int sim_stretch_pct = 100;                                                     // a busy game: sleeps overrun

int sys_sdk_proc_info(struct proc_info* info) { snprintf(info->titleid, sizeof(info->titleid), "%s", sim_titleid); return 0; }
int sceKernelGettimeofday(OrbisKernelTimeval* tv) { pthread_mutex_lock(&clk); tv->tv_sec = sim_epoch_base + sim_clock_us / 1000000 + sim_wall_extra_s; tv->tv_usec = 0; pthread_mutex_unlock(&clk); return 0; }
uint64_t sceKernelGetProcessTime(void) { pthread_mutex_lock(&clk); uint64_t v = (uint64_t)sim_clock_us; pthread_mutex_unlock(&clk); return v; }
int sceKernelUsleep(unsigned int us)
{
    pthread_mutex_lock(&clk);
    sim_clock_us += (long long)us * sim_stretch_pct / 100;
    if (sim_wall_jump_at_us >= 0 && sim_clock_us >= sim_wall_jump_at_us) { sim_wall_extra_s += sim_wall_jump_s; sim_wall_jump_at_us = -1; }
    if (sim_jump_at_us >= 0 && sim_clock_us >= sim_jump_at_us) { sim_clock_us += sim_jump_us; sim_jump_at_us = -1; }
    pthread_mutex_unlock(&clk);
    usleep(200);   // let the test thread get a turn
    return 0;
}
int sceKernelMkdir(const char* path, int mode) { return mkdir(path, (mode_t)mode); }
int scePthreadAttrInit(OrbisPthreadAttr* a) { return pthread_attr_init(a); }
int scePthreadAttrSetstacksize(OrbisPthreadAttr* a, size_t s) { return pthread_attr_setstacksize(a, s); }
int scePthreadAttrDestroy(OrbisPthreadAttr* a) { return pthread_attr_destroy(a); }
int scePthreadCreate(OrbisPthread* t, const OrbisPthreadAttr* a, void* entry, void* arg, const char* name) { (void)name; return pthread_create(t, a, (void* (*)(void*))entry, arg); }
int scePthreadSetprio(OrbisPthread t, int prio) { (void)t; (void)prio; return 0; }
int scePthreadJoin(OrbisPthread t, void** ret) { return pthread_join(t, ret); }


static void slurp(const char* path, char* out, size_t n)
{
    out[0] = 0;
    FILE* f = fopen(path, "rb");
    if (!f) return;
    size_t r = fread(out, 1, n - 1, f);
    out[r] = 0;
    fclose(f);
}

static void reset(void)
{
    system("rm -rf " TALLY_DATA_DIR);
    system("mkdir -p " TALLY_DATA_DIR);
    sim_clock_us = 0; sim_jump_at_us = -1; sim_jump_us = 0;
    sim_wall_jump_at_us = -1; sim_wall_jump_s = 0; sim_wall_extra_s = 0; sim_stretch_pct = 100;
    unloading = 0; worker = NULL;
}

static void wait_clock(long long secs)
{
    for (;;) {
        pthread_mutex_lock(&clk);
        long long c = sim_clock_us;
        pthread_mutex_unlock(&clk);
        if (c >= secs * 1000000LL) return;
        usleep(500);
    }
}

int main(void)
{
    char buf[1024];

    // 1. a normal session: ten minutes, written down every 15 s, filed when the game ends
    reset();
    sim_titleid = "CUSA12345";
    plugin_load(0, NULL);
    assert(worker != NULL);
    wait_clock(300);
    slurp(TALLY_DATA_DIR "/live.txt", buf, sizeof(buf));
    printf("live: %s", buf);
    assert(strncmp(buf, "CUSA12345\t", 10) == 0);
    long long st = 0, act = 0, last = 0;
    char id[32];
    assert(sscanf(buf, "%31s\t%lld\t%lld\t%lld", id, &st, &act, &last) == 4);
    assert(act > 250 && act < 320);
    assert(st == sim_epoch_base);            // started when the process started (the delay counts)
    wait_clock(600);
    plugin_unload(0, NULL);
    slurp(TALLY_DATA_DIR "/sessions.tsv", buf, sizeof(buf));
    printf("sessions: %s", buf);
    assert(sscanf(buf, "%31s\t%lld\t%lld", id, &st, &act) == 3);
    assert(strcmp(id, "CUSA12345") == 0 && act >= 595 && act <= 625);
    assert(access(TALLY_DATA_DIR "/live.txt", F_OK) != 0);   // the live file is gone

    // 2. rest mode for an hour in the middle: that hour is not play, and what comes after is a session of its own,
    //    so it lands on the day and hour it was really played
    long long st2 = 0, act2 = 0;
    reset();
    sim_jump_at_us = 120 * 1000000LL;
    sim_jump_us = 3600LL * 1000000LL;
    plugin_load(0, NULL);
    wait_clock(3600 + 400);
    plugin_unload(0, NULL);
    slurp(TALLY_DATA_DIR "/sessions.tsv", buf, sizeof(buf));
    printf("with rest mode: %s", buf);
    assert(sscanf(buf, "%31s\t%lld\t%lld %31s\t%lld\t%lld", id, &st, &act, id, &st2, &act2) == 6);
    assert(st == sim_epoch_base && act >= 100 && act <= 130);
    assert(st2 >= sim_epoch_base + 3700 && st2 <= sim_epoch_base + 3730);
    assert(act2 >= 270 && act2 <= 320);

    // 2b. the same when the process clock stands still in rest mode and only the wall clock shows the three days
    reset();
    sim_wall_jump_at_us = 120 * 1000000LL;
    sim_wall_jump_s = 3 * 86400;
    plugin_load(0, NULL);
    wait_clock(400);
    plugin_unload(0, NULL);
    slurp(TALLY_DATA_DIR "/sessions.tsv", buf, sizeof(buf));
    printf("three days asleep: %s", buf);
    assert(sscanf(buf, "%31s\t%lld\t%lld %31s\t%lld\t%lld", id, &st, &act, id, &st2, &act2) == 6);
    assert(act >= 100 && act <= 130 && act2 >= 270 && act2 <= 320);
    assert(st2 >= sim_epoch_base + 3 * 86400 + 110 && st2 <= sim_epoch_base + 3 * 86400 + 130);

    // 2c. a minute's stall is not rest mode: still one session
    reset();
    sim_jump_at_us = 120 * 1000000LL;
    sim_jump_us = 60LL * 1000000LL;
    plugin_load(0, NULL);
    wait_clock(460);
    plugin_unload(0, NULL);
    slurp(TALLY_DATA_DIR "/sessions.tsv", buf, sizeof(buf));
    printf("stall: %s", buf);
    assert(strchr(buf, '\n') == strrchr(buf, '\n'));
    assert(sscanf(buf, "%31s\t%lld\t%lld", id, &st, &act) == 3 && act >= 395 && act <= 430);

    // 2d. every step takes 1.4 s (the lowest priority in a busy game): the seconds are not lost
    reset();
    sim_stretch_pct = 140;
    plugin_load(0, NULL);
    wait_clock(600);
    plugin_unload(0, NULL);
    slurp(TALLY_DATA_DIR "/sessions.tsv", buf, sizeof(buf));
    printf("slow steps: %s", buf);
    assert(sscanf(buf, "%31s\t%lld\t%lld", id, &st, &act) == 3 && act >= 595 && act <= 640);

    // 3. a game that never said goodbye: the next game finds its live line and files it
    reset();
    FILE* f = fopen(TALLY_DATA_DIR "/live.txt", "wb");
    fprintf(f, "CUSA55555\t1799990000\t1800\t1799991800\n");
    fclose(f);
    plugin_load(0, NULL);
    wait_clock(30);
    plugin_unload(0, NULL);
    slurp(TALLY_DATA_DIR "/sessions.tsv", buf, sizeof(buf));
    printf("recovered: %s", buf);
    assert(strstr(buf, "CUSA55555\t1799990000\t1800\n") != NULL);

    // 4. things that are not games are left alone
    reset();
    sim_titleid = "NPXS20001";
    plugin_load(0, NULL);
    assert(worker == NULL);
    sim_titleid = "TALY00001";
    plugin_load(0, NULL);
    assert(worker == NULL);
    sim_titleid = "CUSA00001";
    plugin_load(0, NULL);
    assert(worker != NULL);
    plugin_unload(0, NULL);   // closed before the start delay is over: nothing is written
    assert(access(TALLY_DATA_DIR "/sessions.tsv", F_OK) != 0);

    printf("plugin tests: PASS\n");
    return 0;
}
