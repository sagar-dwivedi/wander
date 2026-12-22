RAYLIB := $(shell brew --prefix raylib)
CFLAGS := -std=c11 -Wall -Wextra -Wshadow -Wstrict-prototypes -g -I$(RAYLIB)/include
LDLIBS := -L$(RAYLIB)/lib -lraylib
SRC := $(wildcard src/*.c)
HDR := $(wildcard src/*.h)

.PHONY: all run debug test clean
all: build/wander
debug: build/wander-debug

run: build/wander
	./build/wander

build/wander: $(SRC) $(HDR) Makefile
	@mkdir -p build
	$(CC) $(CFLAGS) -O2 $(SRC) -o $@ $(LDLIBS)

# Lightly optimised so land loads quickly, and catches memory bugs with a clear report
build/wander-debug: $(SRC) $(HDR) Makefile
	@mkdir -p build
	$(CC) $(CFLAGS) -O1 -fsanitize=address,undefined $(SRC) -o $@ $(LDLIBS)

test: build/terrain-test
	./build/terrain-test

build/terrain-test: tests/terrain_test.c src/terrain.c $(HDR) Makefile
	@mkdir -p build
	$(CC) $(CFLAGS) -O1 -fsanitize=address,undefined tests/terrain_test.c -o $@ $(LDLIBS)

clean:
	rm -rf build
