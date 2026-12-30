# ft2-clone-pi-baremetal
This is an experimental, detached fork of the spectacular
[Fasttracker II clone](https://github.com/8bitbubsy/ft2-clone) for Windows/macOS/Linux
by Olav "8bitbubsy" Sørensen. It adds a build target for the bare-metal (no OS)
Raspberry Pi Zero with a WM8731 audio codec.

> **This is an unofficial port.** It is not affiliated with or endorsed by Olav Sørensen or Triton.
> Please report problems with it [here](https://github.com/caiannello/ft2-clone-pi-baremetal/issues), not to them.

[What is Fasttracker II? Read about it on Wikipedia.](https://en.wikipedia.org/wiki/FastTracker_2)

(Please see the [original project](https://github.com/8bitbubsy/ft2-clone) for official releases, screenshots, features, and instructions.)

## Why Detached Fork?

This port was written with heavy use of Anthropic's Claude, so it's kept separate from the original
project, in its own little corner.

It's working pretty well for me so far, though, and I thought others might want to run 
the best tracker ever created on a Pi Zero!

## Features (Thanks Triton and 8bitbubsy!)

  - XM and MOD playback
  - USB Keyboard, Mouse, MIDI Controller
  - Low-Latency live play via MIDI Controller and/or Keyboard
  - Sound sampling to make new instruments in the tracker
  - FAT32 SD card for firmware, song, and instrument transfer/storage

## Releases

An SD card image will be provided in the releases, together with the matching source code. The port has its
own version numbers: `pi-0.1` is based on ft2-clone 2.33. For Windows, macOS and Linux, please get the
official version from [16-bits.org](https://16-bits.org/ft2.php).

Note the target system is as follows:

  - Raspberry Pi Zero v1.2
  - Audio Injector Zero* (bidirectional sound card)

#### * Why that old sound card?

Had one laying around! I intend to add support for the newer sound card from the Pi Shop, the [Raspberry Pi Codec Zero](https://www.raspberrypi.com/products/codec-zero/), since it has guaranteed availability through 2028. I've ordered one to test with.

## Build Instructions for Bare Metal Pi

[Build Instructions are here.](https://github.com/caiannello/ft2-clone-pi-baremetal/tree/pi-zero-baremetal/pi-baremetal)

## Project Notes

### Porting Method

The original ft2-clone project relies on the SDL2 libraries and either a Windows or POSIX OS, but for this experiment, Claude has made us a shim to adapt all those OS and API calls to instead refer to the excellent [rsta/Circle](https://github.com/rsta2/circle) C++ bare metal programming environment for the Raspberry Pi.  

### Why Bare Metal? Latency.

Bare-metal was chosen to try to avoid the audio latency and stuttering experienced with non-realtime OS'es such as Linux or Windows, especially when running on an older, single-core CPU architectures. "Bare metal" means the whole CPU belongs to the Tracker, without spurious CPU-pegging background tasks, such as drive indexing, antivirus, software updates, Slack messages, etc., etc. 

I think we've been somewhat successful in this regard, since the latency when playing notes seems (to me) no worse than good old MSDOS days, even on a Pi Zero!

### CPU Usage On Pi Zero v1.2

Some of the Audio interpolation methods, such as Sinc-16, chew up a lot of CPU, and on a 28-channel song with Sinc-8, the o-scopes drop down into single-digit framerates, but the playback continues smoothly. Interpolation method can be changed in the config screen, and Quadratic, Linear, or None result in a smooth-as silk UI for me, for the same 28-channel XM module. (I haven't tried a 32-channel song yet.)

## Credits

  - **Fasttracker II**: Fredrik "Mr.H" Huss and Magnus "Vogue" Högdahl of Triton
  - **Fasttracker II clone**: Olav "8bitbubsy" Sørensen. In his words, big parts of the code (except the GUI)
    are directly ported from the original FT2 source code, with permission to use a BSD 3-Clause license.
  - **Graphics**: mostly by Magnus Högdahl ([details](src/gfxdata/bmp/LICENSE.txt))
  - **Circle**, the bare-metal environment: Rene Stange and contributors, used through Stephan Mühlstrasser's
    [circle-stdlib](https://github.com/smuehlst/circle-stdlib)
  - **Raspberry Pi port**: Craig Iannello, with Anthropic's Claude

## Licences

  - The Fasttracker II clone's code is [BSD 3-Clause](LICENSE), and so are [the port's own files](pi-baremetal/LICENSE).
  - Most of the graphics are [CC BY-NC-SA 4.0](src/gfxdata/bmp/LICENSE.txt), which does not allow commercial use.
  - The Pi build is linked with Circle and circle-stdlib, which are GPLv3. They are downloaded when you build, not
    included here.

GPLv3 and the NonCommercial graphics don't fit together cleanly in one binary. See
[THIRD_PARTY.md](pi-baremetal/THIRD_PARTY.md) before you redistribute the SD card image. The full list of
licences is in [LICENSES.txt](LICENSES.txt).
