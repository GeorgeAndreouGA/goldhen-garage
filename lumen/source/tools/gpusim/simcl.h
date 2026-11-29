// The GCN builtins the kernels use, for the host simulator (cl2c.py, sim_rt.c).
#include <stdint.h>
float sqrtf(float), sinf(float), cosf(float);
extern __thread unsigned sim_lid, sim_gid;
void sim_barrier(void);
#define __builtin_amdgcn_workitem_id_x() sim_lid
#define __builtin_amdgcn_workgroup_id_x() sim_gid
#define __builtin_amdgcn_s_barrier() sim_barrier()
#define __builtin_amdgcn_wave_barrier() sim_barrier()
#define __builtin_amdgcn_fence(a, b) ((void)0)
#define __builtin_amdgcn_readfirstlane(x) (x)
#define __builtin_amdgcn_rsqf(x) (1.0f / sqrtf(x))
#define __builtin_amdgcn_sinf(x) sinf((x) * 6.2831853071795864f)
#define __builtin_amdgcn_cosf(x) cosf((x) * 6.2831853071795864f)
static inline int sim_i24(int v) { return (int)((unsigned)v << 8) >> 8; }
