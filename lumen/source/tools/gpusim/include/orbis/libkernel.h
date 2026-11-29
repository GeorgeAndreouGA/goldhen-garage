#pragma once
#include <stdint.h>
#include <stddef.h>
#include <sys/types.h>
int sceKernelDebugOutText(int ch, const char* text);
uint64_t sceKernelGetTscFrequency(void);
uint64_t sceKernelReadTsc(void);
int sceKernelUsleep(unsigned us);
size_t sceKernelGetDirectMemorySize(void);
int sceKernelAllocateDirectMemory(off_t start, off_t end, size_t len, size_t align, int type, off_t* out);
int sceKernelMapDirectMemory(void** addr, size_t len, int prot, int flags, off_t off, size_t align);
int sceKernelReleaseDirectMemory(off_t start, size_t len);
int sceKernelMunmap(void* addr, size_t len);
int sceKernelMapFlexibleMemory(void** addr, size_t len, int prot, int flags);
int sceKernelAvailableFlexibleMemorySize(size_t* size);
