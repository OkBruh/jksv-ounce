# JKSV for Switch 2 (kaiHEN / libounce)

Switch 2 port of [J-D-K/JKSV](https://github.com/J-D-K/JKSV) (`rewrite` branch, commit `d39fd80a208b7c802d12edb12f362506a0addb47`, GPL-3.0).

## Install

Copy `JKSV.nro` to `/switch/JKSV.nro` on your SD card and launch it under kaiHEN.

- Backups: `sdmc:/JKSV/` (configurable)
- Config & log: `sdmc:/config/JKSV/` (`JKSV.log`)

## What changed for Switch 2

- **Toolchain (`switch2/Makefile`)**: Builds with `libounce/switch2_rules`, `-mcpu=cortex-a78c+crypto`, `libounce/switch.specs`, and Switch 2 portlibs (OunceVK/EGL). `FsLib` and `SDLLib` build as static libraries with the same rules.
- **Native 1080p UI**: Window and backbuffer render at 1920x1080 with a 1.5x UI scale in `SDLLib`, rasterising FreeType glyphs and render targets at native resolution.
- **Switch 2 control data & NACP**: Supports compressed 21.0.0+ NACP language blocks (`TitlesDataFormat == 1`) and 384x384 icons (up to 0x44000-byte NS control data buffers, with NCM + control-NCA fallback). Save-only records for uninstalled titles show the low 8 hex digits of their title ID and sort after installed games.
- **Defaults & safety**: `AutoNameBackups` defaults to `1` (with keyboard fallback if `swkbd` fails), the in-app Switch 1 updater is disabled, and `AllowSystemSaveWriting` stays off by default.
- **Reliability fixes**:
  - Fixed `FsLib` path overflow handling (`FS_MAX_PATH`) so deep save directories do not cause infinite recursion during backup or restore.
  - Switched `fslib::delete_directory_recursively()` to use Horizon's native `fsFsCleanDirectoryRecursively` / `fsFsDeleteDirectoryRecursively` IPCs first.
  - Fixed strict-weak-ordering crash in `fslib::Directory` sorting, threaded zip/file I/O synchronization (0-byte files and read errors), `FsLib` mutex protection, and main-thread-only menu refresh.

## Build

Requires `ounce-devkit` (`DEVKITPRO=/opt/devkitpro` with `libounce`, `ouncevk`, and Switch 2 portlibs):

```sh
export DEVKITPRO=/opt/devkitpro
export PATH=$DEVKITPRO/tools/bin:$DEVKITPRO/devkitA64/bin:$DEVKITPRO/portlibs/switch/bin:$PATH
make -f switch2/Makefile
```

Clean with `make -f switch2/Makefile clean`.

## Credits & Licence

JKSV, `FsLib`, and `SDLLib` are by JK (J-D-K), licensed under GPL-3.0 (see `LICENSE`).
