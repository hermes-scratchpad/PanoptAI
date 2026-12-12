CC      = gcc
CFLAGS  = -O2 -Wall -Wextra -std=c11 -pthread $(shell pkg-config --cflags sdl2 SDL2_image)
LDFLAGS = $(shell pkg-config --libs sdl2 SDL2_image) -lm -pthread -ldl

TARGET  = game
SRCS    = main.c sdl_wrapper.c sdl_wrapper_sw.c headless.c game.c mapgen.c maplayout.c
OBJS    = $(SRCS:.c=.o)

all: $(TARGET)

$(TARGET): $(OBJS)
	$(CC) -o $@ $^ $(LDFLAGS)

# Verifikations-Tools (brauchen kein SDL): tools/test_layouts, tools/render_map
tools/test_layouts: tools/test_layouts.c maplayout.c maplayout.h
	$(CC) $(CFLAGS) -o $@ tools/test_layouts.c maplayout.c $(LDFLAGS)

tools/render_map: tools/render_map.c maplayout.c maplayout.h
	$(CC) $(CFLAGS) -o $@ tools/render_map.c maplayout.c $(LDFLAGS)

tools: tools/test_layouts tools/render_map

%.o: %.c FORCE
	$(CC) $(CFLAGS) -c $< -o $@

clean:
	rm -f $(OBJS) $(TARGET) tools/test_layouts tools/render_map

.PHONY: all clean tools FORCE
