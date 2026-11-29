# gpusim: Lumen's GPU kernels on a PC

Runs the real `chat/engine.c` against a software model of the PS4 GPU: the PM4 command buffers the engine builds are
read back, and each dispatched kernel runs as C (`cl2c.py` turns the OpenCL C in `shaders/` into C, one fiber per
work-item, `local` memory per work-group). It is slow (seconds per token for an 8B model) but exact enough to check
a new model's conversion against the official checkpoint before it ships.

    sh tools/gpusim/build.sh shaders/dense.cl out/d128 -DHEAD_DIM=128 -DDENSE_SEQ=4096    # flags as pc/build_dense_kernels.py prints them
    out/d128/sim out/d128 <model dir> <comma-separated prompt ids> [tokens to generate] [logits.f32]

Move the model folder's own `kernels.bin` (the GPU build) aside while you run it: the engine prefers that file.
Environment: `SIM_THREADS` (worker threads), `SIM_GPU_MB` (GPU memory, default 4544).
