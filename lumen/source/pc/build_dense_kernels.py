"""The GPU kernels of a dense model (shaders/dense.cl), built for its shape, into its folder as kernels.bin.

Reads the folder's model.idx (pc/convert_dense.py): heads of 128 or 256, the context, RMS norm on q and k or not
(Llama 3), Gemma's sliding window. The app uses a model folder's own kernels.bin instead of assets/kernels.bin.

    python build_dense_kernels.py <model dir>        (GARLIC_TOOLCHAIN as for build.py)
"""
import struct
import subprocess
import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
from gpu import CLANG, SHADERS, Kernel, elf_symbols  # noqa: E402


def defines(model_dir):
    d = (Path(model_dir) / "model.idx").read_bytes()
    assert d[:4] == b"PMD3", "not a dense model (pc/convert_dense.py)"
    v = struct.unpack_from("<10I", d, 4)
    head_dim, max_seq = v[5], v[7]
    rope_dim, flags, window, lm_lo, _scale, _bos, lm_hi, _ = struct.unpack_from("<4IfI2I", d, 192)
    out = [f"-DHEAD_DIM={head_dim}", f"-DDENSE_SEQ={max_seq}"]
    if not flags & 8:
        out.append("-DATTN_NO_QK_NORM")
    if lm_lo or lm_hi:
        out.append(f"-DLOCAL_SEQ={window}")
    return out


def build(model_dir):
    model_dir = Path(model_dir)
    obj = model_dir / "dense.o"
    flags = defines(model_dir)
    subprocess.run(CLANG + flags + ["-c", str(SHADERS / "dense.cl"), "-o", str(obj)], check=True)
    syms, sections = elf_symbols(obj.read_bytes())
    text = sections[".text"]
    recs = []
    for sym, (sec, value, _size) in sorted(syms.items()):
        if sym.endswith(".kd"):
            name = sym[:-3]
            entry = syms[name][1]
            assert entry % 256 == 0, name
            assert len(name) < 32, name
            k = Kernel(name, entry, sections[sec][value: value + 64])
            recs.append(struct.pack("<32sIIIII", name.encode(), entry, k.rsrc1, k.rsrc2, k.user_sgprs, k.kernarg_sgpr))
    data = struct.pack("<4sII", b"PKRN", len(recs), len(text)) + b"".join(recs) + text
    (model_dir / "kernels.bin").write_bytes(data)
    obj.unlink()
    print(f"{model_dir / 'kernels.bin'}: {len(recs)} kernels ({' '.join(flags)}), {len(text)} bytes of code")


if __name__ == "__main__":
    build(sys.argv[1])
