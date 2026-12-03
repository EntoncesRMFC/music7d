# Magic Lantern lua_fix API 7 headers are vendored for reproducible builds.
ML ?= vendor/magic-lantern
CROSS_COMPILE ?= arm-none-eabi-
CC = $(CROSS_COMPILE)gcc
LD = $(CROSS_COMPILE)ld
STRIP = $(CROSS_COMPILE)strip

CPPFLAGS += -DMODULE -DMODULE_NAME=music7d -DCONFIG_MAGICLANTERN -D__ARM__
CPPFLAGS += -DFPM_ARM -DNDEBUG -I. -I$(ML)/platform/all -I$(ML)/src
CFLAGS += -std=gnu99 -O2 -march=armv5te -marm -msoft-float -ffreestanding
CFLAGS += -fno-builtin -fno-common -fno-strict-aliasing -ffunction-sections -fdata-sections
CFLAGS += -Wall -Wextra -Wno-unused-parameter -Wno-unused-function -MMD -MP

MAD_NAMES = bit fixed frame huffman layer12 layer3 stream synth timer
MAD_OBJS = $(addprefix build/mad_,$(addsuffix .o,$(MAD_NAMES)))
OBJECTS = build/music7d.o build/now_playing.o build/decoder.o $(MAD_OBJS)
ENTRY_POINTS = -u __module_info_music7d -u __module_strings_music7d -u __module_cbr_music7d
ENTRY_POINTS += -u __module_config_music7d -u __module_prophandlers_music7d

.DELETE_ON_ERROR:
.PHONY: all
all: build/music7d.mo

build:
	mkdir -p $@

build/%.o: %.c | build
	$(CC) $(CPPFLAGS) $(CFLAGS) -c $< -o $@

build/mad_%.o: libmad/%.c memory.h | build
	$(CC) $(CPPFLAGS) $(CFLAGS) -DMUSIC_CAMERA -include memory.h -c $< -o $@

build/music7d.mo: $(OBJECTS)
	$(LD) -r --gc-sections $(ENTRY_POINTS) -o $@ $^
	$(STRIP) --strip-unneeded --discard-locals $@

-include $(OBJECTS:.o=.d)
