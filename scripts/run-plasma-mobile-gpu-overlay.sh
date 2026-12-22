#!/bin/sh
# Start a full Plasma Mobile Wayland session with Zink on the PowerVR GE8320.
#
# Run from the test14 recovery initramfs (root shell). The alpha rootfs on
# /dev/mmcblk0p51 is mounted read-only and never modified; all changes and the
# extracted GPU overlay live in a tmpfs upper layer and disappear on reboot.
#
# Usage: sh run-plasma-mobile-gpu-overlay.sh [path/to/smt220-gpu-test14-overlay.tar.gz]
# Stop:  kill the processes inside /mnt/alpha (or reboot the tablet).

set -e

BUNDLE="${1:-$(dirname "$0")/smt220-gpu-test14-overlay.tar.gz}"
[ -f "$BUNDLE" ] || { echo "missing overlay bundle: $BUNDLE" >&2; exit 1; }
[ -e /dev/dri/renderD128 ] || { echo "PowerVR renderD128 missing (test14 kernel/module not loaded?)" >&2; exit 1; }
cat /sys/kernel/debug/dri/128/name 2>/dev/null | grep -q powervr || {
	echo "renderD128 is not PowerVR; aborting" >&2; exit 1; }

mkdir -p /mnt/alpha-ro /mnt/alpha /mnt/alpha-ovl
mountpoint -q /mnt/alpha-ro || mount -o ro /dev/mmcblk0p51 /mnt/alpha-ro
mountpoint -q /mnt/alpha-ovl || mount -t tmpfs -o size=512m tmpfs /mnt/alpha-ovl
mkdir -p /mnt/alpha-ovl/upper /mnt/alpha-ovl/work
mountpoint -q /mnt/alpha || mount -t overlay overlay \
	-o lowerdir=/mnt/alpha-ro,upperdir=/mnt/alpha-ovl/upper,workdir=/mnt/alpha-ovl/work /mnt/alpha

tar -xzf "$BUNDLE" -C /mnt/alpha

mountpoint -q /mnt/alpha/dev || mount --bind /dev /mnt/alpha/dev
mountpoint -q /mnt/alpha/proc || mount --bind /proc /mnt/alpha/proc
mountpoint -q /mnt/alpha/sys || mount --bind /sys /mnt/alpha/sys
mountpoint -q /mnt/alpha/run || mount -t tmpfs -o mode=755,size=128m tmpfs /mnt/alpha/run
mkdir -p /mnt/alpha/run/user/0 /mnt/alpha/run/udev
chmod 700 /mnt/alpha/run/user/0
# Share the initramfs udev database read-only so KWin's libinput sees the
# touchscreen/input devices (the initramfs already runs udevd).
if [ -d /run/udev ] && ! mountpoint -q /mnt/alpha/run/udev; then
	mount --bind /run/udev /mnt/alpha/run/udev
	mount -o remount,ro,bind /mnt/alpha/run/udev 2>/dev/null || true
fi
mkdir -p /dev/shm
mountpoint -q /dev/shm || mount -t tmpfs -o mode=1777,size=64m tmpfs /dev/shm

# Keep sound untouched: make audio daemons no-ops inside the overlay.
for b in pulseaudio pipewire wireplumber paplay pactl; do
	if [ -e "/mnt/alpha-ro/usr/bin/$b" ] || [ -e "/mnt/alpha-ro/bin/$b" ]; then
		printf '#!/bin/sh\nexit 0\n' > "/mnt/alpha/usr/bin/$b"
		chmod 755 "/mnt/alpha/usr/bin/$b"
	fi
done

cat > /mnt/alpha/tmp/run-plasma.sh <<'EOF'
#!/bin/sh
exec /usr/bin/env -i \
 PATH=/usr/local/sbin:/usr/local/bin:/usr/sbin:/usr/bin:/sbin:/bin \
 HOME=/home/anton USER=root LOGNAME=root SHELL=/bin/ash LANG=C.UTF-8 \
 XDG_RUNTIME_DIR=/run/user/0 XDG_SESSION_TYPE=wayland XDG_CURRENT_DESKTOP=KDE XDG_SESSION_DESKTOP=KDE \
 KWIN_DRM_DEVICES=/dev/dri/card0 KWIN_RENDER_NODES=/dev/dri/renderD128 \
 KWIN_COMPOSE=O2ES KWIN_DISABLE_VULKAN=1 QSG_RHI_BACKEND=opengl QT_QUICK_BACKEND=opengl \
 PVR_I_WANT_A_BROKEN_VULKAN_DRIVER=1 MESA_LOADER_DRIVER_OVERRIDE=zink GALLIUM_DRIVER=zink \
 VK_DRIVER_FILES=/usr/share/vulkan/icd.d/powervr_mesa_icd.aarch64.json \
 VK_ICD_FILENAMES=/usr/share/vulkan/icd.d/powervr_mesa_icd.aarch64.json \
 QT_QPA_PLATFORMTHEME=KDE EGL_PLATFORM=wayland \
 QT_QUICK_CONTROLS_STYLE=org.kde.breeze QT_QUICK_CONTROLS_MOBILE=true \
 QT_ENABLE_GLYPH_CACHE_WORKAROUND=1 PLASMA_INTEGRATION_USE_PORTAL=1 \
 PLASMA_PLATFORM=phone:handset \
 dbus-run-session -- /usr/bin/startplasmamobile
EOF
chmod 755 /mnt/alpha/tmp/run-plasma.sh

rm -f /mnt/alpha/tmp/plasma-session.log
chroot /mnt/alpha /bin/sh -c 'nohup /tmp/run-plasma.sh > /tmp/plasma-session.log 2>&1 &'
echo "Plasma Mobile launched in /mnt/alpha; log: /mnt/alpha/tmp/plasma-session.log"
echo "KWin should log 'Chose /dev/dri/renderD128 as the primary GPU' with debug logging."
