# Rookery - Modern Game Studio
# Build natively on the Raspberry Pi 5:  make        (or: make run / make shot)
# Needs: libgbm-dev libegl-dev libgles-dev libdrm-dev
# Post/HUD/lighting shaders shared with Understorey are vendored in games/rookery/shaders.
CC      ?= gcc
ARCH    := $(shell uname -m)
ifeq ($(ARCH),aarch64)
  CPUFLAGS := -mcpu=cortex-a76
else
  CPUFLAGS := -march=native
endif
CFLAGS  ?= -O2 -pipe $(CPUFLAGS) -ffast-math -std=c11 -D_GNU_SOURCE -Wall -Wextra -Wno-unused-parameter
LDLIBS  := -lm

all: bin/rookery

# World and game logic come from games/rookery-sw (the software original); its
# rasteriser is linked away. The GPU game is what bin/rookery and play.sh launch.
GLLIBS   := -lEGL -lGLESv2 -lgbm -ldrm
GLCFLAGS := $(subst -O2,-Os,$(CFLAGS)) -fno-asynchronous-unwind-tables -fno-unwind-tables -fno-stack-protector -I/usr/include/libdrm -ffunction-sections -fdata-sections -Wno-unused-function -Wno-unused-variable -Wno-unused-but-set-variable
GLENGINE := engine/gl.c engine/input.c engine/noise.c engine/loop.c engine/display.c engine/raster.c
GLEOBJ   := $(GLENGINE:%.c=obj-gl/%.o)
RGLSHADERS := $(sort $(wildcard games/rookery/shaders/*))

obj-gl/engine/%.o: engine/%.c engine/*.h
	@mkdir -p $(dir $@)
	$(CC) $(GLCFLAGS) -Iengine -c $< -o $@

obj-gl/rookery/shaders.h: $(RGLSHADERS)
	@mkdir -p $(dir $@)
	@for f in $(RGLSHADERS); do n=$$(basename $$f | tr '.-' '__'); echo "static const char S_$$n[] ="; \
	  sed -e 's,/\*.*\*/,,g' -e 's/^[ \t]*//' -e 's/[ \t]*$$//' -e '/^$$/d' \
	      -e 's# *\([]+=*/<>,;:?(){}\&|![-]\) *#\1#g' -e 's/"/\\"/g' -e 's/^/"/' -e 's/$$/\\n"/' $$f; echo ";"; done > $@

# Procedural sound is compiled in (engine/audio.c, games/rookery/sound.c).
# libpulse-simple / ALSA are dlopen()ed at run time; no extra build deps.
obj-gl/games/rookery/rookery.o: games/rookery/rookery.c games/rookery/sound.c games/rookery-sw/rookery.c obj-gl/rookery/shaders.h engine/*.h
	@mkdir -p $(dir $@)
	$(CC) $(GLCFLAGS) -DROOKERY_SOUND -Iengine -Iobj-gl/rookery -c $< -o $@

bin/rookery: obj-gl/games/rookery/rookery.o obj-gl/engine/audio.o $(GLEOBJ)
	@mkdir -p bin
	$(CC) $(GLCFLAGS) -Wl,--gc-sections -Wl,-z,max-page-size=16384 -Wl,-z,norelro -Wl,-z,common-page-size=64 -Wl,--hash-style=gnu -Wl,--build-id=none -o $@ $^ $(LDLIBS) $(GLLIBS) -lpthread
	strip $@

.SECONDARY:

run: all
	tools/play.sh rookery

shot: all
	bin/rookery --headless --seconds 3 --shot shots/rookery.ppm --shot-frame 150

size: all
	@ls -l bin/ && du -ch engine games | tail -1

clean:
	rm -rf obj obj-gl bin

.PHONY: all run shot size clean
