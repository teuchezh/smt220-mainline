#!/bin/bash
# capture-rear-tuned.sh — rear GC8054 capture with simple AE (shutter/gain)
# and host-side soft ISP. Drives the tablet over SSH; nothing installed there.
# Env: IP=192.168.1.162 PASS=<redacted> OUTDIR=../rear-tuned TARGET_P99=600
set -u

DIR=$(cd "$(dirname "$0")" && pwd)
IP=${IP:-192.168.1.162}
PASS=${PASS:-}
OUTDIR=${OUTDIR:-$DIR/../rear-tuned}
RAWNAME=${RAWNAME:-rear-ae}
TARGET_P99=${TARGET_P99:-600}
MAX_SHUTTER_PREF=${MAX_SHUTTER_PREF:-16000}
MAX_SHUTTER=${MAX_SHUTTER:-65000}
DENOISE=${DENOISE:-1.2}
SAT=${SAT:-1.15}
PATTERN=${PATTERN:-GRBG}
W=${W:-3264}
H=${H:-2448}

SSH="sshpass -p $PASS ssh -o StrictHostKeyChecking=no -o ConnectTimeout=8 root@$IP"
mkdir -p "$OUTDIR/logs"
LOG="$OUTDIR/logs/capture-rear-tuned.log"
: > "$LOG"
exec > >(tee -a "$LOG") 2>&1

$SSH true || { echo "cannot reach tablet at $IP"; exit 1; }

# Push helpers to /tmp if missing.
for pair in "gta7-cam-capture:/tmp/gta7-cam-capture" "i2c-poke:/tmp/i2c-poke" "i2craw:/tmp/i2craw"; do
	src=${pair%%:*}; dst=${pair##*:}
	if ! $SSH "test -x $dst"; then
		cat "$DIR/$src" | $SSH "cat > $dst && chmod +x $dst" || exit 1
	fi
done
if [ -f "$DIR/softisp.c" ] && command -v aarch64-linux-gnu-gcc >/dev/null; then
	aarch64-linux-gnu-gcc -static -O2 -o "$OUTDIR/logs/softisp-aarch64" "$DIR/softisp.c" -lm || exit 1
	cat "$OUTDIR/logs/softisp-aarch64" | $SSH 'cat > /tmp/softisp && chmod +x /tmp/softisp' || exit 1
fi
$SSH 'test -x /tmp/softisp' || { echo "no /tmp/softisp"; exit 1; }
SOFTISP=${SOFTISP:-$OUTDIR/logs/softisp-host}
if [ ! -x "$SOFTISP" ] || [ "$DIR/softisp.c" -nt "$SOFTISP" ]; then
	gcc -O2 -o "$SOFTISP" "$DIR/softisp.c" -lm || exit 1
fi
cleanup() { $SSH 'echo off > /sys/devices/platform/camera-probe/power_state' 2>/dev/null; }
trap cleanup EXIT

# capture_remote <gain_reg_hex> <shutter> — writes /tmp/ae.raw, prints stats
capture_remote() {
	local greg=$1 sh=$2 gl gh sl shh fl flh fll
	gl=$(( (greg >> 8) & 0xff )); gh=$(( greg & 0xff ))
	sl=$(( (sh >> 8) & 0xff )); shh=$(( sh & 0xff ))
	fl=$(( sh + 16 )); [ "$fl" -gt 65534 ] && fl=65534
	flh=$(( (fl >> 8) & 0xff )); fll=$(( fl & 0xff ))
	$SSH "
echo off > /sys/devices/platform/camera-probe/power_state
echo cam0 > /sys/devices/platform/camera-probe/power_state || exit 1
sleep 1
# AF actuator at i2c2 0x0c: advance mode + best-focus DAC position 0
/tmp/i2craw 2 0x0c w ed ab >/dev/null 2>&1
/tmp/i2craw 2 0x0c w 03 00 >/dev/null 2>&1
/tmp/i2craw 2 0x0c w 04 00 >/dev/null 2>&1
rm -f /tmp/ae.raw /tmp/ae.out
( timeout 30 /tmp/gta7-cam-capture /tmp/ae.raw 6 9000 gc8054 2200 2 > /tmp/ae.out 2>&1 ) &
CAP=\$!
sleep 1.0
/tmp/i2c-poke /dev/i2c-2 0x31 0x008c 0x00 \
  0x0202 $sl 0x0203 $shh 0x0340 $flh 0x0341 $fll \
  0x0204 $gl 0x0205 $gh > /tmp/poke.out 2>&1
wait \$CAP
RC=\$?
echo off > /sys/devices/platform/camera-probe/power_state
echo cap_rc=\$RC
tail -2 /tmp/ae.out
test -s /tmp/ae.raw || exit 1
/tmp/softisp --stats /tmp/ae.raw $W $H
" || return 1
}

echo "=== rear AE loop (target raw p99=$TARGET_P99, prefer shutter<=$MAX_SHUTTER_PREF) ==="
gain=1024   # 1.0x; register = 0x0400 * gain
shutter=2304
accepted=0
for iter in 1 2 3 4 5; do
	out=$(capture_remote "$gain" "$shutter") || { echo "capture failed"; echo "$out"; exit 1; }
	echo "--- iter $iter: gain_reg=0x$(printf %04x "$gain") ($(awk -v g="$gain" 'BEGIN{printf "%.2fx", g/1024}')) shutter=$shutter framelen=$((shutter+16))"
	echo "$out" | grep -E '^(cap_rc|RAW mean|PHASE_BL|RAW noise_sigma|pattern|Y p)'
	rawline=$(echo "$out" | grep '^RAW mean')
	p99=$(echo "$rawline" | sed -n 's/.* p99=\([0-9]*\).*/\1/p')
	p999=$(echo "$rawline" | sed -n 's/.* p99\.9=\([0-9]*\).*/\1/p')
	clip=$(echo "$rawline" | sed -n 's/.* clip=\([0-9.]*\).*/\1/p')
	[ -n "$p99" ] || { echo "cannot parse stats"; exit 1; }
	sig=$((p99 - 64))
	echo "p99=$p99 p99.9=$p999 clip=$clip signal_p99=$sig"
	if [ "$p99" -ge $((TARGET_P99 * 85 / 100)) ] && [ "$p99" -le $((TARGET_P99 * 125 / 100)) ] \
	   && awk "BEGIN{exit !($clip < 0.002)}"; then
		accepted=1; break
	fi
	ts_eff=$((TARGET_P99 - 64))
	if awk "BEGIN{exit !($clip > 0.005)}"; then ts_eff=$((sig * 85 / 100)); fi
	[ "$sig" -lt 1 ] && sig=1
	read -r gain shutter < <(awk -v sh="$shutter" -v g="$gain" -v sig="$sig" \
		-v ts="$ts_eff" -v pref="$MAX_SHUTTER_PREF" -v maxsh="$MAX_SHUTTER" '
	BEGIN {
		# total exposure scales linearly with shutter * (gain/1024)
		target = sh * (g / 1024.0) * ts / sig
		# prefer shutter up to pref at gain 1x; then raise gain up to 16x
		if (target <= pref) { gs = 1024; shs = target }
		else { shs = pref; gs = 1024.0 * target / pref }
		if (gs > 16384) { gs = 16384; shs = target / 16.0 }
		if (shs > maxsh) shs = maxsh
		if (shs < 4) shs = 4
		printf "%d %d\n", int(gs + 0.5), int(shs + 0.5)
	}')
done

final_raw="$OUTDIR/$RAWNAME.raw"
if [ "$accepted" != 1 ]; then
	echo "--- did not converge in 5 iterations, capturing final with gain=0x$(printf %04x "$gain") shutter=$shutter"
	out=$(capture_remote "$gain" "$shutter") || { echo "final capture failed"; exit 1; }
	echo "$out" | grep -E '^(cap_rc|RAW mean|PHASE_BL|RAW noise_sigma)'
fi
echo "final: gain_reg=0x$(printf %04x "$gain") ($(awk -v g="$gain" 'BEGIN{printf "%.2fx", g/1024}')) shutter=$shutter framelen=$((shutter+16))"
printf 'gain_reg=0x%04x gain=%.3f shutter=%s framelen=%s\n' "$gain" "$(awk -v g="$gain" 'BEGIN{printf "%.3f", g/1024}')" "$shutter" "$((shutter+16))" > "$OUTDIR/logs/$RAWNAME-params.txt"
$SSH 'cat /tmp/ae.raw' > "$final_raw" || exit 1
ls -la "$final_raw"

# Host softISP: MTISP RAW10 -> PNG (rotate 90 for sensor orientation; can disable with ROTATE=0)
"$SOFTISP" "$final_raw" "$OUTDIR/.$RAWNAME.ppm" "$W" "$H" pattern="$PATTERN" bl=64 awb=white \
	sat="$SAT" denoise="$DENOISE" lo=0.3 hi=99.7 gamma=2.2 >/dev/null || exit 1
python3 - "$OUTDIR/.$RAWNAME.ppm" "$OUTDIR/$RAWNAME.png" "${ROTATE:-90}" <<'PY'
import sys
from PIL import Image
im=Image.open(sys.argv[1])
if int(sys.argv[3]): im=im.rotate(int(sys.argv[3]), expand=True)
im.save(sys.argv[2])
PY
rm -f "$OUTDIR/.$RAWNAME.ppm"
echo "saved $OUTDIR/$RAWNAME.png"
echo "power_state=$($SSH 'cat /sys/devices/platform/camera-probe/power_state')"
