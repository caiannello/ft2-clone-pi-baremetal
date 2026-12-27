# ft2-clone-pi-baremetal
This is an experimental, detached fork of 8bitbusby and Triton Productions' spectacular 
[Fasttracker II clone](https://github.com/8bitbubsy/ft2-clone)
for Windows/macOS/Linux, which adds an additional build target for bare-metal (No OS) 
Raspberry Pi Zero with an WM8731 audio CODEC.

[What is Fasttracker II? Read about it on Wikipedia.](https://en.wikipedia.org/wiki/FastTracker_2)

(Please see the [original project](https://github.com/8bitbubsy/ft2-clone) for official releases, screenshots, features, and instructions.)

## Why Detached Fork?

This experiment was made using Anthropic Claude, which clashes with the sensibilities of the
original hand-crafted project, and so will be kept here in it's own little corner. 

It's working pretty well for me so far, though, and I thought others might want to run 
the best tracker ever created on a Pi Zero!

## Features (Thanks Triton and 8bitbusby!)

  - XM and MOD playback
  - USB Keyboard, Mouse, MIDI Controller
  - Low-Latency live play via MIDI Controller and/or Keyboard
  - Sound sampling to make new instruments in the tracker
  - FAT32 SD card for firmware, song, and instrument transfer/storage

## Releases

An SD card image will be provided in the releases. Note the target system is as follows:

  - Raspberry Pi Zero v1.2
  - Audio Injector Zero (bidirectional sound card)

I intend to add support for the newer sound card from the Pi Shop, since it has guaranteed availability through 2028.

## Build Instructions

[Build Instructions are here.](https://github.com/caiannello/ft2-clone-pi-baremetal/tree/pi-zero-baremetal/pi-baremetal)

## Project Notes

### Porting Method

The original ft2-clone project relies on the SDL2 libraries and either a Windows or POSIX OS, but for this experiment, Claude has made us a shim to adapt all those OS and API calls to instead refer to the excellent [rsta/Circle](https://github.com/rsta2/circle) C++ bare metal programming environment for the Raspberry Pi.  

### Why Bare Metal? Latency.

Bare-metal was chosen to try to avoid the audio latency imposed on music software when running on an older architectures on top of a non-realtime OS' such as Linux or Windows. 

I think we've been somewhat successful in this regard, since the latency when playing notes seems (to me) no worse than good old MSDOS days, even on a Pi Zero!

### CPU Usage On Pi Zero v1.2

Some of the Audio interpolation methods, such as Sinc-16, chew up a lot of CPU, and on a 24-channel song with Sinc-8, the o-scopes drop down into single-digit framerates, but the playback continues smoothly. Interpolation method can be changed in the config screen, and Linear or None result in a smooth-as silk UI for me, for the same 24-channel XM modules. (I haven't tried a 32-channel song yet.)

