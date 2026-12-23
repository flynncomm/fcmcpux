CC ?= cc
CFLAGS ?= -O2
BUILD ?= build

# Fetch exact revisions into a project-local checkout. No system installation.
CLAY_REV := e6cc36941ab2af5d81107617039d6f527a1c660b
RAYLIB_REV := 02566453880e06bec97f5b8160fa6fe1e98397ca
CLAY := .deps/clay-$(CLAY_REV)
RAYLIB := .deps/raylib-$(RAYLIB_REV)/src
COMPILE = $(CC) $(CPPFLAGS) $(CFLAGS) -std=c11 -Wall -Wextra -Iinclude \
          -isystem $(CLAY) -isystem $(RAYLIB) -MMD -MP
LIB := $(BUILD)/libfcmcpux.a
RAY := $(BUILD)/libraylib.a

ifeq ($(shell uname -s),Darwin)
    PLATFORM_LIBS := -framework OpenGL -framework Cocoa -framework IOKit \
                     -framework CoreAudio -framework CoreVideo -framework QuartzCore
else
    PLATFORM_LIBS := -lGL -lpthread -ldl -lrt -lX11 -lm
endif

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

$(CLAY)/clay.h:
	sh tools/fetch.sh nicbarker/clay $(CLAY_REV) $(CLAY)
$(RAYLIB)/raylib.h:
	sh tools/fetch.sh raysan5/raylib $(RAYLIB_REV) $(dir $(RAYLIB))

$(BUILD):
	mkdir -p $@

$(RAY): $(RAYLIB)/raylib.h | $(BUILD)
	$(MAKE) -C $(RAYLIB) RAYLIB_RELEASE_PATH="$(abspath $(BUILD))" raylib

$(BUILD)/layout.o: src/layout.c $(CLAY)/clay.h | $(BUILD)
	$(COMPILE) -c $< -o $@
$(BUILD)/row.o: src/row.c | $(BUILD)
	$(COMPILE) -c $< -o $@
$(BUILD)/row-portable.o: src/row.c | $(BUILD)
	$(COMPILE) -DFCM_NO_NEON -c $< -o $@
$(BUILD)/surface.o: src/surface.c $(RAYLIB)/raylib.h | $(BUILD)
	$(COMPILE) -c $< -o $@
# Keep Apple's ar from stamping the archive with local times and user IDs.
$(LIB): $(BUILD)/layout.o $(BUILD)/row.o $(BUILD)/surface.o Makefile
	ZERO_AR_DATE=1 $(AR) rcs $@ $(filter %.o,$^)

$(BUILD)/preview.o: examples/preview.c $(RAYLIB)/raylib.h | $(BUILD)
	$(COMPILE) -c $< -o $@
$(BUILD)/preview: $(BUILD)/preview.o $(LIB) $(RAY)
	$(CC) $(CFLAGS) $(LDFLAGS) $^ $(PLATFORM_LIBS) -o $@
$(BUILD)/render-test.o: tests/render.c $(RAYLIB)/raylib.h | $(BUILD)
	$(COMPILE) -c $< -o $@
$(BUILD)/render-test: $(BUILD)/render-test.o $(LIB) $(RAY)
	$(CC) $(CFLAGS) $(LDFLAGS) $^ $(PLATFORM_LIBS) -o $@

$(BUILD)/test.o: tests/test.c | $(BUILD)
	$(COMPILE) -c $< -o $@
$(BUILD)/test: $(BUILD)/test.o $(BUILD)/layout.o $(BUILD)/row.o
	$(CC) $(CFLAGS) $(LDFLAGS) $^ -lm -o $@
$(BUILD)/test-portable: $(BUILD)/test.o $(BUILD)/layout.o $(BUILD)/row-portable.o
	$(CC) $(CFLAGS) $(LDFLAGS) $^ -lm -o $@
$(BUILD)/benchmark.o: tests/benchmark.c | $(BUILD)
	$(COMPILE) -c $< -o $@
$(BUILD)/benchmark: $(BUILD)/benchmark.o $(BUILD)/row.o
	$(CC) $(CFLAGS) $(LDFLAGS) $^ -o $@
$(BUILD)/benchmark-portable: $(BUILD)/benchmark.o $(BUILD)/row-portable.o
	$(CC) $(CFLAGS) $(LDFLAGS) $^ -o $@

-include $(wildcard $(BUILD)/*.d)
