// Lumen: the GPU kernels of a dense decoder (Llama 3, Qwen3 / DeepSeek-R1-0528-Qwen3, Gemma 3), one kernel set per
// model shape, built by pc/build_dense_kernels.py into the model's folder (kernels.bin) with
//   -DHEAD_DIM=128 or 256   heads of the model (RoPE on the whole head)
//   -DDENSE_SEQ=4096 ...    positions of the context (the cache is in two halves, ATTN_SPLIT: voice mode lends one)
//   -DATTN_NO_QK_NORM       no RMS norm on q and k (Llama 3)
//   -DLOCAL_SEQ=1024        Gemma 3's sliding-window layers: a ring of that many positions (kernels *_loc)
// Every layer is full attention + MLP (chat/engine.c step_dense / prefill_dense). The products, norms, embedding,
// sampling, the batched prompt and the SWAR kernels are the ones of the Qwen3.5 set (common.h, prefill.h, spec.h);
// the voice kernels (Parakeet, T3, S3Gen) are included as in chat.cl, so voice mode works with these models too.

#define ROPE_DIM HEAD_DIM
#define MAX_SEQ DENSE_SEQ
#define V_INT8
#define ATTN_SPLIT
#define DK 128              // (the DeltaNet row kernels of prefill.h / spec.h, unused here, need them)
#define DV 128

#include "common.h"
#include "attn.h"
#undef ATTN_SPLIT

#ifdef LOCAL_SEQ
#undef MAX_SEQ
#define MAX_SEQ LOCAL_SEQ
#undef ATTN_NAME
#define ATTN_NAME(x) x##_loc
#include "attn.h"
#undef ATTN_NAME
#undef MAX_SEQ
#define MAX_SEQ DENSE_SEQ
#endif

// ---- Gemma 3 --------------------------------------------------------------------------------------------------
// GELU, tanh form (transformers' gelu_pytorch_tanh): 0.5 x (1 + tanh(sqrt(2 / pi) (x + 0.044715 x^3))).
static float gelu_tanh(float x) {
    float u = 0.7978845608028654f * (x + 0.044715f * x * x * x);
    float t = 1.0f - 2.0f / (1.0f + exp_(2.0f * u));
    return 0.5f * x * (1.0f + t);
}

// h[i] = gelu(gate[i]) * up[i], gate = gu[0..n), up = gu[n..2n) (silu_mul's layout).
kernel __attribute__((reqd_work_group_size(256, 1, 1)))
void gelu_mul(global const float* gu, global float* h, uint n) {
    uint i = GID * 256 + LID;
    if (i < n) h[i] = gelu_tanh(gu[i]) * gu[n + i];
}

kernel __attribute__((reqd_work_group_size(256, 1, 1)))
void gelu_mul_rows(global const float* gu, global float* h, uint n, uint rows) {
    uint i = GID * 256 + LID;
    if (i >= n * rows) return;
    uint v = i / n, j = i - v * n;
    global const float* r = gu + (ulong)v * 2 * n;
    h[i] = gelu_tanh(r[j]) * r[n + j];
}

// x += y / rms(y) * w: Gemma's norm after attention and after the MLP, then the residual add. One group per row.
kernel __attribute__((reqd_work_group_size(256, 1, 1)))
void add_rmsnorm(global float* x, global const float* y, global const float* w, uint n, float eps) {
    local float red[256];
    x += (ulong)GID * n;
    y += (ulong)GID * n;
    float ss = 0.0f;
    for (uint i = LID; i < n; i += 256) ss += y[i] * y[i];
    float r = rsq(group_sum(red, ss) / (float)n + eps);
    for (uint i = LID; i < n; i += 256) x[i] += y[i] * r * w[i];
}

#include "prefill.h"
#include "spec.h"
#include "parakeet.cl"
#include "t3.cl"
#include "s3gen.cl"
