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
