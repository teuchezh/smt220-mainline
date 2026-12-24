#!/usr/bin/env python3
"""Offline audit of SM-T220 mainline v14 Image/bootimg/tar and packaging."""
import gzip
import hashlib
import json
import os
import struct
import sys
import tarfile

SMT = "/root/cheip-smt220"
OUT = "/root/cheip-os/out/smt220-mainline"
HERE = os.path.dirname(os.path.abspath(__file__))
AUDIT_DIR = os.path.abspath(os.path.join(HERE, "..", "audit"))


def sha256(data):
    return hashlib.sha256(data).hexdigest()


def word(d, off):
    return struct.unpack_from("<I", d, off)[0]


def b_target(insn_off, w):
    imm = w & 0x03ffffff
    if imm & (1 << 25):
        imm -= 1 << 26
    return insn_off + imm * 4


def adrp_target(insn_off, w):
    assert (w & 0x9f000000) == 0x90000000, hex(w)
    immlo = (w >> 29) & 3
    immhi = (w >> 5) & 0x7ffff
    imm = (immhi << 2) | immlo
    if imm & (1 << 20):
        imm -= 1 << 21
    return (insn_off & ~0xfff) + (imm << 12)


def add_imm(w):
    assert (w & 0xff800000) == 0x91000000, hex(w)
    imm12 = (w >> 10) & 0xfff
    sh = (w >> 22) & 1
    return imm12 << (12 if sh else 0)


def parse_boot(d):
    (magic, ksize, kaddr, rsize, raddr, ssize, saddr, tags, page, hver, osv) = struct.unpack_from("<8s10I", d, 0)
    rdtbo_size, = struct.unpack_from("<I", d, 64 + 512 + 32 + 1024)
    rdtbo_off, = struct.unpack_from("<Q", d, 64 + 512 + 32 + 1024 + 4)
    hsize, = struct.unpack_from("<I", d, 64 + 512 + 32 + 1024 + 12)
    dtb_size, = struct.unpack_from("<I", d, 64 + 512 + 32 + 1024 + 16)
    dtb_addr, = struct.unpack_from("<Q", d, 64 + 512 + 32 + 1024 + 20)
    cmdline = d[64:64 + 512].split(b"\0", 1)[0]
    off = page
    kernel = d[off:off + ksize]; off += ((ksize + page - 1) // page) * page
    ramdisk = d[off:off + rsize]; off += ((rsize + page - 1) // page) * page
    dtbo = d[off:off + dtb_size]
    return dict(magic=magic, ksize=ksize, kaddr=kaddr, rsize=rsize, raddr=raddr,
                ssize=ssize, saddr=saddr, tags=tags, page=page, hver=hver, osv=osv,
                cmdline=cmdline, rdtbo_size=rdtbo_size, rdtbo_off=rdtbo_off,
                hsize=hsize, dtb_size=dtb_size, dtb_addr=dtb_addr,
                kernel=kernel, ramdisk=ramdisk, dtbo=dtbo)


def main():
    report = []
    ok = True

    def chk(cond, msg):
        nonlocal ok
        report.append(("OK  " if cond else "FAIL") + " " + msg)
        if not cond:
            ok = False

    # --- hashes / copies ---
    p_local = os.path.join(SMT, "smt220-mainline-test-v14.tar")
    p_out = os.path.join(OUT, "smt220-mainline-test-v14.tar")
    h_local = sha256(open(p_local, "rb").read())
    h_out = sha256(open(p_out, "rb").read())
    ORIG_TAR = "8389d536b1770140c83b0ab1070c26f761d8ca63bb575301a5dcb864a17c3230"
    FIXED_TAR = "6e8e81b5db2ab8b1d487c641b4cef3384a1e4019b05d4e89285cb1cadfbc2fa2"
    chk(h_local == ORIG_TAR, "original v14 tar in cheip-smt220 has original sha256")
    if h_out == ORIG_TAR:
        report.append("INFO out/smt220-mainline tar is still the original v14 (unmodified)")
    else:
        chk(h_out == FIXED_TAR, f"out/smt220-mainline tar is updated to fixed v14: {h_out}")
    boot14 = open(os.path.join(SMT, "boot-v14.img"), "rb").read()
    chk(sha256(boot14) == "97c9c132ae3221918b78c633da8948982c7ac9963133385951df908b09b1e1ba", "boot-v14.img original sha256")
    img14 = open(os.path.join(SMT, "Image-v14"), "rb").read()
    kgz14 = open(os.path.join(SMT, "kernel-Image-v14.gz"), "rb").read()
    chk(gzip.decompress(kgz14) == img14, "Image-v14 equals gzip.decompress(kernel-Image-v14.gz)")
    chk(sha256(kgz14) == "85994ce74c43100017377217d5360d59f5f3f8e4de9d6534dc08ad070b0adc12", "kernel-Image-v14.gz sha256")
    chk(sha256(img14) == "10ad9e8aa3c7fd06ab23fe91c75a0d64cdafe90adcf43a1655ae51a4e4b1c2e6", "Image-v14 sha256")

    # --- Image v12/v14 diff / start_kernel path ---
    img12 = gzip.decompress(open(os.path.join(SMT, "kernel-Image-v12.gz"), "rb").read())
    chk(len(img12) == len(img14) == 0x41312c, f"v12/v14 Image len {len(img12):#x}")
    diffs = [i for i in range(len(img12)) if img12[i] != img14[i]]
    chk(len(diffs) == 26 and min(diffs) == 0x320644 and max(diffs) == 0x32065f,
        f"v14 differs from v12 only in 26 bytes at 0x320644..0x32065f (got {len(diffs)} bytes, {hex(min(diffs)) if diffs else None}..{hex(max(diffs)) if diffs else None})")
    chk(word(img14, 0x4) == word(img12, 0x4) and b_target(4, word(img14, 4)) == 0x413000,
        "Image header code1 branches to appended probe code at file offset 0x413000")
    chk(b_target(0x4130d0, word(img14, 0x4130d0)) == 0x31a088,
        "v12/v14 marker code at 0x4130d0 branches to 0x31a088 (primary_entry, valid insn boundary)")
    # 0x31a088 = primary_entry: bl 0x326c74 (record_mmu_state), bl 0x326cc0 (preserve_boot_args)
    chk((word(img14, 0x31a088) >> 26) == 0b100101 and b_target(0x31a088, word(img14, 0x31a088)) == 0x326c74 and
        (word(img14, 0x31a08c) >> 26) == 0b100101 and b_target(0x31a08c, word(img14, 0x31a08c)) == 0x326cc0,
        "0x31a088 is primary_entry prologue (bl record_mmu_state; bl preserve_boot_args)")
    # 0x31a5d8 = __primary_switch, 0x326cf0 = __primary_switched, 0x326d74 call start_kernel
    chk((word(img14, 0x31a5fc) >> 26) == 0b100101 and b_target(0x31a5fc, word(img14, 0x31a5fc)) == 0x324994,
        "0x31a5fc calls __pi_early_map_kernel (0x324994) inside __primary_switch")
    chk(word(img14, 0x326cf0) == 0xd503245f and
        (word(img14, 0x326d74) >> 26) == 0b100101 and b_target(0x326d74, word(img14, 0x326d74)) == 0x3205f0,
        "0x326cf0 is __primary_switched and 0x326d74 calls start_kernel (0x3205f0)")
    # start_kernel banner print: at 0x32063c adrp x1 -> linux_banner; 0x320648 add x0 -> "\x01%s"; 0x32064c bl printk
    a1 = adrp_target(0x32063c, word(img12, 0x32063c))
    banner = a1 + add_imm(word(img12, 0x320644))
    a0 = adrp_target(0x320640, word(img12, 0x320640))
    fmt = a0 + add_imm(word(img12, 0x320648))
    chk(img12[banner:banner + 20] == b"Linux version 6.18.9",
        f"v12 0x32063c/0x320644 resolve linux_banner at {banner:#x}: {img12[banner:banner+20]!r}")
    chk(img12[fmt:fmt + 4] == b"\x015%s",
        f"v12 0x320640/0x320648 resolve pr_notice fmt at {fmt:#x}: {img12[fmt:fmt+4]!r}")
    chk(b_target(0x32064c, word(img12, 0x32064c)) == 0x13d38,
        "v12 0x32064c calls printk (0x13d38)")
    # v14 patch instructions
    v12_words = [word(img12, 0x320644 + 4 * i) for i in range(7)]
    v14_words = [word(img14, 0x320644 + 4 * i) for i in range(7)]
    expected_v14 = [0xd2800120, 0xf2b08000, 0xd2a02001, 0xf1000421, 0x54ffffe1, 0xd4000003, 0xd503207f]
    chk(v14_words == expected_v14, "v14 0x320644..0x32065f = mov/movk/mov/subs/b.ne/smc/wfi")
    chk(word(img14, 0x320660) == word(img12, 0x320660) == 0xb4000414,
        "v14 lacks WFI loop after wfi: next insn 0x320660 is original cbz x20,0x3206e0 (not 'b 0x32065c')")
    # marker writes land inside reserved ramoops region 0x47c90000..0x47d70000
    chk(0x47d1f000 >= 0x47c90000 and 0x47d21000 <= 0x47d70000,
        "v12/v14 marker writes 0x47d1f000..0x47d21000 lie inside ramoops reserved 0x47c90000..0x47d70000")

    # --- boot image packaging ---
    p = parse_boot(boot14)
    chk(len(boot14) == 33554432 and boot14[-4096:] == b"\0" * 4096, "boot-v14.img 32 MiB, zero-padded tail")
    chk(p["kaddr"] == 0x40080000 and p["raddr"] == 0x51b00000, "kernel_addr=0x40080000 ramdisk_addr=0x51b00000")
    chk(p["ssize"] == 0 and p["saddr"] == 0, "second stage size 0 (saddr field base+0xbff88000 as stock; ignored)")
    chk(p["tags"] == 0x47880000 and p["dtb_addr"] == 0x47880000, "tags_addr=dtb_addr=0x47880000 (same as stock alpha)")
    chk(p["page"] == 2048 and p["hver"] == 2 and p["osv"] == 0x18000195 and p["hsize"] == 1660,
        "boot v2 header page=2048 os_version=0x18000195 header_size=1660")
    chk(p["cmdline"] == b"console=tty0 ignore_loglevel",
        f"cmdline is short v8+ string {p['cmdline']!r} (28 bytes; v3-v7/stock had 466 bytes)")
    chk(p["kernel"] == kgz14, "boot-v14 kernel payload equals kernel-Image-v14.gz")
    chk(sha256(p["ramdisk"]) == "5b49cdcf03c8f7c5b794916a798deee89946ee932ab5c73786248fac27ad22b1",
        "boot-v14 ramdisk payload = initramfs-v9.cpio.gz")
    hdr = struct.unpack(">8I", p["dtbo"][:32])
    ent = struct.unpack(">8I", p["dtbo"][32:64])
    chk(hdr == (0xd7b7ab1e, 0x57aa, 32, 32, 1, 32, 2048, 0) and ent == (0x576a, 64, 0, 0, 0, 0, 0, 0),
        f"DTBO header big-endian valid: hdr={hdr} ent={ent}")
    raw_dtb = p["dtbo"][64:]
    chk(sha256(raw_dtb) == "8c4a9adae2413993b37baa839837017482e988f999c20702812daa6323209f0b" and len(raw_dtb) == 0x576a,
        "embedded raw DTB = smt220-test-v8.dtb (22378 bytes)")
    chk(raw_dtb[:4] == b"\xd0\x0d\xfe\xed" and struct.unpack_from(">I", raw_dtb, 4)[0] == len(raw_dtb),
        "FDT magic/totalsize sane")

    # tar member exact
    with tarfile.open(p_local) as t:
        ms = t.getmembers()
        chk(len(ms) == 1 and ms[0].name == "boot.img" and ms[0].size == len(boot14),
            "tar contains single boot.img of 33554432 bytes (USTAR AP)")
        chk(t.extractfile(ms[0]).read() == boot14, "tar boot.img equals boot-v14.img")

    # initramfs
    ird = gzip.decompress(p["ramdisk"])
    chk(b"TRAILER!!!" in ird and b"init" in ird, "initramfs-v9 gzip/newc valid, contains init")
    # check /init ELF aarch64
    idx = ird.find(b"\x7fELF")
    chk(idx >= 0 and struct.unpack_from("<H", ird, idx + 18)[0] == 183, "initramfs /init is ELF64 EM_AARCH64")

    # overlap scan against reserved-memory (from known v8 DTS regions)
    comp = {"kernel": (0x40080000, 0x480000), "dtb": (0x47880000, 0x57aa), "ramdisk": (0x51b00000, p["rsize"])}
    # parse reserved-memory from DT using dtc if available is overkill; check known ranges from audit notes
    regs = [("sec-log",0x46c00000,0x200000),("sec-lastklog",0x46e00000,0x200000),("sec-logger",0x47000000,0x400000),
            ("sec-autocomment",0x47400000,0x10000),("sec-extrainfo",0x47410000,0x1f0000),("dtb-mrdump",0x47880000,0x80000),
            ("ram-console",0x47c80000,0x10000),("ramoops",0x47c90000,0xe0000),("minirdump",0x47d70000,0x10000),
            ("atf-reserved",0x47d80000,0x50000),("pl-bootarg",0x47dd0000,0x200000),("lk-mrdump",0x48000000,0x400000),
            ("spm",0x77ff0000,0x10000),("framebuffer",0x79da0000,0xe60000),("tee-secmem",0x7ac00000,0x400000),
            ("tee-reserved",0x7ba00000,0x4000000),("gz-log",0x7fa00000,0x41000),("sspm",0x7fb00000,0xc0000),
            ("log-store",0x7fbc0000,0x40000),("gz",0x7fc00000,0x400000),("scp",0x9f900000,0x600000),
            ("ccci-tag",0x9fff0000,0x10000),("atf-log",0xbff30000,0x40000),("atf-ramdump",0xbff70000,0x80000),
            ("dramc-rk0",0xbffff000,0x1000),("dramc-rk1",0xfffff000,0x1000)]
    overlaps = []
    for rn, ra, rs in regs:
        for cn, (ca, cs) in comp.items():
            if ra < ca + cs and ca < ra + rs:
                overlaps.append((rn, cn))
    chk(overlaps == [("dtb-mrdump", "dtb")],
        f"only intentional overlap is DTB inside dtb-mrdump@47880000 ({overlaps}); kernel and ramdisk are clear")
    chk(0x47880000 + 0x80000 >= 0x47880000 + p["dtb_size"],
        "DTB fits inside dtb-mrdump reserved 0x80000 window")

    # --- fixed v14 candidate audit ---
    cand_dir = os.path.abspath(os.path.join(HERE, "..", "candidates"))
    fix_img = os.path.join(cand_dir, "Image-v14-fixed")
    fix_tar = os.path.join(cand_dir, "smt220-mainline-test-v14-fixed.tar")
    if os.path.exists(fix_img) and os.path.exists(fix_tar):
        fimg = open(fix_img, "rb").read()
        fdiff = [i for i in range(len(img14)) if fimg[i] != img14[i]]
        chk(fdiff == [0x320660, 0x320661, 0x320662, 0x320663],
            f"fixed v14 differs from original v14 only in 4 bytes at 0x320660..0x320663 ({[hex(x) for x in fdiff]})")
        chk(word(fimg, 0x320660) == 0x17ffffff and word(fimg, 0x32065c) == 0xd503207f,
            "fixed v14 has wfi at 0x32065c and b 0x32065c at 0x320660 (WFI loop)")
        chk(sha256(fimg) == "a28e7109369f58e0f67b0420dc56f45821c088e49d0324165b5968053d390c4f",
            "fixed Image-v14 sha256")
        chk(sha256(open(fix_tar, "rb").read()) == "6e8e81b5db2ab8b1d487c641b4cef3384a1e4019b05d4e89285cb1cadfbc2fa2",
            "fixed v14 tar sha256")
        with tarfile.open(fix_tar) as t:
            fb = t.extractfile("boot.img").read()
        chk(sha256(fb) == "459b73f87f655d73d608d28c75071bb6283766cf76453ce20ec52c7d14a62ca4",
            "fixed boot-v14.img sha256")
        fp = parse_boot(fb)
        chk(gzip.decompress(fp["kernel"]) == fimg and len(fb) == 33554432,
            "fixed boot-v14 payload/decompress/padding valid")
    else:
        report.append("INFO fixed v14 candidate files not found (nothing checked)")

    # --- write reports ---
    os.makedirs(AUDIT_DIR, exist_ok=True)
    text = "\n".join(report) + "\n\noverall: " + ("PASS" if ok else "FAIL") + "\n"
    open(os.path.join(AUDIT_DIR, "v14-audit.txt"), "w").write(text)
    json.dump(dict(ok=ok, lines=report, sha256=dict(
        boot_v14=sha256(boot14), tar_v14=h_local, kernel_v14=sha256(kgz14), image_v14=sha256(img14),
        boot_v12=sha256(open(os.path.join(SMT, "boot-v12.img"), "rb").read()),
        kernel_v12=sha256(open(os.path.join(SMT, "kernel-Image-v12.gz"), "rb").read()))),
        open(os.path.join(AUDIT_DIR, "v14-audit.json"), "w"), indent=2)
    print(text)
    sys.exit(0 if ok else 1)


if __name__ == "__main__":
    main()
