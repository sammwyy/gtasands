CC ?= cc
CXX ?= g++
WINCXX ?= clang++
ifeq ($(OS),Windows_NT)
WINCC ?= cc
else
WINCC ?= x86_64-w64-mingw32-gcc
endif
CFLAGS := -std=c11 -O2 -Wall -Wextra -Werror -I.
COMMON := engine/original_world.c platform/pc/world_view.c \
	tools/portable/gamefiles.c tools/portable/img.c tools/portable/ide.c \
	tools/portable/ipl.c tools/portable/worldplan.c tools/portable/dff_mesh.c \
	tools/portable/txd.c tools/portable/ifp.c
SHARED_CPP := src/game/pad.cpp src/game/pedmove_core.cpp src/game/anim.cpp \
	src/game/pedanim.cpp \
	src/game/animstore.cpp platform/pc/input_bridge.cpp \
	platform/pc/assets/anim_source.cpp platform/pc/mem/mem.cpp \
	platform/pc/platform/files.cpp platform/pc/platform/input.cpp \
	platform/pc/platform/clock.cpp \
	platform/pc/platform/log.cpp platform/pc/game_state_bridge.cpp \
	src/game/zones.cpp src/game/text/gxt.cpp
LINUX_CPP_OBJ := $(patsubst %.cpp,build/linux/%.o,$(SHARED_CPP))
WIN_CPP_OBJ := $(patsubst %.cpp,build/windows/%.o,$(SHARED_CPP))
HEADERS := engine/original_world.h engine/clock.h engine/input_bits.h \
	platform/pc/world_view.h platform/pc/input_bridge.h platform/pc/assets/anim_source.h \
	platform/pc/platform/files.h platform/pc/platform/input.h \
	platform/pc/game_state_bridge.h src/platform/files.h \
	src/platform/input.h src/platform/anim_source.h src/platform/frame_clock.h \
	src/platform/uptime.h src/platform/log.h src/game/anim.h \
	src/game/anim_clip.h src/game/animstore.h src/game/skeleton.h src/game/pedanim.h \
	src/game/pad.h src/game/pedmove_core.h src/game/zones.h \
	src/game/text/gxt.h src/mem/mem.h \
	src/game/pedmove_internal.h src/game/trig.h engine/types.h \
	platform/pc/backend/math.h platform/pc/backend/animation.h platform/pc/mem/budget.h \
	tools/portable/gamefiles.h tools/portable/img.h tools/portable/ide.h \
	tools/portable/ipl.h tools/portable/worldplan.h tools/portable/dff_mesh.h \
	tools/portable/txd.h tools/portable/ifp.h

.PHONY: linux windows
linux: build/linux/gtasa
windows: build/windows/gtasa.exe

build/linux/%.o: %.cpp $(HEADERS)
	@mkdir -p $(dir $@)
	$(CXX) -std=c++17 -O2 -Wall -Wextra -Werror -fno-rtti -fno-exceptions \
		-I. -Isrc -Iplatform/pc -MMD -MP -c $< -o $@

build/windows/%.o: %.cpp $(HEADERS)
	@mkdir -p $(dir $@)
	$(WINCXX) --target=x86_64-w64-mingw32 -std=c++17 -O2 -Wall -Wextra -Werror \
		-fno-rtti -fno-exceptions -I. -Isrc -Iplatform/pc -MMD -MP -c $< -o $@

build/linux/gtasa: $(COMMON) $(HEADERS) platform/pc/main_linux.c $(LINUX_CPP_OBJ)
	$(CC) $(CFLAGS) $(shell pkg-config --cflags sdl2 gl) \
		$(COMMON) platform/pc/main_linux.c $(LINUX_CPP_OBJ) -o $@ \
		$(shell pkg-config --libs sdl2 gl) -lm

build/windows/gtasa.exe: $(COMMON) $(HEADERS) platform/pc/main_windows.c $(WIN_CPP_OBJ)
	$(WINCC) $(CFLAGS) $(COMMON) platform/pc/main_windows.c \
		$(WIN_CPP_OBJ) \
		-o $@ -lopengl32 -lgdi32 -luser32 -lm

-include $(LINUX_CPP_OBJ:.o=.d) $(WIN_CPP_OBJ:.o=.d)
