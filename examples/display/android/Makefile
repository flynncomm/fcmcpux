ROOT := ../../..
FLAGS := -std=c11 -O2 -Wall -Wextra -Werror -I$(ROOT)/include -I..
RENDERER := $(ROOT)/src/display.c
BOX2D := 3.1.1
BOX2D_SHA := fb6ef914b50f4312d7d921a600eabc12318bb3c55a0b8c0b90608fa4488ef2e4
ENGINE_REV := e257a09527062bfb986b6e5e0780839b6cbd5b71
ENGINE_SHA := 69e3355b11741cdfde5bcbb5bc1af45f115648010baa3c4af06e1fb3ef218f7b

.DELETE_ON_ERROR:
.PHONY: apk showcase observatory host check check-physics check-release freedoom-host
apk:
	python3 -B apk.py

showcase:
	python3 -B apk.py showcase $(BOX2D) $(BOX2D_SHA)

observatory:
	python3 -B apk.py observatory

check-release:
	python3 -B apk.py check-release

check-physics:
	python3 -B apk.py check-physics $(BOX2D) $(BOX2D_SHA)

freedoom-host:
	python3 -B engine.py $(ENGINE_REV) $(ENGINE_SHA)

host: build/host
build/host: host.c net.h batch.h scenes.h ../pattern.h $(RENDERER) $(ROOT)/include/fcmcpux_display.h
	@mkdir -p build
	$(CC) $(FLAGS) host.c $(RENDERER) -lm -o $@

check: host
	$(CC) $(FLAGS) check.c panel.c monitor.c game.c $(RENDERER) -lm -o build/check
	build/check
