# KWin / Plasma Mobile environment for the PowerVR experiment.
# Source after env-zink.sh, before kwin_wayland starts (e.g. from
# ~/.config/plasma-workspace/env/90-powervr.sh or a systemd user environment).
#
# KWin's GpuManager picks a render node per KMS device; for platform devices
# it accepts any platform render device.  Restricting the list avoids vgem
# and any other virtual render node.

# The KMS card that drives the panel (check: ls -l /dev/dri/by-path/).
export KWIN_DRM_DEVICES=/dev/dri/card0

# The PowerVR render node (check: cat /sys/class/drm/renderD*/device/uevent).
# This variable exists in current KWin; on test14 with vgem disabled powervr is
# renderD128. If the installed version lacks it, blacklist vgem instead or use an
# older KWIN_DRM_DEVICES-only setup.
export KWIN_RENDER_NODES=/dev/dri/renderD128

# OpenGL ES through EGL (Zink exposes GLES).  "O" (desktop GL) is the other
# option; O2ES is the safer one for Zink.
export KWIN_COMPOSE=O2ES

# The display controller may reject GBM modifiers it does not know.
# Try with modifiers first; set to 0 if atomic commits fail.
# export KWIN_DRM_USE_MODIFIERS=0

# KWin's Vulkan helper requires VK_EXT_shader_object etc.; pvr does not have
# all of them, so keep the Vulkan helper off to reduce log noise.
export KWIN_DISABLE_VULKAN=1

# Fallback if atomic modesetting misbehaves with imported buffers:
# export KWIN_DRM_NO_AMS=1

# Qt / Plasma shell (Qt Quick) should use OpenGL, not the RHI Vulkan backend.
export QSG_RHI_BACKEND=opengl
export QT_QUICK_BACKEND=opengl

# Zink / Mesa pvr (same as env-zink.sh; kept inline so this file can be
# sourced on its own).
export PVR_I_WANT_A_BROKEN_VULKAN_DRIVER=1
export MESA_LOADER_DRIVER_OVERRIDE=zink
export GALLIUM_DRIVER=zink
if [ -f /usr/share/vulkan/icd.d/powervr_mesa_icd.aarch64.json ]; then
	export VK_DRIVER_FILES=/usr/share/vulkan/icd.d/powervr_mesa_icd.aarch64.json
	export VK_ICD_FILENAMES=/usr/share/vulkan/icd.d/powervr_mesa_icd.aarch64.json
fi
unset LIBGL_ALWAYS_SOFTWARE
