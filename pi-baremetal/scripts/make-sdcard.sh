#!/bin/bash
# usage: make-sdcard.sh
# Builds the real-hardware kernel and stages the files for a Raspberry Pi Zero / Pi 1 SD card in
# pi-baremetal/build-hw/sdcard/ (copy them onto a FAT32-formatted card), plus a 128 MiB raw image
# pi-baremetal/build-hw/ft2-pi-sdcard.img (for Raspberry Pi Imager / balenaEtcher).
set -e

# Raspberry Pi firmware commit pinned by Circle Step 51.1.1 (libs/circle/boot/Makefile)
FIRMWARE=0641c5bf25d185d5bf25d8dcafd1da6dc8fdbf68
FW_FILES="bootcode.bin start.elf fixup.dat LICENCE.broadcom"

here=$(cd "$(dirname "$0")/.." && pwd)
"$here/scripts/build.sh" hw

fwcache=~/pi/firmware/$FIRMWARE
mkdir -p "$fwcache"
for f in $FW_FILES; do
	if [ ! -s "$fwcache/$f" ]; then
		echo "  GET   $f"
		curl -sSfL -o "$fwcache/$f" "https://github.com/raspberrypi/firmware/raw/$FIRMWARE/boot/$f"
	fi
done

out=$here/build-hw/sdcard
rm -rf "$out"
mkdir -p "$out/ft2"
for f in $FW_FILES; do cp "$fwcache/$f" "$out/"; done
cp "$here/build-hw/kernel.img" "$here/boot-config/config.txt" "$out/"
"$here/scripts/copy-licenses.sh" "$out/LICENSES"
echo "Put your modules, instruments and samples here." > "$out/ft2/README.txt"

# raw image with the same contents
export PATH=~/local/root/usr/sbin:~/local/root/usr/bin:$PATH
export MTOOLS_SKIP_CHECK=1
img=$here/build-hw/ft2-pi-sdcard.img
"$here/scripts/mksd.sh" "$img" > /dev/null
mcopy -i "$img@@1M" -s "$out"/* ::/
mdir -i "$img@@1M" -/ ::/ | grep -v "^$"
echo
echo "SD card files: $out"
echo "SD card image: $img"
