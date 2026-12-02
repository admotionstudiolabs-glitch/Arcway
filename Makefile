CXX ?= c++
CC ?= cc
PYTHON ?= python3
FONT_DIR ?= /usr/share/fonts/truetype/dejavu
CXXFLAGS ?= -O2 -g
CFLAGS ?= -O2 -g
SDL_CFLAGS := $(shell pkg-config --cflags sdl2)
SDL_LIBS := $(shell pkg-config --libs sdl2)
HOST_OS := $(shell uname -s)
ifeq ($(HOST_OS),Darwin)
POINTER_LIBS := -framework ApplicationServices
else ifeq ($(HOST_OS),Linux)
POINTER_CFLAGS := $(shell pkg-config --cflags x11 xtst)
POINTER_LIBS := $(shell pkg-config --libs x11 xtst)
endif

.PHONY: all assets test clean mac-preview
all: build/arcway build/arcway-browser assets

assets: build/assets/.ready

build/arcway: src/main.cpp src/launcher.cpp src/launcher.hpp src/controller_pointer.hpp src/desktop_pointer.cpp src/desktop_pointer.hpp src/desktop_input.h
	mkdir -p build
	$(CXX) $(CXXFLAGS) -std=c++17 -Wall -Wextra -Wpedantic $(SDL_CFLAGS) $(POINTER_CFLAGS) src/main.cpp src/launcher.cpp src/desktop_pointer.cpp -o $@ $(SDL_LIBS) $(POINTER_LIBS)

ifeq ($(HOST_OS),Darwin)
build/arcway-browser: src/browser/mac.m src/browser/common.h src/browser/controller.c src/browser/controller.h src/desktop_input.h
	mkdir -p build
	$(CC) $(CFLAGS) -Wall -Wextra -Wpedantic -fobjc-arc $(SDL_CFLAGS) src/browser/mac.m src/browser/controller.c -o $@ -framework Cocoa -framework WebKit $(SDL_LIBS)
else
build/arcway-browser: src/browser/linux.c src/browser/common.h src/browser/controller.c src/browser/controller.h src/desktop_input.h
	mkdir -p build
	pkg-config --exists webkit2gtk-4.1
	$(CC) $(CFLAGS) -std=c11 -Wall -Wextra -Wpedantic $$(pkg-config --cflags webkit2gtk-4.1 x11) $(SDL_CFLAGS) src/browser/linux.c src/browser/controller.c -o $@ $$(pkg-config --libs webkit2gtk-4.1 x11) $(SDL_LIBS)
endif

mac-preview: all
	./scripts/package-mac-preview.sh

build/assets/.ready: scripts/make-font.py $(wildcard assets/*.bmp)
	mkdir -p build/assets
	$(PYTHON) scripts/make-font.py build/assets --fonts "$(FONT_DIR)"
	cp assets/*.bmp build/assets/
	touch $@

build/browser-controller-test: tests/browser-controller.c src/browser/controller.c src/browser/controller.h src/desktop_input.h
	mkdir -p build
	$(CC) $(CFLAGS) -std=c11 -Wall -Wextra -Wpedantic $(SDL_CFLAGS) tests/browser-controller.c src/browser/controller.c -o $@ $(SDL_LIBS)

test: all build/browser-controller-test
	SDL_VIDEODRIVER=dummy ./build/browser-controller-test
	SDL_VIDEODRIVER=dummy ARCWAY_ASSETS=build/assets ./build/arcway --self-test

clean:
	rm -rf build
