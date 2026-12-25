# Blacksmith SDK — Out-of-Tree Patron & Host Build Fragment
#
# Include this file from any independent Patron repository to compile and pack
# a Mach-O MH_BUNDLE `<name>.patron` strictly against an installed Blacksmith
# SDK (zero access to Blacksmith's source repository required):
#
#   BLACKSMITH_SDK ?= $(HOME)/Library/Application Support/Blacksmith/SDK
#   _BS_SP := $(subst ,, )
#   include $(subst $(_BS_SP),\$(_BS_SP),$(BLACKSMITH_SDK))/share/blacksmith-sdk.mk

_BS_EMPTY        :=
_BS_SPACE        := $(_BS_EMPTY) $(_BS_EMPTY)
bs_sdk_esc        = $(subst $(_BS_SPACE),\$(_BS_SPACE),$(1))

BLACKSMITH_SDK   ?= $(HOME)/Library/Application Support/Blacksmith/SDK
BS_SDK_INCDIR    := $(BLACKSMITH_SDK)/include
BS_SDK_LIBDIR    := $(BLACKSMITH_SDK)/lib
BS_SDK_LIBDIR_ABS := $(shell cd "$(BS_SDK_LIBDIR)" 2>/dev/null && pwd -P || printf '%s' "$(BS_SDK_LIBDIR)")
BS_SDK_SHAREDIR  := $(BLACKSMITH_SDK)/share
BS_SDK_BINDIR    := $(BLACKSMITH_SDK)/bin
BS_SDK_VERSION   := $(shell awk '$$2=="BS_VER_STRING"{print $$3}' "$(BS_SDK_INCDIR)/bs_abi_version.h" 2>/dev/null | tr -d '"')
BS_SDK_ABI_GEN   := $(shell awk '$$2=="BS_ABI_GEN"{print $$3}' "$(BS_SDK_INCDIR)/bs_abi_version.h" 2>/dev/null | tr -d 'uU')
BS_PATRON_MIN_SDK := $(or $(PATRON_MIN_SDK),$(shell awk -F'"' '/"min_sdk_version"/{print $$4; exit}' blacksmith-source.json 2>/dev/null),$(BS_SDK_VERSION))

BS_SDK_HOST_LIB       := $(BS_SDK_LIBDIR)/blacksmith.bsmith
BS_SDK_KH_LIB         := $(BS_SDK_LIBDIR)/blacksmith_vk_khronos.bsmith
BS_SDK_BELLOWS_LIB    := $(BS_SDK_LIBDIR)/libbs_bellows.a
BS_SDK_ENTRY_C        := $(BS_SDK_SHAREDIR)/p_plugin_entry.c
BS_SDK_ENTRY_EXP      := $(BS_SDK_SHAREDIR)/p_plugin_entry.exp
BS_SDK_PACK           := $(BS_SDK_BINDIR)/bs-patron-pack
BS_SDK_WINEGEN        := $(BS_SDK_BINDIR)/bs-patron-winegen
BS_SDK_SOURCE_AUDIT   := $(BS_SDK_BINDIR)/bs-source-audit
BS_SDK_WINE_INCDIR    := $(BS_SDK_SHAREDIR)/wine
BS_SDK_WINE_BRIDGE_C  := $(BS_SDK_WINE_INCDIR)/bs_wine_patron_bridge.c
BS_SDK_WINE_DISPLAY_C := $(BS_SDK_WINE_INCDIR)/bs_wine_patron_display.c

# Space-escaped Make prerequisite paths (safe when BLACKSMITH_SDK contains spaces)
BS_SDK_HOST_LIB_MK      := $(call bs_sdk_esc,$(BS_SDK_HOST_LIB))
BS_SDK_KH_LIB_MK        := $(call bs_sdk_esc,$(BS_SDK_KH_LIB))
BS_SDK_BELLOWS_LIB_MK   := $(call bs_sdk_esc,$(BS_SDK_BELLOWS_LIB))
BS_SDK_ENTRY_C_MK       := $(call bs_sdk_esc,$(BS_SDK_ENTRY_C))
BS_SDK_WINE_BRIDGE_C_MK  := $(call bs_sdk_esc,$(BS_SDK_WINE_BRIDGE_C))
BS_SDK_WINE_DISPLAY_C_MK := $(call bs_sdk_esc,$(BS_SDK_WINE_DISPLAY_C))

BS_CC            ?= clang
BS_CXX           ?= clang++

# Optional Win32 / ARM64EC / i386 PE cross-compilers (for Patron Wine bridges)
BS_HOMEBREW_PREFIX ?= $(or $(shell brew --prefix 2>/dev/null),/opt/homebrew)
BS_LLVM_MINGW_BIN  ?= $(or $(LLVM_MINGW_BIN),$(shell for d in \
	"$(HOME)/Library/Application Support/Blacksmith/Cache/wine-build/llvm-mingw/bin" \
	"$(BLACKSMITH_SDK)/../../../deps"/llvm-mingw-*/llvm-mingw-*/bin \
	"$(HOME)/Blacksmith/deps"/llvm-mingw-*/llvm-mingw-*/bin \
	"$(BS_HOMEBREW_PREFIX)/opt/llvm-mingw/bin" \
	/opt/llvm-mingw/bin; do \
	[ -x "$$d/arm64ec-w64-mingw32-gcc" ] && { printf '%s' "$$d"; break; }; done))
BS_PE_EC_CC        ?= $(shell if [ -n "$(BS_LLVM_MINGW_BIN)" ] && [ -x "$(BS_LLVM_MINGW_BIN)/arm64ec-w64-mingw32-gcc" ]; then printf '%s/arm64ec-w64-mingw32-gcc' "$(BS_LLVM_MINGW_BIN)"; else command -v arm64ec-w64-mingw32-gcc 2>/dev/null; fi)
BS_PE_X64_CC       ?= $(shell command -v x86_64-w64-mingw32-gcc 2>/dev/null || { [ -x "$(BS_HOMEBREW_PREFIX)/bin/x86_64-w64-mingw32-gcc" ] && printf '%s/bin/x86_64-w64-mingw32-gcc' "$(BS_HOMEBREW_PREFIX)"; } || { [ -n "$(BS_LLVM_MINGW_BIN)" ] && [ -x "$(BS_LLVM_MINGW_BIN)/x86_64-w64-mingw32-gcc" ] && printf '%s/x86_64-w64-mingw32-gcc' "$(BS_LLVM_MINGW_BIN)"; })
BS_PE_I386_CC      ?= $(shell if [ -n "$(BS_LLVM_MINGW_BIN)" ] && [ -x "$(BS_LLVM_MINGW_BIN)/i686-w64-mingw32-gcc" ]; then printf '%s/i686-w64-mingw32-gcc' "$(BS_LLVM_MINGW_BIN)"; else command -v i686-w64-mingw32-gcc 2>/dev/null; fi)
BS_PE_CFLAGS       := -O2 -std=c23 -fno-builtin -Wall -Wextra -Werror -I"$(BS_SDK_WINE_INCDIR)" -I"$(BS_SDK_INCDIR)"
BS_PE_EC_LDFLAGS   := -shared -Wl,-e,DllMain
BS_PE_X64_LDFLAGS  := -shared
BS_PE_I386_LDFLAGS := -shared -Wl,--enable-stdcall-fixup -Wl,--kill-at

BS_PATRON_INCFLAGS := -I"$(BS_SDK_INCDIR)"
BS_PATRON_CFLAGS   := -arch arm64 -O2 -std=c23 -fno-builtin -fPIC -fvisibility=hidden -Wall -Wextra -Werror $(BS_PATRON_INCFLAGS)
BS_PATRON_CXXFLAGS := -arch arm64 -O2 -std=c++20 -fno-builtin -fPIC -fvisibility=hidden -Wall -Wextra -Werror $(BS_PATRON_INCFLAGS)
BS_PATRON_RPATHS   := \
	-Wl,-rpath,@loader_path/../../../.. \
	-Wl,-rpath,@loader_path/../../../../Runtime/bin \
	-Wl,-rpath,@loader_path/../../../../runtime/bin \
	-Wl,-rpath,@loader_path/../../../../SDK/lib \
	-Wl,-rpath,@loader_path/../../../../bin \
	-Wl,-rpath,@loader_path/../../../../Blacksmith.app/Contents/Resources/runtime/bin
BS_PATRON_LDFLAGS  := -arch arm64 -bundle "-Wl,-exported_symbols_list,$(BS_SDK_ENTRY_EXP)" $(BS_PATRON_RPATHS) $(BS_PATRON_EXTRA_RPATH)

BS_HOST_CFLAGS     := -arch arm64 -O2 -std=c23 -Wall -Wextra -Werror $(BS_PATRON_INCFLAGS)
BS_HOST_LDFLAGS    := -arch arm64 "$(BS_SDK_HOST_LIB)" "-Wl,-rpath,$(BS_SDK_LIBDIR_ABS)"
