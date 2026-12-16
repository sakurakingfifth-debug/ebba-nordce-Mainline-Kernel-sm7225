#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""Offline binary patch: 64-px wide / 4-row-high alignment for uncompressed RGB in
QTI libgrallocutils.so (v2: width patch + height/size patch).

Target : D:\\ebba-kernel\\work\\gfx\\libs\\libgrallocutils.so
         (ELF64 AArch64 PIE, 68160 bytes, sha256
          99861adc34421834f04c027c6793251cd9b5f01c32c762e6c5e527bf192d7d9c)

Goal   : every *linear* uncompressed-RGB GPU buffer allocated through this
         library gets a width (== QTI 'stride' in pixels) rounded up to a
         multiple of 64 px, and a height rounded up to a multiple of 4 rows
         both in the aligned-height output AND in the size/metadata path.
         With bpp in {1,2,3,4,8}, 64*bpp is always a multiple of 64 bytes, so
         the byte pitch handed to Mesa/freedreno is 64-byte aligned
         (1080 -> 1088, 314 -> 320, 720 -> 768, ...).

         Height 4 is what freedreno's fdl6_layout does for the last level
         ("nblocksy = align(nblocksy, 4)", 99 -> 100, 98 -> 100; 1080p's
         1920 is already aligned): BO size must be >= pitch * round_up(h,4) * bpp.

Why these ten words (all in .text; VA == file offset in this binary):

  gralloc::AdrenoMemInfo::AlignUnCompressedRGB(int width,int height,int format,
                                               int isUBWC,uint* w,uint* h)
    0xb584  add  w8,  w1, #0x1f  ->  add  w8,  w1, #0x3f
    0xb590  and  w8,  w8, #~0x1f ->  and  w8,  w8, #~0x3f
        these two instructions form the local *aligned_w =
        (width + 63) & ~63.  (Originally 32 px, which is what the unused
        pre-compute value used to be.)
    0xb620  mov  w0,  w21        ->  ldr  w0,  [x19]
        compute_fmt_aligned_width_and_height() is called with w0=width.
        x19 points at *aligned_w (written at 0xb5b8).  Feeding the already
        64-px-aligned width into Adreno's own aligner makes its returned
        aligned width >= round_up(width,64) for *all* uncompressed RGB
        formats (including RGB565 / RGBA_FP16) and leaves the UBWC path
        (w4=isUBWC) untouched in behaviour -- 64-px rounding is idempotent
        for Adreno's larger UBWC alignments.

    0xb58c  add  w10, w2, #0x1f  ->  add  w10, w2, #0x3
    0xb5a4  and  w9,  w10, #~0x1f ->  and  w9,  w10, #~0x3
        same trick for the local *aligned_h = (height + 3) & ~3
        (originally 32-px alignment which was also overwritten by Adreno).
    0xb624  mov  w1,  w23        ->  ldr  w1,  [x22]
        pass the 4-row-aligned *aligned_h to compute_fmt_aligned_width_and_
        height() instead of the original height.  Its returned aligned
        height is then >= round_up(height,4) -> handle+0x20, plane
        scanlines and GetSize()/plain path all agree with freedreno.

  gralloc::AdrenoMemInfo::AdrenoInitMemoryLayout(...)
    0xbb6c  mov w22, w3          ->  add w22, w3, #0x3
    0xbb88  mov w2,  w22         ->  and w2,  w22, #~0x3
        w3 is the original height handed to adreno_init_memory_layout().
        This is the CRITICAL v2 fix: AdrenoInitMemoryLayout was getting
        info.height=99 (not the aligned height from GetAlignedWidthAndHeight),
        so the BO size was 126976 (=align(320*99*4,4096)) while freedreno's
        linear layout needs pitch 1280 * aligned_height 100 = 128000.
        With h rounded to 100 the Adreno size API / metadata describe
        320x100: allocation size becomes >= 128000 (131072 after 4K align)
        and the freedreno "invalid size (128000 vs 126976)" disappears.

    0xbb70  mov w23, w2          ->  add w23, w2, #0x3f
    0xbb84  mov w1, w23          ->  and w1,  w23, #~0x3f
        w2 is the original width handed to adreno_init_memory_layout().
        Rounding it up to 64 px makes the GraphicsMetadata blob (and hence
        AdrenoGetAlignedGpuBufferSize()'s allocation size) describe the
        SAME 64-px-padded width/pitch as AlignUnCompressedRGB produced.
        Without these two words, size would stay 1080*1920*4 while the
        handle stride became 1088.

Everything else (ELF header, program headers, section headers, dynamic
symbols/relocations, file size) is left byte-identical; verify_patched()
asserts that the ONLY changed bytes are these ten u32 instruction words.

NOTE: this script never writes to work/gfx/libs.  It reads the pristine
copy and writes libgrallocutils.align64.so next to itself (or --out).

Usage:
  python patch_grallocutils.py                  # orig -> libgrallocutils.align64.so
  python patch_grallocutils.py --verify FILE    # verify a patched file
  python patch_grallocutils.py --src IN --out OUT
"""
import argparse
import hashlib
import struct
from pathlib import Path

HERE = Path(__file__).resolve().parent
DEFAULT_SRC = Path(r"D:\ebba-kernel\work\gfx\libs\libgrallocutils.so")
DEFAULT_OUT = HERE / "libgrallocutils.align64.so"

EXPECTED_SIZE = 68160
EXPECTED_SHA256 = "99861adc34421834f04c027c6793251cd9b5f01c32c762e6c5e527bf192d7d9c"

# (file offset, original u32 LE, patched u32 LE, description)
PATCHES = [
    (0xB584, 0x11007C28, 0x1100FC28,
     "AlignUnCompressedRGB: add w8,w1,#0x1f  -> add w8,w1,#0x3f"),
    (0xB58C, 0x11007C4A, 0x11000C4A,
     "AlignUnCompressedRGB: add w10,w2,#0x1f -> add w10,w2,#0x3"),
    (0xB590, 0x121B6908, 0x121A6508,
     "AlignUnCompressedRGB: and w8,w8,#0xffffffe0 -> and w8,w8,#0xffffffc0"),
    (0xB5A4, 0x121B6949, 0x121E7549,
     "AlignUnCompressedRGB: and w9,w10,#0xffffffe0 -> and w9,w10,#0xfffffffc"),
    (0xB620, 0x2A1503E0, 0xB9400260,
     "AlignUnCompressedRGB: mov w0,w21 -> ldr w0,[x19] (pass aligned_w to Adreno)"),
    (0xB624, 0x2A1703E1, 0xB94002C1,
     "AlignUnCompressedRGB: mov w1,w23 -> ldr w1,[x22] (pass aligned_h to Adreno)"),
    (0xBB6C, 0x2A0303F6, 0x11000C76,
     "AdrenoInitMemoryLayout: mov w22,w3 -> add w22,w3,#0x3"),
    (0xBB70, 0x2A0203F7, 0x1100FC57,
     "AdrenoInitMemoryLayout: mov w23,w2 -> add w23,w2,#0x3f"),
    (0xBB84, 0x2A1703E1, 0x121A66E1,
     "AdrenoInitMemoryLayout: mov w1,w23 -> and w1,w23,#0xffffffc0"),
    (0xBB88, 0x2A1603E2, 0x121E76C2,
     "AdrenoInitMemoryLayout: mov w2,w22 -> and w2,w22,#0xfffffffc"),
]

TEXT_VA = 0x6000
TEXT_OFF = 0x6000
TEXT_SIZE = 0x7C28


def sha256(b: bytes) -> str:
    return hashlib.sha256(b).hexdigest()


def parse_elf64(d: bytes):
    if d[:4] != b"\x7fELF" or d[4] != 2 or d[5] != 1:
        raise ValueError("not an ELF64 little-endian file")
    (e_type, e_machine, e_version, e_entry, e_phoff, e_shoff, e_flags,
     e_ehsize, e_phentsize, e_phnum, e_shentsize, e_shnum, e_shstrndx) = struct.unpack_from(
        "<HHIQQQIHHHHHH", d, 0x10)
    ph = [d[e_phoff + i * e_phentsize:e_phoff + (i + 1) * e_phentsize] for i in range(e_phnum)]
    sh = [d[e_shoff + i * e_shentsize:e_shoff + (i + 1) * e_shentsize] for i in range(e_shnum)]
    # decode section headers (only fields we need)
    secs = {}
    stroff = struct.unpack_from("<Q", sh[e_shstrndx], 0x18)[0]
    for i, s in enumerate(sh):
        name_off, typ, flags, addr, offset, size = struct.unpack_from("<IIQQQQ", s, 0)
        end = d.index(b"\0", stroff + name_off)
        name = d[stroff + name_off:end].decode("latin1")
        secs[name] = dict(index=i, typ=typ, flags=flags, addr=addr, offset=offset, size=size)
    return dict(e_type=e_type, e_machine=e_machine, e_phoff=e_phoff, e_shoff=e_shoff,
                e_phnum=e_phnum, e_shnum=e_shnum, ehsize=e_ehsize, phentsize=e_phentsize,
                shentsize=e_shentsize, ph=ph, sh=sh, secs=secs)


def apply_patch(orig: bytes) -> bytes:
    if len(orig) != EXPECTED_SIZE:
        raise SystemExit("unexpected original size %d (want %d)" % (len(orig), EXPECTED_SIZE))
    if sha256(orig) != EXPECTED_SHA256:
        raise SystemExit("unexpected original sha256 %s (want %s)" % (sha256(orig), EXPECTED_SHA256))
    ea = parse_elf64(orig)
    text = ea["secs"][".text"]
    assert text["offset"] == TEXT_OFF and text["addr"] == TEXT_VA and text["size"] == TEXT_SIZE
    for off, old, new, desc in PATCHES:
        assert TEXT_OFF <= off < TEXT_OFF + TEXT_SIZE, "patch outside .text: 0x%x" % off
        cur = struct.unpack_from("<I", orig, off)[0]
        if cur != old:
            raise SystemExit("offset 0x%x has 0x%08x, expected original 0x%08x (%s)" %
                             (off, cur, old, desc))
    out = bytearray(orig)
    for off, old, new, desc in PATCHES:
        struct.pack_into("<I", out, off, new)
    return bytes(out)


def verify_patched(orig: bytes, patched: bytes, verbose=True):
    ea, eb = parse_elf64(orig), parse_elf64(patched)
    assert len(orig) == len(patched), "file size changed"
    for k in ("e_type", "e_machine", "e_phoff", "e_shoff", "e_phnum", "e_shnum",
              "ehsize", "phentsize", "shentsize"):
        assert ea[k] == eb[k], "ELF header field %s changed" % k
    assert ea["ph"] == eb["ph"], "program header table changed"
    assert ea["sh"] == eb["sh"], "section header table changed"
    assert list(ea["secs"]) == list(eb["secs"]), "section list changed"
    allowed = {}
    for off, old, new, desc in PATCHES:
        assert struct.unpack_from("<I", orig, off)[0] == old, "orig mismatch at 0x%x" % off
        assert struct.unpack_from("<I", patched, off)[0] == new, "patched value wrong at 0x%x" % off
        for i in range(4):
            if orig[off + i] != patched[off + i]:
                allowed[off + i] = (orig[off + i], patched[off + i])
    diff = [i for i in range(len(orig)) if orig[i] != patched[i]]
    assert diff, "no differences!"
    for i in diff:
        assert i in allowed, "unexpected changed byte at 0x%x" % i
        assert (orig[i], patched[i]) == allowed[i]
    if verbose:
        print("original sha256 :", sha256(orig))
        print("patched  sha256 :", sha256(patched))
        print("changed bytes  :", ", ".join("0x%x: %02x->%02x" % (i, orig[i], patched[i]) for i in diff))
        for off, old, new, desc in PATCHES:
            print("  0x%05x  %08x -> %08x  %s" % (off, old, new, desc))
        print("ELF size/phdr/shdr: unchanged; changed bytes only at the 10 instruction words")


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--src", default=str(DEFAULT_SRC))
    ap.add_argument("--out", default=str(DEFAULT_OUT))
    ap.add_argument("--verify", metavar="FILE", help="verify FILE against the pristine src")
    a = ap.parse_args()
    orig = Path(a.src).read_bytes()
    if a.verify:
        patched = Path(a.verify).read_bytes()
        verify_patched(orig, patched)
        print("VERIFY OK:", a.verify)
        return
    patched = apply_patch(orig)
    verify_patched(orig, patched, verbose=False)
    out = Path(a.out)
    out.write_bytes(patched)
    verify_patched(orig, patched)
    print("wrote", out, len(patched), "bytes")


if __name__ == "__main__":
    main()
