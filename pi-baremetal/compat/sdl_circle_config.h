// Force-included before every source file of the Circle build (see Makefile).
//
// SDL2 falls back to SDL_config_minimal.h on an unknown platform such as Circle, which
// declares no C library. ft2-clone relies on <SDL2/SDL.h> pulling in the usual libc headers,
// as it does with the SDL_config.h of a desktop SDL2 build, so declare them here.
#ifndef FT2_SDL_CIRCLE_CONFIG_H
#define FT2_SDL_CIRCLE_CONFIG_H

// Identifies this unofficial port in ft2's About screen and FAQ (src/ft2_about.c, src/ft2_help.c).
// The port has its own version number; ft2-clone's version is PROG_VER_STR in src/ft2_header.h.
#define FT2_PI_VERSION "pi-0.1"
#define FT2_PI_ISSUES "github.com/caiannello/ft2-clone-pi-baremetal/issues"

#define HAVE_LIBC	1
#define HAVE_SYS_TYPES_H 1
#define HAVE_STDIO_H	1
#define STDC_HEADERS	1
#define HAVE_STDLIB_H	1
#define HAVE_STDDEF_H	1
#define HAVE_STDARG_H	1
#define HAVE_STRING_H	1
#define HAVE_STRINGS_H	1
#define HAVE_INTTYPES_H	1
#define HAVE_STDINT_H	1
#define HAVE_CTYPE_H	1
#define HAVE_MATH_H	1
#define HAVE_FLOAT_H	1
#define HAVE_LIMITS_H	1

// arm-none-eabi GCC uses variable-size ("short") enums, like Circle and newlib, while SDL2
// asserts sizeof(enum) == sizeof(int). That assertion protects binary compatibility with a
// prebuilt SDL library; here the "SDL library" (circle/sdl_circle.cpp) is compiled with the same
// settings as ft2-clone, so it does not apply. SDL_COMPILE_TIME_ASSERT is only used for such
// ABI checks in the SDL2 headers, so make it a no-op.
#define SDL_COMPILE_TIME_ASSERT(name, x)

#endif
