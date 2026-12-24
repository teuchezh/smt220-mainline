# Samsung Galaxy Tab A7 Lite (SM-T220 / MT6765) — Hardware Status

**Platform:** Mainline Linux 7.3.5 (test31, kernel #25)
**Updated:** 2026-12-24

| Feature | Status | Notes |
|---|---|---|
| Flashing / recovery | ✅ Works | Mainline in recovery (p39), alpha fallback in boot (p38), Odin AP tar |
| USB networking | ✅ Works | RNDIS gadget `usb0` (172.16.42.1), SSH/SCP |
| Internal storage | ✅ Works | eMMC rootfs (p51), recovery; microSD untested (no card) |
| Battery / power supply | ✅ Works | `mt6357-battery` reports capacity/status (e.g. 85%, discharging); long-term gauge calibration not tested |
| Display | ✅ Works | 800×1340 DSI panel, DRM, brightness/backlight |
| Touchscreen | ✅ Works | FT8201AB mainline driver; physical finger recheck recommended |
| 3D acceleration | ✅ Works | PowerVR GE8320 via `drm/imagination` + Mesa `pvr`/Zink, 400/500/680 MHz; ~15–20 fps UI ceiling |
| Audio | ✅ Works | Speakers, UCM2, ACCDET headset detection; headphones/mic physical check pending |
| Camera (rear) | 🟡 Partial | GC8054 8 MP: raw capture, softISP/AE, AF position control; not stock quality, no libcamera/PipeWire integration |
| Camera (front) | 🟡 Partial | GC02M1 2 MP: real frames, softISP/AE works; same integration limits |
| Camera flash | ❌ Not implemented | No flash driver/bring-up yet |
| Wi‑Fi | ✅ Works | WPA2 5 GHz, DHCP; brought up by initramfs `wpa_supplicant`; GUI applet not wired to NetworkManager |
| Bluetooth | ✅ Works (core) | `hci0`, BlueZ, public address, scanning works; pairing/audio physically untested, no PAN/BNEP |
| Ethernet | ✅ Works (USB only) | Via RNDIS USB gadget; no native Ethernet |
| GPS | ❌ Not implemented | WMT/GPS not brought up |
| Full-disk encryption | ⚪ Untested | Inherited from pmOS; not verified on mainline |
| USB OTG host | ⚪ Untested | Gadget mode works; host mode not verified |
| Accelerometer | ✅ Works | LIS2DW12, ~0.99 g at rest; mount matrix orientation physical check pending |
| Magnetometer | ✅ Works | AF6133E raw data reads; app/calibration untested |
| Ambient light sensor | 🟡 Partial | MN29005 readable (raw counts); lux calibration pending |
| Proximity sensor | ➖ No hardware | PS slot is NULL in vendor firmware |
| Hall effect sensor | ⚪ Untested | No driver/probe |
| Haptics | ⚪ Untested | No driver/probe |
| Barometer | ➖ No hardware | NULL in vendor firmware |
| Suspend (s2idle) | ✅ Works (short) | 4/4 cycles with Wi‑Fi/SSH alive; long soak pending |
| HW video decode | 🟡 Partial | H.264 720p/1080p60 via `/dev/Vcodec` + 32-bit chroot; HEVC broken, not integrated into players |
| CPU overclock | 🟡 Experimental | 2.4 GHz big / 1.8 GHz little turbo OPPs, off by default (`boost=0`); 6-round stress passed, 63.5 °C max; long-term untested |

**Legend:** ✅ Works · 🟡 Partial / limited · ❌ Not implemented · ⚪ Untested · ➖ No hardware
