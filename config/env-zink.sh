# Source this for any process that should render through PowerVR via Zink.
# Do NOT source it for the boot/init environment: if the module or ICD is
# missing, every GL app fails instead of falling back to llvmpipe.

# Mesa pvr refuses to run without this acknowledgement.
export PVR_I_WANT_A_BROKEN_VULKAN_DRIVER=1

# Load Zink instead of the (nonexistent) native DRI driver for "powervr".
export MESA_LOADER_DRIVER_OVERRIDE=zink
export GALLIUM_DRIVER=zink

# Use the patched pvr ICD; adjust the arch suffix to the installed file.
# VK_DRIVER_FILES is the current vulkan-loader variable, VK_ICD_FILENAMES the
# older one; set both for compatibility.
if [ -f /usr/share/vulkan/icd.d/powervr_mesa_icd.aarch64.json ]; then
	export VK_DRIVER_FILES=/usr/share/vulkan/icd.d/powervr_mesa_icd.aarch64.json
	export VK_ICD_FILENAMES=/usr/share/vulkan/icd.d/powervr_mesa_icd.aarch64.json
fi

# Never force software rendering in this environment.
unset LIBGL_ALWAYS_SOFTWARE
