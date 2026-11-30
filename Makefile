CC ?= cc
AR ?= ar
PREFIX ?= /usr/local
DESTDIR ?=
BUILD ?= build
TUI ?= 1
MANDIR ?= $(PREFIX)/share/man
DOCDIR ?= $(PREFIX)/share/doc/wrack
ifeq ($(origin CSTD),undefined)
CSTD := $(shell $(CC) -std=c23 -x c -E /dev/null >/dev/null 2>&1 && echo -std=c23 || echo -std=c2x)
endif
WR_CPPFLAGS = -D_POSIX_C_SOURCE=200809L -D_DEFAULT_SOURCE -Iinclude -Isrc
CFLAGS ?= -O2 -g
WARNINGS = -Wall -Wextra -Wpedantic -Wconversion -Wshadow -Wstrict-prototypes
WR_LDLIBS = -lm
LIBSRC = src/format.c src/codec.c src/effects.c src/dsp.c src/position.c src/recipe.c
LIBOBJ = $(LIBSRC:src/%.c=$(BUILD)/%.o)
APPOBJ = $(BUILD)/main.o $(BUILD)/io.o $(BUILD)/tui.o $(BUILD)/workbench.o $(BUILD)/preview.o $(BUILD)/terminal_image.o
ifeq ($(TUI),1)
WR_CPPFLAGS += -DWR_WITH_TUI $(shell pkg-config --cflags-only-I ncursesw 2>/dev/null)
WR_LDLIBS += $(shell pkg-config --libs ncursesw 2>/dev/null || echo -lncursesw)
endif

.PHONY: all clean test check sanitize install uninstall demo dist distcheck FORCE
all: $(BUILD)/wrack $(BUILD)/libwrack.a $(BUILD)/libwrack.so
FORCE:

$(BUILD):
	mkdir -p $@
$(BUILD)/.config: FORCE | $(BUILD)
	@printf '%s\n' '$(CC)' '$(AR)' '$(CPPFLAGS)' '$(WR_CPPFLAGS)' '$(CSTD)' '$(CFLAGS)' '$(WARNINGS)' '$(LDFLAGS)' '$(LDLIBS)' '$(WR_LDLIBS)' > $@.tmp
	@cmp -s $@.tmp $@ || cp $@.tmp $@
	@rm -f $@.tmp
$(BUILD)/%.o: src/%.c include/wrack.h src/internal.h src/app.h $(BUILD)/.config | $(BUILD)
	$(CC) $(CPPFLAGS) $(WR_CPPFLAGS) $(CSTD) $(CFLAGS) $(WARNINGS) -fPIC -MMD -MP -c $< -o $@
$(BUILD)/libwrack.a: $(LIBOBJ)
	$(AR) rcs $@ $^
$(BUILD)/libwrack.so: $(LIBOBJ)
	$(CC) $(LDFLAGS) -shared -Wl,-soname,libwrack.so -o $@ $^ $(LDLIBS) -lm
$(BUILD)/wrack: $(APPOBJ) $(BUILD)/libwrack.a
	$(CC) $(LDFLAGS) -o $@ $(APPOBJ) $(BUILD)/libwrack.a $(LDLIBS) $(WR_LDLIBS)
$(BUILD)/test_engine: tests/test_engine.c $(BUILD)/libwrack.a
	$(CC) $(CPPFLAGS) $(WR_CPPFLAGS) $(CSTD) $(CFLAGS) $(WARNINGS) $(LDFLAGS) -o $@ $< $(BUILD)/libwrack.a $(LDLIBS) -lm
$(BUILD)/test_dsp: tests/test_dsp.c $(BUILD)/libwrack.a
	$(CC) $(CPPFLAGS) $(WR_CPPFLAGS) $(CSTD) $(CFLAGS) $(WARNINGS) $(LDFLAGS) -o $@ $< $(BUILD)/libwrack.a $(LDLIBS) -lm
$(BUILD)/test_workbench: tests/test_workbench.c $(BUILD)/workbench.o $(BUILD)/libwrack.a
	$(CC) $(CPPFLAGS) $(WR_CPPFLAGS) $(CSTD) $(CFLAGS) $(WARNINGS) $(LDFLAGS) -o $@ $< $(BUILD)/workbench.o $(BUILD)/libwrack.a $(LDLIBS) -lm
$(BUILD)/test_preview: tests/test_preview.c $(BUILD)/preview.o $(BUILD)/terminal_image.o $(BUILD)/workbench.o $(BUILD)/libwrack.a
	$(CC) $(CPPFLAGS) $(WR_CPPFLAGS) $(CSTD) $(CFLAGS) $(WARNINGS) $(LDFLAGS) -o $@ $< $(BUILD)/preview.o $(BUILD)/terminal_image.o $(BUILD)/workbench.o $(BUILD)/libwrack.a $(LDLIBS) -lm
test check: all $(BUILD)/test_engine $(BUILD)/test_dsp $(BUILD)/test_workbench $(BUILD)/test_preview
	$(BUILD)/test_engine
	$(BUILD)/test_dsp
	$(BUILD)/test_workbench
	$(BUILD)/test_preview
	WRACK=$(abspath $(BUILD)/wrack) WRACK_TUI=$(TUI) prove -v tests/*.t
sanitize:
	$(MAKE) BUILD=build/sanitize CC=clang CFLAGS='-O1 -g -fno-omit-frame-pointer -fsanitize=address,undefined' LDFLAGS='-fsanitize=address,undefined' test
$(BUILD)/demo.bmp: tools/make-demo.pl | $(BUILD)
	@temporary='$@.tmp.'$$$$; trap 'rm -f "$$temporary"' EXIT HUP INT TERM; \
	  perl tools/make-demo.pl "$$temporary" && mv -f "$$temporary" "$@"
demo: all $(BUILD)/demo.bmp
	$(BUILD)/wrack -p ghost $(BUILD)/demo.bmp -o $(BUILD)/demo.wracked.bmp --force
install: all
	install -d "$(DESTDIR)$(PREFIX)/bin" "$(DESTDIR)$(PREFIX)/include" "$(DESTDIR)$(PREFIX)/lib" "$(DESTDIR)$(PREFIX)/share/wrack/recipes" "$(DESTDIR)$(MANDIR)/man1" "$(DESTDIR)$(DOCDIR)/docs"
	install -m 755 $(BUILD)/wrack "$(DESTDIR)$(PREFIX)/bin/"
	install -m 644 include/wrack.h "$(DESTDIR)$(PREFIX)/include/"
	install -m 644 $(BUILD)/libwrack.a $(BUILD)/libwrack.so "$(DESTDIR)$(PREFIX)/lib/"
	install -m 644 recipes/*.wrack "$(DESTDIR)$(PREFIX)/share/wrack/recipes/"
	install -m 644 docs/wrack.1 "$(DESTDIR)$(MANDIR)/man1/"
	install -m 644 README.md LICENSE CHANGELOG.md CONTRIBUTING.md SECURITY.md "$(DESTDIR)$(DOCDIR)/"
	install -m 644 docs/*.md "$(DESTDIR)$(DOCDIR)/docs/"
uninstall:
	rm -f "$(DESTDIR)$(PREFIX)/bin/wrack" "$(DESTDIR)$(PREFIX)/include/wrack.h" "$(DESTDIR)$(PREFIX)/lib/libwrack.a" "$(DESTDIR)$(PREFIX)/lib/libwrack.so" "$(DESTDIR)$(MANDIR)/man1/wrack.1"
	for file in $(notdir $(wildcard recipes/*.wrack)); do rm -f "$(DESTDIR)$(PREFIX)/share/wrack/recipes/$$file"; done
	for file in README.md LICENSE CHANGELOG.md CONTRIBUTING.md SECURITY.md; do rm -f "$(DESTDIR)$(DOCDIR)/$$file"; done
	for file in $(notdir $(wildcard docs/*.md)); do rm -f "$(DESTDIR)$(DOCDIR)/docs/$$file"; done
dist:
	perl tools/dist.pl
distcheck: dist
	CC="$(CC)" CSTD="$(CSTD)" perl tools/distcheck.pl
clean:
	rm -rf $(BUILD)

-include $(LIBOBJ:.o=.d) $(APPOBJ:.o=.d)
