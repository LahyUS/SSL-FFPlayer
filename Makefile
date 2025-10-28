# Makefile for the SSL-FFPlayer Project

# Compiler and flags
CC = gcc
CFLAGS = -Wall -g `pkg-config --cflags libavformat libavcodec libswscale libavutil sdl2`
LDFLAGS = `pkg-config --libs libavformat libavcodec libswscale libavutil libswresample sdl2` -lssl -lcrypto -lm

# --- MODIFICATION START ---

# Define the build directory
BUILD_DIR = build

# Executable name
TARGET = ssl_ffplayer

# Source files (no change needed here)
SRCS = main.c net.c player.c utility.c AV_queue.c media_thread.c

# Prepend the build directory to object file paths
OBJS = $(addprefix $(BUILD_DIR)/, $(SRCS:.c=.o))

# Define the full path for the final target executable
TARGET_PATH = $(BUILD_DIR)/$(TARGET)

# Default target now points to the executable inside the build directory
all: $(TARGET_PATH)

# Linking the final executable inside the build directory
$(TARGET_PATH): $(OBJS)
	$(CC) $(OBJS) -o $@ $(LDFLAGS)

# Compiling source files to object files inside the build directory
# This rule takes any .c file and creates its .o file in the BUILD_DIR
$(BUILD_DIR)/%.o: %.c
	$(CC) $(CFLAGS) -c $< -o $@

# Create the build directory if it doesn't exist.
# This is an order-only prerequisite for the object files.
$(OBJS): | $(BUILD_DIR)
$(BUILD_DIR):
	mkdir -p $(BUILD_DIR)

# Clean up by removing the entire build directory
clean:
	rm -rf $(BUILD_DIR)

# --- MODIFICATION END ---

.PHONY: all clean