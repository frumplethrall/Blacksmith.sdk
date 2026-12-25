# Blacksmith SDK (`frumplethrall/Blacksmith.sdk`)

[![Latest Release](https://img.shields.io/github/v/release/frumplethrall/Blacksmith.sdk?display_name=tag&label=Release)](https://github.com/frumplethrall/Blacksmith.sdk/releases/latest)

**Blacksmith SDK** is the standalone C23 / C++20 development kit for building against [Blacksmith Forge](https://github.com/frumplethrall/Blacksmith.forge) without source access to the engine.

The SDK exposes Forge's sealed binary contract, packaging utilities, Wine bridge code generator, developer guides, and runnable Metal 4 examples for three targets:
1. **Out-of-tree `.patron` plugins** (`MH_BUNDLE`) — graphics translators, display/input bridges, overlays, and upscalers loaded dynamically by the Blacksmith runtime.
2. **Windows Wine PE bridge DLLs** — guest DLLs generated from a declarative bridge definition over a batched call ring with automatic 32-bit WoW64 pointer translation.
3. **Native macOS Metal 4 applications and static recompilations** — executables linking `@rpath/blacksmith.bsmith` directly for Metal 4 rendering, MetalFX, Two-Lane Post-FX, raw mouse, gamepad input, and CoreAudio without Wine, Vulkan, or Objective-C.

- **Contract Surface:** Sealed pure-C23 headers (C++20-compatible, with zero Apple, Vulkan, or Win32 includes) and companion C++20 headers
- **License:** [MIT License](LICENSE) (bundled `blacksmith.bsmith` runtime governed by Forge's [PolyForm Strict License 1.0.0](https://github.com/frumplethrall/Blacksmith.forge/blob/main/LICENSE))

---

## How It Works

`Blacksmith.sdk` consumes a pre-compiled payload exported by `Blacksmith.forge` and repackages it into a self-contained toolchain installed under `~/Library/Application Support/Blacksmith/SDK/`. Out-of-tree Patrons, native applications, and `Blacksmith.app` compile strictly against this sealed boundary:

```mermaid
flowchart LR
    FG["Blacksmith.forge\n(Core Engine & SDK Payload)"]
    SDK["Blacksmith.sdk (This Repo)\nHeaders · Libraries · Tools · Docs · Examples"]
    PAT["Out-of-Tree <name>.patron\n(MH_BUNDLE + Optional Wine PE DLLs)"]
    APP["Native macOS App / Static Recomp\nor Blacksmith.app"]
    RT["Blacksmith Runtime\n(Sealed C23 Forge Doorways → Metal 4)"]

    FG -->|"sdk-payload"| SDK
    SDK -->|"blacksmith-sdk.mk"| PAT
    SDK -->|"link @rpath/blacksmith.bsmith"| APP
    PAT -->|"Loaded from Patrons/"| RT
    APP -->|"Host Lifecycle"| RT
```

### Installed SDK Layout

```mermaid
flowchart TD
    ROOT["~/Library/Application Support/Blacksmith/SDK/"]
    INC["include/\nSealed C23 & C++20 Headers\n(Zero Metal / AppKit / Win32)"]
    LIB["lib/\nblacksmith.bsmith · libbs_bellows.a\nblacksmith_vk_khronos.bsmith · pkgconfig"]
    SHR["share/\nblacksmith-sdk.mk · Plugin Entry Stubs\npatrons.conf · Wine Patron Bridge Runtime"]
    BIN["bin/\nbs-patron-pack · bs-patron-winegen\nbs-source-audit"]
    DOC["docs/ & examples/\nDeveloper Guides + Runnable Metal 4 Examples"]

    ROOT --> INC
    ROOT --> LIB
    ROOT --> SHR
    ROOT --> BIN
    ROOT --> DOC
```

---

## Quick Start for Plugin & App Authors

### 1. Install the SDK
Install the latest `Blacksmith-SDK-<ver>.tar.gz` with one click from **08 DEVELOPER** inside [Blacksmith.app](https://github.com/frumplethrall/Blacksmith), or download it from the [Releases](https://github.com/frumplethrall/Blacksmith.sdk/releases) page and extract it to `~/Library/Application Support/Blacksmith/SDK/`.

### 2. Build Your Own `.patron` Plugin in 10 Lines of Make

```makefile
BLACKSMITH_SDK ?= $(HOME)/Library/Application Support/Blacksmith/SDK
_BS_SP         := $(subst ,, )
include $(subst $(_BS_SP),\$(_BS_SP),$(BLACKSMITH_SDK))/share/blacksmith-sdk.mk

build/my.patron: src/my_core.c
	@mkdir -p build/obj
	$(BS_CC) $(BS_PATRON_CFLAGS) -c src/my_core.c -o build/obj/my_core.o
	$(BS_CC) $(BS_PATRON_CFLAGS) -DBS_PATRON_ENTRY_FN=p_my_get_contract_v1 \
		-DBS_PATRON_META_STEM='"my"' -DBS_PATRON_META_TITLE='"My Patron"' \
		-c "$(BS_SDK_ENTRY_C)" -o build/obj/entry.o
	$(BS_CC) $(BS_PATRON_LDFLAGS) -o build/obj/my.bin build/obj/my_core.o build/obj/entry.o "$(BS_SDK_HOST_LIB)"
	"$(BS_SDK_PACK)" --name my --bin build/obj/my.bin --out $@ \
		--title "My Patron" --version 0.1.0.0 --min-sdk "$(BS_SDK_VERSION)" --provides feature.my
```

### 3. Make Your Repo Auto-Discoverable by Blacksmith
Add a `blacksmith-source.json` at your repository root and validate/stamp it in CI with `$(BS_SDK_SOURCE_AUDIT)` (`bin/bs-source-audit`) so users can install and update your Patron or Shelf with one click. See [docs/SOURCE_AND_MASTERLIST_SPEC.md](docs/SOURCE_AND_MASTERLIST_SPEC.md).

---

## Complete Developer Documentation (`docs/`)

| Guide | What You Will Learn |
| :--- | :--- |
| **[Architecture Overview](docs/ARCHITECTURE.md)** | How the Workshop boxes, 6 Metal 4 Core lanes, Spine engines, Forge doorways, Hardware Tempers, and App-Support runtime work together |
| **[Sealed SDK API Reference](docs/API_REFERENCE.md)** | Feature-by-feature reference and include matrix for all 60 pure-C23 headers, Wine bridge tools, and shared Patron service vtables |
| **[Native Recomp & Patron SDK Guide](docs/RECOMP_SDK_GUIDE.md)** | Step-by-step walkthrough for native macOS static recompilations, custom Metal 4 renderers, and out-of-tree `.patron` plugins |
| **[Wine Patron Bridge Guide](docs/WINE_PATRON_BRIDGE_GUIDE.md)** | Zero-boilerplate ARM64EC / x64 / i386 Windows `.dll` generation (`bs-patron-winegen`) with 64 KiB batching and WoW64 `ptr_mask` translation |
| **[Overlay Plugin & Companion IPC Guide](docs/OVERLAY_PLUGIN_GUIDE.md)** | Building GPU/CPU in-process overlay widgets and crash-isolated out-of-process companion apps (BlishHUD, WeMod, Swift, Electron) |
| **[Versioning Control](docs/VERSIONING.md)** | Blacksmith's 4-part `M.A.F.P` versioning policy, feature freezes, ABI splits, 2-generation support window, and Mach-O/`Info.plist` projections |
| **[Masterlist & Valid Source Spec](docs/SOURCE_AND_MASTERLIST_SPEC.md)** | `masterlist.json` and `blacksmith-source.json` schemas plus `bs-source-audit` local and CI stamping workflows |

---

## Packaging & Auditing the SDK Itself (Maintainers)

`BlacksmithSDK` builds strictly from a pre-compiled `Blacksmith.forge` SDK payload (`make -C ../Blacksmith sdk-payload` locally, or downloaded from `frumplethrall/Blacksmith.forge` Releases in CI):

```sh
# Package build/sdk/ from a Forge SDK payload
make FORGE_PAYLOAD=../Blacksmith/build/sdk-payload

# Run the full standalone SDK audit:
#   - 0 Wine/Vulkan/Patron contamination & system-only dylib checks
#   - 60 C23 .h + 2 C++20 .hpp standalone syntax verification
#   - bs-patron-winegen & bs-source-audit self-tests + sample codegen compile
#   - All 7 guides verified for 0 broken links, 0 stale API symbols, 0 retired names
#   - Both Metal 4 examples + out-of-tree /tmp hello.patron under MTL_DEBUG_LAYER=1
make audit

# Install to ~/Library/Application Support/Blacksmith/SDK/ or stage Blacksmith-SDK-<ver>.tar.gz
make install
make release
```
