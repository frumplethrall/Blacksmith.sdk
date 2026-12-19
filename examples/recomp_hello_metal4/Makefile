SDK_DIR      ?= $(or $(BLACKSMITH_SDK),$(if $(wildcard ../../lib/blacksmith.bsmith),../..,$(if $(wildcard ../../build/sdk/lib/blacksmith.bsmith),../../build/sdk,$(HOME)/Library/Application Support/Blacksmith/SDK)))
SDK_LIBDIR   := $(shell cd "$(SDK_DIR)/lib" 2>/dev/null && pwd -P || printf '%s/lib' "$(SDK_DIR)")
CC           := clang
CXX          := clang++
LOADER_RPATH := $(if $(filter /%,$(SDK_DIR)),,"-Wl,-rpath,@loader_path/$(SDK_DIR)/lib")

all: recomp_hello.bsmith recomp_hello_host

recomp_hello.bsmith: recomp_plugin.cpp
	$(CXX) -arch arm64 -O2 -std=c++20 -Wall -Wextra -Werror -dynamiclib \
		-Wl,-install_name,@rpath/recomp_hello.bsmith \
		-I"$(SDK_DIR)/include" "$(SDK_DIR)/lib/blacksmith.bsmith" \
		$(LOADER_RPATH) "-Wl,-rpath,$(SDK_LIBDIR)" \
		$< -o $@
	@codesign --force --sign - $@ >/dev/null 2>&1

recomp_hello_host: host_main.c
	$(CC) -arch arm64 -O2 -std=c23 -Wall -Wextra -Werror \
		-I"$(SDK_DIR)/include" "$(SDK_DIR)/lib/blacksmith.bsmith" \
		"-Wl,-rpath,$(SDK_LIBDIR)" \
		$< -o $@

run: all
	MTL_DEBUG_LAYER=1 ./recomp_hello_host ./recomp_hello.bsmith

clean:
	rm -f recomp_hello.bsmith librecomp_hello.dylib recomp_hello_host

.PHONY: all run clean
