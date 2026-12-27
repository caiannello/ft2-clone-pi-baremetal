# ft2-clone → bare-metal Raspberry Pi Zero (Circle) — feasibility & plan

Status (2026-12-26): **milestones 1 and 2 work in QEMU.** The GUI renders and USB mouse/keyboard input works
(clicking buttons, entering notes in the pattern editor). This needed **no changes to `src/`**. A real-hardware SD card
is staged by `scripts/make-sdcard.sh`. **On the real Pi Zero** (owner test, 2026-12-26) the GUI shows over HDMI and
responds to mouse clicks. The scaling (aspect-kept nearest-neighbour stretch) was confirmed good on the owner's monitor.
Milestone 3 (audio output) works on the real Audio Injector Zero (owner test, 2026-12-26): XM and MOD playback,
no glitches, responsive UI, keyboard note entry. Milestones 4 (audio input) and 5 (USB MIDI input) work in first
owner tests on hardware: stereo sampling (no source connected yet) and notes from a Novation Launchkey Mini MK3.
They still need thorough testing. See "Implementation notes".

Target: Pi Zero v1.2 (BCM2835, one ARM1176JZF-S core at 1 GHz, VFPv2 FPU without NEON, 512 MB RAM),
Audio Injector Zero sound card (WM8731S codec on I2S + I2C), HDMI output, USB keyboard, mouse and MIDI
through a powered hub on the single OTG port.

## Verdict

**Feasible. No hard blockers found.** Every required feature has a building block in Circle or
circle-stdlib. The work is roughly 2–4k lines of new glue code, with almost no changes to ft2's
own logic. The real risks are performance on a single 1 GHz ARM11 core and the quality of USB on the Pi Zero
(see "Risks").

## What ft2-clone needs from the platform (measured in this repo)

| Need | How ft2 uses it today | Bare-metal source |
|---|---|---|
| Video | Software-renders a 632×400 ARGB8888 buffer, then `SDL_UpdateTexture` + `SDL_RenderCopy` (ft2_video.c) | Circle `CBcmFrameBuffer` (32 bpp, GPU scales it to the HDMI mode for free) |
| Mouse | `SDL_GetMouseState`, button/wheel events; ft2 already has a **software cursor** mode (when `HARDWARE_MOUSE` is off) | Circle `CMouseDevice` (relative deltas, so accumulate and clamp them) |
| Keyboard | SDL scancodes + about 77 `SDLK_*` keycodes + `SDL_TEXTINPUT` | Circle `CUSBKeyboardDevice` raw handler. USB HID usage IDs **are** SDL scancodes, so scancodes map 1:1. Keycodes and text need a layout table. |
| Audio out | SDL pull callback; the replayer tick and mixer run *inside* the callback (ft2_audio.c `audioCallback`) | `CI2SSoundBaseDevice::GetChunk()`, called from the DMA IRQ |
| Audio in | Separate SDL capture device with its own callback (ft2_sampling.c) | The same I2S device in `DeviceModeTXRX`, via `PutChunk()` |
| MIDI in | RtMidi C API, only 9 functions (`rtmidi_in_create_default`, `rtmidi_open_port`, `rtmidi_in_set_callback`, …) | Circle `CUSBMIDIDevice` packet handler. Reimplement those 9 functions so ft2_midi.c stays unchanged. |
| Threads | 28× `SDL_CreateThread` (load/save, sample ops, disk op listing, MIDI init, scopes). Workers call `okBoxThreadSafe()`, which **waits for the main loop**, so they cannot just run synchronously. | Circle `CScheduler` / `CTask` (cooperative). `SDL_Delay` becomes `MsSleep`, which yields. |
| Timing | `SDL_GetPerformanceCounter/Frequency` (ft2_hpc.c), `SDL_GetTicks` | `CTimer::GetClockTicks64()` (1 MHz) |
| Files | stdio, `opendir/readdir`, `stat`, `mkdir`, `rename`, `unlink`, `chdir/getcwd`, **`fts_*`** (recursive delete), **`iconv`** (CP850↔UTF-8) | circle-stdlib (newlib on FatFs). All covered except `fts` and `iconv` (verified in circle-stdlib's 03-stdio-fatfs and 05-smoketest samples). |
| Math | float/double, `-ffast-math` | VFPv2 hard-float. Circle already sets FPSCR to flush-to-zero + default-NaN, so denormals are safe. |

The SDL surface used is about 82 distinct functions, most of them trivial to stub (window title, hints,
clipboard, SysWM, display modes, etc.).

## Architecture decision: an SDL2 shim, not `#ifdef`s everywhere

Provide a small fake `SDL2/SDL.h` (types, enums, scancode/keycode values, which are zlib-licensed and can be
copied from SDL) plus a C++ implementation over Circle. ft2 then compiles almost unchanged:

- `SDL_CreateWindow/Renderer/Texture` → allocate the Circle framebuffer. `SDL_UpdateTexture` → copy into it.
  `SDL_RenderPresent` → flip (double-buffer with a virtual offset, so there is no tearing).
- `SDL_OpenAudioDevice(capture=0)` → set up the I2S TX side; `GetChunk` calls ft2's callback and converts the output to the codec format.
  `SDL_OpenAudioDevice(capture=1)` → the RX side; `PutChunk` feeds ft2's capture callback.
  `SDL_LockAudioDevice` → a lock count; see "Implementation notes" for how a chunk that comes due during a lock is handled.
- `SDL_PollEvent` → drain a ring buffer that the Circle USB keyboard/mouse handlers fill.
- `SDL_CreateThread` → spawn a `CTask`. `SDL_Delay` → `CScheduler::MsSleep`.
- `rtmidi_*` (the 9 functions) → Circle USB MIDI.

Source edits originally expected in `src/` (as built, **none were needed**; see "Implementation notes"):
- `ft2_unicode.c`: replace `iconv` with a CP850 table. FatFs's `ffunicode.c` already has one.
- `ft2_diskop.c`: replace `fts` recursive delete with `opendir` recursion. Root/drive list becomes `SD:/` (and `USB:/` later). Set the home dir.
- `ft2_config.c`: put the config path on the SD card, e.g. `/ft2/FT2.CFG`.
- `ft2_main.c`: entry point. The Circle kernel calls ft2's `main()` from a task.
- Possibly `ft2_video.c`: skip window and fullscreen logic that has no meaning on the Pi.

The shim approach keeps the diff to `src/` small, so the port is easier to offer upstream or to keep as a fork that rebases cleanly.

## Layout (existing build targets untouched)

```
pi-baremetal/
  README.md, PORTING_NOTES.md
  Makefile                 Circle-style (includes Circle's Rules.mk); compiles ../src/**/*.c
                           (not src/rtmidi/*.cpp) against the real SDL2 headers
  circle/kernel.cpp/.h     CKernel: init USB, FAT file system, screen, log; runs ft2's main() as a task
  circle/main.cpp          Circle entry point
  circle/sdl_circle.cpp    SDL2 shim: video, input, timers, threads
  circle/sdl_audio.cpp     SDL2 shim: audio output and capture over I2S
  circle/wm8731.cpp/.h     WM8731 codec driver (I2C control)
  circle/rtmidi_circle.cpp RtMidi C API over Circle's USB MIDI driver
  circle/platform.h        interface between the kernel and the shim
  compat/                  POSIX pieces newlib lacks (dirent d_type, fts, iconv, signal)
  scripts/                 toolchain setup, circle-stdlib fetch and build (pinned to v21 =
                           Circle Step 51.1.1), kernel build, SD card staging, QEMU run
  boot-config/config.txt   template copied to the SD card root by make-sdcard.sh
```
CMakeLists.txt, the shell scripts and the VS project stay as they are. Circle is not vendored:
`scripts/fetch-circle-stdlib.sh` clones it outside the repository.

## Hardware-specific notes

- **WM8731S: Circle has no driver** (it ships only PCM512x and WM8960). As far as known, the "S" is a Wolfson ordering/package
  suffix (WM8731SEDS) with the same register map as the WM8731. Raspberry Pi Linux drives this board with the standard
  `wm8731` codec driver through the `audioinjector-wm8731-audio` overlay (machine driver `audioinjector-pi-soundcard.c`);
  those drivers are the reference for the init sequence. The codec is at I2C address 0x1A.
  **Clocking (corrected):** the board has a **12 MHz** crystal, not 12.288 MHz. The codec runs in its "USB mode",
  which makes 44.1, 48 and 96 kHz directly from 12 MHz. It is the I2S clock master (Pi is slave), with BCLK = 12 MHz, so a
  frame is **250 bit clocks at 48 kHz** (272 at 44.1 kHz, 125 at 96 kHz), not 64. The right channel therefore starts at
  bit clock 126 (half a frame + 1), not at 33 as Circle's `CI2SSoundBaseDevice` assumes. Linux handles this with
  `snd_soc_dai_set_bclk_ratio()`. Recording must use the same rate as playback (one I2S link).
- Pins: I2S uses GPIO18–21 and I2C uses GPIO2/3. That leaves UART0 (GPIO14/15) free for a serial debug log and the Circle serial bootloader.
- Display: request a 640×400 (or 632×400) framebuffer and let the GPU scale it. Use `config.txt` with
  `hdmi_group=2, hdmi_mode=28` (1280×800, an exact 2×) if the monitor accepts it, plus `scaling_kernel=8` for crisp nearest-neighbour pixels.
  Keep `gpu_mem` small (e.g. 32–64 MB) so that about 440 MB is left for modules and samples.
- SD card: one FAT32 partition. The boot files (kernel.img, firmware, config.txt) and an `/ft2/` folder for modules, instruments and samples
  share it, and any PC can read and write it. FatFs R0.16 with long file names is in Circle.
- Latency: DMA chunks of 256 frames at 48 kHz are about 5.3 ms each, roughly 11 ms double-buffered. Circle allows chunks as small as 32 words.

## Risks (none fatal, all need measurement early)

1. **CPU budget on one ARM11 core.** Audio runs in the IRQ, so it preempts the GUI and should stay glitch-free.
   The GUI is what suffers. The full 632×400×4 B copy is about 1 MB per frame, about 60 MB/s at 60 Hz, into uncached GPU memory.
   Scopes redraw at 64 Hz, and the pattern editor scrolls during playback.
   Mitigations: dirty-row copying, a 30 Hz UI option, and linear or cubic interpolation as the default instead of 16-tap sinc.
   Rough mixer estimate: cubic at 32 channels × 48 kHz is well under 15% CPU. Sinc16 is maybe 25–40%.
2. **Mixing inside the IRQ vs USB.** The Pi Zero's DWC USB controller needs prompt IRQ service.
   Enable `USE_USB_FIQ` in Circle's sysconfig so USB keeps running while `GetChunk()` mixes. The fallback is
   to mix in a task into Circle's sound queue (`AllocateQueue`/`Write`), at the cost of somewhat higher latency.
3. **USB MIDI on Pi 1/Zero drops events.** The Circle 51.1 notes admit this and offer `usbboost=` in `cmdline.txt` and
   `USB_MIDI_FIQ_COMPLETION`. Test with your controller behind your hub.
4. **Cooperative scheduler.** A worker task that never yields (e.g. a long sample resample) freezes the UI, though not the audio.
   This is acceptable. Add yields only if needed.
5. **Licensing (current status: see [THIRD_PARTY.md](THIRD_PARTY.md)).** Circle is **GPLv3**. ft2-clone's code is BSD-3, which is fine
   inside a GPL binary. But most of the GUI graphics are **CC BY-NC-SA 4.0** (see LICENSES.txt). The NonCommercial
   clause may conflict with distributing a single GPLv3 Pi binary. Today's SDL builds are not affected, because SDL is zlib-licensed.
   Not a technical blocker.

## Development environment

- Build host: **WSL2 (Ubuntu 24.04)**. Plain Circle builds natively on Windows with Git Bash, but circle-stdlib builds newlib
  with Linux-style configure scripts, which are fragile on Windows.
- **Status (2026-12-26): working.** Scripts are in `pi-baremetal/scripts/`:
  - `setup-toolchain.sh`: Arm GNU 15.2.Rel1, checksum verified, into `~/toolchains`, plus dosfstools/mtools unpacked
    into `~/local/root` without root.
  - `fetch-circle-stdlib.sh <dir> [--qemu]`: circle-stdlib v21 built for RASPPI=1.
  - `mksd.sh <img>`: a 128 MiB MBR + FAT32 image.
  - `qrun.sh`: boots headless in QEMU and saves screenshots.

  Verified in QEMU 8.2 `raspi0` ("Raspberry Pi Zero rev 1.2"): Circle 51.1.1 boots, the 640×480 framebuffer works,
  the SD card is detected, a USB hub + keyboard + mouse enumerate, and newlib `fopen`, `opendir`/`readdir`/`readdir_r`
  and `rewinddir` run on FatFs. A file written by the Pi reads back on the host with mtools.
- Gotchas found:
  - newlib's build wants `makeinfo`; pass `MAKEINFO=true`.
  - `--qemu` builds exit through semihosting, so always pass `-semihosting`, or the exit call faults in a loop.
  - QEMU allows `-append` (the kernel command line) only with `-kernel`, not `-bios`.
  - `CStdlibAppStdio` stops at startup if there is no SD card with a FAT partition.
  - Circle's own `sample/*` programs don't link inside a circle-stdlib tree, which is configured for newlib.
  - Running WSL commands through PowerShell mangles quotes, so put the commands in script files.
- **QEMU `-M raspi0`** (officially supported by Circle; see circle doc/qemu.txt) for the fast loop. Use a separate build flavour,
  since circle-stdlib's configure needs `--qemu`, and boot with `-bios kernel.img`
  (32-bit). Useful flags: `-serial stdio`, `-drive file=sd.img,if=sd,format=raw`, `-device usb-kbd`, `-device usb-mouse`,
  `-global bcm2835-fb.xres=640 -global bcm2835-fb.yres=400`, and `-s -S` for GDB.
  - Covers: boot, the GUI, keyboard/mouse, FAT32 file I/O, crashes.
  - Does not cover: I2S/WM8731S audio, USB MIDI, and any performance or latency numbers. Those need the real Pi Zero.
- Real hardware for every audio/MIDI milestone and all CPU measurements. A USB-TTL serial adapter enables the serial log and chainboot.

## Milestones (in the order of your priorities)

0. Toolchain: Arm GNU Toolchain 15.2.Rel1 `arm-none-eabi`. Build in WSL2/Linux, because circle-stdlib's configure is bash.
   Get circle-stdlib's `02-stdio-hello` booting on the Zero, with logging over UART.
1. ft2 compiles and links against the shim with stubs for everything; it boots to a static GUI on HDMI.
2. USB mouse (software cursor) and keyboard (scancodes, US layout, text input).
3. Audio out: WM8731 driver + I2S TX. Load an XM from SD and play it. Measure CPU.
4. Audio in: I2S RX → ft2 sampling.
5. USB MIDI in via the RtMidi C-API reimplementation, with hot-plug through USB plug-and-play.
6. Polish: config persistence, disk op on `SD:/ft2/`, performance work, README, and a GitHub Actions build of the Pi target.

## Implementation notes (as built)

- ft2 compiles **unchanged** against the real SDL 2.32.10 headers in `vs2026_project/ft2-clone/sdl/include`.
  (Since then, `ft2_about.c` and `ft2_help.c` have small `#ifdef` blocks that mark the Pi build as an unofficial port.)
  `circle/sdl_circle.cpp` implements the roughly 80 SDL functions ft2 uses. Platform gaps are filled from `compat/`:
  - `-include compat/sdl_circle_config.h` makes SDL.h pull in libc headers, as a desktop SDL_config.h does.
    It also disables SDL's `sizeof(enum)==sizeof(int)` ABI asserts. arm-none-eabi uses short enums like Circle and newlib,
    and changing that would break the layout of Circle's classes.
  - In newlib for arm-none-eabi, `int32_t` is `long`. ft2 passes `int32_t*` as `int*`, which is harmless at 32 bits
    and silenced with `-Wno-incompatible-pointer-types` for ft2 sources.
  - `iconv`: a byte-for-byte copy. Circle's FatFs uses `FF_CODE_PAGE 850` with the OEM API, so file names
    are already CP850, ft2's own encoding. The PC side still sees proper Unicode long file names.
    A compile-time `#error` fires if FatFs's configuration changes.
  - `dirent.h` wrapper: adds `d_type = DT_UNKNOWN`, so ft2 uses `stat()`. Also `fts` (recursive delete),
    `access`, a no-op `sigaction`/`SA_RESETHAND`, and `usleep`/`sleep`, which sleep through the scheduler and so yield.
  - `main` is renamed to `ft2_main` (`-Dmain=ft2_main` for ft2_main.c). The kernel runs it in a 1 MB-stack task,
    after `chdir("/ft2")`, so FT2.CFG lives in `/ft2` (ft2's own Linux logic does that).
- Threads: `SDL_CreateThread` → a Circle `CTask` with a 256 KB stack. The thread handle outlives the task,
  because the scheduler deletes tasks once they terminate. Frame pacing: the shim reports refresh rate 0, so ft2 uses
  its `hpc_Wait()` → `usleep()` → scheduler sleep, which yields about 60 times a second.
- Video scaling: the frame buffer is allocated with raw property tags, not `CBcmFrameBuffer`, so that the
  "set overscan" tag (0x0004800A) can be added. Borders are computed from `PROPTAG_GET_DISPLAY_DIMENSIONS` so that
  `cmdline.txt` `ft2scale=N` scales 640×400 by an integer factor, centered. The default (0) lets the GPU stretch it,
  aspect ratio kept. On the owner's monitor (2026-12-26) the first build showed scaling artifacts. That build used the
  firmware's default (smoothing) scaling filter. With `scaling_kernel=8` (nearest neighbour), stretching looked clean.
  Integer scaling worked, but 1x filled only about half the screen width, so stretching became the default.
  Stretching is done by computing the borders too, with the aspect ratio kept. `ft2margin=P` (percent per edge) is
  for monitors that crop the picture (TV-style overscan). The owner's monitor turned out not to need it.
  QEMU ignores the overscan tag.
  The log is also copied to `/ft2/ft2-pi.log` every second.
- Video: 640×400×32 frame buffer. Circle's 32-bit pixel layout is the same as ARGB8888, so
  `SDL_UpdateTexture` copies with alpha forced to 0xFF. The "window" reports 632×400, so mouse coordinates are 1:1.
  `SDL_CreateRGBSurface` returns NULL, so ft2 uses its software mouse pointer.
- Input: raw USB HID reports → SDL scancodes (they are identical, and modifier bit i = scancode 224+i). There is a US-layout
  keycode/text table, and key repeat (500 ms, then every 33 ms) is generated in `SDL_PollEvent`. Mouse deltas
  are accumulated and clamped. The kernel task polls USB plug-and-play every 20 ms. Up to four keyboards (`ukbd<n>`)
  and four mice (`mouse<n>`) are used at once, because some keyboards present several keyboard interfaces, or a
  keyboard and a mouse. The log notes which keyboard interface the key reports come from. Circle's keyboard driver
  already sends SET_PROTOCOL (boot) and an LED SET_REPORT when it configures a keyboard.
- Kernel image: about 1.4 MB, under Circle's default 2 MB `KERNEL_MAX_SIZE`.
- Audio output (`circle/sdl_audio.cpp`, `circle/wm8731.cpp`):
  - `CWM8731` writes the codec registers over I2C 1 (GPIO 2/3): I2S master, 24-bit words, USB-mode rate
    (`SRATE` 0x01 = 48 kHz, 0x23 = 44.1 kHz, 0x1D = 96 kHz), DAC to the headphone and line outputs, powered up in the data
    sheet's order. If no codec answers, a "null" output pulls the samples from a 10 ms kernel timer and discards them,
    so playback and the visuals still work (QEMU, or no card fitted).
  - `CI2SOutput` subclasses Circle's `CI2SSoundBaseDevice` (slave, TX only), then rewrites the PCM `TXC_A`/`RXC_A`/`MODE_A`
    registers for the codec's frame length (the right channel position; see the hardware notes).
  - The DMA interrupt calls `GetChunk()`, which runs ft2's SDL callback right there, like SDL's audio thread, which pre-empts
    the GUI. A chunk is half of ft2's configured buffer size (512 → 256 frames = 5.3 ms at 48 kHz). Two chunks are queued,
    so output latency is one to two chunks. ft2's 16-bit or float output is converted to 24-bit.
  - `SDL_LockAudioDevice` only counts. A chunk that comes due while ft2 holds the lock is filled with silence and remembered.
    `SDL_UnlockAudioDevice` renders it, with interrupts disabled, if less than half a chunk has passed since then, which is
    normally the case: ft2 only locks for short moments. This avoids keeping interrupts disabled while ft2 holds the lock.
  - Audio input: the link runs TX+RX (`DeviceModeTXRX`). The RX DMA interrupt (`PutChunk`) converts the 24-bit
    samples to 16-bit and writes them into a ring buffer (2.7 s at 48 kHz). A Circle task passes them to ft2's capture
    callback every 2 ms. The callback must not run in an interrupt, because it grows the sample with `realloc()`.
    Input and output share the link. Opening the input at another rate than the output restarts the link at the
    input's rate (ft2 pauses playback while sampling), and closing it restores the output rate. The codec's input source
    and line gain come from `cmdline.txt` (`ft2input=line|mic|mic20`, `ft2linein=0..31`).
  - circle-stdlib is built with `SAVE_VFP_REGS_ON_IRQ` and `SAVE_VFP_REGS_ON_FIQ`, because the mixer uses floating point
    in the interrupt. (Circle's sysconfig.h also notes that GCC 12+ may use VFP registers in any interrupt handler. It
    turns these options on automatically only for Pi 2 and later.) The hardware build also uses `USE_USB_FIQ`, so USB keeps
    its timing while the mixer runs. `scripts/fetch-circle-stdlib.sh` sets these options and rebuilds the tree from
    scratch when they change.

- Heap: Circle's `malloc` is its bucket allocator. A block is rounded up to a bucket size, and a freed block larger
  than the largest bucket (512 KB by default) is never reused. Sampling grows the sample by `realloc` every few KB,
  so it ran out of memory after about 0.8 MB per channel. circle-stdlib is now built with
  `HEAP_BLOCK_BUCKET_SIZES` doubling up to 128 MB. `realloc` stays in place within a bucket, and large blocks are reused.
  The cost is up to 2x rounding on large blocks, and freed blocks are reused only for the same bucket.
  A real general-purpose allocator (e.g. TLSF) would be better if memory gets tight.
- MIDI input (`circle/rtmidi_circle.cpp`): the 9 RtMidi C API functions ft2 calls, on Circle's USB MIDI driver
  (`umidi<n>`). ft2 is built with `HAS_MIDI`, and `src/rtmidi/*.cpp` is not compiled. Ports are the USB MIDI devices
  present when ft2 scans (at start-up), named after the USB product string. Circle's packet handler (interrupt
  context) queues channel messages, and a task calls ft2's MIDI callback, which records notes and plays them.

## What would help (from the owner)

- Confirm the exact Audio Injector product and revision. Does it have a mic and/or line in? (Answered from the Linux driver:
  the codec is the clock master from a 12 MHz crystal.)
- A 3.3 V USB-TTL serial adapter on GPIO14/15. This is essential for logs and enables serial chainboot instead of swapping SD cards.
- The monitor/HDMI mode you will use. A powered USB hub + OTG adapter. Your keyboard layout. The MIDI controller model.
- Whether builds run in WSL2 (preferred) or native Windows MSYS2.
