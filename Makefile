# Makefile for the SSL-FFPlayer Project

# Compiler and flags
CC = gcc
#CFLAGS = -Wall -g -DDEMO_DTLS_PREFIXED_LENGTH `pkg-config --cflags libavformat libavcodec libswscale libavutil sdl2`
CFLAGS = -Wall -g `pkg-config --cflags libavformat libavcodec libswscale libavutil sdl2`

LDFLAGS = `pkg-config --libs libavformat libavcodec libswscale libavutil libswresample sdl2` -lssl -lcrypto -lm

# Executable name
TARGET = ssl_ffplayer

# Source files
SRCS = main.c net.c player.c utility.c AV_queue.c media_thread.c

# Object files
OBJS = $(SRCS:.c=.o)

# Default target
all: $(TARGET)

# Linking the final executable
$(TARGET): $(OBJS)
	$(CC) $(OBJS) -o $(TARGET) $(LDFLAGS)

# Compiling source files to object files
%.o: %.c
	$(CC) $(CFLAGS) -c $< -o $@

# Clean up build files
clean:
	rm -f $(OBJS) $(TARGET)

.PHONY: all clean