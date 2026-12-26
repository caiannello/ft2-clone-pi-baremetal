#!/bin/bash
# Downloads and verifies the Arm GNU Toolchain (arm-none-eabi) recommended by circle-stdlib,
# and fetches dosfstools + mtools as user-local packages (no root needed) for building SD images.
# Installs into ~/toolchains and ~/local/root. Run inside WSL2/Linux (x86_64).
set -e

TC_VER=15.2.rel1
TC_NAME=arm-gnu-toolchain-$TC_VER-x86_64-arm-none-eabi
TC_URL=https://developer.arm.com/-/media/Files/downloads/gnu/$TC_VER/binrel

mkdir -p ~/toolchains
cd ~/toolchains
if [ ! -d $TC_NAME ]; then
	curl -sSfL -o $TC_NAME.tar.xz $TC_URL/$TC_NAME.tar.xz
	curl -sSfL -o $TC_NAME.tar.xz.sha256asc $TC_URL/$TC_NAME.tar.xz.sha256asc
	sha256sum -c $TC_NAME.tar.xz.sha256asc
	tar xf $TC_NAME.tar.xz
fi
~/toolchains/$TC_NAME/bin/arm-none-eabi-gcc --version | head -1

if [ ! -x ~/local/root/usr/sbin/mkfs.fat ] || [ ! -x ~/local/root/usr/bin/mcopy ]; then
	mkdir -p ~/local/debs
	cd ~/local/debs
	apt-get download dosfstools mtools
	for d in *.deb; do dpkg-deb -x "$d" ~/local/root; done
fi
~/local/root/usr/bin/mtools --version | head -1
