SDK_DIR      ?= $(or $(BLACKSMITH_SDK),$(if $(wildcard ../../lib/blacksmith.bsmith),../..,$(if $(wildcard ../../build/sdk/lib/blacksmith.bsmith),../../build/sdk,$(HOME)/Library/Application Support/Blacksmith/SDK)))
SDK_LIBDIR   := $(shell cd "$(SDK_DIR)/lib" 2>/dev/null && pwd -P || printf '%s/lib' "$(SDK_DIR)")
CC           := clang
LOADER_RPATH := $(if $(filter /%,$(SDK_DIR)),,"-Wl,-rpath,@loader_path/$(SDK_DIR)/lib")

all: present_hybrid.bsmith present_hybrid_demo

present_hybrid.bsmith: present_hybrid_plugin.c bs_present_hybrid.h
	$(CC) -arch arm64 -O2 -std=c23 -Wall -Wextra -Werror -dynamiclib \
		-Wl,-install_name,@rpath/present_hybrid.bsmith \
		-I. -I"$(SDK_DIR)/include" "$(SDK_DIR)/lib/blacksmith.bsmith" \
		$(LOADER_RPATH) "-Wl,-rpath,$(SDK_LIBDIR)" \
		present_hybrid_plugin.c -o $@
	@codesign --force --sign - $@ >/dev/null 2>&1

present_hybrid_demo: demo_host.c bs_present_hybrid.h
	$(CC) -arch arm64 -O2 -std=c23 -Wall -Wextra -Werror \
		-I. -I"$(SDK_DIR)/include" "$(SDK_DIR)/lib/blacksmith.bsmith" -lm \
		"-Wl,-rpath,$(SDK_LIBDIR)" \
		demo_host.c -o $@

run: all
	MTL_DEBUG_LAYER=1 ./present_hybrid_demo --headless ./present_hybrid.bsmith

run-display2: all
	MTL_DEBUG_LAYER=1 ./present_hybrid_demo --phase-test --display 2 ./present_hybrid.bsmith

clean:
	rm -f present_hybrid.bsmith libpresent_hybrid.dylib present_hybrid_demo

.PHONY: all run run-display2 clean
