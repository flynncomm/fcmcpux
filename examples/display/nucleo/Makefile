# External STM32CubeF7 checkout. Only CMSIS headers, startup and SystemInit.
ROOT := ../../..
CMSIS := $(CUBE)/Drivers/CMSIS
DEVICE := $(CMSIS)/Device/ST/STM32F7xx
TEMPLATES := $(DEVICE)/Source/Templates
PREFIX ?= arm-none-eabi-
FLAGS := -mcpu=cortex-m7 -mthumb -Os -g -std=c11 -DSTM32F746xx -Wall -Wextra -Werror \
         -ffunction-sections -fdata-sections -I.. -I$(ROOT)/include
remote := FCM_DISPLAY_REMOTE
capture := FCM_DISPLAY_CAPTURE
both := (FCM_DISPLAY_REMOTE|FCM_DISPLAY_CAPTURE)

.DELETE_ON_ERROR:
.PHONY: all remote capture both
all: remote capture both
remote capture both: %: build/%.elf
build/%.elf: main.c ../pattern.h $(ROOT)/src/display.c $(ROOT)/include/fcmcpux_display.h memory.ld FORCE
	@test -f "$(TEMPLATES)/gcc/startup_stm32f746xx.s" || \
	    { echo 'Set CUBE=/path/to/STM32CubeF7 with its CMSIS device submodule.' >&2; exit 1; }
	@mkdir -p build
	$(PREFIX)gcc $(FLAGS) -DFCM_INPUT='$($*)' -isystem "$(CMSIS)/Include" -isystem "$(DEVICE)/Include" \
	    "$(TEMPLATES)/gcc/startup_stm32f746xx.s" "$(TEMPLATES)/system_stm32f7xx.c" \
	    main.c $(ROOT)/src/display.c -nostartfiles -l:crti.o -l:crtn.o \
	    -Wl,--gc-sections -Tmemory.ld -o $@
	$(PREFIX)size $@

# Recheck the external SDK and compiler selection on every build.
.PHONY: FORCE
FORCE:
