"""Lumen's second voice, "Airy": a soft, breathy female voice cloned from a public-domain LibriVox recording
(Arielle Lipshaw, "Mary Frances Knitting and Crocheting Book", chapter 1, 75-89 s), softened before cloning
(high-pass 120 Hz, low-pass 7 kHz, gentle compression, 0.92x tempo). Writes:
  chat/assets/t3_prefix_airy.bin   "PT3P" with one block ("en", used for every language): T3's 34 conditioning
                                   rows (speaker + perceiver + emotion) at exaggeration 0.25, fp16
  chat/assets/s3g_voice_airy.bin   "PS3V" like s3g_voice.bin: prompt tokens, prompt mel [2P][80],
                                   spk = affine(normalize(x-vector)) of the Turbo meanflow decoder, then a gain (f32)

Run (needs torch + chatterbox-tts): python pc/export_airy_voice.py <reference.wav>
"""
import struct
import sys
from pathlib import Path

import numpy as np
import torch
from safetensors import safe_open

ROOT = Path(__file__).resolve().parent.parent
ASSETS = ROOT / "chat" / "assets"
TURBO = ROOT / "models" / "chatterbox" / "hf_turbo" / "s3gen_meanflow.safetensors"
EXAGGERATION = 0.25
GAIN = 1.0


def main(ref):
    from chatterbox.mtl_tts import ChatterboxMultilingualTTS
    m = ChatterboxMultilingualTTS.from_pretrained(device="cpu")
    # the built-in voice through the same steps, to compare with the shipped files
    builtin_t3 = m.conds.t3
    m.prepare_conditionals(ref, exaggeration=EXAGGERATION)
    with torch.inference_mode():
        pre = m.t3.prepare_conditioning(m.conds.t3)[0].float().numpy()
        pre_b = m.t3.prepare_conditioning(builtin_t3)[0].float().numpy()
    assert pre.shape == (34, 1024), pre.shape
    shipped = np.frombuffer((ASSETS / "t3_prefix.bin").read_bytes()[8 + 4 * 0:], np.uint8)
    d = (ASSETS / "t3_prefix.bin").read_bytes()
    n = struct.unpack("<I", d[4:8])[0]
    langs = [d[8 + 4 * i:12 + 4 * i].rstrip(b"\0").decode() for i in range(n)]
    en = langs.index("en") if "en" in langs else 0
    blk = np.frombuffer(d, np.float16, 34 * 1024, 8 + 4 * n + en * 34 * 2048).astype(np.float32).reshape(34, 1024)
    print("prefix blocks", langs, "| built-in (PC) vs shipped en block: max diff %.4f, rms %.4f vs %.4f"
          % (np.abs(pre_b - blk).max(), np.sqrt((pre_b ** 2).mean()), np.sqrt((blk ** 2).mean())))
    print("airy prefix rms %.4f" % np.sqrt((pre ** 2).mean()))
    (ASSETS / "t3_prefix_airy.bin").write_bytes(struct.pack("<4sI", b"PT3P", 1) + b"en\0\0" +
                                                 pre.astype(np.float16).tobytes())

    g = m.conds.gen
    tok = g["prompt_token"][0].numpy().astype(np.int32)
    mel = g["prompt_feat"][0].detach().numpy().astype(np.float32)
    xv = g["embedding"][0].detach().numpy().astype(np.float32)
    with safe_open(str(TURBO), "np") as f:
        w, b = f.get_tensor("flow.spk_embed_affine_layer.weight"), f.get_tensor("flow.spk_embed_affine_layer.bias")
    spk = (w.astype(np.float32) @ (xv / max(np.linalg.norm(xv), 1e-12)) + b).astype(np.float32)
    assert 2 * len(tok) <= mel.shape[0] <= 2 * len(tok) + 1, mel.shape
    mel = np.ascontiguousarray(mel[: 2 * len(tok)])
    vb = struct.pack("<4sII", b"PS3V", len(tok), mel.shape[0]) + tok.tobytes() + mel.tobytes() + spk.tobytes()
    (ASSETS / "s3g_voice_airy.bin").write_bytes(vb + struct.pack("<f", GAIN))
    sv = (ASSETS / "s3g_voice.bin").read_bytes()
    np0, nm0 = struct.unpack("<II", sv[4:12])
    spk0 = np.frombuffer(sv, np.float32, 80, 12 + np0 * 4 + nm0 * 320)
    print(f"s3g_voice_airy.bin: {len(tok)} prompt tokens ({len(tok) / 25:.2f} s), {mel.shape[0]} frames; "
          f"spk norm {np.linalg.norm(spk):.3f} (built-in {np.linalg.norm(spk0):.3f}); mel mean {mel.mean():.3f}")


if __name__ == "__main__":
    main(sys.argv[1])
