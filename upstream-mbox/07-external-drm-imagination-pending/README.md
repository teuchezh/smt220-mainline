# External pending drm/imagination patches (not authored by Cheip OS)

These three patches were authored by leow149 <leow149@lucidmail.xyz> and
imported unchanged from
`devices/samsung-gta7litewifi/kernel/mainline-7.3.5/gpu/patches/kernel-drm-imagination/`
(originally from rlf3iii/android-kernel-mt6765-rabbitr1 branch
`gta7litewifi-gpu-exp`). They are kept here only as the external dependency
for testing PowerVR on MT6765; they are **not** part of the Cheip OS-signed
series in 01..06 and should be submitted by their author through the
drm-misc / Linux upstream process.

Verified: all three apply with `git am --3way` on 4736e31b1fb7.
