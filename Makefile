CC ?= cc
CFLAGS ?= -O2
BUILD ?= build
APP ?= $(BUILD)/my-console
SDK_VERSION := 0.4.0
.DELETE_ON_ERROR:

# Fetch exact revisions into a project-local checkout. No system installation.
CLAY_REV := e6cc36941ab2af5d81107617039d6f527a1c660b
RAYLIB_REV := 02566453880e06bec97f5b8160fa6fe1e98397ca
# libvterm 0.3.3 with the two generated encoding tables from the release.
VTERM_REV := 0a15c6e983b0db7ef8276e0792414a805d01bdaf
# Opt-in development engine: fcmcpvterm v0.3.0, in a local SHA-256 repository.
FCMCPVTERM_REV := bd923e0bd75cee773a445bdc623fe7da47211a67bd43c3af0a11216973a8ba4b
FCMCPVTERM ?= ../fcmcpvterm
CLAY := .deps/clay-$(CLAY_REV)
RAYLIB_ROOT := .deps/raylib-$(RAYLIB_REV)
RAYLIB := $(RAYLIB_ROOT)/src
VTERM := .deps/libvterm-$(VTERM_REV)
FCMVT := .deps/fcmcpvterm-$(FCMCPVTERM_REV)
CHECKOUTS := $(CLAY) $(RAYLIB_ROOT) $(VTERM)
VTERM_OBJS := $(addprefix $(BUILD)/vt-,encoding.o keyboard.o mouse.o parser.o \
              pen.o screen.o state.o unicode.o vterm.o)
TERM_LIB := $(BUILD)/libfcmcpux_terminal.a
VT_LIB := $(BUILD)/libvterm.a
FCMVT_OBJS := $(addprefix $(BUILD)/fcmvt-,clusters.o encoding.o keyboard.o mouse.o \
              parser.o pen.o screen.o state.o unicode.o vterm.o)
FCMVT_LIB := $(BUILD)/libfcmcpux_fcmcpvterm.a
COMPAT_OBJS := $(patsubst $(BUILD)/fcmvt-%,$(BUILD)/compat-%,$(FCMVT_OBJS))
COMPAT_LIB := $(BUILD)/libfcmcpux_fcmcpvterm_compat.a
FCMVT_DIR := $(BUILD)/fcmcpvterm
FCMVT_INCLUDES := -I$(FCMVT_DIR) -I$(FCMVT)/include -I$(FCMVT)/src
FCMVT_FLAGS := -UFCM_VTERM_COMPAT
COMPAT_FLAGS := $(FCMVT_FLAGS) -DFCM_VTERM_COMPAT
FCMVT_CHANGED := encoding.c parser.c pen.c screen.c state.c unicode.c vterm.c vterm_internal.h
FCMVT_COPIED := $(filter-out $(FCMVT_CHANGED),$(patsubst $(BUILD)/fcmvt-%.o,%.c,$(FCMVT_OBJS)))
VT_HARNESS := $(BUILD)/vterm-t-harness
produce = sh tools/produce.sh $@
# The selected engine's private headers precede caller-supplied include paths.
compile = $(produce) compile $(CC) $(1) $(CPPFLAGS) $(CFLAGS)
PUBLIC := $(BUILD)/public
C11 = $(call compile,-I$(PUBLIC) $(1)) -std=c11 -Wall -Wextra
COMPILE = $(call C11,$(1)) -isystem $(CLAY) -I$(RAYLIB)
LIB := $(BUILD)/libfcmcpux.a
CORE_OBJS := $(addprefix $(BUILD)/,layout.o clay.o row.o surface.o display.o canvas.o stage.o)
SDK_LIB := $(BUILD)/libfcmcpux_sdk.a
RAY := $(BUILD)/libraylib.a
RAY_OBJS := $(addprefix $(BUILD)/ray-,rcore.o rshapes.o rtextures.o rtext.o rglfw.o rmodels.o raudio.o)
RAY_FLAGS := -std=c99 -D_GNU_SOURCE -DPLATFORM_DESKTOP_GLFW -DGRAPHICS_API_OPENGL_33 \
             -fno-strict-aliasing -I$(RAYLIB) -I$(RAYLIB)/external/glfw/include
VT_DIR := $(BUILD)/vterm
VT_INCLUDES := -I$(VT_DIR) -I$(VTERM)/include -I$(VTERM)/src
VT_CHANGED := screen.c state.c unicode.c pen.c vterm.c parser.c encoding.c vterm_internal.h
VT_COPIED := keyboard.c mouse.c
FACES := Share ShareTech ShareTechMono
FONTS := $(addsuffix -Regular.ttf,$(FACES)) $(addsuffix -OFL.txt,$(FACES)) \
         fira_mono.woff2 fonts.txt OFL.txt
NOTICES := $(addprefix $(BUILD)/,LICENSE NOTICE.md clay.LICENSE raylib.LICENSE glfw.LICENSE raylib-third-party.txt)
GRID := $(BUILD)/grid.o $(BUILD)/type.o $(NOTICES) \
         $(addprefix $(BUILD)/grid/,globe.fs horizon.fs land.png flynn-logo.png credits.txt) \
         $(addprefix $(BUILD)/fonts/,$(FONTS))
CONSOLE := $(BUILD)/console.o $(BUILD)/window.o $(BUILD)/console_check.o $(BUILD)/input.o \
           $(BUILD)/session.o $(BUILD)/dashboard.o $(GRID)

ifeq ($(shell uname -s),Darwin)
    MACOSX_DEPLOYMENT_TARGET ?= 13.0
    export MACOSX_DEPLOYMENT_TARGET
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

quote = '$(subst ','"'"',$(1))'
# Help and diagnostics must work even when the compiler or SDK is missing.
ifneq ($(if $(MAKECMDGOALS),$(filter-out help doctor doctor-json,$(MAKECMDGOALS)),all),)
# A changed toolchain or flags invalidate *all* objects, including dependencies.
# Keep a single current marker so A -> B -> A cannot reuse B's outputs.
IDENTITY := $(shell python3 -B tools/config.py \
    $(call quote,$(CC)) $(call quote,$(AR)) $(call quote,$(CPPFLAGS)) \
    $(call quote,$(CFLAGS)) $(call quote,$(LDFLAGS)) $(call quote,$(SDKROOT)) \
    $(call quote,$(MACOSX_DEPLOYMENT_TARGET)) $(call quote,$(RAY_FLAGS)) \
    $(call quote,$(GLFW_FLAGS)) $(call quote,$(FONT_LIBS)) $(call quote,$(PLATFORM_LIBS)) \
    $(call quote,$(CPATH)) $(call quote,$(C_INCLUDE_PATH)) $(call quote,$(LIBRARY_PATH)) \
    $(call quote,$(OBJC_INCLUDE_PATH)) $(call quote,$(DEVELOPER_DIR)) \
    $(CLAY_REV) $(VTERM_REV) $(RAYLIB_REV) $(FCMCPVTERM_REV))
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

.PHONY: deps verify-clay verify-raylib verify-vterm
deps: verify-clay verify-raylib verify-vterm
verify-clay:
	sh tools/fetch.sh nicbarker/clay $(CLAY_REV) $(CLAY)
verify-raylib:
	sh tools/fetch.sh raysan5/raylib $(RAYLIB_REV) $(RAYLIB_ROOT)
verify-vterm:
	sh tools/fetch.sh neovim/libvterm $(VTERM_REV) $(VTERM)
$(CLAY)/clay.h $(CLAY)/LICENSE.md: | verify-clay
	@test -f $@
$(RAYLIB)/../LICENSE $(RAYLIB)/external/glfw/LICENSE.md: $(RAYLIB)/raylib.h
	@test -f $@
$(RAYLIB)/raylib.h $(addprefix $(RAYLIB)/,rcore.c rshapes.c rtextures.c rtext.c rglfw.c rmodels.c raudio.c): | verify-raylib
	@test -f $@
$(VTERM)/include/vterm.h $(VTERM)/include/vterm_keycodes.h $(VTERM)/LICENSE \
    $(VTERM)/t/harness.c $(VTERM)/t/run-test.pl \
    $(addprefix $(VTERM)/src/,$(VT_CHANGED) $(VT_COPIED)): | verify-vterm
	@test -f $@

$(BUILD):
	mkdir -p $@

# All compilers in this invocation see the same copies, including when an
# editor saves and restores an original while a translation unit is built.
.PHONY: public-headers
public-headers: | $(BUILD)
	@python3 -B tools/headers.py prepare $(PUBLIC)

# Load the example only for goals that compile it. A descriptor being
# edited must not block unrelated SDK, terminal or display builds.
ifneq ($(filter check check-desktop strict test-canvas $(BUILD)/test-canvas $(BUILD)/obs-%.o,$(MAKECMDGOALS)),)
    OBSERVATORY_SOURCES := $(shell python3 -B tools/studio/project.py)
    ifeq ($(OBSERVATORY_SOURCES),)
        $(error Cannot load the bundled Observatory source list from examples/observatory/fcm.json)
    endif
    OBSERVATORY_OBJECTS := $(addprefix $(BUILD)/obs-,$(OBSERVATORY_SOURCES:.c=.o))
    # Removing or reordering sources can leave every prerequisite older
    # than the executable. Compare with the actual previous link.
    ifneq ($(wildcard $(BUILD)/test-canvas.inputs),)
        ifneq ($(OBSERVATORY_OBJECTS),$(filter $(BUILD)/obs-%.o,$(shell cat $(BUILD)/test-canvas.inputs)))
            .PHONY: $(BUILD)/test-canvas
        endif
    endif
endif
OBJECTS := $(VTERM_OBJS) $(FCMVT_OBJS) $(RAY_OBJS) $(OBSERVATORY_OBJECTS) $(addprefix $(BUILD)/,clay.o layout.o row.o row-portable.o \
 surface.o display.o display-demo.o test-display.o canvas.o stage.o test-canvas.o observatory.o \
 preview.o test.o benchmark.o terminal.o test-terminal.o test-grid.o \
 session.o live-session.o btop-host.o input.o grid.o type.o dashboard.o console.o window.o failure-window.o console_check.o render-test.o \
  test-consumer.o test-allocation.o test-session.o test-input.o test-files.o \
  test-live.o test-failures.o test-workers.o vt-harness.o fcmvt-terminal.o test-allocation-fcmcpvterm.o)
PROGRAMS := $(addprefix $(BUILD)/,test test-portable benchmark benchmark-portable \
 preview terminal btop-host display-demo test-display test-canvas render-test test-terminal test-grid test-consumer test-allocation \
 test-session test-input test-files test-live test-clay-host test-failures test-workers \
 vterm-t-harness terminal-fcmcpvterm test-terminal-fcmcpvterm test-input-fcmcpvterm test-allocation-fcmcpvterm)
OBJECTS += $(addsuffix .o,$(TEXT_TEST)) $(COMPAT_OBJS) $(BUILD)/compat-terminal.o \
           $(BUILD)/test-allocation-fcmcpvterm-compat.o $(BUILD)/compat-harness.o \
           $(BUILD)/parity.o $(BUILD)/parity-compat.o \
           $(BUILD)/test-stage.o $(BUILD)/adaptive-stage.o $(BUILD)/adaptive-canvas.o
PROGRAMS += $(addprefix $(BUILD)/,terminal-fcmcpvterm-compat btop-host-fcmcpvterm-compat \
            test-terminal-fcmcpvterm-compat test-input-fcmcpvterm-compat test-allocation-fcmcpvterm-compat \
            vterm-t-harness-compat parity parity-compat test-stage)
LINKS := $(LIB) $(RAY) $(VT_LIB) $(TERM_LIB) $(FCMVT_LIB) $(COMPAT_LIB) $(SDK_LIB) $(PROGRAMS) $(TEXT_TEST)
PRODUCTS := $(OBJECTS) $(LINKS)
GENERATED := $(addprefix $(VT_DIR)/,vterm.h vterm_keycodes.h $(VT_CHANGED) $(VT_COPIED)) \
             $(addprefix $(FCMVT_DIR)/,vterm.h vterm_keycodes.h $(FCMVT_CHANGED) $(FCMVT_COPIED)) \
             $(BUILD)/vterm-tests/harness.c $(BUILD)/raylib-third-party.txt \
             $(BUILD)/libvterm.LICENSE $(filter %.LICENSE,$(GRID)) \
             $(BUILD)/fcmcpvterm.LICENSE $(BUILD)/unicode.LICENSE \
             $(if $(GLFW_WINDOW),$(GLFW_SOURCE) $(GLFW_WINDOW))
# Retain the actual prerequisite list for subsecond checks across invocations.
# Each file belongs to one output, so parallel builds need no shared writer.
inputs = $(call quote,$(filter-out force-newer,$^))
archive = $(produce) archive $(inputs) '$(filter %.o,$^)' $(AR)
link = $(produce) link $(inputs) $(CC) $(CFLAGS) $(LDFLAGS) $(filter %.o,$^) $(filter %.a,$^) $(1)
# Apple Make 3.81 compares timestamps at one-second resolution. A fast
# switch can otherwise keep an object built in the same second. Force this
# invocation and retire even unrequested products for future partial builds.
ifeq ($(wildcard $(CONFIG)),)
    PREVIOUS := $(sort $(wildcard $(PRODUCTS) $(OBJECTS:.o=.d) $(addsuffix .inputs,$(LINKS)) \
                                  $(BUILD)/obs-*.o $(BUILD)/obs-*.d $(BUILD)/.config-*))
    .PHONY: $(PRODUCTS) $(GENERATED)
endif
$(CONFIG): | $(BUILD)
ifneq ($(strip $(PREVIOUS)),)
	mv $(PREVIOUS) "$$(mktemp -d $(BUILD)/previous.XXXXXXXX)"
endif
	touch $@

$(filter-out $(BUILD)/ray-rglfw.o,$(RAY_OBJS)): $(BUILD)/ray-%.o: $(RAYLIB)/%.c $(RAYLIB)/raylib.h | $(BUILD)
	$(compile) $(RAY_FLAGS) -c $<
ifneq ($(GLFW_WINDOW),)
# rglfw.c includes the Cocoa source by relative path. Mirror just those
# two files in the build tree; all other includes use verified upstream.
$(RAYLIB)/$(COCOA): | verify-raylib
	@test -f $@
$(GLFW_SOURCE): $(RAYLIB)/rglfw.c | $(BUILD)
	mkdir -p $(dir $@)
	$(produce) copy $<
$(GLFW_WINDOW): $(RAYLIB)/$(COCOA) tools/glfw/cocoa_window.m.patch | $(BUILD)
	mkdir -p $(dir $@)
	$(produce) patch $< tools/glfw/cocoa_window.m.patch
endif
$(BUILD)/ray-rglfw.o: $(GLFW_SOURCE) $(GLFW_WINDOW) $(RAYLIB)/raylib.h | $(BUILD)
	$(compile) $(RAY_FLAGS) $(GLFW_FLAGS) -c $<
$(RAY): $(RAY_OBJS)
	$(archive)

$(BUILD)/clay.o: src/clay.c $(CLAY)/clay.h | $(BUILD)
	$(COMPILE) -c $<
$(BUILD)/layout.o: src/layout.c $(CLAY)/clay.h | $(BUILD)
	$(COMPILE) -c $<
$(BUILD)/row.o: src/row.c | $(BUILD)
	$(COMPILE) -c $<
$(BUILD)/row-portable.o: src/row.c | $(BUILD)
	$(COMPILE) -DFCM_NO_NEON -c $<
$(BUILD)/surface.o: src/surface.c $(RAYLIB)/raylib.h | $(BUILD)
	$(COMPILE) -c $<
$(BUILD)/display.o: src/display.c | $(BUILD)
	$(C11) -ffreestanding -c $<
$(BUILD)/canvas.o $(BUILD)/stage.o: $(BUILD)/%.o: src/%.c | $(BUILD)
	$(C11) -ffreestanding -c $<
# Keep Apple's ar from stamping the archive with local times and user IDs.
$(LIB): $(CORE_OBJS) Makefile
	$(archive)

$(BUILD)/preview.o: examples/preview.c $(RAYLIB)/raylib.h | $(BUILD)
	$(COMPILE) -c $<
$(BUILD)/preview: $(BUILD)/preview.o $(BUILD)/dashboard.o $(GRID) $(LIB) $(RAY)
	$(call link,$(PLATFORM_LIBS) $(FONT_LIBS))
$(BUILD)/render-test.o: tests/render.c $(RAYLIB)/raylib.h | $(BUILD)
	$(COMPILE) -c $<
$(BUILD)/render-test: $(BUILD)/render-test.o $(LIB) $(RAY)
	$(call link,$(PLATFORM_LIBS))

$(BUILD)/test.o: tests/test.c | $(BUILD)
	$(COMPILE) -c $<
$(BUILD)/test: $(BUILD)/test.o $(BUILD)/layout.o $(BUILD)/clay.o $(BUILD)/row.o
	$(call link,-lm)
$(BUILD)/test-portable: $(BUILD)/test.o $(BUILD)/layout.o $(BUILD)/clay.o $(BUILD)/row-portable.o
	$(call link,-lm)
$(BUILD)/benchmark.o: tests/benchmark.c | $(BUILD)
	$(COMPILE) -c $<
$(BUILD)/benchmark: $(BUILD)/benchmark.o $(BUILD)/row.o
	$(call link)
$(BUILD)/benchmark-portable: $(BUILD)/benchmark.o $(BUILD)/row-portable.o
	$(call link)

# Portable displays also work in a cold checkout with no desktop dependencies.
.PHONY: test-display demo-display display-kit test-canvas test-studio test-stage
ADAPTIVE = $(C11) -UFCM_CANVAS_LOGICAL_WIDTH -UFCM_CANVAS_LOGICAL_HEIGHT \
           -DFCM_CANVAS_LOGICAL_WIDTH=800 -DFCM_CANVAS_LOGICAL_HEIGHT=480
$(BUILD)/test-stage.o: tests/stage.c | $(BUILD)
	$(ADAPTIVE) -c $<
$(BUILD)/adaptive-stage.o $(BUILD)/adaptive-canvas.o: $(BUILD)/adaptive-%.o: src/%.c | $(BUILD)
	$(ADAPTIVE) -ffreestanding -c $<
$(BUILD)/test-stage: $(BUILD)/test-stage.o $(BUILD)/adaptive-stage.o $(BUILD)/adaptive-canvas.o
	$(call link,-lm)
test-stage: $(BUILD)/test-stage
	$<
$(BUILD)/test-canvas.o: tests/canvas.c | $(BUILD)
	$(C11) -Iexamples/observatory -c $<
$(BUILD)/observatory.o: examples/observatory/app.c | $(BUILD)
	$(C11) -c $<
$(OBSERVATORY_OBJECTS): $(BUILD)/obs-%.o: examples/observatory/%.c | $(BUILD)
	$(C11) -c $<
$(BUILD)/test-canvas: $(BUILD)/test-canvas.o $(BUILD)/observatory.o $(OBSERVATORY_OBJECTS) $(BUILD)/stage.o $(BUILD)/canvas.o
	$(call link,-lm)
test-canvas: $(BUILD)/test-canvas test-stage
	$<
test-studio:
	python3 -B tests/studio.py
	python3 -B tests/release.py
$(BUILD)/test-display.o: tests/display.c | $(BUILD)
	$(C11) -Iexamples/display -c $<
$(BUILD)/display-demo.o: examples/display/demo.c | $(BUILD)
	$(C11) -c $<
$(BUILD)/test-display: $(BUILD)/test-display.o $(BUILD)/display.o
	$(call link)
$(BUILD)/display-demo: $(BUILD)/display-demo.o $(BUILD)/display.o
	$(call link)
test-display: $(BUILD)/test-display
	$<
demo-display: $(BUILD)/display-demo
	cd $(BUILD) && ./display-demo
display-kit: | $(BUILD)
	@python3 -B tools/sdk.py display-kit $(BUILD) $(SDK_VERSION)

# Optional USB monitor. The host uses the Mac PTY and terminal, without a window.
.PHONY: btop-host
btop-host: $(BUILD)/btop-host $(BUILD)/libvterm.LICENSE $(BUILD)/LICENSE $(BUILD)/NOTICE.md
$(BUILD)/btop-host.o: examples/display/android/btop.c | $(BUILD)
	$(C11) -Iexamples -Iexamples/display -c $<
$(BUILD)/btop-host: $(BUILD)/btop-host.o $(BUILD)/session.o $(BUILD)/display.o $(TERM_LIB) $(VT_LIB)
	$(call link)

# Keep the terminal opt-in. The model and its tests need no graphics or PTY.
.PHONY: test-terminal test-vterm
test-terminal: $(BUILD)/test-terminal
	$<
# Upstream libvterm harness: replace only its private-header include path and
# resolve patched headers first via VT_INCLUDES, never editing .deps/. Keep the
# generated source in its own subdirectory so precise.py's engine glob skips it.
$(BUILD)/vterm-tests/harness.c: $(VTERM)/t/harness.c $(VT_DIR)/vterm_internal.h $(VT_DIR)/vterm.h | $(BUILD)
	mkdir -p $(dir $@)
	$(produce) generate sed 's|#include "../src/vterm_internal.h"|#include "vterm_internal.h"|' $<
$(BUILD)/vt-harness.o: $(BUILD)/vterm-tests/harness.c $(VT_DIR)/vterm.h $(VT_DIR)/vterm_internal.h | $(BUILD)
	$(call compile,$(VT_INCLUDES)) -std=c99 -Wno-sign-compare -Wno-switch -c $<
$(VT_HARNESS): $(BUILD)/vt-harness.o $(VT_LIB)
	$(call link)
test-vterm: $(VT_HARNESS) $(VTERM)/t/run-test.pl
	python3 -B tests/vterm.py "$(BUILD)" "$(VTERM)"

# Patch only the build copies. Every consumer of VTermScreenCell must use
# the same private header, including the wrapper and all engine objects.
$(VT_DIR): | $(BUILD)
	mkdir -p $@
# vterm.h includes its key definitions by name. Keep the pair together so
# a caller's -iquote path cannot substitute a different key enumeration.
$(VT_DIR)/vterm_keycodes.h: $(VTERM)/include/vterm_keycodes.h | $(VT_DIR)
	$(produce) copy $<
$(VT_DIR)/vterm.h: $(VTERM)/include/vterm.h tools/vterm/vterm.h.patch | $(VT_DIR)/vterm_keycodes.h
	$(produce) patch $< tools/vterm/vterm.h.patch
$(addprefix $(VT_DIR)/,$(VT_CHANGED)): $(VT_DIR)/%: $(VTERM)/src/% tools/vterm/%.patch | $(VT_DIR)
	$(produce) patch $< tools/vterm/$*.patch
# Quoted includes search the source directory first. Keep all translation
# units beside the same private headers, including unmodified engine files.
$(addprefix $(VT_DIR)/,$(VT_COPIED)): $(VT_DIR)/%: $(VTERM)/src/% | $(VT_DIR)
	$(produce) copy $<
$(VTERM_OBJS): $(BUILD)/vt-%.o: $(VT_DIR)/%.c $(VT_DIR)/vterm.h $(VT_DIR)/vterm_internal.h | $(BUILD)
	$(call compile,$(VT_INCLUDES)) -std=c99 -c $<
$(VT_LIB): $(VTERM_OBJS) Makefile
	$(archive)
$(BUILD)/terminal.o: src/terminal.c $(VT_DIR)/vterm.h | $(BUILD)
	$(call C11,$(VT_INCLUDES)) -c $<
$(TERM_LIB): $(BUILD)/terminal.o Makefile
	$(archive)
$(BUILD)/test-terminal.o: tests/terminal.c | $(BUILD)
	$(COMPILE) -c $<
$(BUILD)/test-terminal: $(BUILD)/test-terminal.o $(TERM_LIB) $(VT_LIB)
	$(call link)

# The private engine is a development target only. Build its wrapper and
# allocation test against the same headers, separately from the SDK objects.
.PHONY: verify-fcmcpvterm fcmcpvterm test-fcmcpvterm
verify-fcmcpvterm:
	sh tools/fetch.sh flynncomm-llc/fcmcpvterm $(FCMCPVTERM_REV) $(FCMVT) $(call quote,$(FCMCPVTERM))
$(FCMVT)/include/vterm.h $(FCMVT)/include/vterm_keycodes.h $(FCMVT)/LICENSE $(FCMVT)/data/unicode/LICENSE \
    $(addprefix $(FCMVT)/src/,$(FCMVT_CHANGED) $(FCMVT_COPIED)): | verify-fcmcpvterm
	@test -f $@
$(FCMVT_DIR): | $(BUILD)
	mkdir -p $@
$(FCMVT_DIR)/vterm_keycodes.h: $(FCMVT)/include/vterm_keycodes.h | $(FCMVT_DIR)
	$(produce) copy $<
$(FCMVT_DIR)/vterm.h: $(FCMVT)/include/vterm.h tools/fcmcpvterm/vterm.h.patch | $(FCMVT_DIR)/vterm_keycodes.h
	$(produce) patch $< tools/fcmcpvterm/vterm.h.patch
$(addprefix $(FCMVT_DIR)/,$(FCMVT_CHANGED)): $(FCMVT_DIR)/%: $(FCMVT)/src/% tools/fcmcpvterm/%.patch | $(FCMVT_DIR)
	$(produce) patch $< tools/fcmcpvterm/$*.patch
$(addprefix $(FCMVT_DIR)/,$(FCMVT_COPIED)): $(FCMVT_DIR)/%: $(FCMVT)/src/% | $(FCMVT_DIR)
	$(produce) copy $<
$(FCMVT_OBJS): $(BUILD)/fcmvt-%.o: $(FCMVT_DIR)/%.c $(FCMVT_DIR)/vterm_internal.h $(FCMVT_DIR)/vterm.h | $(BUILD)
	$(call compile,$(FCMVT_INCLUDES)) -std=c99 $(FCMVT_FLAGS) -c $<
$(BUILD)/fcmvt-terminal.o: src/terminal.c $(FCMVT_DIR)/vterm.h | $(BUILD)
	$(call C11,$(FCMVT_INCLUDES)) $(FCMVT_FLAGS) -c $<
$(FCMVT_LIB): $(BUILD)/fcmvt-terminal.o $(FCMVT_OBJS) Makefile | $(BUILD)/fcmcpvterm.LICENSE $(BUILD)/unicode.LICENSE
	$(archive)
$(BUILD)/fcmcpvterm.LICENSE: $(FCMVT)/LICENSE | $(BUILD)
	$(produce) copy $<
$(BUILD)/unicode.LICENSE: $(FCMVT)/data/unicode/LICENSE | $(BUILD)
	$(produce) copy $<
$(BUILD)/test-allocation-fcmcpvterm.o: tests/allocation.c $(FCMVT_DIR)/vterm.h | $(BUILD)
	$(call C11,$(FCMVT_INCLUDES)) -I. $(FCMVT_FLAGS) -c $<
$(BUILD)/test-allocation-fcmcpvterm: $(BUILD)/test-allocation-fcmcpvterm.o $(FCMVT_LIB)
	$(call link)
$(BUILD)/test-terminal-fcmcpvterm: $(BUILD)/test-terminal.o $(FCMVT_LIB)
	$(call link)
test-fcmcpvterm: $(BUILD)/test-terminal-fcmcpvterm $(BUILD)/test-allocation-fcmcpvterm
	$< --fcmcpvterm
	$(BUILD)/test-allocation-fcmcpvterm
$(BUILD)/terminal-fcmcpvterm: $(CONSOLE) $(FCMVT_LIB) $(LIB) $(RAY)
	$(call link,$(PLATFORM_LIBS) $(FONT_LIBS))
COPY_OBJS := $(BUILD)/test-input.o $(BUILD)/input.o $(BUILD)/dashboard.o $(BUILD)/session.o $(GRID)
$(BUILD)/test-input-fcmcpvterm: $(COPY_OBJS) $(FCMVT_LIB) $(LIB) $(RAY)
	$(call link,$(PLATFORM_LIBS) $(FONT_LIBS))
fcmcpvterm: test-fcmcpvterm $(BUILD)/terminal-fcmcpvterm $(BUILD)/test-input-fcmcpvterm
	$(BUILD)/test-input-fcmcpvterm --copy-reflow

# Same verified sources, separate private ABI. Compile every translation unit
# that sees an engine header with the profile selected by its archive.
.PHONY: test-fcmcpvterm-compat fcmcpvterm-compat
$(COMPAT_OBJS): $(BUILD)/compat-%.o: $(FCMVT_DIR)/%.c $(FCMVT_DIR)/vterm_internal.h $(FCMVT_DIR)/vterm.h | $(BUILD)
	$(call compile,$(FCMVT_INCLUDES)) -std=c99 $(COMPAT_FLAGS) -c $<
$(BUILD)/compat-terminal.o: src/terminal.c $(FCMVT_DIR)/vterm.h | $(BUILD)
	$(call C11,$(FCMVT_INCLUDES)) $(COMPAT_FLAGS) -c $<
$(COMPAT_LIB): $(BUILD)/compat-terminal.o $(COMPAT_OBJS) Makefile | $(BUILD)/fcmcpvterm.LICENSE $(BUILD)/unicode.LICENSE
	$(archive)
$(BUILD)/test-allocation-fcmcpvterm-compat.o: tests/allocation.c $(FCMVT_DIR)/vterm.h | $(BUILD)
	$(call C11,$(FCMVT_INCLUDES)) -I. $(COMPAT_FLAGS) -c $<
$(BUILD)/test-allocation-fcmcpvterm-compat: $(BUILD)/test-allocation-fcmcpvterm-compat.o $(COMPAT_LIB)
	$(call link)
$(BUILD)/test-terminal-fcmcpvterm-compat: $(BUILD)/test-terminal.o $(COMPAT_LIB)
	$(call link)
test-fcmcpvterm-compat: $(BUILD)/test-terminal-fcmcpvterm-compat $(BUILD)/test-allocation-fcmcpvterm-compat
	$<
	$(BUILD)/test-allocation-fcmcpvterm-compat
$(BUILD)/test-input-fcmcpvterm-compat: $(COPY_OBJS) $(COMPAT_LIB) $(LIB) $(RAY)
	$(call link,$(PLATFORM_LIBS) $(FONT_LIBS))
$(BUILD)/terminal-fcmcpvterm-compat: $(CONSOLE) $(COMPAT_LIB) $(LIB) $(RAY)
	$(call link,$(PLATFORM_LIBS) $(FONT_LIBS))
$(BUILD)/btop-host-fcmcpvterm-compat: $(BUILD)/btop-host.o $(BUILD)/session.o $(BUILD)/display.o $(COMPAT_LIB)
	$(call link)
fcmcpvterm-compat: test-fcmcpvterm-compat $(BUILD)/terminal-fcmcpvterm-compat \
                  $(BUILD)/btop-host-fcmcpvterm-compat $(BUILD)/test-input-fcmcpvterm-compat
	$(BUILD)/test-input-fcmcpvterm-compat --copy-rows

.PHONY: compare-engines check-migration test-vterm-compat
# Both runs use the same upstream harness and the same shipping expectations.
$(BUILD)/compat-harness.o: $(BUILD)/vterm-tests/harness.c $(FCMVT_DIR)/vterm.h $(FCMVT_DIR)/vterm_internal.h | $(BUILD)
	$(call compile,$(FCMVT_INCLUDES)) -std=c99 $(COMPAT_FLAGS) -Wno-sign-compare -Wno-switch -c $<
$(BUILD)/vterm-t-harness-compat: $(BUILD)/compat-harness.o $(COMPAT_LIB)
	$(call link)
test-vterm-compat: $(BUILD)/vterm-t-harness-compat $(VTERM)/t/run-test.pl
	python3 -B tests/vterm.py "$(BUILD)" "$(VTERM)" --compat
$(BUILD)/parity.o: tests/parity.c $(VT_DIR)/vterm_internal.h $(VT_DIR)/vterm.h | $(BUILD)
	$(call C11,$(VT_INCLUDES)) -c $<
$(BUILD)/parity-compat.o: tests/parity.c $(FCMVT_DIR)/vterm_internal.h $(FCMVT_DIR)/vterm.h | $(BUILD)
	$(call C11,$(FCMVT_INCLUDES)) $(COMPAT_FLAGS) -c $<
$(BUILD)/parity: $(BUILD)/parity.o $(TERM_LIB) $(VT_LIB)
	$(call link)
$(BUILD)/parity-compat: $(BUILD)/parity-compat.o $(COMPAT_LIB)
	$(call link)
check-migration: test-vterm test-vterm-compat test-fcmcpvterm test-fcmcpvterm-compat \
                 $(BUILD)/parity $(BUILD)/parity-compat
compare-engines check-migration: $(BUILD)/test-terminal $(BUILD)/test-input \
                               $(BUILD)/test-terminal-fcmcpvterm $(BUILD)/test-input-fcmcpvterm \
                               $(BUILD)/test-terminal-fcmcpvterm-compat $(BUILD)/test-input-fcmcpvterm-compat
	python3 -B tests/compatibility.py $(BUILD) $(if $(filter check-migration,$@),--strict)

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
	$(COMPILE) -Iexamples -c $<
$(BUILD)/test-grid: $(BUILD)/test-grid.o $(BUILD)/dashboard.o $(GRID) $(TERM_LIB) $(VT_LIB) $(LIB) $(RAY)
	$(call link,$(PLATFORM_LIBS) $(FONT_LIBS))
$(BUILD)/session.o: examples/session.c | $(BUILD)
	$(COMPILE) -c $<
$(BUILD)/type.o: examples/type.c $(RAYLIB)/raylib.h | $(BUILD)
	$(COMPILE) -c $<
$(BUILD)/grid.o: examples/grid.c $(RAYLIB)/raylib.h | $(BUILD)
	$(COMPILE) -c $<
$(BUILD)/console.o: examples/console.c $(RAYLIB)/raylib.h | $(BUILD)
	$(COMPILE) -I$(RAYLIB)/external/glfw/include -c $<
$(BUILD)/window.o: examples/window.c $(RAYLIB)/raylib.h | $(BUILD)
	$(COMPILE) -I$(RAYLIB)/external/glfw/include -c $<
$(BUILD)/console_check.o: examples/console_check.c $(RAYLIB)/raylib.h | $(BUILD)
	$(COMPILE) -Iexamples -I$(RAYLIB)/external/glfw/include -c $<
$(BUILD)/input.o: examples/input.c $(RAYLIB)/raylib.h | $(BUILD)
	$(COMPILE) -I$(RAYLIB)/external/glfw/include -c $<
$(BUILD)/dashboard.o: examples/dashboard.c $(RAYLIB)/raylib.h | $(BUILD)
	$(COMPILE) -I$(RAYLIB)/external/glfw/include -c $<
$(BUILD)/fonts/%: assets/fonts/% | $(BUILD)
	mkdir -p $(dir $@)
	$(produce) copy $<
$(BUILD)/grid/%: assets/grid/% | $(BUILD)
	mkdir -p $(dir $@)
	$(produce) copy $<
$(BUILD)/libvterm.LICENSE: $(VTERM)/LICENSE | $(BUILD)
	$(produce) copy $<
$(BUILD)/clay.LICENSE: $(CLAY)/LICENSE.md | $(BUILD)
	$(produce) copy $<
$(BUILD)/raylib.LICENSE: $(RAYLIB)/../LICENSE | $(BUILD)
	$(produce) copy $<
$(BUILD)/glfw.LICENSE: $(RAYLIB)/external/glfw/LICENSE.md | $(BUILD)
	$(produce) copy $<
$(BUILD)/raylib-third-party.txt: tools/notices.py $(RAYLIB)/raylib.h | $(BUILD)
	$(produce) generate python3 -B $< $(RAYLIB)
$(BUILD)/LICENSE $(BUILD)/NOTICE.md: $(BUILD)/%: % | $(BUILD)
	$(produce) copy $<
$(BUILD)/terminal: $(CONSOLE) $(TERM_LIB) $(VT_LIB) $(LIB) $(RAY) $(BUILD)/libvterm.LICENSE
	$(call link,$(PLATFORM_LIBS) $(FONT_LIBS))

# The standalone SDK needs no example objects, private headers or runtime
# assets. Archive object files directly so ld can select just the APIs in use.
.PHONY: sdk new update package check-sdk
ifeq ($(shell uname -s),Darwin)
.PHONY: sdk-profile
sdk-profile: | public-headers
	@$(CC) -I$(PUBLIC) $(CPPFLAGS) $(CFLAGS) -std=c11 -ffreestanding -fsyntax-only tools/sdk_profile.c
$(SDK_LIB): $(CORE_OBJS) $(BUILD)/terminal.o $(VTERM_OBJS) $(RAY_OBJS) Makefile | sdk-profile
	$(produce) sdk-archive $(inputs) '$(filter %.o,$^)' $(AR)
sdk: $(SDK_LIB) $(NOTICES) $(BUILD)/libvterm.LICENSE $(RAYLIB)/raylib.h
	@python3 -B tools/sdk.py build $(BUILD) $(SDK_VERSION) "$(PLATFORM_LIBS)" "vterm.h $(VT_CHANGED)" $(CHECKOUTS)
else
sdk:
	@echo 'The desktop SDK currently requires macOS.' >&2; exit 1
endif
new update: sdk
	@python3 -B tools/sdk.py $@ $(BUILD) $(call quote,$(APP))
package: sdk
	@python3 -B tools/sdk.py package $(BUILD)
check-sdk: package display-kit
	@python3 -B tests/sdk.py $(BUILD)

# The model and public API tests never open a window. The macOS suite
# deliberately runs every window in sequence, even under parallel make.
HOST_TESTS := $(addprefix $(BUILD)/test-,consumer allocation)
WINDOW_TESTS := $(addprefix $(BUILD)/test-,input files live)
ifeq ($(shell uname -s),Darwin)
    HOST_TESTS += $(BUILD)/test-session
endif
$(addsuffix .o,$(HOST_TESTS) $(WINDOW_TESTS)): $(BUILD)/test-%.o: tests/%.c
	$(call COMPILE,$(VT_INCLUDES)) -I. -Iexamples -I$(RAYLIB)/external/glfw/include -c $<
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
	$(COMPILE) -fobjc-arc -Iexamples -I$(RAYLIB)/external/glfw/include -c $<
$(TEXT_TEST): $(TEXT_TEST).o $(BUILD)/input.o $(BUILD)/window.o $(BUILD)/dashboard.o $(BUILD)/session.o $(GRID) $(TERM_LIB) $(VT_LIB) $(LIB) $(RAY)
	$(call link,$(PLATFORM_LIBS) $(FONT_LIBS))
endif
$(BUILD)/test-workers.o: tests/workers.c $(RAYLIB)/raylib.h
	$(COMPILE) -I. -Iexamples -I$(RAYLIB)/external/glfw/include -c $<
$(BUILD)/test-workers: $(BUILD)/test-workers.o $(GRID) $(LIB) $(RAY)
	$(call link,$(PLATFORM_LIBS) $(FONT_LIBS))
$(BUILD)/live-session.o: examples/session.c | $(BUILD)
	$(COMPILE) -Dfcntl=live_fcntl -c $<
$(BUILD)/test-live: $(BUILD)/window.o $(BUILD)/console_check.o $(BUILD)/live-session.o
$(BUILD)/test-failures.o: tests/failures.c $(RAYLIB)/raylib.h
	$(COMPILE) -I. -Iexamples -I$(RAYLIB)/external/glfw/include -c $<
$(BUILD)/failure-window.o: examples/window.c $(RAYLIB)/raylib.h | $(BUILD)
	$(COMPILE) -I$(RAYLIB)/external/glfw/include -DGetTime=test_time -DWindowShouldClose=test_closing \
	    -DglfwWindowShouldClose=test_glfw_closing -DglfwWaitEventsTimeout=test_wake -c $<
$(BUILD)/test-failures: $(BUILD)/test-failures.o $(BUILD)/failure-window.o $(BUILD)/session.o $(filter-out %.o,$(GRID)) \
                        $(TERM_LIB) $(VT_LIB) $(LIB) $(RAY)
	$(call link,$(PLATFORM_LIBS) $(FONT_LIBS))
.PHONY: check check-desktop smoke-input smoke-live desktop-tests test-tools
test-tools:
	python3 -B tests/maintenance.py
check: test test-tools test-display test-canvas test-studio test-terminal test-vterm $(HOST_TESTS) $(BUILD)/test-clay-host
	$(BUILD)/test-consumer
	$(BUILD)/test-clay-host
	$(BUILD)/test-allocation
ifeq ($(shell uname -s),Darwin)
	$(BUILD)/test-session
	$(BUILD)/test-workers
	$(BUILD)/test-input --copy-rows
check: $(BUILD)/test-workers $(BUILD)/test-input
endif
desktop-tests: $(WINDOW_TESTS) $(TEXT_TEST) $(BUILD)/render-test $(BUILD)/preview $(BUILD)/terminal $(BUILD)/test-grid $(BUILD)/test-failures btop-host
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
	$< --ignore-hup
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
	$(CC) $(VT_INCLUDES) $(CPPFLAGS) $(CFLAGS) -fsyntax-only -std=c11 -Wall -Wextra -Werror \
	    -pedantic-errors -Wformat=2 -Wshadow -Wstrict-prototypes -Wmissing-prototypes \
	    -Wundef -Wcast-align -Wimplicit-int-conversion -Wimplicit-fallthrough \
	    -Wshorten-64-to-32 -Wdouble-promotion -Wfloat-conversion -Iinclude -Iexamples \
	    -isystem $(CLAY) -isystem $(RAYLIB) -isystem $(RAYLIB)/external/glfw/include \
	    src/layout.c src/row.c src/terminal.c src/surface.c src/display.c \
	    -Iexamples/observatory src/canvas.c src/stage.c examples/observatory/app.c \
	    $(addprefix examples/observatory/,$(OBSERVATORY_SOURCES)) \
	    tools/studio/worker.c tools/studio/starter.c tests/canvas.c tests/stage.c \
	    examples/*.c -Iexamples/display examples/display/demo.c examples/display/android/btop.c \
	    tests/display.c
	$(CC) $(CPPFLAGS) $(CFLAGS) -fsyntax-only -std=c11 -pedantic-errors \
	    -isystem $(CLAY) src/clay.c

$(OBJECTS) $(GENERATED): $(CONFIG)
$(OBJECTS): | public-headers
ifneq ($(wildcard $(CONFIG)),)
    -include $(wildcard $(OBJECTS:.o=.d))
    # Recover after interruption between publishing a product and its inputs.
    .PHONY: $(filter-out $(patsubst %.d,%.o,$(wildcard $(OBJECTS:.o=.d))),$(OBJECTS)) \
            $(filter-out $(patsubst %.inputs,%,$(wildcard $(addsuffix .inputs,$(LINKS)))),$(LINKS))
    # Backdated patches matter on every Make; 3.81 also misses same-second saves.
    NEWER := $(shell python3 -B tools/precise.py $(CONFIG) $(CLAY) $(RAYLIB) $(VTERM) $(FCMVT) $(PRODUCTS) || echo ERROR)
    ifneq ($(filter ERROR,$(NEWER)),)
        $(error Failed to check build dependencies)
    endif
    ifneq ($(strip $(NEWER)),)
        .PHONY: force-newer
        $(NEWER): force-newer
    endif
endif
endif # ordinary build goals

.PHONY: help doctor doctor-json
help:
	@printf '%s\n' \
	    'FCMCPUx $(SDK_VERSION) | macOS | make -j4 <target>' \
	    '  doctor          Check tools and cached sources offline (doctor-json for automation)' \
	    '  deps            Fetch missing pinned sources and verify all three' \
	    '  new APP=../demo Create a standalone app in a new directory (default: $(BUILD)/my-console)' \
	    '  update APP=...  Refresh only the managed fcmcpux/ directory' \
	    '  sdk             Build a relocatable SDK in $(BUILD)/sdk' \
	    '  package         Bundle SDK and starter as $(BUILD)/fcmcpux-sdk.tar.gz' \
	    '  check-sdk       Test the package outside the source tree, without a display' \
	    '  test-display    Check SPI, capture, overlays and S3 touch drawing offline' \
	    '  test-canvas     Check graphics, input, Observatory and Studio tiles offline' \
	    '  test-stage      Check contact routing and adaptive Inspect overlays offline' \
	    '  test-studio     Check live C rebuilds, inspection and replay without a device' \
	    '  test-tools      Check backup and gazetteer handling with offline fixtures' \
	    '  ./fcm dev       Start Studio with Observatory; ./fcm devices lists USB targets' \
	    '  demo-display    Save remote.ppm, capture.ppm, overlay.ppm and s3.ppm in $(BUILD)/' \
	    '  display-kit     Package the C11 display sources, board projects and Android sample' \
	    '  btop-host       Build the macOS USB monitor for the Android showcase' \
	    '  check strict    Run headless tests and strict compiler checks' \
	    '  run             Open Input Lab (no shell)' \
	    '  terminal        Start an interactive Bash session as your user' \
	    '  test-fcmcpvterm Test the pinned local fcmcpvterm engine without a window or PTY' \
	    '  fcmcpvterm      Test and build $(BUILD)/terminal-fcmcpvterm without launching it' \
	    '  fcmcpvterm-compat Test and build the fixed-row fcmcpvterm console and USB host' \
	    '  compare-engines Compare shipping, modern and compatibility profiles' \
	    '  check-migration Require the compatibility build to pass shipping tests' \
	    '  check-desktop   Run serial window and PTY tests on a focused 2x Mac'
doctor doctor-json:
	@python3 -B tools/doctor.py $@ $(call quote,$(CC)) $(call quote,$(AR)) $(CHECKOUTS)
