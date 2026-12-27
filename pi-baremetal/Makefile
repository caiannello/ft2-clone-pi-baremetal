#
# Bare-metal Raspberry Pi Zero / Pi 1 build of ft2-clone, using Circle through circle-stdlib.
#
# usage:
#	make CIRCLE_STDLIB=<circle-stdlib dir> [BUILD=<output dir>]
#
# CIRCLE_STDLIB is a circle-stdlib tree built by scripts/fetch-circle-stdlib.sh: configure it
# with --qemu for a build that runs in QEMU (-M raspi0), without it for real hardware.
# The kernel image is written to $(BUILD)/kernel.img.
#
# ft2-clone's own sources (../src) are compiled as they are, against the SDL2 headers that ship
# with the Visual Studio project; circle/sdl_circle.cpp implements the SDL functions they use.
#

CIRCLE_STDLIB ?= $(HOME)/pi/circle-stdlib
BUILD ?= build

include $(CIRCLE_STDLIB)/Config.mk

FT2SRC      := ../src
SDL_INCLUDE := ../vs2026_project/ft2-clone/sdl/include
FT2_DIRS    := $(FT2SRC) $(FT2SRC)/gfxdata $(FT2SRC)/mixer $(FT2SRC)/scopes \
	       $(FT2SRC)/modloaders $(FT2SRC)/smploaders

FT2_SRCS    := $(foreach d,$(FT2_DIRS),$(wildcard $(d)/*.c))
PORT_SRCS   := $(wildcard circle/*.cpp)
COMPAT_SRCS := $(wildcard compat/*.c)

OBJS := $(addprefix $(BUILD)/,$(notdir $(PORT_SRCS:.cpp=.o) $(COMPAT_SRCS:.c=.o) $(FT2_SRCS:.c=.o)))

vpath %.c   $(FT2_DIRS) compat
vpath %.cpp circle

# settings for Circle's Rules.mk (must be set before including it)
TARGET      := $(BUILD)/kernel
CHECK_DEPS  := 0
C_STANDARD  := -std=gnu11
GC_SECTIONS := 1
EXTRACLEAN  := -r $(BUILD)

include $(CIRCLEHOME)/Rules.mk

INCLUDE := -I compat $(CIRCLE_STDLIB_INCLUDES) $(INCLUDE) -I $(SDL_INCLUDE)
LIBS    := $(CIRCLEHOME)/lib/sound/libsound.a $(CIRCLE_STDLIB_LIBS)

# the same optimization as ft2-clone's CMake build
FT2_CFLAGS := -O3 -ffast-math -include compat/sdl_circle_config.h

# In newlib for arm-none-eabi, int32_t is "long", not "int". ft2-clone passes int32_t* where SDL
# wants int* (and similar); both are 32 bits on this ABI, so this is harmless.
FT2_CFLAGS += -Wno-incompatible-pointer-types

# MIDI input: ft2's RtMidi C API calls are implemented by circle/rtmidi_circle.cpp
# (src/rtmidi/*.cpp is not compiled)
FT2_CFLAGS += -DHAS_MIDI

# ft2-clone's main() is started from a Circle task (circle/kernel.cpp)
$(BUILD)/ft2_main.o: FT2_CFLAGS += -Dmain=ft2_main

$(BUILD)/%.o: %.c | $(BUILD)
	@echo "  CC    $<"
	@$(CC) $(CFLAGS) $(C_STANDARD) $(FT2_CFLAGS) -MMD -MP -c -o $@ $<

$(BUILD)/%.o: %.cpp | $(BUILD)
	@echo "  CPP   $<"
	@$(CPP) $(CPPFLAGS) -MMD -MP -c -o $@ $<

$(BUILD):
	@mkdir -p $@

-include $(OBJS:.o=.d)
