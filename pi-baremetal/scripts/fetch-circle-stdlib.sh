#!/bin/bash
# usage: fetch-circle-stdlib.sh <dest dir> [extra circle-stdlib configure args, e.g. --qemu]
# Clones circle-stdlib (which pulls Circle in as a submodule) at a pinned tag and builds it
# for the Raspberry Pi Zero / Pi 1 (RASPPI=1, 32-bit, hard-float).
set -e

CSTD_TAG=v21	# circle-stdlib v21 = Circle Step 51.1.1
TC_NAME=arm-gnu-toolchain-15.2.rel1-x86_64-arm-none-eabi
export PATH=~/toolchains/$TC_NAME/bin:$PATH

dest=$1
shift
[ -n "$dest" ] || { echo "usage: $0 <dest dir> [configure args]"; exit 1; }

if [ ! -d "$dest" ]; then
	git -c advice.detachedHead=false clone -q --branch $CSTD_TAG --depth 1 \
		--recursive --shallow-submodules https://github.com/smuehlst/circle-stdlib.git "$dest"
fi
cd "$dest"

# Circle options:
#  SAVE_VFP_REGS_ON_IRQ/FIQ: ft2's mixer runs in the audio DMA interrupt and uses floating point;
#                            GCC 12+ may also use FP registers in other interrupt handlers.
#  USE_USB_FIQ (hardware only): USB keeps its timing while the mixer runs in the interrupt.
#  HEAP_BLOCK_BUCKET_SIZES: Circle's heap (behind malloc) rounds a block up to the next bucket
#                           size and never reuses a freed block larger than the largest bucket
#                           (512 KB by default). ft2 has large, growing blocks (samples, which
#                           sampling grows by realloc), so the buckets double up to 128 MB.
opts="-o SAVE_VFP_REGS_ON_IRQ -o SAVE_VFP_REGS_ON_FIQ"
opts="$opts -o HEAP_BLOCK_BUCKET_SIZES=0x40,0x400,0x1000,0x4000,0x10000,0x20000,0x40000,0x80000,0x100000,0x200000,0x400000,0x800000,0x1000000,0x2000000,0x4000000,0x8000000"
case " $* " in
	*" --qemu "*) ;;
	*) opts="$opts -o USE_USB_FIQ" ;;
esac

# A tree built with other options is rebuilt from scratch (the options apply to newlib too).
args="-r 1 $opts $*"
if [ -f Config.mk ] && [ "$(cat .ft2-configure-args 2>/dev/null)" != "$args" ]; then
	echo "configuration changed, rebuilding $dest from scratch"
	make mrproper > /dev/null 2>&1 || true
fi
./configure $args > configure.log
echo "$args" > .ft2-configure-args
# MAKEINFO=true: skip building newlib's texinfo docs (avoids needing the texinfo package)
make -j"$(nproc)" MAKEINFO=true > build.log 2>&1 || { tail -40 build.log; exit 1; }
echo "circle-stdlib $CSTD_TAG built in $dest ($*)"
