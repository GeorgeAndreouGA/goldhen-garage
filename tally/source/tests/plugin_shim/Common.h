// Stand-in for the GoldHEN plugin SDK's Common.h, so plugin/source/main.c can run on a Linux host (tests/plugin_test.c).
// Time is simulated: sceKernelUsleep advances a clock instead of sleeping, so a long session runs in a moment.
#pragma once
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#define klog printf

typedef struct { long long tv_sec; long long tv_usec; } OrbisKernelTimeval;
typedef pthread_t OrbisPthread;
typedef pthread_attr_t OrbisPthreadAttr;

struct proc_info {
    int pid;
    char name[40];
    char path[64];
    char titleid[16];
    char contentid[64];
    char version[6];
    uint64_t base_address;
};

extern const char* sim_titleid;
extern long long sim_clock_us;          // process clock (what sceKernelGetProcessTime reads)
extern long long sim_epoch_base;        // wall clock = base + clock seconds
extern long long sim_jump_at_us;        // once the clock passes this, one sleep adds sim_jump_us (the console went to rest mode)
extern long long sim_jump_us;

int sys_sdk_proc_info(struct proc_info* info);
int sceKernelGettimeofday(OrbisKernelTimeval* tv);
uint64_t sceKernelGetProcessTime(void);
int sceKernelUsleep(unsigned int us);
int sceKernelMkdir(const char* path, int mode);
int scePthreadAttrInit(OrbisPthreadAttr* a);
int scePthreadAttrSetstacksize(OrbisPthreadAttr* a, size_t s);
int scePthreadAttrDestroy(OrbisPthreadAttr* a);
int scePthreadCreate(OrbisPthread* t, const OrbisPthreadAttr* a, void* entry, void* arg, const char* name);
int scePthreadSetprio(OrbisPthread t, int prio);
int scePthreadJoin(OrbisPthread t, void** ret);
