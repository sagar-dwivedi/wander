RAYLIB := $(shell brew --prefix raylib)
CFLAGS := -std=c11 -Wall -Wextra -Wshadow -Wstrict-prototypes -g -I$(RAYLIB)/include
LDLIBS := -L$(RAYLIB)/lib -lraylib
SRC := $(wildcard src/*.c)
HDR := $(wildcard src/*.h)

.PHONY: all run debug test clean install sounds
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

TESTS := $(patsubst tests/%_test.c,%,$(wildcard tests/*_test.c))

.PHONY: $(TESTS:%=check-%)

# All at once, each printing when it is done. Carries on past a failure, then reports it.
test:
	@$(MAKE) --no-print-directory -k -j$(shell sysctl -n hw.ncpu) $(TESTS:%=check-%)

$(TESTS:%=check-%): check-%: build/%-test
	@./$< > $<.log 2>&1; result=$$?; cat $<.log; exit $$result

# Each test includes the .c files it checks
build/%-test: tests/%_test.c $(SRC) $(HDR) Makefile
	@mkdir -p build
	$(CC) $(CFLAGS) -O1 -fsanitize=address,undefined $< -o $@ $(LDLIBS)

# The app has raylib built in, so upgrading or removing Homebrew's copy won't break it
APP := $(HOME)/Applications/Wander.app
FRAMEWORKS := -framework Cocoa -framework IOKit -framework CoreVideo -framework QuartzCore -framework OpenGL

install: $(SRC) $(HDR) Info.plist assets/Wander.icns Makefile
	@mkdir -p build $(APP)/Contents/MacOS $(APP)/Contents/Resources
	$(CC) $(filter-out -g,$(CFLAGS)) -O2 -DNDEBUG $(SRC) -o build/wander-app $(RAYLIB)/lib/libraylib.a $(FRAMEWORKS)
	strip build/wander-app
	install -m 644 Info.plist $(APP)/Contents/Info.plist
	install -m 755 build/wander-app $(APP)/Contents/MacOS/wander
	install -m 644 assets/Wander.icns $(APP)/Contents/Resources/Wander.icns
	codesign --force --sign - $(APP)
	touch $(APP) # so Finder notices a changed icon

# Writes each sound in turn to build/sounds.wav, to listen to without playing
sounds: build/sound-demo
	./build/sound-demo

build/sound-demo: tools/sound_demo.c $(SRC) $(HDR) Makefile
	@mkdir -p build
	$(CC) $(CFLAGS) -O2 $< -o $@ $(LDLIBS)

clean:
	rm -rf build
