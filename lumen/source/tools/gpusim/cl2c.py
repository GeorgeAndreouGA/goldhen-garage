"""Turn the GPU kernels (OpenCL C for GCN, shaders/*.cl) into host C for the simulator (tools/gpusim).

    python cl2c.py <top.cl> <out.c> <kernels.bin> [-DNAME=VALUE ...]

Each shader file is rewritten into a mirror folder: `local` arrays become per-worker-thread statics (the work items
of a group are fibers of one thread, see sim_rt.c), other address-space words are dropped, empty register asm goes
away. The top file is then preprocessed, every kernel is found, and a trampoline per kernel unpacks its argument
block (laid out as the compiler lays out the C struct: pointers at 8 bytes, scalars at 4), as chat/engine.c's
args() writes it. kernels.bin gets one 256-byte "program" per kernel that only holds its index.
"""
import re
import struct
import subprocess
import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent


def rewrite(text):
    out = []
    for line in text.split("\n"):
        s = line.strip()
        if re.match(r"local\s", s) and "[" in s and re.search(r";\s*(\\)?\s*(//.*)?$", s) and "(" not in s.split("[")[0]:
            line = re.sub(r"\blocal\s", "static __thread ", line, count=1)
        else:
            line = re.sub(r"\blocal\s", "", line)
        line = re.sub(r"\bglobal\s", "", line)
        line = re.sub(r"\bconstant\s", "const ", line)
        line = re.sub(r"\bkernel\s", "__simk__ ", line)
        line = re.sub(r'__asm__\(""\s*:[^;]*?\)\s*;', ";", line)
        line = line.replace('__asm__("v_mad_i32_i24 %0, %1, %2, %0" : "+v"(acc) : "v"(p), "s"(xs))',
                            "((acc) += sim_i24(p) * sim_i24(xs))")
        out.append(line)
    return "\n".join(out)


def main():
    top, out_c, out_bin = Path(sys.argv[1]).resolve(), Path(sys.argv[2]), Path(sys.argv[3])
    defs = [a for a in sys.argv[4:] if a.startswith("-D")]
    mirror = out_c.parent / (out_c.stem + "_src")
    mirror.mkdir(parents=True, exist_ok=True)
    src_dir = top.parent
    for f in list(src_dir.glob("*.cl")) + list(src_dir.glob("*.h")):
        (mirror / f.name).write_text(rewrite(f.read_text()))
    pre = subprocess.run(["clang-18", "-E", "-P", "-x", "c", "-include", str(HERE / "simcl.h"), *defs,
                          "-I", str(mirror), str(mirror / top.name)], capture_output=True, text=True)
    if pre.returncode:
        sys.exit(pre.stderr)
    code = pre.stdout
    kern, pieces, at = [], [], 0
    def balanced(i):   # index just past the parenthesis that closes the one at i
        d = 0
        for j in range(i, len(code)):
            d += code[j] == "("
            d -= code[j] == ")"
            if d == 0:
                return j + 1
        raise ValueError
    while True:
        i = code.find("__simk__", at)
        if i < 0:
            pieces.append(code[at:])
            break
        pieces.append(code[at:i])
        a = code.index("__attribute__", i)
        a_end = balanced(code.index("(", a))
        attr = code[a:a_end]
        m = re.search(r"reqd_work_group_size\((.*)\)\s*\)\s*\)$", attr, re.S)
        size = int(eval(m.group(1).rsplit(",", 2)[0]))
        m2 = re.match(r"\s*void\s+(\w+)\s*", code[a_end:])
        name = m2.group(1)
        p0 = a_end + m2.end()
        params = code[p0 + 1:balanced(p0) - 1]
        plist = [p.strip() for p in params.split(",") if p.strip()]
        kern.append((name, size, plist))
        at = a_end
    code = "".join(pieces)
    tr = ["\n// ---- trampolines (cl2c.py) ----", "#include <string.h>"]
    for name, size, plist in kern:
        pos, calls, decls = 0, [], []
        for i, p in enumerate(plist):
            typ = re.sub(r"\s*\b\w+$", "", p).strip()   # drop the parameter name
            ptr = "*" in typ
            if ptr:
                pos = (pos + 7) & ~7
                decls.append(f"    {typ} a{i}; memcpy(&a{i}, k + {pos}, 8);")
                pos += 8
            else:
                decls.append(f"    {typ} a{i}; memcpy(&a{i}, k + {pos}, 4);")
                pos += 4
            calls.append(f"a{i}")
        tr.append(f"static void tramp_{name}(const unsigned char* k) {{\n" + "\n".join(decls) +
                  f"\n    {name}({', '.join(calls)});\n}}")
    tr.append("typedef void (*sim_tramp)(const unsigned char*);")
    tr.append("const struct { const char* name; sim_tramp f; unsigned size; } sim_kernels[] = {")
    for name, size, _ in kern:
        tr.append(f'    {{"{name}", tramp_{name}, {size}}},')
    tr.append("};")
    tr.append(f"const int sim_n_kernels = {len(kern)};")
    out_c.write_text(code + "\n".join(tr) + "\n")
    # kernels.bin: "PKRN", n, text size; records name[32], entry, rsrc1, rsrc2, user_sgprs, kernarg_sgpr; text
    recs, text = b"", b""
    for i, (name, _, _) in enumerate(kern):
        recs += struct.pack("<32sIIIII", name.encode()[:31], i * 256, 0, 0, 6, 4)
        text += struct.pack("<II", 0x4B4D4953, i).ljust(256, b"\0")   # "SIMK", index
    out_bin.write_bytes(struct.pack("<4sII", b"PKRN", len(kern), len(text)) + recs + text)
    print(f"{len(kern)} kernels -> {out_c}, {out_bin}")


main()
