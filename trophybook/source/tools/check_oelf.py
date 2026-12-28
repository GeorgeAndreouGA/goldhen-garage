#!/usr/bin/env python3
"""Fails the build when initialised data did not make it into the console binary.

create-fself copies only what the linker script gathered into the standard segments. Anything left over (.data.__libc,
.data.__stdout_FILE ...) is silently zero on the console, which the desktop build can never show.

  check_oelf.py <linked.elf> <created.oelf>
"""
import struct
import sys

PT_LOAD, PT_SCE_RELRO = 1, 0x61000010
SHT_NOBITS, SHF_ALLOC = 8, 2


def sections(data):
    shoff, = struct.unpack_from("<Q", data, 0x28)
    entsize, count, names = struct.unpack_from("<HHH", data, 0x3A)
    heads = [struct.unpack_from("<IIQQQQ", data, shoff + i * entsize) for i in range(count)]
    strtab = heads[names][4]
    for name, kind, flags, addr, _off, size in heads:
        if flags & SHF_ALLOC and kind != SHT_NOBITS and size:
            yield data[strtab + name:data.index(b"\0", strtab + name)].decode(), addr, size


def loaded(data):
    phoff, = struct.unpack_from("<Q", data, 0x20)
    entsize, count = struct.unpack_from("<HH", data, 0x36)
    for i in range(count):
        kind, _flags, _off, vaddr, _paddr, filesz = struct.unpack_from("<IIQQQQ", data, phoff + i * entsize)
        if kind in (PT_LOAD, PT_SCE_RELRO):
            yield vaddr, vaddr + filesz


def main(elf_path, oelf_path):
    with open(elf_path, "rb") as f:
        elf = f.read()
    with open(oelf_path, "rb") as f:
        spans = list(loaded(f.read()))
    missing = [(n, a, s) for n, a, s in sections(elf) if not any(lo <= a and a + s <= hi for lo, hi in spans)]
    for name, addr, size in missing:
        print(f"check_oelf: {name} ({size} bytes at 0x{addr:x}) is not in {oelf_path}: it would be zero on the console")
    return 1 if missing else 0


if __name__ == "__main__":
    sys.exit(main(*sys.argv[1:3]))
