# test20 initramfs helpers

`usb_gadget_setup_debug.sh` (installed as `/usr/bin/usb_gadget_setup_debug.sh`):
- USB gadget configfs fields: `idVendor=0x1d6b`, `idProduct=0x0104`,
  serial `postmarketOS`, MS OS descriptors `RNDIS`/`5162001`.
- `bcdDevice` is written explicitly as `0x0100` (USB 1.00) so the
  Windows hardware ID is stable (`USB\VID_1D6B&PID_0104&REV_0100`).
  The kernel configfs default was `get_default_bcdDevice()` =
  `bin2bcd(LINUX_VERSION_MAJOR)<<8 | bin2bcd(LINUX_VERSION_PATCHLEVEL)`
  (7.3 -> `0x0703`, alpha 4.19 -> `0x0419`), which made Windows treat
  every alpha/mainline switch as a new device (Code 28).

`init_2nd-test20d.sh` (final):
- early alpha overlay mount: create `/mnt/alpha-ro`, mount p51 ro; mount
  tmpfs on `/mnt/alpha-ovl`; ONLY THEN `mkdir -p /mnt/alpha-ovl/upper
  /mnt/alpha-ovl/work`; mount overlay on `/mnt/alpha` (the test20b/c
  builds created upper/work before mounting tmpfs, hiding them and
  failing the overlay mount).
- UCM2 files copied into the overlay upper (waits up to 60 s for
  `/mnt/alpha/usr/share/alsa/ucm2`).
- 600 s guard: if `wlan0` has no IPv4, `reboot -f` back to alpha.
