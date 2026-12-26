#!/bin/bash
# usage: mksd.sh <image> [files to copy into /ft2...]
# Creates a 128 MiB raw image (a power of two, as QEMU requires) with an MBR and one FAT32
# partition, laid out like a real Pi SD card. Uses the user-local dosfstools/mtools from setup-toolchain.sh.
set -e
export PATH=~/local/root/usr/sbin:~/local/root/usr/bin:$PATH
export MTOOLS_SKIP_CHECK=1

img=$1
shift
[ -n "$img" ] || { echo "usage: $0 <image> [files...]"; exit 1; }

rm -f "$img"
truncate -s 128M "$img"
echo 'start=2048, type=c' | sfdisk -q "$img"
mkfs.fat -F 32 -n FT2PI --offset 2048 "$img" $(( (128 * 1024 * 1024 / 512 - 2048) / 2 )) > /dev/null
mmd -i "$img@@1M" ::/ft2
for f in "$@"; do mcopy -i "$img@@1M" "$f" ::/ft2/; done
mdir -i "$img@@1M" -/ ::/
