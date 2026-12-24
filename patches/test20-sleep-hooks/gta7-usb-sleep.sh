#!/bin/sh
# OpenRC/initramfs-adapted MUSB gadget resume check for SM-T220 mainline.
# Usage: gta7-usb-sleep.sh post   (after resume, asynchronously reconnects UDC)
[ "$1" = post ] || exit 0
g=/sys/kernel/config/usb_gadget/g1
[ -r "$g/UDC" ] || exit 0
udc=$(cat "$g/UDC" 2>/dev/null); [ -n "$udc" ] || exit 0
(
  sleep 1
  online=$(cat /sys/class/power_supply/mt6370-charger/online 2>/dev/null || echo 1)
  [ "$online" = 0 ] && exit 0
  state=$(cat "/sys/class/udc/$udc/state" 2>/dev/null)
  need_reset=0
  if [ "$state" != configured ]; then
    need_reset=1
  elif [ -d /sys/class/net/usb0 ]; then
    ping -I usb0 -c 1 -W 2 172.16.42.2 >/dev/null 2>&1 || need_reset=1
  fi
  [ "$need_reset" = 0 ] && exit 0
  echo "gta7-usb-sleep: gadget $udc stalled after resume (state=$state); reconnecting" > /dev/kmsg 2>/dev/null || true
  sc="/sys/class/udc/$udc/soft_connect"
  if [ -w "$sc" ]; then
    echo disconnect > "$sc" 2>/dev/null || true; sleep 0.5; echo connect > "$sc" 2>/dev/null || true
  else
    echo "" > "$g/UDC" 2>/dev/null || exit 0; sleep 0.5; echo "$udc" > "$g/UDC" 2>/dev/null || true
  fi
) </dev/null >/dev/null 2>&1 &
