CC       ?= cc
CPPFLAGS += -D_POSIX_C_SOURCE=200809L
CFLAGS   ?= -O2 -std=c11 -Wall -Wextra -pedantic
LDLIBS   += -lm
PREFIX   ?= /usr/local

SRC := $(wildcard src/*.c)
OBJ := $(SRC:src/%.c=build/%.o)

all: loom

loom: $(OBJ)
	$(CC) $(LDFLAGS) -o $@ $(OBJ) $(LDLIBS)

build/%.o: src/%.c src/loom.h src/gfx.h
	@mkdir -p build
	$(CC) $(CPPFLAGS) $(CFLAGS) -c -o $@ $<

test: loom
	sh tests/run.sh ./loom
	LOOM_GC_STRESS=1 sh tests/run.sh ./loom

install: loom
	install -d $(DESTDIR)$(PREFIX)/bin
	install -m 755 loom $(DESTDIR)$(PREFIX)/bin/loom

clean:
	rm -rf build loom

.PHONY: all test install clean
