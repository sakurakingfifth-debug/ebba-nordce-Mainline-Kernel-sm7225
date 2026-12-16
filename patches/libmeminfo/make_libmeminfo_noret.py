#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""从原始 /system/lib64/libmeminfo.so 生成 libmeminfo.noret.so（abortOnMismatch → ret）。

用法：python make_libmeminfo_noret.py [--src ORIGINAL.so] [--out libmeminfo.noret.so]

校验：原文件偏移 0x188c8 处 4 字节必须是 ff 43 05 d1（`sub sp, sp, #0x110`，即
BpfMapRO<unsigned long,unsigned long>::abortOnMismatch(bool) const 的首指令），
patch 成 c0 03 5f d6（AArch64 `ret`）。只改这 4 个字节；文件大小不变，ELF 结构不变。
生成的 libmeminfo.noret.so 应具有 sha256
  c37704bd2d8dfd8c10c336171eadea021c06dbccf221361b8e9d7a0532c356a6
（源自 OnePlus Nord CE 5G / LineageOS 24 (Android 17 base) system 的 libmeminfo.so，161880 B）。
"""
import argparse
import hashlib
import sys

OFF = 0x188C8
ORIG = bytes.fromhex("ff4305d1")
NEW = bytes.fromhex("c0035fd6")
EXPECT_SHA = "c37704bd2d8dfd8c10c336171eadea021c06dbccf221361b8e9d7a0532c356a6"


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--src", default=r"D:\ebba-kernel\work\gfx\libs\libmeminfo.so")
    ap.add_argument("--out", default="libmeminfo.noret.so")
    a = ap.parse_args()
    d = bytearray(open(a.src, "rb").read())
    if len(d) < OFF + 4:
        sys.exit("source too small / wrong file")
    got = bytes(d[OFF:OFF + 4])
    if got != ORIG:
        sys.exit("unexpected bytes at 0x188c8: %s (expected %s)" % (got.hex(), ORIG.hex()))
    d[OFF:OFF + 4] = NEW
    open(a.out, "wb").write(d)
    h = hashlib.sha256(bytes(d)).hexdigest()
    print("wrote", a.out, "sha256", h)
    if h != EXPECT_SHA:
        print("WARN: sha256 differs from the reference patched artifact", EXPECT_SHA)
    else:
        print("OK: matches reference artifact hash")


if __name__ == "__main__":
    main()
