# Licences in the Raspberry Pi build

The port's own files (this folder) are under the BSD 3-Clause license in [LICENSE](LICENSE). They were written
with heavy use of Anthropic's Claude. The rest of the Pi build comes from other people:

| Part | Author | Licence | Where |
|---|---|---|---|
| Fasttracker II clone | Olav Sørensen | BSD 3-Clause | [LICENSE](../LICENSE) |
| Graphics, except the MIDI logo and About logo | Magnus Högdahl | CC BY-NC-SA 4.0 | [LICENSE.txt](../src/gfxdata/bmp/LICENSE.txt) |
| miniflac | John Regan | 0BSD | `src/smploaders/miniflac.h` |
| minimp3 | lieff | CC0 1.0 | `src/smploaders/minimp3.h` |
| minivorbis | Xiph.org Foundation, Eduardo Bart | BSD 3-Clause style | end of `src/smploaders/minivorbis.h` |
| RtMidi (C API header only) | Gary P. Scavone | MIT style | [LICENSE.txt](../src/rtmidi/LICENSE.txt) |
| SDL2 (headers only) | Sam Lantinga | zlib | [LICENSE.txt](../vs2026_project/ft2-clone/sdl/LICENSE.txt) |
| [Circle](https://github.com/rsta2/circle) | Rene Stange and contributors | GPLv3 or later | downloaded |
| [circle-stdlib](https://github.com/smuehlst/circle-stdlib) | Stephan Mühlstrasser | GPLv3 | downloaded |
| EMMC driver (in Circle) | John Cronin, Rene Stange | MIT | downloaded |
| FatFs (in Circle) | ChaN | BSD style | downloaded |
| newlib, as [circle-newlib](https://github.com/smuehlst/circle-newlib) | Red Hat and others | several permissive licences | downloaded |
| libgcc, libstdc++ (Arm GNU toolchain) | Free Software Foundation | GPLv3 with the GCC Runtime Library Exception | downloaded |
| Raspberry Pi boot firmware | Broadcom, Raspberry Pi | binary only, for use with Raspberry Pi devices | downloaded |

`scripts/make-sdcard.sh` copies the licence texts to `LICENSES/` on the SD card. The exact versions are pinned in
`scripts/fetch-circle-stdlib.sh`, `scripts/setup-toolchain.sh` and `scripts/make-sdcard.sh`. Circle and
circle-stdlib are used without source changes, only with the build options in `fetch-circle-stdlib.sh`.

The boot firmware is a separate program that starts `kernel.img`. It is not linked with it.

## Known issue: GPLv3 and the NonCommercial graphics

`kernel.img` contains both Circle (GPLv3) and Magnus Högdahl's graphics (CC BY-NC-SA 4.0). GPLv3 lets everyone who
receives a program use it commercially, and the graphics licence does not. The two licences therefore conflict when
they are combined in one distributed binary, and no special permission has been given to resolve this.

The SD card image is offered in good faith, free of charge, for hobby use:

- Nothing here changes the licence of the graphics or of Circle. Please don't use the image commercially.
- If you redistribute the image, you need to judge this for yourself. Building it yourself from source avoids the question.
- If you hold rights in any of these parts and object, please
  [open an issue](https://github.com/caiannello/ft2-clone-pi-baremetal/issues) and the image will be taken down.
