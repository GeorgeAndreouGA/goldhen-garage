"""Build one model as a Lumen add-on (an additional-content PKG for LUMN00001), see build.py for the toolchain.

Run: python build_model_pkg.py <model dir> [--out=DIR]
The model folder (model.idx, model.json, weights, tokenizer.bin, kernels.bin) goes into the add-on as models/<id>/;
Lumen mounts installed add-ons (sceAppContentAddcontMount) and lists their models next to the built-in ones.
The add-on's label is model_label(<id>): "LM" + the id's letters and digits, upper case, padded with 0 to 16.
"""

import re
import shutil
import sys
from pathlib import Path

import build as b
import build_chat as app


def model_label(mid):
    s = "LM" + re.sub(r"[^A-Z0-9]", "", mid.upper())
    return (s + "0" * 16)[:16]


def main():
    if len(sys.argv) < 2:
        sys.exit(__doc__)
    src = Path(sys.argv[1]).resolve()
    mid = src.name
    out = Path(next((a.split("=", 1)[1] for a in sys.argv if a.startswith("--out=")), app.OUT / "addons")).resolve()
    label = model_label(mid)
    cid = f"IV0000-{app.TITLE_ID}_00-{label}"
    pkgdir = out / f"pkg-{mid}"
    b.PKGDIR = app.PKGDIR = pkgdir
    shutil.rmtree(pkgdir, ignore_errors=True)
    (pkgdir / "sce_sys").mkdir(parents=True)
    dst = pkgdir / "models" / mid
    dst.mkdir(parents=True)
    files = []
    for f in sorted(src.iterdir()):
        if f.is_file() and f.suffix in (".bin", ".idx", ".json"):
            (dst / f.name).hardlink_to(f) if f.stat().st_dev == pkgdir.stat().st_dev else shutil.copy(f, dst / f.name)
            files.append(f"models/{mid}/{f.name}")
    import json
    card = json.loads((src / "model.json").read_text())
    sfo = "sce_sys/param.sfo"
    b.pkgtool("sfo_new", sfo)
    for key, typ, size, value in [("ATTRIBUTE", "Integer", 4, "0"), ("CATEGORY", "Utf8", 4, "ac"),
                                  ("CONTENT_ID", "Utf8", 48, cid), ("FORMAT", "Utf8", 4, "obs"),
                                  ("TITLE", "Utf8", 128, f"Lumen model: {card.get('name', mid)}"),
                                  ("TITLE_ID", "Utf8", 12, app.TITLE_ID), ("VERSION", "Utf8", 8, "01.00")]:
        b.pkgtool("sfo_setentry", sfo, key, "--type", typ, "--maxsize", str(size), "--value", value)
    files = [sfo, *files]
    b.run([b.BIN / f"create-gp4{b.EXE}", "-out", "pkg.gp4", f"--content-id={cid}", "--files", " ".join(files)],
          cwd=pkgdir)
    gp4 = pkgdir / "pkg.gp4"
    t = gp4.read_text(encoding="utf-8")
    t = t.replace("pkg_ps4_app", "pkg_ps4_ac_data")
    t = re.sub(r'<package ', f'<package entitlement_key="{"00" * 16}" ', t, count=1) if "entitlement_key" not in t else t
    gp4.write_text(t, encoding="utf-8")
    app.fix_gp4_dirs()
    b.pkgtool("pkg_build", "pkg.gp4", str(out))
    pkg = out / f"{cid}.pkg"
    final = out / f"Lumen-model-{mid}.pkg"
    pkg.replace(final)
    shutil.rmtree(pkgdir, ignore_errors=True)
    print("built", final, final.stat().st_size, "bytes; label", label)


if __name__ == "__main__":
    main()
