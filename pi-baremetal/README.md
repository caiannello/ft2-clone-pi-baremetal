# ft2-clone for bare-metal Raspberry Pi Zero / Pi 1

An experimental build target that runs ft2-clone without an operating system on a Raspberry Pi Zero
(or Pi 1). It uses [Circle](https://github.com/rsta2/circle) through
[circle-stdlib](https://github.com/smuehlst/circle-stdlib), which are downloaded, not included.

ft2-clone's own sources in `../src` are compiled unchanged. `circle/sdl_circle.cpp` and
`circle/sdl_audio.cpp` implement the parts of the SDL2 API that ft2-clone uses, on top of Circle. The other build targets
(CMake, the shell scripts, Visual Studio) are not affected.

Status and plans: [PORTING_NOTES.md](PORTING_NOTES.md).

## Working so far

- 640x400 GUI on HDMI, stretched by the GPU to fill the monitor (aspect ratio kept, nearest neighbour).
  In `cmdline.txt`: `ft2margin=P` keeps P percent free at each edge for monitors that crop the picture;
  `ft2scale=N` scales by a whole factor instead, centered with black borders
- USB keyboard (US layout, key repeat, text input) and USB mouse, with hot-plugging
- Loading and saving files on the SD card (FAT32, readable by any PC; ft2's folder is `/ft2`)
- Audio output through the Audio Injector Zero (WM8731 codec, I2S): 44.1, 48 or 96 kHz, 24-bit to the codec.
  The latency follows ft2's audio buffer size setting (Config > Audio): 512 gives about 5 to 11 ms.
  Without a sound card the audio is silent, but songs still play (pattern scrolling, scopes).
- Audio input (sampling) from the Audio Injector's line input (or microphone: `ft2input=` in `cmdline.txt`,
  see `boot-config/config.txt`). Input and output share one I2S link, so they run at the same rate.
- USB MIDI input (class-compliant USB MIDI devices), listed under Config > MIDI input by their USB product name.
  The device must be plugged in when the Pi starts (ft2 looks for MIDI devices at start-up).

## Building (Linux or WSL2, x86_64)

```sh
scripts/setup-toolchain.sh                                   # Arm GNU toolchain, mtools, dosfstools
scripts/fetch-circle-stdlib.sh ~/pi/circle-stdlib            # for real hardware
scripts/fetch-circle-stdlib.sh ~/pi/circle-stdlib-qemu --qemu  # for QEMU (optional)
scripts/build.sh hw                                          # -> build-hw/kernel.img
scripts/make-sdcard.sh                                       # -> build-hw/sdcard/ and build-hw/ft2-pi-sdcard.img
```

To make an SD card, format it as FAT32 and copy the contents of `build-hw/sdcard/` onto it,
or write `build-hw/ft2-pi-sdcard.img` with Raspberry Pi Imager or balenaEtcher.

The log goes to the serial port (UART0: GPIO14 TX, GPIO15 RX, 115200 baud), and a copy is
written to `ft2/ft2-pi.log` on the SD card.

## Running in QEMU

```sh
scripts/build.sh qemu
scripts/mksd.sh ~/pi/sd.img
scripts/qrun.sh build-qemu 10 -drive file=$HOME/pi/sd.img,if=sd,format=raw   # screenshots in ./qemu-shots
```

`qrun.sh` runs headless. For a window, run
`qemu-system-arm -M raspi0 -bios build-qemu/kernel.img -semihosting -serial stdio -device usb-kbd -device usb-mouse -drive file=$HOME/pi/sd.img,if=sd,format=raw`.
