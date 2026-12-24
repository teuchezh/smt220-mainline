#!/usr/bin/env python3
"""Reusable offline patcher/packager for SM-T220 (gta7litewifi) mainline test images.

Takes the known-good v12 mainline 6.18.9 Image.gz (decompressed Image),
replaces 32 bytes at a chosen file offset inside the Image with the
delay+PSCI SYSTEM_RESET routine (same as v13, with WFI loop fallback),
gzip-recompresses it exactly like v12/v14, and rebuilds:
  boot-<name>.img (Android boot v2, 32 MiB, DTBO big-endian)
  smt220-mainline-test-<name>.tar (Odin AP, USTAR, single boot.img)
  Image-<name> (decompressed patched Image, for audit)
  README-<name>.txt

All packaging constants were verified to reproduce boot-v12.img byte-for-byte
when the base Image is left unpatched (see --self-test).
"""
import argparse
import gzip
import hashlib
import os
import struct
import sys
import tarfile
import time

BASE_DIR = os.path.abspath(os.path.join(os.path.dirname(__file__), "..", "base"))
DEFAULT_OUT = os.path.abspath(os.path.join(os.path.dirname(__file__), "..", "candidates"))

PAGE = 2048
BASE = 0x40078000
KERNEL_OFF = 0x00008000
RAMDISK_OFF = 0x11a88000
SECOND_OFF = 0xbff88000
TAGS_OFF = 0x07808000
DTB_OFF = 0x07808000
OS_VERSION = 0x18000195
CMD_LINE = b"console=tty0 ignore_loglevel"
BOOT_SIZE = 33554432

# 8 AArch64 instructions, 32 bytes. Position independent (PC-relative only).
# mov x0,#9; movk x0,#0x8400,lsl16; mov x1,#0x1000000;
# loop: subs x1,x1,#1; b.ne loop; smc #0; wfi; b wfi
PATCH_WORDS = [
    0xd2800120,  # mov  x0, #9
    0xf2b08000,  # movk x0, #0x8400, lsl #16   -> x0 = 0x84000009 (PSCI SYSTEM_RESET)
    0xd2a02001,  # mov  x1, #0x1000000          -> ~16M loop iterations (~0.1-0.3 s)
    0xf1000421,  # subs x1, x1, #1
    0x54ffffe1,  # b.ne -4 (to subs)
    0xd4000003,  # smc  #0
    0xd503207f,  # wfi
    0x17ffffff,  # b    -4 (to wfi)
]
PATCH_BYTES = b"".join(struct.pack("<I", w) for w in PATCH_WORDS)
assert len(PATCH_BYTES) == 32

BASE_KERNEL_SHA256 = "51c24de99b3eced5234a9b02f7045ec83f6e5dd1aae7ed15d9ab380c83e561a8"
BASE_RAMDISK_SHA256 = "5b49cdcf03c8f7c5b794916a798deee89946ee932ab5c73786248fac27ad22b1"
BASE_DTB_SHA256 = "8c4a9adae2413993b37baa839837017482e988f999c20702812daa6323209f0b"


def sha256(data):
    return hashlib.sha256(data).hexdigest()


def pad_to(data, page=PAGE):
    return data + b"\0" * ((-len(data)) % page)


def make_dtbo(dtb, page=PAGE):
    # AOSP dt_table_header / dt_table_entry are BIG-ENDIAN (matches stock alpha boot.img)
    hdr = struct.pack(">8I", 0xd7b7ab1e, 32 + 32 + len(dtb), 32, 32, 1, 32, page, 0)
    ent = struct.pack(">8I", len(dtb), 64, 0, 0, 0, 0, 0, 0)
    return hdr + ent + dtb


def make_boot(kernel, ramdisk, dtbo, cmdline=CMD_LINE, pad_to_size=BOOT_SIZE):
    h = bytearray()
    h += b"ANDROID!"
    h += struct.pack("<I", len(kernel)) + struct.pack("<I", (BASE + KERNEL_OFF) & 0xffffffff)
    h += struct.pack("<I", len(ramdisk)) + struct.pack("<I", (BASE + RAMDISK_OFF) & 0xffffffff)
    h += struct.pack("<I", 0) + struct.pack("<I", (BASE + SECOND_OFF) & 0xffffffff)
    h += struct.pack("<I", (BASE + TAGS_OFF) & 0xffffffff)
    h += struct.pack("<I", PAGE) + struct.pack("<I", 2) + struct.pack("<I", OS_VERSION)
    h += b"\0" * 16
    h += cmdline.ljust(512, b"\0")[:512]
    h += b"\0" * 32 + b"\0" * 1024
    h += struct.pack("<I", 0) + struct.pack("<Q", 0) + struct.pack("<I", 1660)
    h += struct.pack("<I", len(dtbo)) + struct.pack("<Q", (BASE + DTB_OFF) & 0xffffffffffffffff)
    assert len(h) == 1660, len(h)
    out = pad_to(bytes(h)) + pad_to(kernel) + pad_to(ramdisk) + pad_to(dtbo)
    if pad_to_size:
        assert len(out) <= pad_to_size
        out = out + b"\0" * (pad_to_size - len(out))
    return out


def parse_boot(d):
    (magic, ksize, kaddr, rsize, raddr, ssize, saddr, tags, page, hver, osv) = struct.unpack_from("<8s10I", d, 0)
    assert magic == b"ANDROID!"
    rdtbo_size, = struct.unpack_from("<I", d, 64 + 512 + 32 + 1024)
    rdtbo_off, = struct.unpack_from("<Q", d, 64 + 512 + 32 + 1024 + 4)
    hsize, = struct.unpack_from("<I", d, 64 + 512 + 32 + 1024 + 12)
    dtb_size, = struct.unpack_from("<I", d, 64 + 512 + 32 + 1024 + 16)
    dtb_addr, = struct.unpack_from("<Q", d, 64 + 512 + 32 + 1024 + 20)
    cmdline = d[64:64 + 512].split(b"\0", 1)[0]
    extra = d[64 + 512 + 32:64 + 512 + 32 + 1024].split(b"\0", 1)[0]
    off = page
    kernel = d[off:off + ksize]; off += ((ksize + page - 1) // page) * page
    ramdisk = d[off:off + rsize]; off += ((rsize + page - 1) // page) * page
    dtbo = d[off:off + dtb_size]
    return dict(ksize=ksize, kaddr=kaddr, rsize=rsize, raddr=raddr, ssize=ssize,
                saddr=saddr, tags=tags, page=page, hver=hver, osv=osv,
                cmdline=cmdline, extra=extra, rdtbo_size=rdtbo_size,
                rdtbo_off=rdtbo_off, hsize=hsize, dtb_size=dtb_size,
                dtb_addr=dtb_addr, kernel=kernel, ramdisk=ramdisk, dtbo=dtbo)


def load_base(base_dir=BASE_DIR):
    kpath = os.path.join(base_dir, "kernel-Image-v12.gz")
    rpath = os.path.join(base_dir, "initramfs-v9.cpio.gz")
    dpath = os.path.join(base_dir, "smt220-test-v8.dtb")
    kgz = open(kpath, "rb").read()
    ramdisk = open(rpath, "rb").read()
    dtb = open(dpath, "rb").read()
    assert sha256(kgz) == BASE_KERNEL_SHA256, "unexpected base kernel-Image-v12.gz"
    assert sha256(ramdisk) == BASE_RAMDISK_SHA256, "unexpected base initramfs-v9.cpio.gz"
    assert sha256(dtb) == BASE_DTB_SHA256, "unexpected base smt220-test-v8.dtb"
    image = gzip.decompress(kgz)
    assert len(image) == 0x41312c, len(image)
    assert gzip.compress(image, compresslevel=9, mtime=0) == kgz, "gzip reproduction mismatch"
    return image, ramdisk, dtb


def build_from_image(image, ramdisk, dtb, cmdline=CMD_LINE):
    kgz = gzip.compress(image, compresslevel=9, mtime=0)
    dtbo = make_dtbo(dtb)
    boot = make_boot(kgz, ramdisk, dtbo, cmdline=cmdline)
    return boot, dtbo, kgz


def make_tar(boot, path, mtime=None):
    if mtime is None:
        mtime = int(time.time())
    with tarfile.open(path, "w", format=tarfile.USTAR_FORMAT) as t:
        ti = tarfile.TarInfo("boot.img")
        ti.size = len(boot)
        ti.mode = 0o644
        ti.mtime = mtime
        ti.uid = ti.gid = 0
        ti.uname = ti.gname = "root"
        import io
        t.addfile(ti, io.BytesIO(boot))


def validate_boot(boot, expected_image, ramdisk, dtb, cmdline=CMD_LINE):
    p = parse_boot(boot)
    assert len(boot) == BOOT_SIZE
    assert p["kaddr"] == 0x40080000 and p["raddr"] == 0x51b00000
    assert p["tags"] == 0x47880000 and p["dtb_addr"] == 0x47880000
    assert p["page"] == 2048 and p["hver"] == 2 and p["osv"] == OS_VERSION
    assert p["hsize"] == 1660 and p["cmdline"] == cmdline
    assert p["ramdisk"] == ramdisk
    # DTBO: 64-byte header + raw DT byte-exact
    assert p["dtbo"][:4] == b"\xd7\xb7\xab\x1e"
    hdr = struct.unpack(">8I", p["dtbo"][:32])
    ent = struct.unpack(">8I", p["dtbo"][32:64])
    assert hdr == (0xd7b7ab1e, 64 + len(dtb), 32, 32, 1, 32, 2048, 0)
    assert ent == (len(dtb), 64, 0, 0, 0, 0, 0, 0)
    assert p["dtbo"][64:] == dtb
    assert p["dtb_size"] == 64 + len(dtb)
    assert gzip.decompress(p["kernel"]) == expected_image
    return p


def self_test():
    """Verify packaging reproduces existing boot-v12.img byte-for-byte."""
    image, ramdisk, dtb = load_base()
    boot, _, _ = build_from_image(image, ramdisk, dtb)
    validate_boot(boot, image, ramdisk, dtb)
    ref = "/root/cheip-smt220/boot-v12.img"
    if os.path.exists(ref):
        r = open(ref, "rb").read()
        assert r == boot, "rebuilt boot image differs from boot-v12.img"
        print("self-test OK: rebuilt boot matches boot-v12.img byte-for-byte, sha256", sha256(boot))
    else:
        print("self-test OK (no reference boot-v12.img to compare), sha256", sha256(boot))


def patch_image(image, offset):
    assert offset % 4 == 0, "patch offset must be 4-byte aligned"
    assert 0 <= offset and offset + len(PATCH_BYTES) <= len(image), "offset outside Image"
    out = bytearray(image)
    out[offset:offset + len(PATCH_BYTES)] = PATCH_BYTES
    return bytes(out)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--self-test", action="store_true")
    ap.add_argument("--offset", default=None, help="file offset in decompressed Image (hex ok)")
    ap.add_argument("--name", default=None, help="candidate short name, e.g. v15-fdt-scan-ok")
    ap.add_argument("--out-dir", default=DEFAULT_OUT)
    ap.add_argument("--base-dir", default=BASE_DIR)
    ap.add_argument("--description", default="")
    ap.add_argument("--mtime", type=int, default=None)
    args = ap.parse_args()
    if args.self_test:
        self_test()
        return
    if args.offset is None or args.name is None:
        ap.error("--offset and --name are required (or use --self-test)")
    offset = int(args.offset, 0)
    image, ramdisk, dtb = load_base(args.base_dir)
    patched = patch_image(image, offset)
    assert patched[offset:offset + len(PATCH_BYTES)] == PATCH_BYTES
    # Sanity: patched bytes exact and no changes outside the 32-byte window
    diff = [i for i in range(len(image)) if image[i] != patched[i]]
    assert patched[offset:offset + len(PATCH_BYTES)] == PATCH_BYTES
    assert all(offset <= i < offset + len(PATCH_BYTES) for i in diff)
    boot, dtbo, kgz = build_from_image(patched, ramdisk, dtb)
    validate_boot(boot, patched, ramdisk, dtb)
    os.makedirs(args.out_dir, exist_ok=True)
    boot_path = os.path.join(args.out_dir, f"boot-{args.name}.img")
    img_path = os.path.join(args.out_dir, f"Image-{args.name}")
    gz_path = os.path.join(args.out_dir, f"kernel-Image-{args.name}.gz")
    tar_path = os.path.join(args.out_dir, f"smt220-mainline-test-{args.name}.tar")
    readme_path = os.path.join(args.out_dir, f"README-{args.name}.txt")
    open(boot_path, "wb").write(boot)
    open(img_path, "wb").write(patched)
    open(gz_path, "wb").write(kgz)
    make_tar(boot, tar_path, mtime=args.mtime)
    # Validate tar round-trip
    with tarfile.open(tar_path) as t:
        ms = t.getmembers()
        assert len(ms) == 1 and ms[0].name == "boot.img" and ms[0].size == len(boot)
        assert t.extractfile(ms[0]).read() == boot
    desc = args.description.strip()
    readme = f"""SM-T220 mainline offline candidate: {args.name}
====================================================

НЕ ПРОШИТО. Требует проверки через Odin (AP only) на устройстве.

База: mainline 6.18.9 Image (та же, что v12/v14), штатные DTB (smt220-test-v8.dtb)
и initramfs-v9.cpio.gz; упаковка boot.img/DTBO/cmdline идентична v12-v14
(console=tty0 ignore_loglevel).

Точка патча: file offset decompressed Image = 0x{offset:x}
(4-байтно выровнена; записано 32 байта):
  mov x0,#9; movk x0,#0x8400,lsl16; mov x1,#0x1000000;
  subs x1,x1,#1; b.ne .; smc #0; wfi; b .
То есть: задержка ~16M итераций, затем PSCI SYSTEM_RESET (0x84000009)
через SMC; если SMC вернётся — бесконечный WFI-цикл.

Ожидание:
- Быстрый сброс (частый PreLoader в Диспетчере устройств Windows, как v13)
  => код в этой точке ДОСТИГНУТ.
- Медленный сброс ~60 с (как v12) => выполнение не дошло до этой точки
  (или сбой/зависание раньше).

{desc}

Файлы:
- boot-{args.name}.img (sha256 {sha256(boot)})
- smt220-mainline-test-{args.name}.tar (sha256 {sha256(open(tar_path,'rb').read())})
- Image-{args.name} (sha256 {sha256(patched)})
- kernel-Image-{args.name}.gz (sha256 {sha256(kgz)})

После теста восстановить alpha: smt220-alpha/smt220-alpha-pstore-read2.tar.
"""
    open(readme_path, "w").write(readme)
    print(f"built {args.name}: offset=0x{offset:x}")
    print(f"  boot  {boot_path} {len(boot)} {sha256(boot)}")
    print(f"  tar   {tar_path} {os.path.getsize(tar_path)} {sha256(open(tar_path,'rb').read())}")
    print(f"  img   {img_path} {len(patched)} {sha256(patched)}")
    print(f"  gz    {gz_path} {len(kgz)} {sha256(kgz)}")
    print(f"  readme {readme_path}")


if __name__ == "__main__":
    main()
