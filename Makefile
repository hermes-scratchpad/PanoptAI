CC      = gcc
CFLAGS  = -O2 -Wall -Wextra -std=c11 -pthread $(shell pkg-config --cflags sdl2 SDL2_image)
LDFLAGS = $(shell pkg-config --libs sdl2 SDL2_image) -lm -pthread -ldl

TARGET  = game
SRCS    = main.c sdl_wrapper.c sdl_wrapper_sw.c headless.c game.c ui.c items.c mapgen.c maplayout.c
OBJS    = $(SRCS:.c=.o)

all: $(TARGET)

$(TARGET): $(OBJS)
	$(CC) -o $@ $^ $(LDFLAGS)

# Verifikations-Tools (brauchen kein SDL): tools/test_layouts, tools/render_map, tools/test_items
tools/test_layouts: tools/test_layouts.c maplayout.c maplayout.h
	$(CC) $(CFLAGS) -o $@ tools/test_layouts.c maplayout.c $(LDFLAGS)

tools/render_map: tools/render_map.c maplayout.c maplayout.h
	$(CC) $(CFLAGS) -o $@ tools/render_map.c maplayout.c $(LDFLAGS)

tools/test_items: tools/test_items.c items.c items.h
	$(CC) $(CFLAGS) -I. -o $@ tools/test_items.c items.c

tools: tools/test_layouts tools/render_map tools/test_items

%.o: %.c FORCE
	$(CC) $(CFLAGS) -c $< -o $@

clean:
	rm -f $(OBJS) $(TARGET) tools/test_layouts tools/render_map tools/test_items

.PHONY: all clean tools FORCE
