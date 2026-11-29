"""Build Lumen (a fork of Garlic LLM) as a fake PKG with the OpenOrbis toolchain (see build.py).

Run: python build_chat.py                           -> build/lumen/IV0000-LUMN00001_00-LUMENAIPS4000000.pkg, no models
     --models=DIR   every model folder in DIR goes into the package (/app0/models/<id>)
     --voice=DIR    the dictation / voice weights go into the package (/app0/models)
     --name=FILE    the package's file name
     --upload       also copies the package to the console (/data/pkg/), see PS4_IP in build.py
Models outside the package: /data/lumen/models/<id>/ (copied over FTP). Icon and background: chat/sce_sys.
"""

import os
import shutil
from pathlib import Path
import subprocess
import sys

import build as b

ROOT = b.ROOT
OUT = ROOT / "build" / "lumen"
PKGDIR = OUT / "pkg"
TITLE, VERSION, TITLE_ID = "Lumen", "1.20", "LUMN00001"
REMOTE = "/data/pkg/Lumen.pkg"
# --models=DIR: every folder in DIR (one per model: model.idx, mtp.idx, weights, model.json) goes to /app0/models/<id>;
# --voice=DIR: the voice files (parakeet-v3-q4i.bin, chatterbox-t3.bin, chatterbox-s3gen-mf.bin) go to /app0/models
def _arg(name):
    for a in sys.argv:
        if a.startswith(f"--{name}="):
            return Path(a.split("=", 1)[1])
    return None
MODELS = _arg("models")
VOICE = _arg("voice")
SUFFIX_NAME = (_arg("name") or Path("")).name
CONTENT_ID = f"IV0000-{TITLE_ID}_00-LUMENAIPS4000000"
SOURCES = sorted((ROOT / "chat").glob("*.c"))
MP = ROOT / "chat" / "py" / "mp"
MP_SOURCES = sorted([*(MP / "py").glob("*.c"), *(MP / "extmod").glob("*.c"), *(MP / "shared" / "runtime").glob("*.c"),
                     ROOT / "chat" / "py" / "garlic_str.c"])
MP_FLAGS = [f"-I{ROOT / 'chat' / 'py'}", f"-I{MP}", "-DNDEBUG", "-std=gnu99", "-fno-strict-aliasing",
            "-Wno-unused-function", "-Wno-unused-variable", "-Wno-unused-but-set-variable"]
LIBS = ["-lc", "-lm", "-lkernel", "-lSceGnmDriver", "-lSceVideoOut", "-lScePad", "-lSceUserService", "-lSceSysmodule",
        "-lSceImeDialog", "-lSceCommonDialog", "-lSceAudioIn", "-lSceAudioOut", "-lSceSystemService", "-lSceNet", "-lSceHttp", "-lSceSsl"]


def compile_all():
    """Every C file, in parallel; MicroPython's objects are kept between builds while unchanged."""
    objdir = OUT / "obj"
    objdir.mkdir(parents=True, exist_ok=True)
    config = max(p.stat().st_mtime for p in (ROOT / "chat" / "py").glob("*.h"))
    jobs = []
    for src in SOURCES:
        jobs.append((src, objdir / (src.stem + ".o"), [*b.CFLAGS, *MP_FLAGS[:2]], True))
    for src in MP_SOURCES:
        obj = objdir / ("mp_" + src.parent.name + "_" + src.stem + ".o")
        fresh = obj.exists() and obj.stat().st_mtime > max(src.stat().st_mtime, config)
        jobs.append((src, obj, [*b.CFLAGS, *MP_FLAGS], not fresh))
    running = []
    for src, obj, flags, needed in jobs:
        if not needed:
            continue
        running.append((src, subprocess.Popen([str(b.ZIG), "cc", *map(str, flags), str(src), "-o", str(obj)], env=b.ENV)))
        if len(running) >= 8:
            for s, p in running:
                if p.wait():
                    sys.exit(f"compile failed: {s}")
            running = []
    for s, p in running:
        if p.wait():
            sys.exit(f"compile failed: {s}")
    return [obj for _, obj, _, _ in jobs]


def fix_gp4_dirs():
    """create-gp4 writes a fixed folder list; the package needs the real one (assets/py/tkinter...)."""
    gp4 = PKGDIR / "pkg.gp4"
    text = gp4.read_text(encoding="utf-8")
    start, end = text.index("<rootdir>"), text.index("</rootdir>") + len("</rootdir>")

    def tree(d, depth):
        out = ""
        for sub in sorted(p for p in d.iterdir() if p.is_dir()):
            inner = tree(sub, depth + 1)
            pad = "\t" * depth
            out += f'{pad}<dir targ_name="{sub.name}">\n{inner}{pad}</dir>\n' if inner else f'{pad}<dir targ_name="{sub.name}" />\n'
        return out
    text = text[:start] + "<rootdir>\n" + tree(PKGDIR, 2) + "\t</rootdir>" + text[end:]
    gp4.write_text(text, encoding="utf-8")


def main():
    b.PKGDIR = PKGDIR            # build.pkgtool() runs in this folder
    shutil.rmtree(PKGDIR, ignore_errors=True)
    (PKGDIR / "sce_sys" / "about").mkdir(parents=True)
    (PKGDIR / "sce_module").mkdir()
    shutil.copytree(ROOT / "chat" / "assets", PKGDIR / "assets", ignore=shutil.ignore_patterns("__pycache__"))
    model_files = []
    if MODELS or VOICE:
        (PKGDIR / "models").mkdir()
    for d in sorted(MODELS.iterdir()) if MODELS else []:   # hard links: no second copy on the disk
        if not (d / "model.idx").exists():
            continue
        (PKGDIR / "models" / d.name).mkdir()
        for f in sorted(d.iterdir()):
            os.link(f, PKGDIR / "models" / d.name / f.name)
            model_files.append(f"models/{d.name}/{f.name}")
    for f in sorted(VOICE.iterdir()) if VOICE else []:
        os.link(f, PKGDIR / "models" / f.name)
        model_files.append(f"models/{f.name}")
    objs = compile_all()
    elf = OUT / "lumen.elf"
    b.run([b.ZIG, "ld.lld", "-m", "elf_x86_64", "-pie", "--script", b.OO / "link.x", "--eh-frame-hdr", *objs,
           "-L", b.OO / "lib", *LIBS, b.OO / "lib" / "crt1.o", "-o", elf])
    b.run([b.BIN / f"create-fself{b.EXE}", f"-in={elf}", f"-out={OUT / 'lumen.oelf'}", f"--eboot={PKGDIR / 'eboot.bin'}",
           "--paid", "0x3800000000000011"])
    sample = b.OO / "samples" / "hello_world"
    shutil.copy(sample / "sce_sys" / "about" / "right.sprx", PKGDIR / "sce_sys" / "about")
    shutil.copy(ROOT / "chat" / "sce_sys" / "icon0.png", PKGDIR / "sce_sys")
    shutil.copy(ROOT / "chat" / "sce_sys" / "pic1.png", PKGDIR / "sce_sys")
    for prx in (sample / "sce_module").glob("*.prx"):
        shutil.copy(prx, PKGDIR / "sce_module")
    sfo = "sce_sys/param.sfo"
    b.pkgtool("sfo_new", sfo)
    for key, typ, size, value in [("APP_TYPE", "Integer", 4, "1"), ("APP_VER", "Utf8", 8, VERSION),
                                  ("ATTRIBUTE", "Integer", 4, "8388608"), ("CATEGORY", "Utf8", 4, "gd"),
                                  ("CONTENT_ID", "Utf8", 48, CONTENT_ID), ("DOWNLOAD_DATA_SIZE", "Integer", 4, "0"),
                                  ("SYSTEM_VER", "Integer", 4, "0"), ("TITLE", "Utf8", 128, TITLE),
                                  ("TITLE_ID", "Utf8", 12, TITLE_ID), ("VERSION", "Utf8", 8, VERSION)]:
        b.pkgtool("sfo_setentry", sfo, key, "--type", typ, "--maxsize", str(size), "--value", value)
    files = ["eboot.bin", sfo, "sce_sys/about/right.sprx", "sce_sys/icon0.png", "sce_sys/pic1.png"]
    files += [f"sce_module/{p.name}" for p in (PKGDIR / "sce_module").glob("*.prx")]
    files += [p.relative_to(PKGDIR).as_posix() for p in sorted((PKGDIR / "assets").rglob("*")) if p.is_file()]
    files += model_files
    b.run([b.BIN / f"create-gp4{b.EXE}", "-out", "pkg.gp4", f"--content-id={CONTENT_ID}", "--files", " ".join(files)],
          cwd=PKGDIR)
    fix_gp4_dirs()
    b.pkgtool("pkg_build", "pkg.gp4", str(OUT))
    pkg = OUT / f"{CONTENT_ID}.pkg"
    if SUFFIX_NAME:
        pkg = pkg.rename(OUT / SUFFIX_NAME)
    print("built", pkg, pkg.stat().st_size, "bytes")
    if "--upload" in sys.argv:
        ftp = b.ps4_ftp()
        with open(pkg, "rb") as f:
            ftp.storbinary(f"STOR {REMOTE}", f, blocksize=1 << 20)
        print(f"uploaded to {REMOTE}")
        ftp.quit()


if __name__ == "__main__":
    main()
