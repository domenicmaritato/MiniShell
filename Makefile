CC ?= cc
CPPFLAGS += -D_POSIX_C_SOURCE=200809L
CFLAGS ?= -std=c11 -Wall -Wextra -Wpedantic -O2
SOURCES = src/main.c src/parser.c src/executor.c
OBJECTS = $(SOURCES:.c=.o)
TARGET = minishell

.PHONY: all clean test

all: $(TARGET)

$(TARGET): $(OBJECTS)
	$(CC) $(CFLAGS) $(LDFLAGS) -o $@ $(OBJECTS) $(LDLIBS)

src/%.o: src/%.c src/shell.h
	$(CC) $(CPPFLAGS) $(CFLAGS) -c $< -o $@

test: $(TARGET)
	python3 tests/test_shell.py

clean:
	rm -f $(TARGET) $(OBJECTS)
