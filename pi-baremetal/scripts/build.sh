#!/bin/bash
# usage: build.sh qemu|hw [make args...]
# Builds pi-baremetal/build-<flavour>/kernel.img against ~/pi/circle-stdlib-qemu or ~/pi/circle-stdlib.
set -e
flavour=$1
shift || true
case "$flavour" in
	qemu) cstd=~/pi/circle-stdlib-qemu ;;
	hw)   cstd=~/pi/circle-stdlib ;;
	*)    echo "usage: $0 qemu|hw [make args...]"; exit 1 ;;
esac
export PATH=~/toolchains/arm-gnu-toolchain-15.2.rel1-x86_64-arm-none-eabi/bin:$PATH
cd "$(dirname "$0")/.."
make -j"$(nproc)" CIRCLE_STDLIB=$cstd BUILD=build-$flavour "$@"
