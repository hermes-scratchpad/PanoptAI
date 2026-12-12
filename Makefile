CC      = gcc
CFLAGS  = -O2 -Wall -Wextra -std=c11 -pthread $(shell pkg-config --cflags sdl2 SDL2_image)
LDFLAGS = $(shell pkg-config --libs sdl2 SDL2_image) -lm -pthread -ldl

TARGET  = game
SRCS    = main.c sdl_wrapper.c sdl_wrapper_sw.c headless.c game.c mapgen.c maplayout.c
OBJS    = $(SRCS:.c=.o)

all: $(TARGET)

$(TARGET): $(OBJS)
	$(CC) -o $@ $^ $(LDFLAGS)

%.o: %.c FORCE
	$(CC) $(CFLAGS) -c $< -o $@

clean:
	rm -f $(OBJS) $(TARGET)

.PHONY: all clean FORCE
