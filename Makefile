# BlacksmithSDK/Makefile (frumplethrall/Blacksmith.sdk)
# Standalone C23/C++20 Blacksmith SDK packager, auditor, installer & release builder.
# Consumes strictly a pre-built Forge SDK payload (`FORGE_PAYLOAD`, produced by
# `make sdk-payload` in frumplethrall/Blacksmith.forge or downloaded from a Forge release).

FORGE_PAYLOAD ?= ../Blacksmith/build/sdk-payload
SDK_PREFIX    ?= $(HOME)/Library/Application Support/Blacksmith/SDK
RELEASE_DIR   ?= $(abspath $(CURDIR)/..)/Release Build

BUILD         := build
SDK_DIR       := $(BUILD)/sdk
TARBALL_DIR   := $(BUILD)/release

ifneq ($(MAKECMDGOALS),clean)
ifeq ($(wildcard $(FORGE_PAYLOAD)/include/bs_abi_version.h),)
$(error Missing Forge SDK payload at $(FORGE_PAYLOAD) — run 'make -C ../Blacksmith sdk-payload' or pass FORGE_PAYLOAD=/path/to/sdk-payload)
endif
endif

SDK_VER := $(shell awk '$$2=="BS_VER_STRING"{print $$3}' "$(FORGE_PAYLOAD)/include/bs_abi_version.h" 2>/dev/null | tr -d '"')

.PHONY: all sdk audit test install release clean

all: sdk

sdk: $(FORGE_PAYLOAD)/include/bs_abi_version.h $(FORGE_PAYLOAD)/lib/blacksmith.bsmith \
     share/blacksmith-sdk.mk share/blacksmith-sdk.pc.in share/p_plugin_entry.c share/p_plugin_entry.exp \
     share/patron.test.template \
     share/wine/bs_wine_patron_bridge.h share/wine/bs_wine_patron_bridge.c \
     share/wine/bs_wine_patron_display.h share/wine/bs_wine_patron_display.c \
     bin/bs-patron-pack bin/bs-patron-winegen LICENSE $(wildcard docs/*.md)
	@rm -rf "$(SDK_DIR)"
	@mkdir -p "$(SDK_DIR)/include" "$(SDK_DIR)/lib/pkgconfig" "$(SDK_DIR)/share/wine" \
	          "$(SDK_DIR)/bin" "$(SDK_DIR)/docs" "$(SDK_DIR)/examples"
	@cp -R "$(FORGE_PAYLOAD)/include/." "$(SDK_DIR)/include/"
	@cp "$(FORGE_PAYLOAD)/lib/blacksmith.bsmith" \
	    "$(FORGE_PAYLOAD)/lib/libbs_bellows.a" \
	    "$(FORGE_PAYLOAD)/lib/blacksmith_vk_khronos.bsmith" "$(SDK_DIR)/lib/"
	@codesign --force --sign - \
	    "$(SDK_DIR)/lib/blacksmith.bsmith" \
	    "$(SDK_DIR)/lib/blacksmith_vk_khronos.bsmith" >/dev/null 2>&1
	@cp share/p_plugin_entry.c share/p_plugin_entry.exp share/blacksmith-sdk.mk \
	    share/patron.test.template \
	    "$(FORGE_PAYLOAD)/share/patrons.conf" "$(SDK_DIR)/share/"
	@cp share/wine/bs_wine_patron_bridge.h share/wine/bs_wine_patron_bridge.c \
	    share/wine/bs_wine_patron_display.h share/wine/bs_wine_patron_display.c "$(SDK_DIR)/share/wine/"
	@cp bin/bs-patron-pack bin/bs-patron-winegen "$(FORGE_PAYLOAD)/bin/bs-source-audit" "$(SDK_DIR)/bin/"
	@chmod +x "$(SDK_DIR)/bin/bs-patron-pack" "$(SDK_DIR)/bin/bs-patron-winegen" "$(SDK_DIR)/bin/bs-source-audit"
	@sed -e 's|@PREFIX@|$(CURDIR)/$(SDK_DIR)|g' -e 's|@VERSION@|$(SDK_VER)|g' \
	    share/blacksmith-sdk.pc.in > "$(SDK_DIR)/lib/pkgconfig/blacksmith-sdk.pc"
	@cp docs/*.md "$(SDK_DIR)/docs/"
	@cp -R examples/. "$(SDK_DIR)/examples/"
	@cp LICENSE "$(SDK_DIR)/LICENSE"
	@if [ -f "$(FORGE_PAYLOAD)/LICENSE" ]; then cp "$(FORGE_PAYLOAD)/LICENSE" "$(SDK_DIR)/FORGE_LICENSE.txt"; fi
	@if [ -f "$(FORGE_PAYLOAD)/NOTICE" ]; then cp "$(FORGE_PAYLOAD)/NOTICE" "$(SDK_DIR)/FORGE_NOTICE.txt"; fi
	@printf '%s\n' "$(SDK_VER)" > "$(SDK_DIR)/VERSION"
	@find "$(SDK_DIR)" -name '.DS_Store' -delete
	@echo "[OK] Packaged standalone Blacksmith SDK $(SDK_VER) -> $(SDK_DIR)/"

audit: sdk
	@python3 scripts/audit_sdk.py --self-test
	@python3 scripts/audit_sdk.py $(if $(AUDIT_NO_GPU),--no-gpu,)
	@python3 "$(SDK_DIR)/bin/bs-source-audit" --check-source blacksmith-source.json --version-header "$(SDK_DIR)/include/bs_abi_version.h"

test: audit

install: audit
	@mkdir -p "$(DESTDIR)$(SDK_PREFIX)"
	@rm -rf "$(DESTDIR)$(SDK_PREFIX)/include" "$(DESTDIR)$(SDK_PREFIX)/lib" \
	        "$(DESTDIR)$(SDK_PREFIX)/share" "$(DESTDIR)$(SDK_PREFIX)/bin" \
	        "$(DESTDIR)$(SDK_PREFIX)/docs" "$(DESTDIR)$(SDK_PREFIX)/examples" \
	        "$(DESTDIR)$(SDK_PREFIX)/LICENSE" "$(DESTDIR)$(SDK_PREFIX)/FORGE_LICENSE.txt" \
	        "$(DESTDIR)$(SDK_PREFIX)/FORGE_NOTICE.txt" "$(DESTDIR)$(SDK_PREFIX)/VERSION"
	@cp -R "$(SDK_DIR)/." "$(DESTDIR)$(SDK_PREFIX)/"
	@sed -e 's|@PREFIX@|$(SDK_PREFIX)|g' -e 's|@VERSION@|$(SDK_VER)|g' \
	    share/blacksmith-sdk.pc.in > "$(DESTDIR)$(SDK_PREFIX)/lib/pkgconfig/blacksmith-sdk.pc"
	@chmod +x "$(DESTDIR)$(SDK_PREFIX)/bin/bs-patron-pack" \
	          "$(DESTDIR)$(SDK_PREFIX)/bin/bs-patron-winegen" \
	          "$(DESTDIR)$(SDK_PREFIX)/bin/bs-source-audit"
	@echo "[OK] Installed standalone Blacksmith SDK $(SDK_VER) -> $(DESTDIR)$(SDK_PREFIX)/"

release: audit
	@mkdir -p "$(TARBALL_DIR)" "$(RELEASE_DIR)/SDK"
	@rm -rf "$(RELEASE_DIR)/SDK/include" "$(RELEASE_DIR)/SDK/lib" \
	        "$(RELEASE_DIR)/SDK/share" "$(RELEASE_DIR)/SDK/bin" \
	        "$(RELEASE_DIR)/SDK/docs" "$(RELEASE_DIR)/SDK/examples" \
	        "$(RELEASE_DIR)/SDK/LICENSE" "$(RELEASE_DIR)/SDK/FORGE_LICENSE.txt" \
	        "$(RELEASE_DIR)/SDK/FORGE_NOTICE.txt" "$(RELEASE_DIR)/SDK/VERSION"
	@cp -R "$(SDK_DIR)/." "$(RELEASE_DIR)/SDK/"
	@sed -e 's|@PREFIX@|$${pcfiledir}/../..|g' -e 's|@VERSION@|$(SDK_VER)|g' \
	    share/blacksmith-sdk.pc.in > "$(RELEASE_DIR)/SDK/lib/pkgconfig/blacksmith-sdk.pc"
	@chmod +x "$(RELEASE_DIR)/SDK/bin/bs-patron-pack" \
	          "$(RELEASE_DIR)/SDK/bin/bs-patron-winegen" \
	          "$(RELEASE_DIR)/SDK/bin/bs-source-audit"
	@rm -f "$(TARBALL_DIR)/Blacksmith-SDK-$(SDK_VER).tar.gz" "$(TARBALL_DIR)/blacksmith-source.json"
	@EXTRA_LIC=""; \
	  [ -f "$(RELEASE_DIR)/SDK/FORGE_LICENSE.txt" ] && EXTRA_LIC="$$EXTRA_LIC FORGE_LICENSE.txt"; \
	  [ -f "$(RELEASE_DIR)/SDK/FORGE_NOTICE.txt" ] && EXTRA_LIC="$$EXTRA_LIC FORGE_NOTICE.txt"; \
	  COPYFILE_DISABLE=1 tar -czf "$(TARBALL_DIR)/Blacksmith-SDK-$(SDK_VER).tar.gz" -C "$(RELEASE_DIR)/SDK" \
	    include lib share bin docs examples LICENSE $$EXTRA_LIC VERSION
	@python3 "$(SDK_DIR)/bin/bs-source-audit" --stamp-release \
	    --source blacksmith-source.json \
	    --out "$(TARBALL_DIR)/blacksmith-source.json" \
	    --tag "v$(SDK_VER)" \
	    --version "$(SDK_VER)" \
	    --asset "sdk=$(TARBALL_DIR)/Blacksmith-SDK-$(SDK_VER).tar.gz"
	@cp -f "$(TARBALL_DIR)/Blacksmith-SDK-$(SDK_VER).tar.gz" "$(TARBALL_DIR)/blacksmith-source.json" "$(RELEASE_DIR)/SDK/"
	@codesign --verify --strict \
	    "$(RELEASE_DIR)/SDK/lib/blacksmith.bsmith" \
	    "$(RELEASE_DIR)/SDK/lib/blacksmith_vk_khronos.bsmith" || \
	    { echo "[FAIL] codesign verify failed on released SDK .bsmith libraries"; exit 1; }
	@echo "[OK] Staged Blacksmith SDK release -> $(TARBALL_DIR)/ & $(RELEASE_DIR)/SDK/"

clean:
	@rm -rf "$(BUILD)"
