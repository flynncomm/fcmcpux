include fcmcpux/fcmcpux.mk

CFLAGS ?= -O2
MACOSX_DEPLOYMENT_TARGET ?= $(FCMCPUX_MINIMUM_MACOS)
export MACOSX_DEPLOYMENT_TARGET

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
	@set -eu; \
	stage=$$(mktemp -d build/.bundle.XXXXXXXX); \
	trap 'if [ ! -e "$$stage/previous" ]; then rm -rf "$$stage"; fi' EXIT; \
	app="$$stage/Console.app"; contents="$$app/Contents"; \
	mkdir -p "$$contents/MacOS" "$$contents/Resources/licenses"; \
	cp build/console "$$contents/MacOS/"; \
	cp Info.plist "$$contents/"; \
	cp fcmcpux/licenses/* "$$contents/Resources/licenses/"; \
	diff -rq fcmcpux/licenses "$$contents/Resources/licenses"; \
	codesign --force --sign - "$$app"; \
	codesign --verify --strict "$$app"; \
	test ! -L build/Console.app; \
	if [ -e build/Console.app ]; then mv build/Console.app "$$stage/previous"; fi; \
	if ! mv "$$app" build/Console.app; then \
	    if [ -e "$$stage/previous" ]; then mv "$$stage/previous" build/Console.app; fi; \
	    exit 1; \
	fi; \
	rm -rf "$$stage/previous"
	@echo 'Local app: build/Console.app'
