HOSTCC ?= cc
CROSS ?= m68k-cbm-sysv4-
HOSTFLAGS ?= -std=gnu99 -Wall -Wextra -O2
TESTS = test-map test-txcache test-ioctl test-delta
.PHONY: check-sources test sanitize module userland
check-sources:
	python3 tests/verify-test-source.py
build/tests/%: tests/%.c module/zz9000ethuser.h tools/zzerrdelta.h Makefile
	mkdir -p build/tests
	$(HOSTCC) $(HOSTFLAGS) -I. -Imodule -Itools $< -o $@
test: check-sources $(addprefix build/tests/,$(TESTS))
	@set -e; for t in $(TESTS); do ./build/tests/$$t; done
sanitize: check-sources
	mkdir -p build/sanitize
	@set -e; for t in $(TESTS); do $(HOSTCC) -std=gnu99 -O1 -g -fsanitize=address,undefined -fno-omit-frame-pointer -I. -Imodule -Itools tests/$$t.c -o build/sanitize/$$t; ASAN_OPTIONS=detect_leaks=1 ./build/sanitize/$$t; done
module:
	@test -n "$(KIT)" || { echo 'Set KIT to the matching generated k46 DLM kit'; exit 2; }
	$(MAKE) -C module KIT="$(KIT)"
userland:
	mkdir -p build/tools
	$(CROSS)gcc -m68020 -O2 -Imodule tools/zzd.c -o build/tools/zzd
	$(CROSS)gcc -m68020 -O2 -Imodule -Itools tools/zzarp.c -o build/tools/zzarp-v3
	$(CROSS)gcc -m68020 -O2 -I. tools/zzwire.c -o build/tools/zzwire
	$(CROSS)gcc -m68020 -O2 -Itools tools/zzsha.c tools/sha256.c -o build/tools/zzsha
