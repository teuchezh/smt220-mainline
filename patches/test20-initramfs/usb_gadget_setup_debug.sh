#!/bin/busybox sh
# SMT220 test8: traced, timeout-guarded, idempotent USB RNDIS with MS OS descriptors.
CFG=/sys/kernel/config/usb_gadget
G1=$CFG/g1
LOG=/tmp/usb-setup.log
: > "$LOG"
trace() {
	t=$(cat /proc/uptime 2>/dev/null); t=${t%%.*}
	line="SMT220-USB [$t] $*"
	echo "$line" >> "$LOG"
	printf '<6>%s\n' "$line" > /dev/kmsg 2>/dev/null || echo "$line"
}
step() {
	to="$1"; desc="$2"; shift 2
	trace "STEP start: $desc (to=${to}s) :: $*"
	: > /tmp/step.err
	timeout "$to" "$@" 2>/tmp/step.err
	rc=$?
	err="$(tr '\n' ' ' < /tmp/step.err 2>/dev/null | cut -c1-180)"
	[ -n "$err" ] && trace "STEP err:   $desc :: $err"
	trace "STEP end:   $desc rc=$rc"
	return $rc
}
ensure_dir() {
	path="$1"; desc="$2"
	if [ -d "$path" ]; then
		trace "already exists: $desc ($path)"
		return 0
	fi
	step 5 "$desc ($path)" mkdir "$path"
}
ensure_link() {
	link="$1"; target="$2"; desc="$3"
	if [ -L "$link" ] || [ -e "$link" ]; then
		trace "already exists: $desc ($link)"
		return 0
	fi
	step 5 "$desc ($link -> $target)" ln -s "$target" "$link"
}
read_nul() {
	tr -d '\000' < "$1" 2>/dev/null
}
trace "script start pid $$"
trace "cmdline: $(cat /proc/cmdline 2>/dev/null | cut -c1-240)"
trace "initial udc=[$(ls /sys/class/udc 2>/dev/null | tr '\n' ' ')] net=[$(ls /sys/class/net 2>/dev/null | tr '\n' ' ')]"

# 1) Ensure configfs is mounted at /sys/kernel/config.
if mountpoint -q /sys/kernel/config 2>/dev/null || grep -q ' /sys/kernel/config configfs ' /proc/mounts 2>/dev/null; then
	trace "configfs already mounted"
else
	trace "configfs NOT mounted; mounting"
	mkdir -p /sys/kernel/config
	step 5 "mount configfs" mount -t configfs none /sys/kernel/config
fi
trace "proc/mounts configfs: $(grep configfs /proc/mounts 2>/dev/null | cut -c1-180)"
if [ ! -d "$CFG" ]; then trace "ABORT: $CFG missing after mount attempt"; exit 1; fi
trace "configfs ls: $(ls -la $CFG 2>/dev/null | tr '\n' ';' | cut -c1-260)"

# 2) Wait up to 20 s for MUSB UDC.
i=0
while [ -z "$(ls /sys/class/udc 2>/dev/null)" ] && [ $i -lt 40 ]; do
	[ $((i % 10)) -eq 0 ] && trace "waiting UDC... i=$i"
	sleep 0.5; i=$((i+1))
done
udc="$(ls /sys/class/udc 2>/dev/null | head -1)"
trace "selected UDC='$udc'"
[ -n "$udc" ] || { trace "ABORT: no UDC"; exit 1; }

# 3) Idempotent setup of g1, matching alpha deviceinfo strings.
ensure_dir "$G1" "mkdir g1"
trace "g1 ls: $(ls -la $G1 2>/dev/null | tr '\n' ';' | cut -c1-300)"
if [ -s "$G1/UDC" ] && [ -n "$(cat $G1/UDC 2>/dev/null)" ]; then
	trace "existing UDC bound: '$(cat $G1/UDC 2>/dev/null)' -> clearing"
	step 5 "clear existing UDC" sh -c "echo '' > $G1/UDC"
fi
step 5 "write idVendor 0x1d6b" sh -c "echo 0x1d6b > $G1/idVendor" || true
step 5 "write idProduct 0x0104" sh -c "echo 0x0104 > $G1/idProduct" || true
# SMT220: fixed bcdDevice so Windows hardware ID stays USB\VID_1D6B&PID_0104&REV_0100
step 5 "write bcdDevice 0x0100" sh -c "echo 0x0100 > $G1/bcdDevice" || true
trace "gadget ids: idVendor=[$(cat $G1/idVendor 2>/dev/null)] idProduct=[$(cat $G1/idProduct 2>/dev/null)] bcdUSB=[$(cat $G1/bcdUSB 2>/dev/null)] bcdDevice=[$(cat $G1/bcdDevice 2>/dev/null)]"
ensure_dir "$G1/strings" "mkdir strings"
ensure_dir "$G1/strings/0x409" "mkdir strings/0x409"
trace "strings ls: $(ls -la $G1/strings/0x409 2>/dev/null | tr '\n' ';' | cut -c1-260)"
step 5 "write manufacturer Samsung" sh -c "echo Samsung > $G1/strings/0x409/manufacturer" || true
step 5 "write product Samsung Galaxy Tab A7 Lite" sh -c "echo 'Samsung Galaxy Tab A7 Lite' > $G1/strings/0x409/product" || true
step 5 "write serialnumber postmarketOS" sh -c "echo postmarketOS > $G1/strings/0x409/serialnumber" || true
trace "string values: man=[$(cat $G1/strings/0x409/manufacturer 2>/dev/null)] prod=[$(cat $G1/strings/0x409/product 2>/dev/null)] serial=[$(cat $G1/strings/0x409/serialnumber 2>/dev/null)]"

# 4) RNDIS function exactly like alpha (rndis.usb0, ifname usb0).
func=rndis.usb0
if [ -d "$G1/functions/$func" ]; then
	trace "function $func already exists -> reuse"
else
	step 5 "mkdir function $func" mkdir "$G1/functions/$func" || {
		trace "ABORT: mkdir function $func failed; functions now=[$(ls $G1/functions 2>/dev/null | tr '\n' ' ')]"
		exit 1
	}
fi
trace "function list=[$(ls $G1/functions 2>/dev/null | tr '\n' ' ')]"
step 5 "write ifname usb0" sh -c "echo usb0 > $G1/functions/$func/ifname" || true
trace "func ifname=[$(cat $G1/functions/$func/ifname 2>/dev/null)] class=[$(cat $G1/functions/$func/class 2>/dev/null)] subclass=[$(cat $G1/functions/$func/subclass 2>/dev/null)] protocol=[$(cat $G1/functions/$func/protocol 2>/dev/null)]"

# 4b) RNDIS function's Microsoft OS descriptor CompatibleID/SubCompatibleID.
# In 7.3.5 rndis_ext_compat_id is zero-initialized and only filled from these attrs.
OSIF="$G1/functions/$func/os_desc/interface.rndis"
trace "rndis os_iface ls: $(ls -la $OSIF 2>/dev/null | tr '\n' ';' | cut -c1-320)"
if [ -d "$OSIF" ]; then
	step 5 "write compatible_id RNDIS" sh -c "echo RNDIS > '$OSIF/compatible_id'" || true
	step 5 "write sub_compatible_id 5162001" sh -c "echo 5162001 > '$OSIF/sub_compatible_id'" || true
	trace "rndis compat_id=[$(read_nul "$OSIF/compatible_id")] sub_compatible_id=[$(read_nul "$OSIF/sub_compatible_id")]"
else
	trace "WARN: $OSIF missing, cannot set RNDIS compatible_id"
fi

# 5) Configuration and function symlink.
ensure_dir "$G1/configs" "mkdir configs"
ensure_dir "$G1/configs/c.1" "mkdir configs/c.1"
ensure_dir "$G1/configs/c.1/strings" "mkdir configs/c.1/strings"
ensure_dir "$G1/configs/c.1/strings/0x409" "mkdir configs/c.1/strings/0x409"
step 5 "write configuration name USB network" sh -c "echo 'USB network' > $G1/configs/c.1/strings/0x409/configuration" || true
ensure_link "$G1/configs/c.1/$func" "$G1/functions/$func" "ln function -> configs/c.1"
trace "config ls: $(ls -la $G1/configs/c.1 2>/dev/null | tr '\n' ';' | cut -c1-320)"

# 6) Gadget-level Microsoft OS descriptors, as documented for configfs.
step 5 "os_desc use=1" sh -c "echo 1 > '$G1/os_desc/use'" || true
step 5 "os_desc b_vendor_code=0xcd" sh -c "echo 0xcd > '$G1/os_desc/b_vendor_code'" || true
step 5 "os_desc qw_sign=MSFT100" sh -c "echo MSFT100 > '$G1/os_desc/qw_sign'" || true

# Link direction: os_desc/c.1 -> configs/c.1 (target resolved from g1 cwd).
LINK="$G1/os_desc/c.1"
if [ -L "$LINK" ] || [ -e "$LINK" ]; then
	cur="$(readlink -f "$LINK" 2>/dev/null)"
	if [ "$cur" = "$G1/configs/c.1" ]; then
		trace "os_desc link already correct: resolved=$cur"
	else
		trace "os_desc link WRONG: resolved='$cur' (want $G1/configs/c.1) -> removing"
		step 5 "remove wrong os_desc link" rm -f "$LINK"
	fi
fi
if [ ! -L "$LINK" ] && [ ! -e "$LINK" ]; then
	step 5 "ln -s configs/c.1 os_desc/c.1 (cwd g1)" sh -c "cd '$G1' && ln -s configs/c.1 os_desc/c.1"
fi
trace "os_desc ls: $(ls -la $G1/os_desc 2>/dev/null | tr '\n' ';' | cut -c1-360)"
trace "os_desc attrs: use=[$(cat $G1/os_desc/use 2>/dev/null)] b_vendor_code=[$(cat $G1/os_desc/b_vendor_code 2>/dev/null)] qw_sign=[$(cat $G1/os_desc/qw_sign 2>/dev/null)]"
trace "os_desc link: readlink=[$(readlink "$LINK" 2>/dev/null)] resolved=[$(readlink -f "$LINK" 2>/dev/null)] expected=[$G1/configs/c.1]"

# 7) Bind UDC in a child so a stuck configfs write doesn't stop us polling for usb0.
trace "binder UDC bind start udc=$udc"
( timeout 15 sh -c "echo '$udc' > '$G1/UDC'"; rc=$?; trace "binder UDC child returned rc=$rc; g1/UDC=[$(cat $G1/UDC 2>/dev/null)]" ) &
BIND_PID=$!

iface=""
i=0
while [ $i -lt 40 ]; do
	for n in usb0 rndis0 ncm0; do
		[ -e "/sys/class/net/$n" ] && iface="$n" && break
	done
	[ -n "$iface" ] && break
	if [ $((i % 10)) -eq 0 ]; then
		trace "wait iface i=$i UDC=[$(cat $G1/UDC 2>/dev/null)] net=[$(ls /sys/class/net 2>/dev/null | tr '\n' ' ')]"
	fi
	sleep 0.5; i=$((i+1))
done
if [ -z "$iface" ]; then
	trace "NO usb0/rndis0/ncm0 after 20s; g1/UDC=[$(cat $G1/UDC 2>/dev/null)] net=[$(ls /sys/class/net 2>/dev/null | tr '\n' ' ')]"
	exit 1
fi
trace "iface=$iface; net=[$(ls /sys/class/net 2>/dev/null | tr '\n' ' ')]"
echo "$iface" > /tmp/usb-iface
step 10 "ifconfig $iface up 172.16.42.1" ifconfig "$iface" 172.16.42.1 netmask 255.255.255.0 up || true
if [ -z "$(pidof unudhcpd 2>/dev/null)" ]; then
	step 5 "start unudhcpd" sh -c "unudhcpd -i '$iface' -s 172.16.42.1 -c 172.16.42.2 >/tmp/unudhcpd.log 2>&1 & echo \$! >/tmp/unudhcpd.pid"
fi
if [ -z "$(pidof telnetd 2>/dev/null)" ]; then
	trace "telnetd not running; starting fallback on 172.16.42.1:23"
	step 5 "start telnetd fallback" sh -c "telnetd -b 172.16.42.1:23 -l /bin/sh >/tmp/telnetd.log 2>&1 &"
fi
trace "FINAL gadget: idVendor=[$(cat $G1/idVendor 2>/dev/null)] idProduct=[$(cat $G1/idProduct 2>/dev/null)] bcdUSB=[$(cat $G1/bcdUSB 2>/dev/null)] bcdDevice=[$(cat $G1/bcdDevice 2>/dev/null)] ifname=[$(cat $G1/functions/$func/ifname 2>/dev/null)]"
trace "FINAL rndis desc: class=[$(cat $G1/functions/$func/class 2>/dev/null)] subclass=[$(cat $G1/functions/$func/subclass 2>/dev/null)] protocol=[$(cat $G1/functions/$func/protocol 2>/dev/null)] compat=[$(read_nul "$OSIF/compatible_id")] sub=[$(read_nul "$OSIF/sub_compatible_id")]"
trace "FINAL os_desc: use=[$(cat $G1/os_desc/use 2>/dev/null)] code=[$(cat $G1/os_desc/b_vendor_code 2>/dev/null)] sign=[$(cat $G1/os_desc/qw_sign 2>/dev/null)] link=[$(readlink -f "$LINK" 2>/dev/null)]"
trace "FINAL ifconfig: $(ifconfig -a 2>/dev/null | tr '\n' ';' | cut -c1-420)"
trace "FINAL procs: dropbear=[$(pidof dropbear 2>/dev/null | tr '\n' ' ')] telnetd=[$(pidof telnetd 2>/dev/null | tr '\n' ' ')] unudhcpd=[$(pidof unudhcpd 2>/dev/null | tr '\n' ' ')]"
trace "script done"
