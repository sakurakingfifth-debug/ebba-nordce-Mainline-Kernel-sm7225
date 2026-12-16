#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""Offline binary patch for the QTI composer-service null-display size.

Target : OnePlus Nord CE 5G (SM7225 "lagoon") vendor.qti.hardware.display.composer-service
         (ELF64 AArch64 PIE, 763920 bytes, sha256 d9ee8bb4...1262c)

Change : the single u32 null-display x_res constant 1080 -> 1088 at file offset 0x27288
         (.rodata, VA 0x27288 in the first R segment; file offset == VA).
         Original bytes:  38 04 00 00
         Patched  bytes:  40 04 00 00
         (y_res at 0x2728c stays 1920, fps=60 / vsync_period=16600000 ns at 0x27280 stay)

Why this one word:
  * 0x27288 is the ONLY 1080 literal in the whole file, and it is loaded together with
    the neighbouring 1920 (LDRD d3, [page, #0x288]) at exactly two code sites:
      - 0x712e8  (inside HWCDisplay::Init)   : inline init of the DisplayNull object when
                                                 vendor.display.enable_null_display=1
      - 0x978c4  (DisplayNull::Init)         : same defaults for the DisplayNull class
    Both feed DisplayNull::GetConfig(idx, DisplayConfigVariableInfo*) (+0xc/+0x10),
    which HWCDisplay::Init copies into its config map; SurfaceFlinger's HWC2
    getDisplayConfigs()/getDisplayAttributes()/getActiveConfig() are served from
    that map (HWCSession::GetDisplayConfigs 0x64f64 / GetDisplayAttribute 0x64dfc
    -> HWCDisplay::GetDisplayConfigs 0x7680c / GetDisplayAttribute 0x768fc).
  * It is pure .rodata: no instruction, relocation, size or section-table change.

NOTE: this script never writes to work/gfx/libs.  It only reads the original and
writes the patched copy next to itself (or --out).

Usage:
  python pad1088.py                 # original -> composer-service.pad1088
  python pad1088.py --verify FILE   # verify an already patched file
  python pad1088.py --src IN --out OUT
"""
import argparse
import hashlib
import struct
import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent
DEFAULT_SRC = Path(r"D:\ebba-kernel\work\gfx\libs\vendor.qti.hardware.display.composer-service")
DEFAULT_OUT = HERE / "composer-service.pad1088"

OFF = 0x27288
ORIG = 1080
NEW = 1088
ORIG_BYTES = struct.pack("<I", ORIG)     # 38 04 00 00
NEW_BYTES = struct.pack("<I", NEW)       # 40 04 00 00
EXPECTED_SIZE = 763920
EXPECTED_SHA256 = "d9ee8bb40f1345604d33402870764dbd6c75b9525531e31baca77b157e21262c"


def sha256(b: bytes) -> str:
    return hashlib.sha256(b).hexdigest()


def parse_elf64(d: bytes):
    """Return header fields + program headers + section headers for an ELF64 LE file."""
    if d[:4] != b"\x7fELF" or d[4] != 2 or d[5] != 1:
        raise ValueError("not an ELF64 little-endian file")
    (e_type, e_machine, e_version, e_entry, e_phoff, e_shoff, e_flags,
     e_ehsize, e_phentsize, e_phnum, e_shentsize, e_shnum, e_shstrndx) = struct.unpack_from(
        "<HHIQQQIHHHHHH", d, 0x10)
    ph = []
    for i in range(e_phnum):
        off = e_phoff + i * e_phentsize
        ph.append(d[off:off + e_phentsize])
    sh = []
    for i in range(e_shnum):
        off = e_shoff + i * e_shentsize
        sh.append(d[off:off + e_shentsize])
    # decode section headers (only need addr/offset/size/flags/name)
    secs = {}
    stroff = struct.unpack_from("<Q", sh[e_shstrndx], 0x18)[0]
    for i, s in enumerate(sh):
        name_off, typ, flags, addr, offset, size = struct.unpack_from("<IIQQQQ", s, 0)
        end = d.index(b"\0", stroff + name_off)
        name = d[stroff + name_off:end].decode("latin1")
        secs[name] = dict(index=i, typ=typ, flags=flags, addr=addr, offset=offset, size=size)
    return dict(e_type=e_type, e_machine=e_machine, e_phoff=e_phoff, e_shoff=e_shoff,
                e_phnum=e_phnum, e_shnum=e_shnum, ph=[bytes(x) for x in ph],
                sh=[bytes(x) for x in sh], secs=secs)


def check_structure(a: bytes, b: bytes):
    """Assert that two images differ in ELF structure only where allowed (nowhere)."""
    ea, eb = parse_elf64(a), parse_elf64(b)
    for k in ("e_type", "e_machine", "e_phoff", "e_shoff", "e_phnum", "e_shnum"):
        assert ea[k] == eb[k], "ELF header field %s changed" % k
    assert ea["ph"] == eb["ph"], "program header table changed"
    assert ea["sh"] == eb["sh"], "section header table changed"
    assert len(a) == len(b), "file size changed"
    # changed bytes
    diff = [i for i in range(len(a)) if a[i] != b[i]]
    return diff, ea


def verify_patched(orig: bytes, patched: bytes, verbose=True):
    ea = parse_elf64(orig)
    eb = parse_elf64(patched)
    diff, _ = check_structure(orig, patched)
    assert diff, "no differences!"
    # Allowed: only the 0x27288 word, 1080 -> 1088 (2 changed bytes: 0x38->0x40 at +0, 0x04 stays)
    allowed = {OFF: (ORIG_BYTES[0], NEW_BYTES[0]), OFF + 1: (ORIG_BYTES[1], NEW_BYTES[1])}
    for i in diff:
        assert i in allowed, "unexpected changed byte at 0x%x" % i
        assert orig[i] == allowed[i][0] and patched[i] == allowed[i][1], "unexpected value at 0x%x" % i
    # confirm the patched word and that the file-level sha matches expectations
    assert struct.unpack_from("<I", patched, OFF)[0] == NEW
    assert struct.unpack_from("<I", patched, OFF + 4)[0] == 1920
    ro = ea["secs"][".rodata"]
    assert ro["offset"] <= OFF < ro["offset"] + ro["size"]
    assert ro["addr"] > 0 and (ro["addr"] - ro["offset"]) == 0  # VA==file offset in this binary
    if verbose:
        print("original sha256 :", sha256(orig))
        print("patched  sha256 :", sha256(patched))
        print("changed bytes   :", ", ".join("0x%x: %02x -> %02x" % (i, orig[i], patched[i]) for i in diff))
        print("u32 @0x%x      : %d -> %d" % (OFF, struct.unpack_from("<I", orig, OFF)[0],
                                              struct.unpack_from("<I", patched, OFF)[0]))
        print("ELF header/phdr/shdr: identical; size identical; only .rodata word changed: OK")
    return diff


def main(argv=None):
    ap = argparse.ArgumentParser(description="Patch QTI composer-service null-display width 1080 -> 1088")
    ap.add_argument("--src", default=str(DEFAULT_SRC), help="original composer-service")
    ap.add_argument("--out", default=str(DEFAULT_OUT), help="patched output file")
    ap.add_argument("--verify", metavar="FILE", help="verify an already patched file against --src")
    args = ap.parse_args(argv)

    src = Path(args.src)
    if not src.is_file():
        print("source not found:", src, file=sys.stderr)
        return 2
    orig = src.read_bytes()
    print("source :", src, len(orig), "bytes, sha256", sha256(orig))
    if len(orig) != EXPECTED_SIZE or sha256(orig) != EXPECTED_SHA256:
        print("WARNING: source is not the known 763920-byte image (sha differs); "
              "continuing with same offset/bytes check only", file=sys.stderr)
    if orig[OFF:OFF + 4] != ORIG_BYTES:
        print("ERROR: bytes at 0x%x are %s, expected %s" % (OFF, orig[OFF:OFF + 4].hex(), ORIG_BYTES.hex()),
              file=sys.stderr)
        return 3

    if args.verify:
        patched = Path(args.verify).read_bytes()
        verify_patched(orig, patched)
        print("VERIFY OK:", args.verify)
        return 0

    out = Path(args.out)
    if out.resolve() == src.resolve():
        print("ERROR: refusing to overwrite the original", file=sys.stderr)
        return 4
    buf = bytearray(orig)
    buf[OFF:OFF + 4] = NEW_BYTES
    patched = bytes(buf)
    verify_patched(orig, patched)
    out.write_bytes(patched)
    print("wrote  :", out)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
