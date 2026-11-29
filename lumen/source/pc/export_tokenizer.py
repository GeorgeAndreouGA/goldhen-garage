"""A Hugging Face tokenizer.json -> Lumen's tokenizer.bin (chat/tokenizer.c).

Byte-level BPE (Qwen, Llama 3, DeepSeek) as pc/export_chat.py writes it, or SentencePiece-style BPE (Gemma: spaces
as U+2581, merges over characters, unknown characters as <0xNN> byte tokens). "PTK2" header: n_vocab, n_merges,
flags (1 numbers in runs of up to 3 digits, Llama 3; 2 SentencePiece; 4 a pre-token that is a whole vocabulary entry
is taken as it is, "ignore_merges"); then the 256 byte token ids, the tokens (special flag, length, raw bytes) and the
merges (a, b, merged), in rank order.

    python export_tokenizer.py <model dir with tokenizer.json> <out tokenizer.bin>
"""
import json
import struct
import sys
from pathlib import Path


def bytes_to_unicode():
    bs = list(range(ord("!"), ord("~") + 1)) + list(range(ord("¡"), ord("¬") + 1)) + list(range(ord("®"), ord("ÿ") + 1))
    cs = bs[:]
    n = 0
    for b in range(256):
        if b not in bs:
            bs.append(b)
            cs.append(256 + n)
            n += 1
    return {chr(c): b for b, c in zip(bs, cs)}


def export_tokenizer(model_dir, out):
    tj = json.loads((Path(model_dir) / "tokenizer.json").read_text(encoding="utf-8"))
    m = tj["model"]
    assert m["type"] == "BPE", m["type"]
    vocab, merges = m["vocab"], m["merges"]
    sp = bool(m.get("byte_fallback")) or (tj.get("normalizer") or {}).get("content") == "▁"
    pre = json.dumps(tj.get("pre_tokenizer"))
    flags = (1 if "\\\\p{N}{1,3}" in pre else 0) | (2 if sp else 0) | (4 if m.get("ignore_merges") else 0)
    n = max(max(vocab.values()), max((a["id"] for a in tj["added_tokens"]), default=0)) + 1
    raw = [b""] * n
    special = [0] * n
    if sp:
        byte_id = [0] * 256
        for tok, i in vocab.items():
            if len(tok) == 6 and tok.startswith("<0x") and tok.endswith(">"):
                b = int(tok[3:5], 16)
                byte_id[b] = i
                raw[i] = bytes([b])
            else:
                raw[i] = tok.replace("▁", " ").encode()
    else:
        dec = bytes_to_unicode()
        for tok, i in vocab.items():
            raw[i] = bytes(dec[ch] for ch in tok)
        byte_id = [vocab[next(ch for ch, b in dec.items() if b == x)] for x in range(256)]
    for a in tj["added_tokens"]:
        if a.get("special", True) or a["id"] not in vocab:
            raw[a["id"]] = a["content"].encode()
            special[a["id"]] = 1 if a.get("special", True) else 0
    mrec = []
    for mg in merges:
        a, b = mg.split(" ") if isinstance(mg, str) else mg
        if a + b in vocab:
            mrec.append(struct.pack("<III", vocab[a], vocab[b], vocab[a + b]))
    data = struct.pack("<4sIII", b"PTK2", n, len(mrec), flags) + struct.pack("<256I", *byte_id)
    data += b"".join(struct.pack("<BH", special[i], len(r)) + r for i, r in enumerate(raw))
    data += b"".join(mrec)
    Path(out).write_bytes(data)
    print(f"tokenizer.bin: {n} tokens, {len(mrec)} merges, flags {flags}")


if __name__ == "__main__":
    export_tokenizer(sys.argv[1], sys.argv[2])
