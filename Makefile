CC ?= cc
CFLAGS ?= -O2
BUILD ?= build
.DELETE_ON_ERROR:

# Fetch exact revisions into a project-local checkout. No system installation.
CLAY_REV := e6cc36941ab2af5d81107617039d6f527a1c660b
RAYLIB_REV := 02566453880e06bec97f5b8160fa6fe1e98397ca
# libvterm 0.3.3 with the two generated encoding tables from the release.
VTERM_REV := 0a15c6e983b0db7ef8276e0792414a805d01bdaf
CLAY := .deps/clay-$(CLAY_REV)
RAYLIB := .deps/raylib-$(RAYLIB_REV)/src
VTERM := .deps/libvterm-$(VTERM_REV)
VTERM_OBJS := $(addprefix $(BUILD)/vt-,encoding.o keyboard.o mouse.o parser.o \
              pen.o screen.o state.o unicode.o vterm.o)
TERM_LIB := $(BUILD)/libfcmcpux_terminal.a
VT_LIB := $(BUILD)/libvterm.a
COMPILE = $(CC) $(CPPFLAGS) $(CFLAGS) -std=c11 -Wall -Wextra -Iinclude \
          -isystem $(CLAY) -I$(RAYLIB) -MMD -MP
LIB := $(BUILD)/libfcmcpux.a
RAY := $(BUILD)/libraylib.a
RAY_OBJS := $(addprefix $(BUILD)/ray-,rcore.o rshapes.o rtextures.o rtext.o rglfw.o rmodels.o raudio.o)
RAY_FLAGS := -std=c99 -D_GNU_SOURCE -DPLATFORM_DESKTOP_GLFW -DGRAPHICS_API_OPENGL_33 \
             -fno-strict-aliasing -I$(RAYLIB) -I$(RAYLIB)/external/glfw/include
VT_DIR := $(BUILD)/vterm
VT_INCLUDES := -I$(VT_DIR) -I$(VTERM)/include -I$(VTERM)/src
VT_CHANGED := screen.c state.c unicode.c pen.c vterm.c vterm_internal.h
VT_COPIED := encoding.c keyboard.c mouse.c parser.c
FACES := Share ShareTech ShareTechMono
FONTS := $(addsuffix -Regular.ttf,$(FACES)) $(addsuffix -OFL.txt,$(FACES)) \
         fira_mono.woff2 fonts.txt OFL.txt
GRID := $(BUILD)/grid.o $(BUILD)/type.o \
         $(addprefix $(BUILD)/grid/,globe.fs horizon.fs land.png flynn-logo.png credits.txt) \
         $(addprefix $(BUILD)/fonts/,$(FONTS)) \
         $(addprefix $(BUILD)/,NOTICE.md clay.LICENSE raylib.LICENSE glfw.LICENSE)

ifeq ($(shell uname -s),Darwin)
    PLATFORM_LIBS := -framework OpenGL -framework Cocoa -framework IOKit \
                     -framework CoreAudio -framework CoreVideo -framework QuartzCore
    FONT_LIBS := -framework CoreText -framework CoreGraphics -framework CoreFoundation
    GLFW_FLAGS := -x objective-c -U_GNU_SOURCE -I$(RAYLIB)/external/glfw/src
    GLFW_SOURCE := $(BUILD)/glfw/rglfw.c
    COCOA := external/glfw/src/cocoa_window.m
    GLFW_WINDOW := $(BUILD)/glfw/$(COCOA)
    TEXT_TEST := $(BUILD)/test-marked
else
    PLATFORM_LIBS := -lGL -lpthread -ldl -lrt -lX11 -lm
    GLFW_FLAGS := -D_GLFW_X11
    GLFW_SOURCE := $(RAYLIB)/rglfw.c
endif

# A changed toolchain or flags invalidate *all* objects, including dependencies.
# Keep a single current marker so A -> B -> A cannot reuse B's outputs.
quote = '$(subst ','"'"',$(1))'
IDENTITY := $(shell { $(CC) --version; $(CC) -dumpmachine; uname -sm; \
    printf '%s\n' $(call quote,$(CC)) $(call quote,$(AR)) $(call quote,$(CPPFLAGS)) \
    $(call quote,$(CFLAGS)) $(call quote,$(LDFLAGS)) $(call quote,$(SDKROOT)) \
    $(call quote,$(MACOSX_DEPLOYMENT_TARGET)) $(call quote,$(RAY_FLAGS)) \
    $(call quote,$(GLFW_FLAGS)) $(call quote,$(FONT_LIBS)) $(call quote,$(PLATFORM_LIBS)) \
    $(call quote,$(CPATH)) $(call quote,$(C_INCLUDE_PATH)) $(call quote,$(LIBRARY_PATH)) \
    $(CLAY_REV) $(VTERM_REV) $(RAYLIB_REV); \
    cat Makefile tools/precise.py; } | shasum -a 256 | cut -d' ' -f1)
ifeq ($(IDENTITY),)
    $(error Unable to fingerprint build inputs)
endif
CONFIG := $(BUILD)/.config-$(IDENTITY)

.PHONY: all test run smoke benchmark
all: $(LIB) $(BUILD)/preview
test: $(BUILD)/test $(BUILD)/test-portable
	$(BUILD)/test
	$(BUILD)/test-portable
run: $(BUILD)/preview
	$<
smoke: $(BUILD)/render-test $(BUILD)/preview
	$(BUILD)/render-test
	$(BUILD)/preview --smoke
benchmark: $(BUILD)/benchmark $(BUILD)/benchmark-portable
	@echo "Default"
	$(BUILD)/benchmark
	@echo "Portable C"
	$(BUILD)/benchmark-portable

.PHONY: verify-clay verify-raylib verify-vterm
verify-clay:
	sh tools/fetch.sh nicbarker/clay $(CLAY_REV) $(CLAY)
verify-raylib:
	sh tools/fetch.sh raysan5/raylib $(RAYLIB_REV) $(patsubst %/src,%,$(RAYLIB))
verify-vterm:
	sh tools/fetch.sh neovim/libvterm $(VTERM_REV) $(VTERM)
$(CLAY)/clay.h $(CLAY)/LICENSE.md: | verify-clay
	@test -f $@
$(RAYLIB)/../LICENSE $(RAYLIB)/external/glfw/LICENSE.md: $(RAYLIB)/raylib.h
	@test -f $@
$(RAYLIB)/raylib.h $(addprefix $(RAYLIB)/,rcore.c rshapes.c rtextures.c rtext.c rglfw.c rmodels.c raudio.c): | verify-raylib
	@test -f $@
$(VTERM)/include/vterm.h $(VTERM)/LICENSE $(addprefix $(VTERM)/src/,$(VT_CHANGED) $(VT_COPIED)): | verify-vterm
	@test -f $@

$(BUILD):
	mkdir -p $@

OBJECTS := $(VTERM_OBJS) $(RAY_OBJS) $(addprefix $(BUILD)/,clay.o layout.o row.o row-portable.o \
 surface.o preview.o test.o benchmark.o terminal.o test-terminal.o test-grid.o \
 session.o input.o grid.o type.o dashboard.o console.o window.o smoke.o render-test.o \
  test-consumer.o test-allocation.o test-session.o test-input.o test-files.o test-live.o test-failures.o test-workers.o)
PROGRAMS := $(addprefix $(BUILD)/,test test-portable benchmark benchmark-portable \
 preview terminal render-test test-terminal test-grid test-consumer test-allocation \
 test-session test-input test-files test-live test-clay-host test-failures test-workers)
OBJECTS += $(addsuffix .o,$(TEXT_TEST))
LINKS := $(LIB) $(RAY) $(VT_LIB) $(TERM_LIB) $(PROGRAMS) $(TEXT_TEST)
PRODUCTS := $(OBJECTS) $(LINKS)
# Retain the actual prerequisite list for subsecond checks across invocations.
# Each file belongs to one output, so parallel builds need no shared writer.
define archive
ZERO_AR_DATE=1 $(AR) rcs $@ $(filter %.o,$^)
@printf '%s\n' $(filter-out force-newer,$^) > $@.inputs
endef
define link
$(CC) $(CFLAGS) $(LDFLAGS) $(filter %.o,$^) $(filter %.a,$^) $(1) -o $@
@printf '%s\n' $(filter-out force-newer,$^) > $@.inputs
endef
# Apple Make 3.81 compares timestamps at one-second resolution. A fast
# switch can otherwise keep an object built in the same second. Force this
# invocation and retire even unrequested products for future partial builds.
ifeq ($(wildcard $(CONFIG)),)
    PREVIOUS := $(wildcard $(PRODUCTS) $(OBJECTS:.o=.d) $(addsuffix .inputs,$(LINKS)) $(BUILD)/.config-*)
    .PHONY: $(PRODUCTS)
endif
$(CONFIG): | $(BUILD)
ifneq ($(strip $(PREVIOUS)),)
	mv $(PREVIOUS) "$$(mktemp -d $(BUILD)/previous.XXXXXXXX)"
endif
	touch $@
$(OBJECTS): $(CONFIG)

$(filter-out $(BUILD)/ray-rglfw.o,$(RAY_OBJS)): $(BUILD)/ray-%.o: $(RAYLIB)/%.c $(RAYLIB)/raylib.h | $(BUILD)
	$(CC) $(CPPFLAGS) $(CFLAGS) $(RAY_FLAGS) -MMD -MP -c $< -o $@
ifneq ($(GLFW_WINDOW),)
# rglfw.c includes the Cocoa source by relative path. Mirror just those
# two files in the build tree; all other includes use verified upstream.
$(RAYLIB)/$(COCOA): | verify-raylib
	@test -f $@
$(GLFW_SOURCE): $(RAYLIB)/rglfw.c | $(BUILD)
	mkdir -p $(dir $@)
	cp $< $@
$(GLFW_WINDOW): $(RAYLIB)/$(COCOA) tools/glfw/cocoa_window.m.patch | $(BUILD)
	mkdir -p $(dir $@)
	patch -s -F 0 -o $@ $< < tools/glfw/cocoa_window.m.patch
endif
$(BUILD)/ray-rglfw.o: $(GLFW_SOURCE) $(GLFW_WINDOW) $(RAYLIB)/raylib.h | $(BUILD)
	$(CC) $(CPPFLAGS) $(CFLAGS) $(RAY_FLAGS) $(GLFW_FLAGS) -MMD -MP -c $< -o $@
$(RAY): $(RAY_OBJS)
	$(archive)

$(BUILD)/clay.o: src/clay.c $(CLAY)/clay.h | $(BUILD)
	$(COMPILE) -c $< -o $@
$(BUILD)/layout.o: src/layout.c $(CLAY)/clay.h | $(BUILD)
	$(COMPILE) -c $< -o $@
$(BUILD)/row.o: src/row.c | $(BUILD)
	$(COMPILE) -c $< -o $@
$(BUILD)/row-portable.o: src/row.c | $(BUILD)
	$(COMPILE) -DFCM_NO_NEON -c $< -o $@
$(BUILD)/surface.o: src/surface.c $(RAYLIB)/raylib.h | $(BUILD)
	$(COMPILE) -c $< -o $@
# Keep Apple's ar from stamping the archive with local times and user IDs.
$(LIB): $(BUILD)/layout.o $(BUILD)/clay.o $(BUILD)/row.o $(BUILD)/surface.o Makefile
	$(archive)

$(BUILD)/preview.o: examples/preview.c $(RAYLIB)/raylib.h | $(BUILD)
	$(COMPILE) -c $< -o $@
$(BUILD)/preview: $(BUILD)/preview.o $(BUILD)/dashboard.o $(GRID) $(LIB) $(RAY)
	$(call link,$(PLATFORM_LIBS) $(FONT_LIBS))
$(BUILD)/render-test.o: tests/render.c $(RAYLIB)/raylib.h | $(BUILD)
	$(COMPILE) -c $< -o $@
$(BUILD)/render-test: $(BUILD)/render-test.o $(LIB) $(RAY)
	$(call link,$(PLATFORM_LIBS))

$(BUILD)/test.o: tests/test.c | $(BUILD)
	$(COMPILE) -c $< -o $@
$(BUILD)/test: $(BUILD)/test.o $(BUILD)/layout.o $(BUILD)/clay.o $(BUILD)/row.o
	$(call link,-lm)
$(BUILD)/test-portable: $(BUILD)/test.o $(BUILD)/layout.o $(BUILD)/clay.o $(BUILD)/row-portable.o
	$(call link,-lm)
$(BUILD)/benchmark.o: tests/benchmark.c | $(BUILD)
	$(COMPILE) -c $< -o $@
$(BUILD)/benchmark: $(BUILD)/benchmark.o $(BUILD)/row.o
	$(call link)
$(BUILD)/benchmark-portable: $(BUILD)/benchmark.o $(BUILD)/row-portable.o
	$(call link)

# Keep the terminal opt-in. The model and its tests need no graphics or PTY.
.PHONY: test-terminal
test-terminal: $(BUILD)/test-terminal
	$<
# Patch only the build copies. Every consumer of VTermScreenCell must use
# the same private header, including the wrapper and all engine objects.
$(VT_DIR): | $(BUILD)
	mkdir -p $@
$(VT_DIR)/vterm.h: $(VTERM)/include/vterm.h tools/vterm/vterm.h.patch | $(VT_DIR)
	patch -s -F 0 -o $@ $< < tools/vterm/vterm.h.patch
$(addprefix $(VT_DIR)/,$(VT_CHANGED)): $(VT_DIR)/%: $(VTERM)/src/% tools/vterm/%.patch | $(VT_DIR)
	patch -s -F 0 -o $@ $< < tools/vterm/$*.patch
# Quoted includes search the source directory first. Keep all translation
# units beside the same private headers, including unmodified engine files.
$(addprefix $(VT_DIR)/,$(VT_COPIED)): $(VT_DIR)/%: $(VTERM)/src/% | $(VT_DIR)
	cp $< $@
$(VTERM_OBJS): $(BUILD)/vt-%.o: $(VT_DIR)/%.c $(VT_DIR)/vterm.h $(VT_DIR)/vterm_internal.h | $(BUILD)
	$(CC) $(CPPFLAGS) $(CFLAGS) -std=c99 $(VT_INCLUDES) -MMD -MP -c $(VT_DIR)/$*.c -o $@
$(VT_LIB): $(VTERM_OBJS) Makefile
	$(archive)
$(BUILD)/terminal.o: src/terminal.c $(VT_DIR)/vterm.h | $(BUILD)
	$(COMPILE) $(VT_INCLUDES) -c $< -o $@
$(TERM_LIB): $(BUILD)/terminal.o Makefile
	$(archive)
$(BUILD)/test-terminal.o: tests/terminal.c | $(BUILD)
	$(COMPILE) -c $< -o $@
$(BUILD)/test-terminal: $(BUILD)/test-terminal.o $(TERM_LIB) $(VT_LIB)
	$(call link)

# Both examples load the bundled fonts directly with macOS Core Text.
.PHONY: terminal smoke-terminal smoke-wide smoke-grid
terminal: $(BUILD)/terminal
	$<
smoke-terminal: $(BUILD)/terminal
	$< --smoke
	$< --smoke-close
smoke-wide: $(BUILD)/terminal
	$< --smoke-wide
smoke-grid: $(BUILD)/test-grid
	$<
	$< --1x
$(BUILD)/test-grid.o: tests/grid.c $(RAYLIB)/raylib.h | $(BUILD)
	$(COMPILE) -Iexamples -c $< -o $@
$(BUILD)/test-grid: $(BUILD)/test-grid.o $(BUILD)/dashboard.o $(GRID) $(TERM_LIB) $(VT_LIB) $(LIB) $(RAY)
	$(call link,$(PLATFORM_LIBS) $(FONT_LIBS))
$(BUILD)/session.o: examples/session.c | $(BUILD)
	$(COMPILE) -c $< -o $@
$(BUILD)/type.o: examples/type.c $(RAYLIB)/raylib.h | $(BUILD)
	$(COMPILE) -c $< -o $@
$(BUILD)/grid.o: examples/grid.c $(RAYLIB)/raylib.h | $(BUILD)
	$(COMPILE) -c $< -o $@
$(BUILD)/console.o: examples/console.c $(RAYLIB)/raylib.h | $(BUILD)
	$(COMPILE) -I$(RAYLIB)/external/glfw/include -c $< -o $@
$(BUILD)/window.o: examples/window.c $(RAYLIB)/raylib.h | $(BUILD)
	$(COMPILE) -I$(RAYLIB)/external/glfw/include -c $< -o $@
$(BUILD)/smoke.o: tests/smoke.c $(RAYLIB)/raylib.h | $(BUILD)
	$(COMPILE) -Iexamples -I$(RAYLIB)/external/glfw/include -c $< -o $@
$(BUILD)/input.o: examples/input.c $(RAYLIB)/raylib.h | $(BUILD)
	$(COMPILE) -I$(RAYLIB)/external/glfw/include -c $< -o $@
$(BUILD)/dashboard.o: examples/dashboard.c $(RAYLIB)/raylib.h | $(BUILD)
	$(COMPILE) -I$(RAYLIB)/external/glfw/include -c $< -o $@
$(BUILD)/fonts/%: assets/fonts/% | $(BUILD)
	mkdir -p $(dir $@)
	cp $< $@
$(BUILD)/grid/%: assets/grid/% | $(BUILD)
	mkdir -p $(dir $@)
	cp $< $@
$(BUILD)/libvterm.LICENSE: $(VTERM)/LICENSE | $(BUILD)
	cp $(VTERM)/LICENSE $@
$(BUILD)/clay.LICENSE: $(CLAY)/LICENSE.md | $(BUILD)
	cp $< $@
$(BUILD)/raylib.LICENSE: $(RAYLIB)/../LICENSE | $(BUILD)
	cp $< $@
$(BUILD)/glfw.LICENSE: $(RAYLIB)/external/glfw/LICENSE.md | $(BUILD)
	cp $< $@
$(BUILD)/NOTICE.md: NOTICE.md | $(BUILD)
	cp $< $@
$(BUILD)/terminal: $(BUILD)/console.o $(BUILD)/window.o $(BUILD)/smoke.o $(BUILD)/input.o \
                   $(BUILD)/session.o $(BUILD)/dashboard.o $(GRID) \
                   $(TERM_LIB) $(VT_LIB) $(LIB) $(RAY) $(BUILD)/libvterm.LICENSE
	$(call link,$(PLATFORM_LIBS) $(FONT_LIBS))

# The model and public API tests never open a window. The macOS suite
# deliberately runs every window in sequence, even under parallel make.
HOST_TESTS := $(addprefix $(BUILD)/test-,consumer allocation)
WINDOW_TESTS := $(addprefix $(BUILD)/test-,input files live)
ifeq ($(shell uname -s),Darwin)
    HOST_TESTS += $(BUILD)/test-session
endif
$(addsuffix .o,$(HOST_TESTS) $(WINDOW_TESTS)): $(BUILD)/test-%.o: tests/%.c
	$(COMPILE) -I. -Iexamples $(VT_INCLUDES) -I$(RAYLIB)/external/glfw/include -c $< -o $@
$(BUILD)/test-allocation.o: $(VT_DIR)/vterm.h
$(addsuffix .o,$(WINDOW_TESTS)): $(RAYLIB)/raylib.h
$(HOST_TESTS): $(BUILD)/test-%: $(BUILD)/test-%.o $(TERM_LIB) $(VT_LIB) $(LIB)
	$(call link,-lm)
$(BUILD)/test-consumer.o: override CFLAGS += -pedantic-errors
$(BUILD)/test-clay-host: $(BUILD)/test-consumer.o $(BUILD)/clay.o $(TERM_LIB) $(VT_LIB) $(LIB)
	$(call link,-lm)
$(WINDOW_TESTS): $(BUILD)/test-%: $(BUILD)/test-%.o $(GRID) $(TERM_LIB) $(VT_LIB) $(LIB) $(RAY)
	$(call link,$(PLATFORM_LIBS) $(FONT_LIBS))
$(BUILD)/test-input $(BUILD)/test-live: $(BUILD)/input.o $(BUILD)/dashboard.o
$(BUILD)/test-input: $(BUILD)/session.o
ifneq ($(TEXT_TEST),)
$(TEXT_TEST).o: tests/marked.m $(RAYLIB)/raylib.h | $(BUILD)
	$(COMPILE) -fobjc-arc -Iexamples -I$(RAYLIB)/external/glfw/include -c $< -o $@
$(TEXT_TEST): $(TEXT_TEST).o $(BUILD)/input.o $(BUILD)/window.o $(BUILD)/dashboard.o $(BUILD)/session.o $(GRID) $(TERM_LIB) $(VT_LIB) $(LIB) $(RAY)
	$(call link,$(PLATFORM_LIBS) $(FONT_LIBS))
endif
$(BUILD)/test-workers.o: tests/workers.c $(RAYLIB)/raylib.h
	$(COMPILE) -I. -Iexamples -I$(RAYLIB)/external/glfw/include -c $< -o $@
$(BUILD)/test-workers: $(BUILD)/test-workers.o $(GRID) $(LIB) $(RAY)
	$(call link,$(PLATFORM_LIBS) $(FONT_LIBS))
$(BUILD)/test-live: $(BUILD)/window.o $(BUILD)/smoke.o
$(BUILD)/test-failures.o: tests/failures.c $(RAYLIB)/raylib.h
	$(COMPILE) -I. -Iexamples -I$(RAYLIB)/external/glfw/include -c $< -o $@
$(BUILD)/test-failures: $(BUILD)/test-failures.o $(BUILD)/session.o $(filter-out %.o,$(GRID)) \
                        $(TERM_LIB) $(VT_LIB) $(LIB) $(RAY)
	$(call link,$(PLATFORM_LIBS) $(FONT_LIBS))
.PHONY: check check-desktop smoke-input smoke-live desktop-tests
check: test test-terminal $(HOST_TESTS) $(BUILD)/test-clay-host
	$(BUILD)/test-consumer
	$(BUILD)/test-clay-host
	$(BUILD)/test-allocation
ifeq ($(shell uname -s),Darwin)
	$(BUILD)/test-session
	$(BUILD)/test-workers
check: $(BUILD)/test-workers
endif
desktop-tests: $(WINDOW_TESTS) $(TEXT_TEST) $(BUILD)/render-test $(BUILD)/preview $(BUILD)/terminal $(BUILD)/test-grid $(BUILD)/test-failures
smoke-input: $(BUILD)/test-input $(BUILD)/test-files $(TEXT_TEST)
	$(TEXT_TEST)
ifneq ($(TEXT_TEST),)
	$(TEXT_TEST) --pixels
	$(TEXT_TEST) --1x
endif
	$(BUILD)/test-input
	mkdir -p $(addprefix $(BUILD)/file-test/,東 西 東京 大阪 .hidden)
	$(BUILD)/test-files $(BUILD)/file-test
smoke-live: $(BUILD)/test-live
	$<
	$< --fail-setup
check-desktop: check desktop-tests
	$(MAKE) smoke
	$(BUILD)/test-failures
	$(MAKE) smoke-input
	$(MAKE) smoke-grid
	$(MAKE) smoke-terminal
	$(MAKE) smoke-wide
	$(MAKE) smoke-live

.PHONY: strict
strict: $(VT_DIR)/vterm.h $(RAYLIB)/raylib.h $(CLAY)/clay.h
	$(CC) $(CPPFLAGS) $(CFLAGS) -fsyntax-only -std=c11 -Wall -Wextra -Werror \
	    -pedantic-errors -Wformat=2 -Wshadow -Wstrict-prototypes -Wmissing-prototypes \
	    -Wundef -Wcast-align -Wimplicit-int-conversion -Wimplicit-fallthrough \
	    -Wshorten-64-to-32 -Wdouble-promotion -Wfloat-conversion -Iinclude -Iexamples \
	    -isystem $(CLAY) -isystem $(RAYLIB) -isystem $(RAYLIB)/external/glfw/include \
	    $(VT_INCLUDES) src/layout.c src/row.c src/terminal.c src/surface.c examples/*.c tests/smoke.c
	$(CC) $(CPPFLAGS) $(CFLAGS) -fsyntax-only -std=c11 -pedantic-errors \
	    -isystem $(CLAY) src/clay.c

ifneq ($(wildcard $(CONFIG)),)
    -include $(wildcard $(OBJECTS:.o=.d))
    ifeq ($(MAKE_VERSION),3.81)
        # Apple's Make misses same-second edits even with complete depfiles.
        NEWER := $(shell python3 -B tools/precise.py $(BUILD) $(CLAY) $(RAYLIB) $(VTERM) $(PRODUCTS) || echo ERROR)
        ifneq ($(filter ERROR,$(NEWER)),)
            $(error Failed to check subsecond dependencies)
        endif
        ifneq ($(strip $(NEWER)),)
            .PHONY: force-newer
            $(NEWER): force-newer
        endif
    endif
endif
