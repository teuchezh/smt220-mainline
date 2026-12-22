#!/bin/sh
# Build Mesa pvr (Vulkan) + Zink for aarch64 from the Omamobile/Allwinner port.
#
# Provenance:
#   base: Mesa 27.0.0-devel, commit 01bab9302a6b (parent of the pvr patch stack)
#   branch: https://github.com/rlf3iii/mesa pvr-ge8320 @ 56a28a47b8fe
#   patches: ../patches/mesa/*.patch (11 commits, apply in the order below)
#
# Use a dedicated prefix (/usr or /usr/local on the tablet).  Building only
# the pvr ICD and keeping the distro Mesa for Zink is the lower-risk variant;
# see docs/INTEGRATION-PLAN-RU.md.

set -eu
MESA_SRC=${MESA_SRC:-"$HOME/src/mesa"}
MESA_BASE=${MESA_BASE:-01bab9302a6b}
PATCH_DIR=$(CDPATH= cd -- "$(dirname -- "$0")/../patches/mesa" && pwd)

if [ ! -d "$MESA_SRC/.git" ]; then
	git clone https://gitlab.freedesktop.org/mesa/mesa.git "$MESA_SRC"
fi
cd "$MESA_SRC"
git checkout "$MESA_BASE"

# Oldest patch first (the order of the pvr-ge8320 branch).
for sha in d032b4fc1fc7 46781ecc5af8 6103efbb223f 4b5973ddf8f0 \
	   7cadc843e01b 1ff1556dd678 b0a408292d1e 23df84409af1 \
	   bd326ddd7b4c b90e5cfeceb6 56a28a47b8fe; do
	git am "$PATCH_DIR/$sha.patch"
done

# aarch64 native build.  `-Dlibgbm-external=true` if the distro libgbm is used.
meson setup build-pvr \
	--buildtype=release --prefix=/usr \
	-Dplatforms=wayland \
	-Dgbm=enabled \
	-Dglx=disabled \
	-Degl=enabled \
	-Dgles2=enabled \
	-Dopengl=true \
	-Dvulkan-drivers=imagination \
	-Dgallium-drivers=zink \

ninja -C build-pvr
# sudo ninja -C build-pvr install
# The ICD JSON is under build-pvr/src/imagination/vulkan/ (powervr_mesa_icd.*.json).
