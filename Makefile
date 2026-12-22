TARGET = encore_step3c
OBJS = \
	src/main.o \
	src/core/system.o \
	src/core/gfx.o \
	src/core/audio.o \
	src/game/party.o \
	src/game/save.o \
	src/ui/font.o \
	src/ui/dialogue.o \
	src/ui/menu.o \
	src/ui/menu_goods.o \
	src/ui/menu_equip.o \
	src/ui/menu_psi.o \
	src/ui/menu_opts.o \
	src/world/world_load.o \
	src/world/collision.o \
	src/world/camera.o \
	src/world/world_render.o \
	src/world/npc.o \
	src/player/player.o

INCDIR = src
CFLAGS = -O2 -G0 -Wall -Wextra
CXXFLAGS = $(CFLAGS) -fno-exceptions -fno-rtti
ASFLAGS = $(CFLAGS)

LIBDIR =
LDFLAGS =
LIBS = -lpspgu -lm -lpspmp3 -lpspaudiocodec -lpspaudio -lpsppower -lpsprtc

EXTRA_TARGETS = EBOOT.PBP
PSP_EBOOT_TITLE = MOTHER Encore PSP - Menu M2

PSPSDK = $(shell psp-config --pspsdk-path)
include $(PSPSDK)/lib/build.mak