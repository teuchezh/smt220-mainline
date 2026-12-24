Flat copy of series 01..06 for a pmaports kernel package directory.

`0001`..`0013` are the same 13 patches as in the per-series directories,
renumbered so they can all sit in one `device/testing/linux-.../` directory
and be listed in `source=` (APKBUILD `default_prepare` applies `*.patch`
listed there). They apply with `patch -p1` / `git am --3way` in this order on
base 4736e31b1fb7. See `../../UPSTREAM.md` for the APKBUILD instructions.

Do not copy the external `07-external-*` patches into pmaports until their
author has submitted them upstream.
