#!/usr/bin/env python3
"""Offline static analysis helper for the SM-T220 mainline Image.

Derives key checkpoint addresses from raw Image bytes using:
 - Image header branch / call decoding (B/BL imm26)
 - ADRP+ADD string cross-references
 - known function-prologue / branch patterns
No symbols or source tree required.

Usage: analyze_image.py [Image] [--json out.json]
Default Image: ../base/kernel-Image-v12.gz (decompressed in memory).
"""
import argparse
import gzip
import json
import os
import struct
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
BASE_GZ = os.path.abspath(os.path.join(HERE, "..", "base", "kernel-Image-v12.gz"))


def w(d, off):
    return struct.unpack_from("<I", d, off)[0]


def btarget(off, insn):
    imm = insn & 0x03ffffff
    if imm & (1 << 25):
        imm -= 1 << 26
    return off + imm * 4


def is_bl(insn):
    return (insn >> 26) == 0b100101


def is_b(insn):
    return (insn >> 26) == 0b000101


def adrp_target(off, insn):
    if (insn & 0x9f000000) != 0x90000000:
        return None
    immlo = (insn >> 29) & 3
    immhi = (insn >> 5) & 0x7ffff
    imm = (immhi << 2) | immlo
    if imm & (1 << 20):
        imm -= 1 << 21
    return ((off & ~0xfff) + (imm << 12)) & 0xffffffffffffffff


def add_imm(insn):
    if (insn & 0xff800000) != 0x91000000:
        return None
    imm12 = (insn >> 10) & 0xfff
    sh = (insn >> 22) & 1
    return imm12 << (12 if sh else 0)


def string_xrefs(d, text):
    """Return all code offsets that load address of text (ADRP+ADD with optional loglevel prefix)."""
    pat = text if isinstance(text, bytes) else text.encode()
    hits = []
    s = 0
    while True:
        i = d.find(pat, s)
        if i < 0:
            break
        # allow 1-4 byte printk loglevel prefix before the literal text
        for off in range(0x40000, min(len(d) - 16, 0x413000), 4):
            insn = w(d, off)
            a = adrp_target(off, insn)
            if a is None:
                continue
            rd = insn & 0x1f
            for j in range(1, 5):
                insn2 = w(d, off + 4 * j)
                imm = add_imm(insn2)
                if imm is not None and (insn2 & 0x1f) == rd and ((insn2 >> 5) & 0x1f) == rd:
                    target = a + imm
                    if i - 4 <= target <= i:
                        hits.append((off, target))
                    break
        s = i + 1
    return hits


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("image", nargs="?", default=BASE_GZ)
    ap.add_argument("--json", default=None)
    args = ap.parse_args()
    raw = open(args.image, "rb").read()
    d = gzip.decompress(raw) if raw[:2] == b"\x1f\x8b" else raw
    res = {"image": args.image, "len": len(d), "observations": {}}
    obs = res["observations"]

    # Entry chain: header code1 -> appended probe (or primary_entry) -> primary_entry
    entry_branch = btarget(4, w(d, 4))
    obs["header_code1_branch"] = hex(entry_branch)
    if entry_branch == 0x413000:
        # find final branch in appended probe area back to primary_entry
        back = None
        for off in range(0x413000, min(len(d) - 4, 0x41312c), 4):
            if is_b(w(d, off)):
                t = btarget(off, w(d, off))
                if t == 0x31a088:
                    back = off
        obs["probe_branch_to_primary_entry"] = hex(back) if back is not None else None
        obs["primary_entry"] = "0x31a088"
    else:
        obs["primary_entry"] = hex(entry_branch)
    pe = int(obs["primary_entry"], 16)
    obs["primary_entry_first_calls"] = [
        hex(btarget(pe + 4 * k, w(d, pe + 4 * k))) for k in range(2) if is_bl(w(d, pe + 4 * k))
    ]

    # start_kernel: find function whose code loads linux_banner and is called by head
    banner_xrefs = string_xrefs(d, b"Linux version 6.18.9")
    obs["linux_banner_xrefs"] = [(hex(a), hex(b)) for a, b in banner_xrefs]
    # find callers of candidate starts by checking BL targets into .init.text region near banner
    starts = []
    # start_kernel starts with stp x29,x30,[sp,#-112]! = 0xa9b97bfd, immediately before adrp of init_task
    for off in range(0, min(len(d), 0x413000) - 8, 4):
        if w(d, off) == 0xa9b97bfd:
            # look for adrp+add to init_task then bl calls; accept the one whose code range contains banner xref
            for a, _ in banner_xrefs:
                if off < a < off + 0x200:
                    starts.append(off)
    obs["start_kernel_candidates"] = [hex(x) for x in starts]
    if starts:
        sk = starts[0]
        obs["start_kernel"] = hex(sk)
        callers = []
        for off in range(0, min(len(d), 0x413000), 4):
            if is_bl(w(d, off)) and btarget(off, w(d, off)) == sk:
                callers.append(off)
        obs["start_kernel_callers"] = [hex(x) for x in callers]
        # call sites within start_kernel: first 0x600 bytes, list bl targets
        calls = []
        for off in range(sk, sk + 0x500, 4):
            if is_bl(w(d, off)):
                calls.append((hex(off), hex(btarget(off, w(d, off)))))
        obs["start_kernel_call_sites"] = calls

    # setup_arch: start_kernel call immediately after pr_notice (after banner printk call)
    if banner_xrefs:
        bx = banner_xrefs[0][0]
        # find printk bl after xref
        pr = None
        for off in range(bx, bx + 0x20, 4):
            if is_bl(w(d, off)) and btarget(off, w(d, off)) == 0x13d38:
                pr = off
        obs["pr_notice_banner_call"] = hex(pr) if pr else None
        if pr is not None:
            # next bl after pr is setup_arch
            for off in range(pr + 4, pr + 0x20, 4):
                if is_bl(w(d, off)):
                    sa = btarget(off, w(d, off))
                    obs["setup_arch_call_site"] = hex(off)
                    obs["setup_arch"] = hex(sa)
                    break

    # FDT scan failure/success path inside setup_arch/its inlined setup_machine_fdt
    err_xrefs = string_xrefs(d, b"Error: invalid device tree blob")
    obs["fdt_error_xrefs"] = [(hex(a), hex(b)) for a, b in err_xrefs]
    if err_xrefs:
        ex = err_xrefs[0][0]
        # find yield; b . loop after error printk and the success branch target
        for off in range(ex, ex + 0x80, 4):
            if w(d, off) == 0xd503203f and w(d, off + 4) == 0x17ffffff:
                obs["fdt_error_loop"] = hex(off)
            if is_bl(w(d, off)):
                pass
        for off in range(ex - 0x40, ex, 4):
            insn = w(d, off)
            if (insn >> 24) == 0x37:  # tbnz w?
                imm = (insn >> 5) & 0x3fff
                if imm & 0x2000:
                    imm -= 0x4000
                t = off + imm * 4
                if t > ex:
                    obs["fdt_scan_success_branch"] = {"from": hex(off), "to": hex(t)}

    # setup_arch return site in start_kernel (next bl after setup_arch call)
    if "setup_arch_call_site" in obs:
        sc = int(obs["setup_arch_call_site"], 16)
        obs["after_setup_arch_bl"] = hex(sc + 4)

    # console_init: find xref "console [%s%d] enabled" or use known call ordering? identify kernel_init by "Failed to execute %s"
    fx = string_xrefs(d, b"Failed to execute %s")
    obs["failed_exec_xrefs"] = [(hex(a), hex(b)) for a, b in fx]
    noir = string_xrefs(d, b"No working init found")
    obs["no_working_init_xrefs"] = [(hex(a), hex(b)) for a, b in noir]
    un = string_xrefs(d, b"Unpacking initramfs")
    obs["unpacking_initramfs_xrefs"] = [(hex(a), hex(b)) for a, b in un]

    print(json.dumps(res, indent=2))
    if args.json:
        open(args.json, "w").write(json.dumps(res, indent=2) + "\n")


if __name__ == "__main__":
    main()
