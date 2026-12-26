TARGET = silent_reflections
OBJS = main.o
CFLAGS = -O2 -G0 -Wall
BUILD_PRX = 1
EXTRA_TARGETS = EBOOT.PBP
PSP_EBOOT_TITLE = Silent Reflections Portable
LIBS = -lpspgum -lpspgu -lpspaudiolib -lpspaudio -lm
PSPSDK = $(shell psp-config --pspsdk-path)
include $(PSPSDK)/lib/build.mak
