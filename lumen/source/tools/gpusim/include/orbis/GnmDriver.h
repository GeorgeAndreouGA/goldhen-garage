#pragma once
#include <stdint.h>
int sceGnmDrawInitDefaultHardwareState350(uint32_t* cmd, uint64_t dwords);
int sceGnmSubmitCommandBuffers(uint32_t count, void** dcb, uint32_t* dcb_sizes, void** ccb, uint32_t* ccb_sizes);
int sceGnmSubmitDone(void);
