include fcmcpux/fcmcpux.mk

CFLAGS ?= -O2
CONTENTS := build/Console.app/Contents

.PHONY: all verify check run smoke bundle
all: verify
	@mkdir -p build
	$(CC) $(CPPFLAGS) $(FCMCPUX_CPPFLAGS) $(CFLAGS) -std=c11 -Wall -Wextra \
	    main.c $(LDFLAGS) $(FCMCPUX_LIBS) -o build/console

verify:
	@cd fcmcpux && shasum -a 256 --check --quiet SHA256SUMS

check: all
	@build/console --check

run: all
	@build/console

smoke: all
	@build/console --smoke

bundle: check
	@mkdir -p $(CONTENTS)/MacOS $(CONTENTS)/Resources/licenses
	@cp build/console $(CONTENTS)/MacOS/
	@cp Info.plist $(CONTENTS)/
	@cp fcmcpux/licenses/* $(CONTENTS)/Resources/licenses/
	@codesign --force --sign - build/Console.app
	@codesign --verify --strict build/Console.app
	@echo 'Local app: build/Console.app'
