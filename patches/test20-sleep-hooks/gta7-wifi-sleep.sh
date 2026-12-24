#!/bin/sh
# OpenRC/initramfs-adapted Wi-Fi sleep hook for SM-T220 mainline (no systemd/nmcli).
# Usage: gta7-wifi-sleep.sh pre|post  (call from an OpenRC local.d/suspend wrapper
# around "echo mem > /sys/power/state"; keep-mode file /etc/omamobile/wifi-sleep-keep).
KEEP=/etc/omamobile/wifi-sleep-keep
FAILED=/etc/omamobile/wifi-sleep-off
RESUMING=/run/omamobile-wifi-resuming
RESUME_TS=/run/omamobile-wifi-ts
[ -w /dev/wmtWifi ] || exit 0
case "$1" in
pre)
  if [ -e "$KEEP" ] && [ ! -e "$FAILED" ] && [ -d /sys/class/net/wlan0 ]; then
    iw dev wlan0 set power_save on 2>/dev/null || true
    date +%s > "$RESUME_TS"
    exit 0
  fi
  : > "$RESUMING"
  echo 0 > /dev/wmtWifi 2>/dev/null || true
  ;;
post)
  : > "$RESUMING" 2>/dev/null || true
  if [ -e "$RESUME_TS" ]; then
    t0=$(cat "$RESUME_TS" 2>/dev/null); rm -f "$RESUME_TS"
    if [ $(( $(date +%s) - ${t0:-0} )) -le 2 ] && \
       dmesg | grep -qiE "failed to suspend|suspend of devices failed|suspend.*abort"; then
      mkdir -p /etc/omamobile; date > "$FAILED"
      dmesg -n 1 2>/dev/null || true; echo "gta7-wifi-sleep: suspend aborted with Wi-Fi on, falling back to power-down" > /dev/kmsg
      exit 0
    fi
  fi
  # Bring WMT Wi-Fi up again (initramfs helper; alpha's own wifi service on normal boot).
  [ -x /usr/bin/wifi-up.sh ] && /usr/bin/wifi-up.sh >/tmp/wifi-up-resume.log 2>&1 &
  rm -f "$RESUMING"
  ;;
esac
