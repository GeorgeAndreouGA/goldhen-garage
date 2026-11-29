"""A dense transformer (Llama 3, Qwen3 / DeepSeek-R1-0528-Qwen3, Gemma 3) -> Lumen's layout, on an ordinary PC.

Lumen 1.20 runs these with the "dense" path of chat/engine.c (step_dense / prefill_dense) and a kernel set built for
the model's head size (shaders/dense.cl, compiled by build_dense_kernels.py into the model's folder):

  <name>.bin    [GPU part: final_norm, rope frequencies, layers (every matrix q4s; gate/up q3s with --q3gu),
                 lm_head (q4s, every token)] [input embedding rows (q4row, read by the CPU)]
  model.idx     PMD3 header + records
  tokenizer.bin the model's own tokenizer (PTOK, pc/export_tokenizer.py)
  model.json    Lumen's model card (name, size, chat template, notes)

PMD3 header: as PMQ5 ("<4s10I2f128sQI": layers, hidden, inter, heads, kv heads, head dim, vocab, max_seq, eos, eos2,
eps, rope theta, weights path, GPU bytes, records), then "<4IfI2I": rope_dim, flags, window, local_mask (layers
0..31), attention scale, bos, local_mask (layers 32..63), 0. flags: 2 embedding on the CPU, 8 RMS norm on q and k, 16 Gemma (norms after attention and
MLP too, GELU-tanh MLP). Records: embed, final_norm, rope_freqs, rope_freqs_local, then per layer attn_norm, mlp_norm,
q_norm, k_norm, wqkv, wo, wgu, wdown (+ post_attn_norm, post_mlp_norm with flag 16), then lm_head.
Layers with bit i of local_mask set are sliding-window layers: they keep only the last `window` positions (a ring)
and use the local rope frequencies.

Run:  python convert_dense.py <hf model dir> <out dir> <file name> "<display name>" --ctx=4096 [--q3gu] [--blurb=...] [--params=<millions>]
"""
import json
import struct
import sys
from pathlib import Path

import numpy as np

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
from q4 import quantize_q4  # noqa: E402
from q3 import quantize_q3  # noqa: E402
from convert_qwen35_any import Checkpoint, q4s_bytes, pad128, Writer  # noqa: E402

FMT = {"q4": 2, "q8": 1, "q4i": 3, "q4row": 4, "q3i": 5, "q4s": 6, "ids": 7, "q3s": 8}


def to_q3s(q, d):
    """q [rows, cols] in 0..7, d [rows, nb] fp16 -> q3s words and scales (as pc/convert_9b_q4s.py)."""
    rows, cols = q.shape
    T, nb = rows // 128, cols // 32
    q = q.astype(np.uint32).reshape(T, 2, 64, nb, 32)
    w = np.zeros((T, 64, nb, 6), np.uint32)
    for h in range(2):
        for k in range(6):
            for i in range(5):
                w[..., k] |= q[:, h, :, :, 5 * k + i] << (16 * h + 3 * i)
        for j in range(3):
            w[..., j] |= ((q[:, h, :, :, 30] >> j) & 1) << (16 * h + 15)
            w[..., 3 + j] |= ((q[:, h, :, :, 31] >> j) & 1) << (16 * h + 15)
    run0 = w[..., :4].transpose(0, 2, 1, 3)
    run1 = w[..., 4:].transpose(0, 2, 1, 3)
    words = np.concatenate([run0.reshape(T, nb, 256), run1.reshape(T, nb, 128)], axis=2)
    dd = d.astype(np.float16).view(np.uint16).astype(np.uint32).reshape(T, 2, 64, nb)
    sc = (dd[:, 0] | (dd[:, 1] << 16)).transpose(0, 2, 1)
    return np.ascontiguousarray(words).tobytes(), np.ascontiguousarray(sc).tobytes()


def q3s_bytes(w, chunk=8192):
    ws, ss, rows = [], [], 0
    for r in range(0, w.shape[0], chunk):
        q, d = quantize_q3(np.ascontiguousarray(w[r:r + chunk], np.float32))
        p = (-q.shape[0]) % 128
        if p:
            q = np.concatenate([q, np.full((p, q.shape[1]), 4, np.uint8)])     # (q - 4) * d = 0
            d = np.concatenate([d, np.full((p, d.shape[1]), 6.2e-5, np.float16)])
        a, b = to_q3s(q, d)
        ws.append(a)
        ss.append(b)
        rows += q.shape[0]
    return b"".join(ws), b"".join(ss), rows


def arg(name, default=None):
    for a in sys.argv:
        if a.startswith(f"--{name}="):
            return a.split("=", 1)[1]
    return default


YARN_AF = [1.0]   # YaRN scales cos/sin, so q.k by its square (folded into the attention scale)


def rope_inv_freq(c, hd, local=False):
    """The model's RoPE inverse frequencies [hd / 2], with its scaling (Llama 3, linear) as transformers does."""
    rp = c.get("rope_parameters") or c.get("rope_scaling") or {}
    if isinstance(rp, dict) and ("full_attention" in rp or "sliding_attention" in rp):   # (transformers 5: per type)
        rp = rp.get("sliding_attention" if local else "full_attention") or {}
    elif local:   # (older configs: the scaling is for the global layers; Gemma 3's local ones use plain RoPE)
        rp = {}
    theta = rp.get("rope_theta") or c.get("rope_theta", 10000.0)
    if local:
        theta = rp.get("rope_theta") or c.get("rope_local_base_freq", 10000.0)
    inv = 1.0 / (theta ** (np.arange(0, hd, 2, dtype=np.float64) / hd))
    kind = rp.get("rope_type") or rp.get("type") or "default"
    if kind == "linear":
        inv = inv / rp["factor"]
    elif kind == "llama3":
        f, lo, hi, old = rp["factor"], rp["low_freq_factor"], rp["high_freq_factor"], rp["original_max_position_embeddings"]
        wl = 2 * np.pi / inv
        lo_wl, hi_wl = old / lo, old / hi
        out = np.where(wl > lo_wl, inv / f, inv)
        smooth = (old / wl - lo) / (hi - lo)
        mid = (1 - smooth) * out / f + smooth * out
        inv = np.where((wl >= hi_wl) & (wl <= lo_wl), mid, out)
    elif kind == "yarn":   # as transformers: ramp between interpolated and extrapolated, cos/sin times attention_factor
        f, old = rp["factor"], rp["original_max_position_embeddings"]
        af = rp.get("attention_factor") or (0.1 * np.log(f) + 1.0 if f > 1 else 1.0)
        bf, bs = rp.get("beta_fast") or 32, rp.get("beta_slow") or 1
        cdim = lambda r: hd * np.log(old / (r * 2 * np.pi)) / (2 * np.log(theta))
        lo, hi = max(np.floor(cdim(bf)), 0), min(np.ceil(cdim(bs)), hd - 1)
        if lo == hi:
            hi += 0.001
        ramp = np.clip((np.arange(hd // 2, dtype=np.float64) - lo) / (hi - lo), 0, 1)
        ex = 1 - ramp
        inv = (inv / f) * (1 - ex) + inv * ex
        YARN_AF[0] = float(af)
    elif kind != "default":
        raise ValueError(f"rope type {kind}")
    return inv.astype(np.float32), float(theta)


def main():
    if len(sys.argv) < 5:
        sys.exit(__doc__)
    src, out_dir, name, display = Path(sys.argv[1]), Path(sys.argv[2]), sys.argv[3], sys.argv[4]
    ctx, q3gu, blurb = int(arg("ctx", "4096")), "--q3gu" in sys.argv, arg("blurb", "")
    out_dir.mkdir(parents=True, exist_ok=True)
    full = json.loads((src / "config.json").read_text())
    c = full.get("text_config", full)
    mt = c.get("model_type", full.get("model_type"))
    gemma = mt.startswith("gemma3")
    family = "gemma" if gemma else "qwen3" if mt == "qwen3" else "llama" if mt == "llama" else None
    if not family:
        sys.exit(f"model type {mt} is not supported")
    nh, nkv, H = c["num_attention_heads"], c["num_key_value_heads"], c["hidden_size"]
    hd = c.get("head_dim") or H // nh
    assert hd in (128, 256), f"head dim {hd}: the dense kernels have heads of 128 or 256"
    assert nh % nkv == 0 and nh // nkv <= 4, "at most 4 q heads per kv head (shaders/attn.h GQ_MAX)"
    ck = Checkpoint(src)
    P = next(p for p in ("model.language_model.", "language_model.model.", "model.") if ck.has(p + "embed_tokens.weight"))
    L = c["num_hidden_layers"]
    qk_norm = ck.has(P + "layers.0.self_attn.q_norm.weight")
    norm1 = (lambda a: 1.0 + a) if gemma else (lambda a: a)   # Gemma's RMS norms scale by 1 + w
    types = c.get("layer_types") or ["full_attention"] * L
    if gemma and not c.get("layer_types"):
        pat = c.get("sliding_window_pattern", 6)
        types = ["full_attention" if (i + 1) % pat == 0 else "sliding_attention" for i in range(L)]
    local_mask = sum(1 << i for i, t in enumerate(types) if t == "sliding_attention")
    window = c.get("sliding_window") or 0 if local_mask else 0
    if local_mask:
        window = min(window, ctx)
        assert window % 64 == 0
    w = Writer(out_dir / f"{name}.bin")
    w.f32("final_norm", norm1(ck.get(P + "norm.weight")))
    inv_g, theta = rope_inv_freq(c, hd)
    inv_l, _ = rope_inv_freq(c, hd, local=True) if local_mask else (inv_g, theta)
    w.f32("rope_freqs", inv_g)
    w.f32("rope_freqs_local", inv_l)
    one = np.ones(hd, np.float32)
    for i in range(L):
        p = f"{P}layers.{i}."
        a = p + "self_attn."
        w.f32(f"{i}.attn_norm", norm1(ck.get(p + "input_layernorm.weight")))
        w.f32(f"{i}.mlp_norm", norm1(ck.get(p + ("pre_feedforward_layernorm.weight" if gemma
                                                    else "post_attention_layernorm.weight"))))
        w.f32(f"{i}.q_norm", norm1(ck.get(a + "q_norm.weight")) if qk_norm else one)
        w.f32(f"{i}.k_norm", norm1(ck.get(a + "k_norm.weight")) if qk_norm else one)
        assert not ck.has(a + "q_proj.bias"), "attention biases are not supported"
        w.q4s(f"{i}.wqkv", np.concatenate([ck.get(a + "q_proj.weight"), ck.get(a + "k_proj.weight"),
                                           ck.get(a + "v_proj.weight")]))
        w.q4s(f"{i}.wo", ck.get(a + "o_proj.weight"))
        gu = np.concatenate([ck.get(p + "mlp.gate_proj.weight"), ck.get(p + "mlp.up_proj.weight")])
        if q3gu:
            wb, sb, rows = q3s_bytes(gu)
            w.put(f"{i}.wgu", wb, sb, rows=rows, cols=int(gu.shape[1]), scales=len(wb), fmt="q3s")
        else:
            w.q4s(f"{i}.wgu", gu)
        del gu
        w.q4s(f"{i}.wdown", ck.get(p + "mlp.down_proj.weight"))
        if gemma:
            w.f32(f"{i}.post_attn_norm", norm1(ck.get(p + "post_attention_layernorm.weight")))
            w.f32(f"{i}.post_mlp_norm", norm1(ck.get(p + "post_feedforward_layernorm.weight")))
        print(f"layer {i:2d} {types[i]:18s} {w.f.tell() / 2**20:7.0f} MiB", flush=True)

    emb = ck.get(P + "embed_tokens.weight")
    head = ck.get("lm_head.weight") if ck.has("lm_head.weight") else emb
    vocab = int(c["vocab_size"])
    head = head[:vocab]
    wb, sb, rows = q4s_bytes(head)
    w.put("lm_head", wb, sb, rows=rows, cols=int(head.shape[1]), scales=len(wb), fmt="q4s", vocab=vocab)
    del head
    gpu_size = (w.f.tell() + 4095) // 4096 * 4096
    w.f.write(b"\0" * (gpu_size - w.f.tell()))
    if gemma:   # Gemma scales the input embedding by sqrt(hidden), rounded to bf16 as the model computes it
        scale = np.float32(np.sqrt(H))
        scale = ((np.array([scale], np.float32).view(np.uint32) + 0x8000) & 0xFFFF0000).view(np.float32)[0]
    rows_e, cols = emb.shape
    rowbytes = cols // 2 + cols // 32 * 2
    start = w.f.tell()
    for r0 in range(0, rows_e, 8192):
        blk = np.ascontiguousarray(emb[r0:r0 + 8192], np.float32)
        if gemma:
            blk = blk * scale
        packed, d16 = quantize_q4(blk)
        w.f.write(np.concatenate([packed, d16.view(np.uint8)], axis=1).tobytes())
    w.t["embed"] = dict(offset=start, size=rows_e * rowbytes, rows=rows_e, cols=cols, scales=cols // 2,
                        rowbytes=rowbytes, fmt="q4row")
    size = w.f.tell()
    w.f.close()

    gen = json.loads((src / "generation_config.json").read_text()) if (src / "generation_config.json").exists() else {}
    eos = gen.get("eos_token_id", c.get("eos_token_id"))
    eos = eos if isinstance(eos, list) else [eos]
    tcfg = json.loads((src / "tokenizer_config.json").read_text()) if (src / "tokenizer_config.json").exists() else {}
    eos_name = tcfg.get("eos_token")
    eos_name = eos_name.get("content") if isinstance(eos_name, dict) else eos_name
    tj = json.loads((src / "tokenizer.json").read_text(encoding="utf-8"))
    added = {a["content"]: a["id"] for a in tj["added_tokens"]}
    if gemma and "<end_of_turn>" in added and added["<end_of_turn>"] not in eos:
        eos = [added["<end_of_turn>"]] + eos
    if eos_name in added:   # the chat's end-of-turn token first (Llama 3: <|eot_id|>), then the others
        eos = [added[eos_name]] + [x for x in eos if x != added[eos_name]]
    eos = [int(x) for x in eos if x is not None] + [0xFFFFFFFF, 0xFFFFFFFF]
    bos = gen.get("bos_token_id", c.get("bos_token_id"))
    bos = int(bos) if bos is not None and family != "qwen3" else 0xFFFFFFFF
    if "<｜begin▁of▁sentence｜>" in added:
        bos = added["<｜begin▁of▁sentence｜>"]
    scale = (c.get("query_pre_attn_scalar") or hd) ** -0.5 * YARN_AF[0] ** 2
    flags = 2 | (8 if qk_norm else 0) | (16 if gemma else 0)
    order = ["embed", "final_norm", "rope_freqs", "rope_freqs_local"]
    for i in range(L):
        order += [f"{i}.{k}" for k in ("attn_norm", "mlp_norm", "q_norm", "k_norm", "wqkv", "wo", "wgu", "wdown")]
        if gemma:
            order += [f"{i}.post_attn_norm", f"{i}.post_mlp_norm"]
    order += ["lm_head"]
    path = f"/data/{name}.bin".encode()
    hdr = struct.pack("<4s10I2f128sQI", b"PMD3", L, H, c["intermediate_size"], nh, nkv, hd, vocab, ctx, eos[0], eos[1],
                      c["rms_norm_eps"], theta, path, gpu_size, len(order))
    hdr += struct.pack("<4IfI2I", hd, flags, window, local_mask & 0xFFFFFFFF, scale, bos, local_mask >> 32, 0)
    recs = []
    for k in order:
        e = w.t[k]
        recs.append(struct.pack("<QQIIQI", e["offset"], e["size"], e.get("rows", 0), e.get("cols", 0),
                                e.get("scales", 0), FMT.get(e.get("fmt"), 0)))
    (out_dir / "model.idx").write_bytes(hdr + b"".join(recs))

    sys.path.insert(0, str(HERE))
    from export_tokenizer import export_tokenizer   # noqa: E402
    export_tokenizer(src, out_dir / "tokenizer.bin")
    template = {"gemma": "gemma", "llama": "llama3"}.get(family) or ("deepseek" if "<｜User｜>" in added else "chatml")
    think = template == "deepseek" or "<think>" in added and family == "qwen3"
    card = dict(name=display, file=f"{name}.bin", blurb=blurb, params=int(arg("params", "0")), bytes=size, gpu_mib=gpu_size >> 20,
                layers=L, hidden=H, spec=False, think=bool(think), source=src.name, family=family, template=template,
                ctx=ctx, arch="dense", head_dim=hd)
    (out_dir / "model.json").write_text(json.dumps(card, indent=1))
    print(f"{name}.bin: {size / 2**20:.0f} MiB, GPU part {gpu_size / 2**20:.0f} MiB; eos {eos[:2]}, bos {bos}; "
          f"{bin(local_mask).count('1')} sliding layers (window {window})")
    print("model.json:", card)


if __name__ == "__main__":
    main()
