#!/bin/bash
# usage: [OUT=dir] [KEYS="<tick>:<key> <key> ..."] [CMDS="<tick>:<cmd>|<cmd>;..."] qrun.sh <dir with kernel.img> <seconds> [extra qemu args...]
#
# Boots a Circle kernel.img (built with circle-stdlib's --qemu option) in QEMU's Pi Zero
# emulation (-M raspi0), headless. Takes a screenshot about four times a second into $OUT/shot-<n>.png
# (default ./qemu-shots) and prints the serial log afterwards. KEYS sends QEMU "sendkey" names
# at the given tick (1 tick = one screenshot interval).
#
# Example: qrun.sh ~/pi/circle-stdlib-qemu/samples/03-stdio-fatfs 8 -drive file=sd.img,if=sd,format=raw

out=$(realpath -m "${OUT:-./qemu-shots}")
dir=$1
secs=$2
shift 2
mkdir -p "$out"
cd "$dir" || exit 1
rm -f /tmp/qmon /tmp/qrun-serial.txt /tmp/qrun-screen-*.ppm "$out"/shot-*.png

monitor() {	# send one command to the QEMU monitor
	python3 -c '
import socket, sys, time
s = socket.socket(socket.AF_UNIX); s.connect("/tmp/qmon"); time.sleep(0.1)
s.sendall((sys.argv[1] + "\n").encode()); time.sleep(0.2); s.close()' "$1" 2>/dev/null
}

# -semihosting lets the --qemu build exit QEMU on halt (without it, the exit call faults in a loop)
qemu-system-arm -M raspi0 -bios kernel.img -display none -semihosting \
	-serial file:/tmp/qrun-serial.txt -monitor unix:/tmp/qmon,server,nowait \
	-device usb-kbd -device usb-mouse "$@" &
qpid=$!

for i in $(seq 1 $((secs * 4))); do
	sleep 0.25
	kill -0 $qpid 2>/dev/null || { echo "qemu exited (tick $i)"; break; }
	if [ -n "$KEYS" ] && [ "$i" = "${KEYS%%:*}" ]; then
		for k in ${KEYS#*:}; do monitor "sendkey $k"; done
	fi
	# CMDS="<tick>:<monitor cmd>|<monitor cmd>;<tick>:..." runs QEMU monitor commands at ticks,
	# e.g. "20:mouse_move 10 -190|mouse_button 1|mouse_button 0"
	IFS=';' read -ra groups <<< "$CMDS"
	for g in "${groups[@]}"; do
		if [ "$i" = "${g%%:*}" ]; then
			IFS='|' read -ra cmds <<< "${g#*:}"
			for c in "${cmds[@]}"; do monitor "$c"; done
		fi
	done
	monitor "screendump /tmp/qrun-screen-$i.ppm"
done
kill $qpid 2>/dev/null
wait $qpid 2>/dev/null

for p in /tmp/qrun-screen-*.ppm; do
	[ -f "$p" ] || continue
	n=$(basename "$p" .ppm | sed 's/qrun-screen-//')
	python3 - "$p" "$out/shot-$n.png" <<'EOF'
import sys, zlib, struct
d = open(sys.argv[1], 'rb').read()
parts = d.split(b'\n', 3)
w, h = map(int, parts[1].split())
px = parts[3]
raw = b''.join(b'\x00' + px[y * w * 3:(y + 1) * w * 3] for y in range(h))
def chunk(t, b):
	return struct.pack('>I', len(b)) + t + b + struct.pack('>I', zlib.crc32(t + b) & 0xffffffff)
open(sys.argv[2], 'wb').write(b'\x89PNG\r\n\x1a\n'
	+ chunk(b'IHDR', struct.pack('>IIBBBBB', w, h, 8, 2, 0, 0, 0))
	+ chunk(b'IDAT', zlib.compress(raw)) + chunk(b'IEND', b''))
EOF
done
ls "$out"/shot-*.png 2>/dev/null | xargs -n1 basename | sort -V | tr '\n' ' '
echo
echo "--- serial ---"
head -60 /tmp/qrun-serial.txt 2>/dev/null
