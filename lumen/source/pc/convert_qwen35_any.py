"""Any Qwen3.5 text model (0.8B, 2B, 4B, 9B or a fine-tune with the same architecture) -> Lumen's fast layout, in one
pass on an ordinary PC (no Modal, no GPU; about 2.5x the model's bf16 size of RAM at most for the 9B's embedding).

It writes exactly what pc/convert_9b_q4s.py writes for the 9B, but straight from the bf16 checkpoint:
  <name>.bin   [GPU part: final_norm, layers (every matrix q4s, SWAR), lm_head (q4s, rows in vocab_order.npy order)]
               [input embedding rows (q4row, read by the CPU)] [ids: uint32 per lm_head row]
  model.idx    PMQ5 header + records (flags 1 | 2 | 4: own head, CPU embedding, ids record)
  <name>-mtp.bin + mtp.idx   the MTP head for speculative decoding (if the checkpoint has mtp.* tensors)
  model.json   Lumen's model card (name, size, notes) for the model picker

Every matrix is Q4 (pc/q4.py, blocks of 32, fp16 scales); --q3 is not offered here (only the 9B needs it to fit).

Run:  python convert_qwen35_any.py <hf model dir> <out dir> <file name> "<display name>" ["<blurb>"]
The model dir holds config.json, model.safetensors.index.json (or one model.safetensors) and the shards.
"""
import json
import struct
import sys
from pathlib import Path

import numpy as np

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
from q4 import quantize_q4  # noqa: E402

KEEP = np.load(HERE / "vocab_order.npy").astype(np.int64)   # every token id that counts, most frequent first
ND = 32768                                                   # draft rows of the MTP head (as the 9B)
FMT = {"q4": 2, "q8": 1, "q4i": 3, "q4row": 4, "q3i": 5, "q4s": 6, "ids": 7, "q3s": 8}
MAX_SEQ = 8192                                               # MAX_SEQ of shaders/qwen35.cl


# ---- reading bf16 safetensors without torch -------------------------------------------------------------------------
class Checkpoint:
    def __init__(self, d):
        self.d = Path(d)
        self.wmap = {}   # from the shards' own headers (some uploads ship an index that does not match them)
        for shard in sorted(p.name for p in self.d.glob("*.safetensors")):
            self.wmap.update({k: shard for k in self._header(shard)[1] if k != "__metadata__"})
        self.headers = {}

    def _header(self, shard):
        with open(self.d / shard, "rb") as f:
            n = struct.unpack("<Q", f.read(8))[0]
            return 8 + n, json.loads(f.read(n))

    def has(self, name):
        return name in self.wmap

    def get(self, name):
        shard = self.wmap[name]
        if shard not in self.headers:
            self.headers[shard] = (self._header(shard), np.memmap(self.d / shard, np.uint8, "r"))
        (base, h), mm = self.headers[shard]
        e = h[name]
        a, b = e["data_offsets"]
        raw = mm[base + a: base + b]
        if e["dtype"] == "BF16":
            w = (np.frombuffer(raw, np.uint16).astype(np.uint32) << 16).view(np.float32)
        elif e["dtype"] == "F32":
            w = np.frombuffer(raw, np.float32).copy()
        elif e["dtype"] == "F16":
            w = np.frombuffer(raw, np.float16).astype(np.float32)
        else:
            raise ValueError(f"{name}: dtype {e['dtype']}")
        return w.reshape(e["shape"])


# ---- formats (the same as pc/convert_9b_q4s.py) -----------------------------------------------------------------------
def to_q4s(q, d):
    rows, cols = q.shape
    T, nb = rows // 128, cols // 32
    q = q.astype(np.uint32).reshape(T, 2, 64, nb, 8, 4)
    half = q[..., 0] | (q[..., 1] << 4) | (q[..., 2] << 8) | (q[..., 3] << 12)
    words = half[:, 0] | (half[:, 1] << 16)
    words = words.reshape(T, 64, nb, 2, 4).transpose(0, 2, 3, 1, 4)
    d = d.astype(np.float16).view(np.uint16).astype(np.uint32).reshape(T, 2, 64, nb)
    sc = (d[:, 0] | (d[:, 1] << 16)).transpose(0, 2, 1)
    return np.ascontiguousarray(words).tobytes(), np.ascontiguousarray(sc).tobytes()


def from_q4s(wb, sb, rows, cols):
    T, nb = rows // 128, cols // 32
    words = np.frombuffer(wb, np.uint32).reshape(T, nb, 2, 64, 4).transpose(0, 3, 1, 2, 4).reshape(T, 64, nb, 8)
    q = np.zeros((T, 2, 64, nb, 8, 4), np.uint8)
    for h in range(2):
        for i in range(4):
            q[:, h, :, :, :, i] = (words >> (16 * h + 4 * i)) & 15
    sc = np.frombuffer(sb, np.uint32).reshape(T, nb, 64).transpose(0, 2, 1)
    d = np.stack([(sc & 0xFFFF).astype(np.uint16), (sc >> 16).astype(np.uint16)], axis=1).view(np.float16)
    return q.reshape(rows, cols), d.reshape(rows, nb)


def q4_of(w):
    packed, d16 = quantize_q4(w)
    rows = w.shape[0]
    p = packed.reshape(rows, -1, 16)
    return np.concatenate([p & 15, p >> 4], axis=2).reshape(rows, -1), d16


def pad128(q, d):
    p = (-q.shape[0]) % 128
    if p:
        q = np.concatenate([q, np.full((p, q.shape[1]), 8, np.uint8)])
        d = np.concatenate([d, np.full((p, d.shape[1]), 6.2e-5, np.float16)])
    return q, d


def q4s_bytes(w, chunk=8192):
    """float matrix -> q4s (words, scales), rows padded to 128, quantized in chunks (big lm_heads)."""
    ws, ss, rows = [], [], 0
    for r in range(0, w.shape[0], chunk):
        q, d = q4_of(np.ascontiguousarray(w[r:r + chunk], np.float32))
        q, d = pad128(q, d)
        a, b = to_q4s(q, d)
        ws.append(a)
        ss.append(b)
        rows += q.shape[0]
    return b"".join(ws), b"".join(ss), rows


class Writer:
    def __init__(self, path):
        self.f = open(path, "wb")
        self.t = {}

    def put(self, key, wb, sb=b"", **meta):
        off = self.f.tell()
        self.f.write(wb)
        self.f.write(sb)
        self.t[key] = dict(offset=off, size=len(wb) + len(sb), **meta)
        self.f.write(b"\0" * ((-self.f.tell()) % 256))

    def f32(self, key, a):
        a = np.ascontiguousarray(a, np.float32)
        self.put(key, a.tobytes(), cols=int(a.size), n=int(a.size))

    def q4s(self, key, w):
        wb, sb, rows = q4s_bytes(w)
        self.put(key, wb, sb, rows=rows, cols=int(w.shape[1]), scales=len(wb), fmt="q4s")


def main():
    if len(sys.argv) < 5:
        sys.exit(__doc__)
    src, out_dir, name, display = Path(sys.argv[1]), Path(sys.argv[2]), sys.argv[3], sys.argv[4]
    blurb = sys.argv[5] if len(sys.argv) > 5 else ""
    out_dir.mkdir(parents=True, exist_ok=True)
    full_cfg = json.loads((src / "config.json").read_text())
    c = full_cfg.get("text_config", full_cfg)
    assert c.get("model_type") in ("qwen3_5_text", "qwen3_5"), c.get("model_type")
    assert c["head_dim"] == 256 and c["num_attention_heads"] // c["num_key_value_heads"] <= 4, "kernel shape"
    ck = Checkpoint(src)
    P = "model.language_model." if ck.has("model.language_model.embed_tokens.weight") else "model."
    nh, hd = c["num_attention_heads"], c["head_dim"]
    w = Writer(out_dir / f"{name}.bin")

    w.f32("final_norm", 1.0 + ck.get(P + "norm.weight"))
    for i, kind in enumerate(c["layer_types"]):
        p = f"{P}layers.{i}."
        w.f32(f"{i}.attn_norm", 1.0 + ck.get(p + "input_layernorm.weight"))
        w.f32(f"{i}.mlp_norm", 1.0 + ck.get(p + "post_attention_layernorm.weight"))
        if kind == "full_attention":
            a = p + "self_attn."
            w.f32(f"{i}.q_norm", 1.0 + ck.get(a + "q_norm.weight"))
            w.f32(f"{i}.k_norm", 1.0 + ck.get(a + "k_norm.weight"))
            qg = ck.get(a + "q_proj.weight").reshape(nh, 2, hd, -1)       # per head: [query | gate]
            q, gate = qg[:, 0].reshape(nh * hd, -1), qg[:, 1].reshape(nh * hd, -1)
            w.q4s(f"{i}.wqkv", np.concatenate([q, ck.get(a + "k_proj.weight"), ck.get(a + "v_proj.weight"), gate]))
            w.q4s(f"{i}.wo", ck.get(a + "o_proj.weight"))
        else:
            a = p + "linear_attn."
            w.q4s(f"{i}.w_in", np.concatenate([ck.get(a + "in_proj_qkv.weight"), ck.get(a + "in_proj_z.weight"),
                                               ck.get(a + "in_proj_b.weight"), ck.get(a + "in_proj_a.weight")]))
            w.f32(f"{i}.conv", ck.get(a + "conv1d.weight").reshape(-1, c["linear_conv_kernel_dim"]))
            w.f32(f"{i}.A", -np.exp(ck.get(a + "A_log")))
            w.f32(f"{i}.dt_bias", ck.get(a + "dt_bias"))
            w.f32(f"{i}.gnorm", ck.get(a + "norm.weight"))
            w.q4s(f"{i}.wout", ck.get(a + "out_proj.weight"))
        w.q4s(f"{i}.wgu", np.concatenate([ck.get(p + "mlp.gate_proj.weight"), ck.get(p + "mlp.up_proj.weight")]))
        w.q4s(f"{i}.wdown", ck.get(p + "mlp.down_proj.weight"))
        print(f"layer {i:2d} ({kind}) {w.f.tell() / 2**20:7.0f} MiB", flush=True)

    emb = ck.get(P + "embed_tokens.weight")
    tied = not ck.has("lm_head.weight")
    head = emb if tied else ck.get("lm_head.weight")
    keep = KEEP[KEEP < head.shape[0]]
    wb, sb, rows = q4s_bytes(head[keep])
    w.put("lm_head", wb, sb, rows=rows, cols=int(head.shape[1]), scales=len(wb), fmt="q4s", vocab=len(keep))
    del head
    print(f"lm_head {rows} rows ({'tied' if tied else 'own'})", flush=True)
    gpu_size = (w.f.tell() + 4095) // 4096 * 4096
    w.f.write(b"\0" * (gpu_size - w.f.tell()))
    rows_e, cols = emb.shape
    rowbytes = cols // 2 + cols // 32 * 2
    start = w.f.tell()
    for r0 in range(0, rows_e, 8192):
        packed, d16 = quantize_q4(np.ascontiguousarray(emb[r0:r0 + 8192], np.float32))
        w.f.write(np.concatenate([packed, d16.view(np.uint8)], axis=1).tobytes())
    w.t["embed"] = dict(offset=start, size=rows_e * rowbytes, rows=rows_e, cols=cols, scales=cols // 2,
                        rowbytes=rowbytes, fmt="q4row")
    w.f.write(b"\0" * ((-w.f.tell()) % 256))
    ids = keep.astype(np.uint32).tobytes()
    w.t["ids"] = dict(offset=w.f.tell(), size=len(ids), rows=len(keep), cols=1, scales=0, fmt="ids")
    w.f.write(ids)
    size = w.f.tell()
    w.f.close()
    write_index(out_dir, name, c, w.t, gpu_size, len(keep))
    print(f"{name}.bin: {size / 2**20:.0f} MiB, GPU part {gpu_size / 2**20:.0f} MiB", flush=True)

    has_mtp = ck.has("mtp.fc.weight")
    if has_mtp:
        mtp_size = mtp(ck, c, emb, keep, out_dir, name)
    card = dict(name=display, file=f"{name}.bin", blurb=blurb, params=param_count(c, emb.shape),
                bytes=size + (mtp_size if has_mtp else 0), gpu_mib=gpu_size >> 20, layers=c["num_hidden_layers"],
                hidden=c["hidden_size"], spec=has_mtp, think=True, source=src.name)
    (out_dir / "model.json").write_text(json.dumps(card, indent=1))
    print("model.json:", card)


def param_count(c, emb_shape):
    return 0   # (set by hand in model.json: the converter does not count every tensor)


def write_index(out_dir, name, c, t, gpu_size, vocab):
    order, mask = ["embed", "final_norm"], 0
    for i, kind in enumerate(c["layer_types"]):
        full = kind == "full_attention"
        mask |= full << i
        mixer = ("q_norm", "k_norm", "wqkv", "wo") if full else ("w_in", "conv", "A", "dt_bias", "gnorm", "wout")
        order += [f"{i}.{k}" for k in ("attn_norm", "mlp_norm", *mixer, "wgu", "wdown")]
    order += ["lm_head", "ids"]
    rp = c.get("rope_parameters") or {"rope_theta": c.get("rope_theta", 1e7),
                                      "partial_rotary_factor": c.get("partial_rotary_factor", 0.25)}
    rope_dim = int(c["head_dim"] * rp.get("partial_rotary_factor", 1.0))
    path = f"/data/{name}.bin".encode()
    head = struct.pack("<4s10I2f128sQI", b"PMQ5", c["num_hidden_layers"], c["hidden_size"], c["intermediate_size"],
                       c["num_attention_heads"], c["num_key_value_heads"], c["head_dim"], vocab,
                       MAX_SEQ, 248046, 248044, c["rms_norm_eps"], rp["rope_theta"], path, gpu_size, len(order))
    head += struct.pack("<8I", c["linear_num_key_heads"], c["linear_num_value_heads"], c["linear_key_head_dim"],
                        c["linear_value_head_dim"], rope_dim, mask, 248045, 1 | 2 | 4)
    recs = []
    for k in order:
        e = t[k]
        recs.append(struct.pack("<QQIIQI", e["offset"], e["size"], e.get("rows", 0), e.get("cols", 0),
                                e.get("scales", 0), FMT.get(e.get("fmt"), 0)))
    (out_dir / "model.idx").write_bytes(head + b"".join(recs))


MTP_ORDER = ["pre_e", "pre_h", "fc", "attn_norm", "mlp_norm", "q_norm", "k_norm", "wqkv", "wo", "wgu", "wdown", "norm"]


def mtp(ck, c, emb, keep, out_dir, name):
    nh, hd = c["num_attention_heads"], c["head_dim"]
    mname = f"{name}-mtp"
    out = open(out_dir / f"{mname}.bin", "wb")
    recs = {}

    def put(key, data, rows=0, cols=0, scales=0, fmt=0):
        off = out.tell()
        out.write(data)
        recs[key] = (off, len(data), rows, cols, scales, fmt)
        out.write(b"\0" * ((-out.tell()) % 256))

    def f32(key, a):
        put(key, np.ascontiguousarray(a, np.float32).tobytes(), cols=a.size)

    def q4s(key, a):
        wb, sb, rows = q4s_bytes(a)
        put(key, wb + sb, rows=rows, cols=a.shape[1], scales=len(wb), fmt=6)

    P = "mtp."
    f32("pre_e", 1.0 + ck.get(P + "pre_fc_norm_embedding.weight"))
    f32("pre_h", 1.0 + ck.get(P + "pre_fc_norm_hidden.weight"))
    q4s("fc", ck.get(P + "fc.weight"))
    L = P + "layers.0."
    f32("attn_norm", 1.0 + ck.get(L + "input_layernorm.weight"))
    f32("mlp_norm", 1.0 + ck.get(L + "post_attention_layernorm.weight"))
    f32("q_norm", 1.0 + ck.get(L + "self_attn.q_norm.weight"))
    f32("k_norm", 1.0 + ck.get(L + "self_attn.k_norm.weight"))
    qg = ck.get(L + "self_attn.q_proj.weight").reshape(nh, 2, hd, -1)
    q, gate = qg[:, 0].reshape(nh * hd, -1), qg[:, 1].reshape(nh * hd, -1)
    q4s("wqkv", np.concatenate([q, ck.get(L + "self_attn.k_proj.weight"), ck.get(L + "self_attn.v_proj.weight"), gate]))
    q4s("wo", ck.get(L + "self_attn.o_proj.weight"))
    q4s("wgu", np.concatenate([ck.get(L + "mlp.gate_proj.weight"), ck.get(L + "mlp.up_proj.weight")]))
    q4s("wdown", ck.get(L + "mlp.down_proj.weight"))
    f32("norm", 1.0 + ck.get(P + "norm.weight"))
    wsize = out.tell()
    nd = min(ND, len(keep))
    for r0 in range(0, nd, 8192):   # the draft rows' input embeddings (q4row), in lm_head row order
        rows = emb[keep[r0:min(nd, r0 + 8192)]]
        packed, d16 = quantize_q4(np.ascontiguousarray(rows, np.float32))
        out.write(np.concatenate([packed, d16.view(np.uint8)], axis=1).tobytes())
    tsize = out.tell() - wsize
    out.close()
    path = f"/data/{mname}.bin".encode()
    head = struct.pack("<4sI128sQQI", b"PMTP", nd, path, wsize, tsize, len(MTP_ORDER))
    body = b"".join(struct.pack("<QQIIQI", *recs[k]) for k in MTP_ORDER)
    (out_dir / "mtp.idx").write_bytes(head + body)
    print(f"{mname}.bin: {wsize / 2**20:.1f} MiB + draft table {tsize / 2**20:.1f} MiB", flush=True)
    return wsize + tsize


if __name__ == "__main__":
    main()
