VERSION := $(shell cat VERSION)
PKGS := wayland-client cairo pangocairo fontconfig xkbcommon libsystemd glib-2.0
CFLAGS ?= -O2 -g
override CFLAGS += -std=gnu11 -Wall -Wextra -Wno-missing-field-initializers -DVERSION='"$(VERSION)"' -Ibuild $(shell pkg-config --cflags $(PKGS))
LDLIBS := $(shell pkg-config --libs $(PKGS)) -lm -pthread
PROTO := wlr-layer-shell-unstable-v1 fractional-scale-v1 viewporter xdg-shell input-method-unstable-v1 \
	xdg-output-unstable-v1 cursor-shape-v1 tablet-unstable-v2 pointer-warp-v1 xdg-decoration-unstable-v1
HDR := $(PROTO:%=build/%.h)
OBJ := build/main.o build/deck.o build/pad.o build/typer.o build/accents.o $(PROTO:%=build/%.o)

build/thumbdeck: $(OBJ)
	$(CC) $(LDFLAGS) -o $@ $^ $(LDLIBS)
build/%.h: proto/%.xml | build
	wayland-scanner client-header $< $@
build/%.c: proto/%.xml | build
	wayland-scanner private-code $< $@
build/%.o: build/%.c
	$(CC) $(CFLAGS) -c -o $@ $<
build/main.o: src/window.c src/editor.c src/themes.h
build/%.o: src/%.c src/deck.h src/pad.h src/typer.h src/accents.h VERSION $(HDR)
	$(CC) $(CFLAGS) -c -o $@ $<
build:
	mkdir -p build
build/test-pointer: tests/pointer.c build/wlr-virtual-pointer-unstable-v1.h build/wlr-virtual-pointer-unstable-v1.o
	$(CC) $(CFLAGS) -o $@ $< build/wlr-virtual-pointer-unstable-v1.o $(LDLIBS)
build/wlr-virtual-pointer-unstable-v1.h: tests/wlr-virtual-pointer-unstable-v1.xml | build
	wayland-scanner client-header $< $@
build/wlr-virtual-pointer-unstable-v1.c: tests/wlr-virtual-pointer-unstable-v1.xml | build
	wayland-scanner private-code $< $@
build/test-keyboard: tests/keyboard.c build/virtual-keyboard-unstable-v1.h build/virtual-keyboard-unstable-v1.o
	$(CC) $(CFLAGS) -o $@ $< build/virtual-keyboard-unstable-v1.o $(LDLIBS)
build/virtual-keyboard-unstable-v1.h: tests/virtual-keyboard-unstable-v1.xml | build
	wayland-scanner client-header $< $@
build/virtual-keyboard-unstable-v1.c: tests/virtual-keyboard-unstable-v1.xml | build
	wayland-scanner private-code $< $@
test: build/thumbdeck build/test-pointer build/test-keyboard
	python3 tests/setup.py
	python3 tests/appimage.py
	python3 tests/run.py
dist: build/thumbdeck
	packaging/make-dist.sh
.PHONY: test dist install
# For packages (see packaging/aur). Everyone else uses the AppImage or setup.sh, which install into the home folder.
PREFIX ?= /usr
install: build/thumbdeck
	install -Dm755 build/thumbdeck $(DESTDIR)$(PREFIX)/bin/thumbdeck
	install -Dm644 -t $(DESTDIR)$(PREFIX)/share/applications packaging/system/*.desktop
	install -Dm644 packaging/thumbdeck.svg $(DESTDIR)$(PREFIX)/share/icons/hicolor/scalable/apps/thumbdeck.svg
	install -Dm644 packaging/system/60-thumbdeck.rules $(DESTDIR)$(PREFIX)/lib/udev/rules.d/60-thumbdeck.rules
	install -Dm644 packaging/system/modules-load.conf $(DESTDIR)$(PREFIX)/lib/modules-load.d/thumbdeck.conf
	install -Dm644 -t $(DESTDIR)$(PREFIX)/share/doc/thumbdeck-keyboard packaging/config.example DEV_DIARY.txt
.SECONDARY:

# KDE test, on a machine with Plasma 6: dbus-run-session -- python3 tests/kde.py FOLDER_WITH_SETUP_SH
build/test-fakeinput: tests/fakeinput.c build/fake-input.h build/fake-input.o
	$(CC) $(CFLAGS) -o $@ $< build/fake-input.o $(LDLIBS)
build/fake-input.h: tests/fake-input.xml | build
	wayland-scanner client-header $< $@
build/fake-input.c: tests/fake-input.xml | build
	wayland-scanner private-code $< $@
build/test-idle: tests/idle.c build/ext-idle-notify-v1.h build/ext-idle-notify-v1.o
	$(CC) $(CFLAGS) -o $@ $< build/ext-idle-notify-v1.o $(LDLIBS)
build/ext-idle-notify-v1.h: tests/ext-idle-notify-v1.xml | build
	wayland-scanner client-header $< $@
build/ext-idle-notify-v1.c: tests/ext-idle-notify-v1.xml | build
	wayland-scanner private-code $< $@
