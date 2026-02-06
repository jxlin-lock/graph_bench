# Makefile for cooperative_graph_bfs

# Compiler: Use gcc
CC = gcc

# Target executable name
TARGET = graph

# Source file
SRC = $(TARGET).c

# Compiler flags:
# -g:         Include debug symbols
# -Wall:      Enable all standard warnings
# -Wextra:    Enable extra (non-standard) warnings
# -O2:        Optimization level 2
# -pthread:   Enable thread support (sets correct defines and links libpthread)
CFLAGS = -g -Wall -Wextra -O2 -pthread

# Default target: build the executable
.PHONY: all
all: $(TARGET)

# Rule to build the target
$(TARGET): $(SRC)
	$(CC) $(CFLAGS) -o $(TARGET) $(SRC)

# Clean target: remove the compiled executable
.PHONY: clean
clean:
	rm -f $(TARGET)
