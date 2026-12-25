RAYLIB := $(shell brew --prefix raylib)
ifneq ($(MAKECMDGOALS),clean)
$(if $(wildcard $(RAYLIB)/include/raylib.h),,$(error raylib is missing. Install it with: brew install raylib))
endif

CFLAGS := -std=c11 -Wall -Wextra -Wshadow -Wstrict-prototypes -I$(RAYLIB)/include
CHECKED := -g -O1 -fsanitize=address,undefined # lightly optimised, and catches memory bugs with a clear report
LDLIBS := -L$(RAYLIB)/lib -lraylib
SRC := $(wildcard src/*.c)
TESTS := $(patsubst tests/%_test.c,%,$(wildcard tests/*_test.c))

# Use every core, except that "make clean all" must finish cleaning first
ifeq ($(filter clean,$(MAKECMDGOALS)),)
MAKEFLAGS += -j$(shell sysctl -n hw.ncpu)
endif

.DEFAULT_GOAL := all
.DELETE_ON_ERROR:
.PHONY: all run debug test $(TESTS:%=check-%) install sounds profile profile-keep clean help

all: build/wander ## build the game (the default)

run: build/wander ## build and play, writing down what happens in build/play; R in the game saves pictures there
	./build/wander build/play

debug: build/wander-debug ## build a slower game that reports memory bugs

# All at once, each printing when it is done. Carries on past a failure, then reports it.
ifneq ($(filter test,$(MAKECMDGOALS)),)
MAKEFLAGS += -k
endif
test: $(TESTS:%=check-%) ## run every test; make check-deer runs only one
	@echo "all $(words $(TESTS)) tests passed"

$(TESTS:%=check-%): check-%: build/%-test
	@./$< > $<.log 2>&1; result=$$?; cat $<.log; exit $$result

# --- Building ---------------------------------------------------------------

# The compiler notes which files each result was made from, in a .d file beside it,
# so a change rebuilds only what it affects
NOTE = -MMD -MP -MT $@ -MF $@.d
-include $(wildcard build/*.d build/*/*.d)

build/wander: $(SRC:src/%.c=build/release/%.o)
	$(CC) $^ -o $@ $(LDLIBS)

build/wander-debug: $(SRC:src/%.c=build/debug/%.o)
	$(CC) $(CHECKED) $^ -o $@ $(LDLIBS)

build/release/%.o: src/%.c Makefile
	@mkdir -p $(@D)
	$(CC) $(CFLAGS) -g -O2 $(NOTE) -c $< -o $@

build/debug/%.o: src/%.c Makefile
	@mkdir -p $(@D)
	$(CC) $(CFLAGS) $(CHECKED) $(NOTE) -c $< -o $@

build/app/%.o: src/%.c Makefile
	@mkdir -p $(@D)
	$(CC) $(CFLAGS) -O2 -DNDEBUG $(NOTE) -c $< -o $@

# Each test includes the .c files it checks
build/%-test: tests/%_test.c Makefile
	@mkdir -p $(@D)
	$(CC) $(CFLAGS) $(CHECKED) $(NOTE) $< -o $@ $(LDLIBS)

build/%: tools/%.c Makefile
	@mkdir -p $(@D)
	$(CC) $(CFLAGS) -O2 $(NOTE) $< -o $@ $(LDLIBS)

# --- The app ----------------------------------------------------------------

APP := $(HOME)/Applications/Wander.app
FRAMEWORKS := -framework Cocoa -framework IOKit -framework CoreVideo -framework QuartzCore -framework OpenGL

# Has raylib built in, so upgrading or removing Homebrew's copy won't break it
build/wander-app: $(SRC:src/%.c=build/app/%.o)
	$(CC) $^ -o $@ $(RAYLIB)/lib/libraylib.a $(FRAMEWORKS)
	strip $@

install: build/wander-app ## put Wander.app in your Applications folder
	mkdir -p "$(APP)/Contents/MacOS" "$(APP)/Contents/Resources"
	install -m 644 Info.plist "$(APP)/Contents/Info.plist"
	install -m 755 build/wander-app "$(APP)/Contents/MacOS/wander"
	install -m 644 assets/Wander.icns "$(APP)/Contents/Resources/Wander.icns"
	codesign --force --sign - "$(APP)"
	touch "$(APP)" # so Finder notices a changed icon

# --- Other ------------------------------------------------------------------

sounds: build/sound_demo ## write each sound in turn to build/sounds.wav, to listen to without playing
	./build/sound_demo

profile: build/profile ## measure where frame time goes, and what changed since the last profile-keep
	./build/profile

profile-keep: build/profile ## measure, and save the result for "make profile" to compare with
	./build/profile keep

clean: ## delete everything built
	rm -rf build

help: ## show this list
	@sed -nE 's/^([a-z-]+):.*## (.*)/make \1	\2/p' Makefile | expand -t 16
