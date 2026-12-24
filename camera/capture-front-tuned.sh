#!/bin/bash
# capture-front-tuned.sh — front GC02M1 capture with simple AE (shutter/gain)
# plus host-side software ISP (MTISP RAW10 unpack -> black level -> Malvar
# demosaic -> AWB -> bilateral luma/chroma denoise -> tone/gamma -> PNG).
#
# Runs on the HOST and drives the tablet over SSH (dropbear). Requires sshpass,
# ssh and python3+PIL or ImageMagick on the host. Nothing is installed on the
# tablet: helpers live in /tmp and camera power is switched off on exit.
#
# Env: IP=192.168.1.233 PASS=<redacted> OUTDIR=../front-tuned
#      TARGET_P99=600 MAX_SHUTTER_PREF=12000 DENOISE=1.2 SAT=1.15
set -u

DIR=$(cd "$(dirname "$0")" && pwd)
IP=${IP:-192.168.1.233}
PASS=${PASS:-}
OUTDIR=${OUTDIR:-$DIR/../front-tuned}
RAWNAME=${RAWNAME:-front-ae}     # basename of final raw/png
TARGET_P99=${TARGET_P99:-600}
MAX_SHUTTER_PREF=${MAX_SHUTTER_PREF:-12000}
MAX_SHUTTER=16367
DENOISE=${DENOISE:-1.2}
SAT=${SAT:-1.15}
# GC02M1 AGC table (vendor gc02m1sub_cxt): total analog gain per 0xb6 index
AGAIN=(1.0 1.5 1.987 2.46 3.09 3.54 4.05 4.485 4.975 5.564 6.123 6.557 7.041 7.506 8.021 10.095)

SSH="sshpass -p $PASS ssh -o StrictHostKeyChecking=no -o ConnectTimeout=8 root@$IP"
mkdir -p "$OUTDIR/logs"
LOG="$OUTDIR/logs/capture-front-tuned.log"
: > "$LOG"
exec > >(tee -a "$LOG") 2>&1

$SSH true || { echo "cannot reach tablet at $IP"; exit 1; }

# Push helpers to /tmp if missing (source files live next to this script).
if ! $SSH 'test -x /tmp/gta7-cam-capture'; then
	cat "$DIR/gta7-cam-capture" | $SSH 'cat > /tmp/gta7-cam-capture && chmod +x /tmp/gta7-cam-capture' || exit 1
fi
if ! $SSH 'test -x /tmp/i2c8'; then
	cat "$DIR/i2c8" | $SSH 'cat > /tmp/i2c8 && chmod +x /tmp/i2c8' || exit 1
fi
# Rebuild/push the static aarch64 statistics binary (same source as host).
if [ -f "$DIR/softisp.c" ] && command -v aarch64-linux-gnu-gcc >/dev/null; then
	aarch64-linux-gnu-gcc -static -O2 -o "$OUTDIR/logs/softisp-aarch64" "$DIR/softisp.c" -lm || exit 1
	cat "$OUTDIR/logs/softisp-aarch64" | $SSH 'cat > /tmp/softisp && chmod +x /tmp/softisp' || exit 1
fi
$SSH 'test -x /tmp/softisp' || { echo "no /tmp/softisp stats helper"; exit 1; }

# Build the host softISP if needed.
SOFTISP=${SOFTISP:-$OUTDIR/logs/softisp-host}
if [ ! -x "$SOFTISP" ] || [ "$DIR/softisp.c" -nt "$SOFTISP" ]; then
	gcc -O2 -o "$SOFTISP" "$DIR/softisp.c" -lm || exit 1
fi

cleanup() {
	$SSH 'echo off > /sys/devices/platform/camera-probe/power_state' 2>/dev/null
}
trap cleanup EXIT

# capture_remote <gain_idx> <shutter> — writes /tmp/ae.raw on tablet, prints stats
capture_remote() {
	local g=$1 sh=$2 fl
	fl=$((sh + 16))
	[ "$fl" -gt $((MAX_SHUTTER + 16)) ] && fl=$((MAX_SHUTTER + 16))
	$SSH "
echo off > /sys/devices/platform/camera-probe/power_state
echo cam1 > /sys/devices/platform/camera-probe/power_state || exit 1
sleep 1
rm -f /tmp/ae.raw /tmp/ae.out
( timeout 25 /tmp/gta7-cam-capture /tmp/ae.raw 6 8000 gc02m1 2200 2 > /tmp/ae.out 2>&1 ) &
CAP=\$!
sleep 1.0
/tmp/i2c8 /dev/i2c-4 0x37 0xfe 0x00 \
  0x41 $(( (fl >> 8) & 0x3f )) 0x42 $(( fl & 0xff )) \
  0x03 $(( (sh >> 8) & 0x3f )) 0x04 $(( sh & 0xff )) \
  0xb6 $g 0xb1 0x04 0xb2 0x00 > /tmp/poke.out 2>&1
wait \$CAP
RC=\$?
echo off > /sys/devices/platform/camera-probe/power_state
echo cap_rc=\$RC
tail -2 /tmp/ae.out
test -s /tmp/ae.raw || exit 1
/tmp/softisp --stats /tmp/ae.raw 1600 1200
" || return 1
}

echo "=== AE loop (target raw p99=$TARGET_P99, prefer shutter<=$MAX_SHUTTER_PREF) ==="
gain_idx=0
shutter=4000
accepted=0
for iter in 1 2 3 4; do
	out=$(capture_remote "$gain_idx" "$shutter") || { echo "capture failed"; echo "$out"; exit 1; }
	echo "--- iter $iter: gain_idx=$gain_idx (${AGAIN[$gain_idx]}x) shutter=$shutter framelen=$((shutter+16))"
	echo "$out" | grep -E '^(cap_rc|RAW mean|PHASE_BL|RAW noise_sigma|pattern)'
	rawline=$(echo "$out" | grep '^RAW mean')
	p99=$(echo "$rawline" | sed -n 's/.* p99=\([0-9]*\).*/\1/p')
	p999=$(echo "$rawline" | sed -n 's/.* p99\.9=\([0-9]*\).*/\1/p')
	clip=$(echo "$rawline" | sed -n 's/.* clip=\([0-9.]*\).*/\1/p')
	[ -n "$p99" ] || { echo "cannot parse stats"; exit 1; }
	sig=$((p99 - 64))
	echo "p99=$p99 p99.9=$p999 clip=$clip signal_p99=$sig"
	# accept when in range and not clipping meaningfully
	if [ "$p99" -ge $((TARGET_P99 * 85 / 100)) ] && [ "$p99" -le $((TARGET_P99 * 125 / 100)) ] \
	   && awk "BEGIN{exit !($clip < 0.002)}"; then
		accepted=1; break
	fi
	# if clipping is already noticeable, back off instead of chasing p99
	ts_eff=$((TARGET_P99 - 64))
	if awk "BEGIN{exit !($clip > 0.005)}"; then
		ts_eff=$((sig * 85 / 100))
	fi
	[ "$sig" -lt 1 ] && sig=1
	read -r gain_idx shutter < <(awk -v sh="$shutter" -v gi="$gain_idx" -v sig="$sig" \
		-v ts="$ts_eff" -v pref="$MAX_SHUTTER_PREF" -v maxsh="$MAX_SHUTTER" \
		-v g="${AGAIN[*]}" '
	BEGIN {
		split(g, a, " "); n = 16
		desired = sh * a[gi + 1] * ts / sig
		if (desired < 4) desired = 4
		if (desired / a[1] <= pref) { gsel = 0; shsel = desired }
		else {
			gsel = n - 1
			for (i = 2; i <= n; i++)
				if (desired / a[i] <= pref) { gsel = i - 1; break }
			shsel = desired / a[gsel + 1]
		}
		if (shsel > maxsh) shsel = maxsh
		if (shsel < 4) shsel = 4
		printf "%d %d\n", gsel, int(shsel + 0.5)
	}')
done

# Final raw: reuse the accepted capture, otherwise recapture with last settings.
final_raw="$OUTDIR/$RAWNAME.raw"
if [ "$accepted" != 1 ]; then
	echo "--- did not converge in 4 iterations, capturing final with gain_idx=$gain_idx shutter=$shutter"
	out=$(capture_remote "$gain_idx" "$shutter") || { echo "final capture failed"; exit 1; }
	echo "$out" | grep -E '^(cap_rc|RAW mean|PHASE_BL|RAW noise_sigma)'
fi
echo "final: gain_idx=$gain_idx (${AGAIN[$gain_idx]}x) shutter=$shutter framelen=$((shutter+16))"
printf 'gain_idx=%s again=%.3f shutter=%s framelen=%s\n' "$gain_idx" "${AGAIN[$gain_idx]}" "$shutter" "$((shutter+16))" > "$OUTDIR/logs/$RAWNAME-params.txt"
$SSH 'cat /tmp/ae.raw' > "$final_raw" || exit 1
ls -la "$final_raw"

# Host softISP: MTISP RAW10 -> PNG
"$SOFTISP" "$final_raw" "$OUTDIR/.$RAWNAME.ppm" 1600 1200 pattern=RGGB bl=64 awb=white \
	sat="$SAT" denoise="$DENOISE" lo=0.3 hi=99.7 gamma=2.2 >/dev/null || exit 1
if command -v magick >/dev/null; then
	magick "$OUTDIR/.$RAWNAME.ppm" "$OUTDIR/$RAWNAME.png"
else
	python3 - "$OUTDIR/.$RAWNAME.ppm" "$OUTDIR/$RAWNAME.png" <<'PY'
import sys
from PIL import Image
Image.open(sys.argv[1]).save(sys.argv[2])
PY
fi
rm -f "$OUTDIR/.$RAWNAME.ppm"
echo "saved $OUTDIR/$RAWNAME.png"
echo "power_state=$($SSH 'cat /sys/devices/platform/camera-probe/power_state')"
