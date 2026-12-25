ROOT := ../../..
PREFIX ?= xtensa-esp32s3-elf-
ESPTOOL ?= esptool
FLAGS := -std=c11 -Os -g -Wall -Wextra -Werror -Wshadow -Wconversion \
         -Wmissing-prototypes -ffreestanding -nostdlib \
         -mabi=call0 -mtext-section-literals -mserialize-volatile \
         -ffunction-sections -fdata-sections -I$(ROOT)/include
COMMON := start.S main.c $(ROOT)/src/display.c

.DELETE_ON_ERROR:
.PHONY: probe panel all FORCE
probe: build/probe.bin
panel: build/panel.bin
all: probe panel

# The default image has no panel driver. Building never opens a port.
build/panel.elf: panel.c
build/panel.elf: S3_DRIVER := -DS3_PANEL panel.c
build/probe.elf build/panel.elf: $(COMMON) board.h scene.h memory.ld \
                                $(ROOT)/include/fcmcpux_display.h FORCE
	@mkdir -p build
	$(PREFIX)gcc $(FLAGS) $(COMMON) $(S3_DRIVER) -Tmemory.ld -Wl,--gc-sections -o $@
	$(PREFIX)size $@
build/%.bin: build/%.elf
	$(ESPTOOL) --chip esp32s3 elf2image -o $@ $<
