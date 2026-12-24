#!/usr/bin/env python3
"""Package a freshly built mainline Image.gz + board DTB into SM-T220 boot.img/tar.

Uses the same verified v12-v14 boot v2 header / big-endian DTBO / USTAR tar
layout as tools/patch_bootimg.py. Recompresses the Image with Python gzip
(level 9, mtime=0) for byte-deterministic packaging and validates all fields.
"""
import argparse
import gzip
import hashlib
import os
import sys
import tarfile

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import patch_bootimg as pb

DEFAULT_RAMDISK = "/root/cheip-smt220/initramfs-v9.cpio.gz"


def sha(data):
    return hashlib.sha256(data).hexdigest()


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--image-gz", required=True)
    ap.add_argument("--dtb", required=True)
    ap.add_argument("--ramdisk", default=DEFAULT_RAMDISK)
    ap.add_argument("--name", required=True)
    ap.add_argument("--out-dir", required=True)
    ap.add_argument("--description", default="")
    ap.add_argument("--mtime", type=int, default=None)
    ap.add_argument("--cmdline", default=pb.CMD_LINE.decode())
    args = ap.parse_args()

    image_gz_raw = open(args.image_gz, "rb").read()
    image = gzip.decompress(image_gz_raw)
    kgz = gzip.compress(image, compresslevel=9, mtime=0)
    assert gzip.decompress(kgz) == image
    ramdisk = open(args.ramdisk, "rb").read()
    assert sha(ramdisk) == pb.BASE_RAMDISK_SHA256, "unexpected initramfs"
    dtb = open(args.dtb, "rb").read()
    assert dtb[:4] == b"\xd0\x0d\xfe\xed", "not a DTB"

    cmdline = args.cmdline.encode()
    boot, dtbo, _ = pb.build_from_image(image, ramdisk, dtb, cmdline=cmdline)
    pb.validate_boot(boot, image, ramdisk, dtb, cmdline=cmdline)
    os.makedirs(args.out_dir, exist_ok=True)
    boot_path = os.path.join(args.out_dir, f"boot-{args.name}.img")
    img_path = os.path.join(args.out_dir, f"Image-{args.name}")
    gz_path = os.path.join(args.out_dir, f"kernel-Image-{args.name}.gz")
    dtb_path = os.path.join(args.out_dir, f"smt220-test-{args.name}.dtb")
    tar_path = os.path.join(args.out_dir, f"smt220-mainline-test-{args.name}.tar")
    readme_path = os.path.join(args.out_dir, f"README-{args.name}.txt")
    open(boot_path, "wb").write(boot)
    open(img_path, "wb").write(image)
    open(gz_path, "wb").write(kgz)
    open(dtb_path, "wb").write(dtb)
    pb.make_tar(boot, tar_path, mtime=args.mtime)
    with tarfile.open(tar_path) as t:
        ms = t.getmembers()
        assert len(ms) == 1 and ms[0].name == "boot.img"
        assert t.extractfile(ms[0]).read() == boot
    desc = args.description.strip()
    readme = f"""SM-T220 mainline candidate: {args.name}
=========================================

НЕ ПРОШИТО. Офлайн-сборка; требует проверки через Odin (AP only).

{desc}

Упаковка: Android boot header v2, page=2048, os_version=0x18000195,
kernel_addr=0x40080000, ramdisk_addr=0x51b00000, dtb_addr/tags=0x47880000,
cmdline "{args.cmdline}", DTBO big-endian, ramdisk
initramfs-v9.cpio.gz. Tar USTAR с одним boot.img (32 MiB payload).

Файлы и sha256:
- boot-{args.name}.img              {sha(boot)}
- smt220-mainline-test-{args.name}.tar {sha(open(tar_path,'rb').read())}
- Image-{args.name}                  {sha(image)}
- kernel-Image-{args.name}.gz       {sha(kgz)}
- smt220-test-{args.name}.dtb       {sha(dtb)}

После теста восстановить alpha: smt220-alpha/smt220-alpha-pstore-read2.tar.
"""
    open(readme_path, "w").write(readme)
    print(f"built {args.name}")
    print("  boot", boot_path, len(boot), sha(boot))
    print("  tar ", tar_path, os.path.getsize(tar_path), sha(open(tar_path, "rb").read()))
    print("  img ", img_path, len(image), sha(image))
    print("  gz  ", gz_path, len(kgz), sha(kgz))
    print("  dtb ", dtb_path, len(dtb), sha(dtb))
    print("  readme", readme_path)


if __name__ == "__main__":
    main()
