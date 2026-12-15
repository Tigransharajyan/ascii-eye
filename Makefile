CC      ?= cc
CFLAGS  ?= -O2
CFLAGS  += -Wall -Wextra -std=c11 -D_GNU_SOURCE -MMD -MP -Ibuild -I.
PKGS     = wayland-client freetype2 fontconfig
CFLAGS  += $(shell pkg-config --cflags $(PKGS))
LDLIBS  += $(shell pkg-config --libs $(PKGS)) -lm
PREFIX  ?= $(HOME)/.local

PROTO    = protocol/wlr-layer-shell-unstable-v1.xml
GEN_H    = build/wlr-layer-shell-unstable-v1-client-protocol.h
GEN_C    = build/wlr-layer-shell-unstable-v1-protocol.c
XDG_XML  = $(shell pkg-config --variable=pkgdatadir wayland-protocols)/stable/xdg-shell/xdg-shell.xml
SRC      = main.c app.c font.c paint.c dump.c hypr_ipc.c eye.c eye_draw.c eye_theme.c eye_vessels.c
OBJ      = $(SRC:%.c=build/%.o) build/wlr-layer-shell-unstable-v1-protocol.o build/xdg-shell-protocol.o

ascii-eye: $(OBJ)
	$(CC) $(LDFLAGS) -o $@ $^ $(LDLIBS)

build/%.o: %.c $(GEN_H) | build
	$(CC) $(CFLAGS) -c -o $@ $<

build/wlr-layer-shell-unstable-v1-protocol.o: $(GEN_C) | build
	$(CC) $(CFLAGS) -c -o $@ $<

build/xdg-shell-protocol.o: build/xdg-shell-protocol.c | build
	$(CC) $(CFLAGS) -c -o $@ $<

build/xdg-shell-protocol.c: $(XDG_XML) | build
	wayland-scanner private-code $< $@

$(GEN_H): $(PROTO) | build
	wayland-scanner client-header $< $@

$(GEN_C): $(PROTO) | build
	wayland-scanner private-code $< $@

build:
	mkdir -p build

install: ascii-eye
	install -Dm755 ascii-eye $(DESTDIR)$(PREFIX)/bin/ascii-eye

uninstall:
	rm -f $(DESTDIR)$(PREFIX)/bin/ascii-eye

clean:
	rm -rf build ascii-eye

TEST_SRC = test/eye_test.c eye.c eye_draw.c eye_theme.c eye_vessels.c

build/eye_test: $(TEST_SRC) eye.h eye_priv.h | build
	$(CC) $(filter-out -MMD -MP,$(CFLAGS)) $(LDFLAGS) -o $@ $(TEST_SRC) -lm

test: build/eye_test
	./$<

.PHONY: install uninstall clean test
-include $(OBJ:.o=.d)
