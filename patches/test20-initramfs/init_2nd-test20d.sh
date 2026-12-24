#!/bin/busybox ash
# shellcheck disable=SC1091

# This is the "real" init.sh script, it's either jumped to immediately
# from init.sh, or loaded from initramfs-extra on the boot partition
# on space constrained devices with deviceinfo_create_initfs_extra="true".

# The set -a in init.sh only exports variables, not functions
. /init_functions.sh
. /init_functions_2nd.sh

# Handle halt/poweroff/reboot
# Signals from busybox/halt.c
trap 'halt -f' USR1
trap 'poweroff -f' USR2
trap 'reboot -f' TERM

# SMT220 test18/taken for test19: record init_2nd start timestamp early.
read _smt_upt </proc/uptime
printf '<6>SMT220-TEST20D init_2nd start uptime=%s\n' "$_smt_upt" > /dev/kmsg 2>/dev/null || true

# SMT220 test20b: mount the alpha overlay early so Wi-Fi/UCM do not depend on GPU probe.
mkdir -p /mnt/alpha-ro /mnt/alpha-ovl /mnt/alpha
if ! mountpoint -q /mnt/alpha-ro; then mount -o ro /dev/mmcblk0p51 /mnt/alpha-ro 2>/dev/null || true; fi
if ! mountpoint -q /mnt/alpha-ovl; then mount -t tmpfs -o size=512m tmpfs /mnt/alpha-ovl 2>/dev/null || true; fi
mkdir -p /mnt/alpha-ovl/upper /mnt/alpha-ovl/work
if ! mountpoint -q /mnt/alpha; then mount -t overlay overlay -o lowerdir=/mnt/alpha-ro,upperdir=/mnt/alpha-ovl/upper,workdir=/mnt/alpha-ovl/work /mnt/alpha 2>/dev/null || true; fi
printf '<6>SMT220-ALPHA-MOUNT alpha=[%s] wpa=[%s]\n' "$(mountpoint -q /mnt/alpha && echo yes || echo no)" "$([ -x /mnt/alpha/usr/bin/wpa_supplicant ] && echo yes || echo no)" > /dev/kmsg 2>/dev/null || true

# SMT220 test8: start SSH, watchdog feeder, telnetd and USB setup FIRST,
# all independent and non-blocking.

# 1) SSH (binds 0.0.0.0:22 as soon as init runs)
/usr/bin/dropbear -p 22 -R -E -F >/tmp/dropbear.log 2>&1 &
DROPBEAR_PID=$!

# 2) Watchdog feeder: ONE open fd, write '1' on the same fd, never close.
(
	w=""
	while [ -z "$w" ]; do
		if [ -e /dev/watchdog0 ]; then w=/dev/watchdog0; break; fi
		if [ -e /dev/watchdog ]; then w=/dev/watchdog; break; fi
		sleep 0.2
	done
	exec 3>"$w" || exit 0
	while true; do
		printf '1' >&3 2>/dev/null || true
		sleep 2
	done
) &
WATCHDOG_FEEDER_PID=$!

# 3) Telnet without waiting for network: listen on all addresses, port 23.
telnetd -b 0.0.0.0:23 -l /bin/sh >/tmp/telnetd.log 2>&1 &

# 4) USB gadget setup in background with tracing/timeouts (never blocks init).
/usr/bin/usb_gadget_setup_debug.sh >/tmp/usb-setup.stdout 2>&1 &
USB_SETUP_PID=$!

# 5) udev in background too (with timeout inside) so it cannot block init.
# 6) GPU test14: load powervr in background after SSH/USB are already up.
(
	sleep 5
	if [ -d "/usr/lib/modules/$(uname -r)" ]; then
		/usr/bin/modprobe powervr >/tmp/gpu-load.log 2>&1
		echo "modprobe_rc=$?" >>/tmp/gpu-load.log
		dmesg | grep -i powervr | tail -40 >/tmp/gpu-dmesg.txt 2>&1
	fi
) &

# 6b) test15: autostart persisted GPU Plasma overlay (marker /opt/powervr-gpu/autostart)
if [ -x /usr/bin/gpu-plasma-autostart ]; then
	/usr/bin/gpu-plasma-autostart >/tmp/gpu-plasma-autostart.log 2>&1 &
fi

# 6d) test20d: install Omamobile UCM2 into the alpha overlay (wait up to 60s if not yet mounted)
(
	n=0
	while [ "$n" -lt 60 ] && [ ! -d /mnt/alpha/usr/share/alsa/ucm2 ]; do n=$((n+1)); sleep 1; done
	if [ -d /mnt/alpha/usr/share/alsa/ucm2 ]; then
		mkdir -p /mnt/alpha/usr/share/alsa/ucm2
		cp -a /usr/share/omamobile-ucm2/. /mnt/alpha/usr/share/alsa/ucm2/ 2>/tmp/ucm-copy.log
	fi
) &

# 6c) test18: Wi-Fi after function drivers and alpha overlay are ready
(
	n=0
	while [ "$n" -lt 40 ] && [ ! -x /mnt/alpha/usr/bin/wpa_supplicant ]; do n=$((n+1)); sleep 1; done
	if [ -x /usr/bin/wifi-up.sh ]; then
		/usr/bin/wifi-up.sh >/tmp/wifi-up.log 2>&1
	fi
) &

# 6e) test20b safety: if wlan0 never gets an IPv4 address, return to alpha via reset.
(
	sleep 600
	if ! ip -4 addr show wlan0 2>/dev/null | grep -q "inet "; then
		printf '<6>SMT220-WATCHDOG-GUARD: wlan0 has no IPv4 after 600s, rebooting\n' > /dev/kmsg 2>/dev/null || true
		reboot -f
	fi
) &

( timeout 15 udevd -d --resolve-names=never; timeout 15 udevadm trigger --type=devices --action=add; timeout 15 udevadm settle ) >/tmp/udev.log 2>&1 &

if [ -e /stay_initramfs ]; then
	mount -t pstore pstore /sys/fs/pstore 2>/dev/null || true
	mount -t debugfs none /sys/kernel/debug 2>/dev/null || true
	ln -sf /sys/kernel/debug /d
	cat > /README <<'EOF'
SMT220 7.3.5 test8 initramfs debug shell (NO switch_root, NO X/OpenRC)
  USB RNDIS 172.16.42.1, DHCP 172.16.42.2-10
  SSH:     ssh root@172.16.42.1   (alpha root password/key)
  Telnet:  telnet 172.16.42.1     (no password, USB only)
  Logs:    /sys/fs/pstore/console-ramoops-0, dmesg, /tmp/dropbear.log,
           /tmp/usb-setup.log, /tmp/telnetd.log, /tmp/udev.log
  Optional: touch /tmp/continue_boot -> proceed to alpha rootfs (OpenRC/X)
EOF
	# Periodic compact status to console/kmsg so a photo shows progress.
	n=0
	while [ ! -e /tmp/continue_boot ]; do
		t=$(cat /proc/uptime 2>/dev/null); t=${t%%.*}
		g1="$CONFIGFS/g1"
		udc=$(ls /sys/class/udc 2>/dev/null | tr '
' ' ')
		g1udc=$(cat "$g1/UDC" 2>/dev/null | tr -d '
')
		funcs=$(ls "$g1/functions" 2>/dev/null | tr '
' ' ')
		nets=$(ls /sys/class/net 2>/dev/null | grep -E 'usb|rndis|ncm' | tr '
' ' ')
		last=$(tail -n 1 /tmp/usb-setup.log 2>/dev/null | cut -c1-140)
		st="SMT220-STATUS [$t] udc=[$udc] g1UDC=[$g1udc] funcs=[$funcs] net=[$nets] procs=[db:$(pidof dropbear 2>/dev/null) td:$(pidof telnetd 2>/dev/null)] last=[$last]"
		printf '<6>%s
' "$st" > /dev/kmsg 2>/dev/null || echo "$st"
		osif="$g1/functions/rndis.usb0/os_desc/interface.rndis"
		compat=$(tr -d '\000' < "$osif/compatible_id" 2>/dev/null)
		sub=$(tr -d '\000' < "$osif/sub_compatible_id" 2>/dev/null)
		osls=$(ls -la "$g1/os_desc" 2>/dev/null | tr '
' ';' | cut -c1-220)
		desc="SMT220-DESC [$t] vid=[$(cat "$g1/idVendor" 2>/dev/null)] pid=[$(cat "$g1/idProduct" 2>/dev/null)] bcdUSB=[$(cat "$g1/bcdUSB" 2>/dev/null)] bcdDevice=[$(cat "$g1/bcdDevice" 2>/dev/null)] ifname=[$(cat "$g1/functions/rndis.usb0/ifname" 2>/dev/null)] os_use=[$(cat "$g1/os_desc/use" 2>/dev/null)] os_code=[$(cat "$g1/os_desc/b_vendor_code" 2>/dev/null)] os_sign=[$(cat "$g1/os_desc/qw_sign" 2>/dev/null)] compat=[$compat] sub=[$sub] link=[$(readlink -f "$g1/os_desc/c.1" 2>/dev/null)] osls=[$osls]"
		printf '<6>%s
' "$desc" > /dev/kmsg 2>/dev/null || echo "$desc"
		n=$((n+1))
		sleep 10
	done
fi
# Start splash
if [ "$nosplash" != "y" ] && [ "$IN_CI" = "false" ]; then
	setup_framebuffer
	splash_start
	splash_set_message "Loading"
fi

setup_dynamic_partitions "${deviceinfo_super_partitions:=}"

run_hooks /hooks

if [ "$debug_shell" = "y" ]; then
	debug_shell
fi

check_keys

# If running from initramfs-extra this will be a no-op since it was
# called before to mount the boot partition
mount_subpartitions

run_hooks /hooks-extra

sleep 5
delete_old_install_partition
resize_root_partition
unlock_root_partition
resize_root_filesystem
/dump_dbg.sh
mkdir -p /sysroot && mount -t ext4 /dev/mmcblk0p51 /sysroot
resize_filesystem_after_mount /sysroot

# Mount boot partition into sysroot if needed since some
# old installations don't have a proper /etc/fstab file. See #2800
if [ -z "$(cat /sysroot/etc/fstab | grep -v "#" | tr -d '[:space:]')" ]; then
	wait_boot_partition
	mount_boot_partition /sysroot/boot "rw"
fi

init="/sbin/init"
setup_bootchart2

# Switch root
run_hooks /hooks-cleanup

echo "Switching root"

# Restore stdout and stderr to their original values if they
# were stashed
if [ -e "/proc/1/fd/3" ]; then
	exec 1>&3 2>&4
elif [ "$debug_shell" != "y" ]; then
	echo "$LOG_PREFIX Disabling console output again (use 'pmos.debug-shell' to keep it enabled)"
	exec >/dev/null 2>&1
fi

# Make it clear that we're at the end of the initramfs
splash_set_message "Starting"

# Re-enable kmsg ratelimiting (might have been disabled for logging)
echo ratelimit > /proc/sys/kernel/printk_devkmsg

# Vibrate to indicate that we are booting
if [ "$IN_CI" != "true" ]; then
	beebzzr &
fi

killall udevd syslogd unudhcpd 2>/dev/null

# Kill any getty shells that might be running
for pid in $(pidof sh); do
	if [ "$pid" = "1" ] || [ "$pid" = "$WATCHDOG_FEEDER_PID" ]; then
		continue
	fi
	kill -9 "$pid"
done

# cleanup after ourselves
# switch_root does a mount --move , keeping stale filesystems like devtmpfs
# with /dev/log in there.
rm /dev/log 2>/dev/null || true

# shellcheck disable=SC2093
exec switch_root /sysroot "$init"

echo "$LOG_PREFIX ERROR: switch_root failed!" > /dev/kmsg
echo "$LOG_PREFIX Looping forever. Install and use the debug-shell hook to debug this." > /dev/kmsg
echo "$LOG_PREFIX For more information, see <https://postmarketos.org/debug-shell>" > /dev/kmsg
fail_halt_boot
