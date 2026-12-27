#!/bin/bash
# usage: copy-licenses.sh <dest dir>
# Collects the licence texts for everything in the SD card files (see THIRD_PARTY.md), plus
# SOURCE.txt, which says where the matching source code is. Called by make-sdcard.sh.
set -e
dest=$1
[ -n "$dest" ] || { echo "usage: $0 <dest dir>"; exit 1; }

here=$(cd "$(dirname "$0")/.." && pwd)
root=$here/..
cstd=~/pi/circle-stdlib
tc=~/toolchains/arm-gnu-toolchain-15.2.rel1-x86_64-arm-none-eabi
version=$(sed -n 's/^#define FT2_PI_VERSION "\(.*\)".*/\1/p' "$here/compat/sdl_circle_config.h")
ft2version=$(sed -n 's/^#define PROG_VER_STR "\(.*\)".*/\1/p' "$root/src/ft2_header.h")

mkdir -p "$dest"
cp "$root/LICENSE"                                    "$dest/ft2-clone.txt"
cp "$here/LICENSE"                                    "$dest/pi-port.txt"
cp "$here/THIRD_PARTY.md"                             "$dest/THIRD_PARTY.md"
cp "$root/src/gfxdata/bmp/LICENSE.txt"                "$dest/graphics.txt"
cp "$root/src/rtmidi/LICENSE.txt"                     "$dest/rtmidi.txt"
cp "$root/vs2026_project/ft2-clone/sdl/LICENSE.txt"   "$dest/sdl2.txt"
sed -n '1,/\*\//p' "$root/src/smploaders/miniflac.h"  > "$dest/miniflac.txt"
sed -n '1,/\*\//p' "$root/src/smploaders/minimp3.h"   > "$dest/minimp3.txt"
sed -n '/^Copyright (c) 2002-2020 Xiph/,$p' "$root/src/smploaders/minivorbis.h" > "$dest/minivorbis.txt"
cp "$cstd/libs/circle/LICENSE"                        "$dest/circle-GPLv3.txt"
cp "$cstd/libs/circle/CREDITS"                        "$dest/circle-credits.txt"
cp "$cstd/LICENSE"                                    "$dest/circle-stdlib-GPLv3.txt"
cp "$cstd/libs/circle/addon/fatfs/LICENSE.txt"        "$dest/fatfs.txt"
sed -n '1,/^\/\/ THE SOFTWARE\.$/p' "$cstd/libs/circle/addon/SDCard/emmc.cpp" > "$dest/emmc.txt"
cp "$cstd/libs/circle-newlib/COPYING.NEWLIB"          "$dest/newlib.txt"
cp "$cstd/libs/circle-newlib/COPYING.LIBGLOSS"        "$dest/libgloss.txt"
cp "$tc/license.txt"                                  "$dest/arm-gnu-toolchain.txt"
for f in "$dest"/*; do [ -s "$f" ] || { echo "error: $f is empty"; exit 1; }; done

# autocrlf=input: a Windows checkout has CRLF line ends, which are not changes
rev=$(git -C "$root" rev-parse HEAD 2>/dev/null || echo unknown)
[ -z "$(git -C "$root" -c core.autocrlf=input -c core.fileMode=false status --porcelain 2>/dev/null)" ] || rev="$rev (plus uncommitted changes)"

cat > "$dest/SOURCE.txt" <<END
Unofficial bare-metal Raspberry Pi port of the Fasttracker II clone, $version
(based on ft2-clone $ft2version by Olav "8bitbubsy" Sorensen)

kernel.img is linked with Circle and circle-stdlib, which are licensed under the
GNU General Public License version 3. It comes with NO WARRANTY.

The complete matching source code is in ft2-pi-source.tar.gz, next to the SD card
image in the same release:
  https://github.com/caiannello/ft2-clone-pi-baremetal/releases

Built from these versions:
  port:          $rev
                 https://github.com/caiannello/ft2-clone-pi-baremetal
  circle-stdlib: $(git -C "$cstd" rev-parse HEAD)
                 https://github.com/smuehlst/circle-stdlib
  circle:        $(git -C "$cstd/libs/circle" rev-parse HEAD)
                 https://github.com/rsta2/circle
  circle-newlib: $(git -C "$cstd/libs/circle-newlib" rev-parse HEAD)
                 https://github.com/smuehlst/circle-newlib
  compiler:      $(basename "$tc")

The other files here are the licences of the parts. THIRD_PARTY.md is the overview.
END
