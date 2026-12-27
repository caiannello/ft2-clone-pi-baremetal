#!/bin/bash
# usage: make-source-bundle.sh
# Packs the source code that matches the SD card image into pi-baremetal/build-hw/ft2-pi-source.tar.gz:
# this repository at HEAD, and circle-stdlib with its submodules (Circle, newlib, ...) at the pinned
# versions. The GPL requires offering this wherever the image is published.
set -eo pipefail

here=$(cd "$(dirname "$0")/.." && pwd)
root=$(cd "$here/.." && pwd)
cstd=~/pi/circle-stdlib
out=$here/build-hw/ft2-pi-source.tar.gz

# autocrlf=input: a Windows checkout has CRLF line ends, which are not changes
if [ -n "$(git -C "$root" -c core.autocrlf=input -c core.fileMode=false status --porcelain)" ]; then
	echo "error: commit your changes first, the bundle is made from the last commit"
	exit 1
fi
for d in "$cstd" "$cstd"/libs/circle "$cstd"/libs/circle-newlib; do
	git -C "$d" diff --quiet HEAD --ignore-submodules=dirty || { echo "error: $d has local changes"; exit 1; }
done

tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
top=$tmp/ft2-pi-source
mkdir -p "$top"

echo "  PACK  ft2-clone-pi-baremetal"
git -C "$root" archive --prefix=ft2-clone-pi-baremetal/ HEAD | tar -x -C "$top"

# packs a git tree and its submodules, at every level (Circle's build needs its own submodule hostap)
pack() {	# <dir> <path in the bundle>
	local sub
	echo "  PACK  $2"
	[ -e "$1/.git" ] || { echo "error: $1 is not a git checkout"; exit 1; }
	git -C "$1" archive --prefix="$2/" HEAD | tar -x -C "$top"
	[ -f "$1/.gitmodules" ] || return 0
	for sub in $(git -C "$1" config -f .gitmodules --get-regexp 'path$' | cut -d' ' -f2); do
		pack "$1/$sub" "$2/$sub"
	done
}
pack "$cstd" circle-stdlib

cat > "$top/README.txt" <<END
Source code for the SD card image of the unofficial bare-metal Raspberry Pi port of
the Fasttracker II clone. To build it on x86_64 Linux or WSL2:

  mkdir -p ~/pi && cp -r circle-stdlib ~/pi/circle-stdlib
  cd ft2-clone-pi-baremetal/pi-baremetal
  scripts/setup-toolchain.sh
  scripts/fetch-circle-stdlib.sh ~/pi/circle-stdlib    (builds the copy that is there)
  scripts/make-sdcard.sh

circle-stdlib was configured with: $(cat "$cstd/.ft2-configure-args")
END

mkdir -p "$here/build-hw"
tar -czf "$out" -C "$tmp" ft2-pi-source
echo "source bundle: $out ($(du -h "$out" | cut -f1))"
