# Blacksmith SDK (`frumplethrall/Blacksmith.sdk`)

The **Blacksmith SDK** is the standalone C23 / C++20 developer kit for building:
1. **Drop-in `.patron` plugins** (`MH_BUNDLE`) — custom graphics drivers, upscalers, overlays, or game-specific extensions that plug into [Blacksmith](https://github.com/frumplethrall/Blacksmith) with zero access to `Blacksmith.forge` source code.
2. **Windows Wine PE Bridge DLLs** — zero-boilerplate ARM64EC / x64 / i386 DLLs generated from a tiny `wine_bridge.conf` with a 64 KiB batch ring and automatic 32-bit WoW64 pointer translation.
3. **Native macOS Metal 4 apps & static recompilations** — link `@rpath/blacksmith.bsmith` directly to run Apple Silicon Metal 4 graphics, MetalFX, Two-Lane Post-FX, raw mouse, 4-player gamepads, and CoreAudio with zero Wine, Vulkan, or Objective-C.

- **Current SDK Version:** `0.4.5.0` (`BS_ABI_GEN = 4`, Forge ABI v1)
- **Headers:** **60** pure-C23 `.h` headers (C++20-compatible via `extern "C"`, zero `static inline`, zero Apple/Vulkan/Win32 includes) + **2** grandfathered C++20 `.hpp` headers

---

## How the SDK Fits Into Blacksmith

```mermaid
flowchart LR
    FG["Blacksmith.forge\n(Core Engine & Payload)"]
    SDK["Blacksmith.sdk (This Repo)\nHeaders · blacksmith.bsmith · Tools · Docs · Examples"]
    PAT["Your <name>.patron\n(MH_BUNDLE + optional Wine PE DLLs)"]
    APP["Your Native macOS App\nor Static Recomp"]
    RT["Blacksmith Runtime\n(11 Direct Forge Doorways → Metal 4)"]

    FG -->|"sdk-payload"| SDK
    SDK -->|"include blacksmith-sdk.mk"| PAT
    SDK -->|"link blacksmith.bsmith"| APP
    PAT -->|"Drop into Patrons/"| RT
    APP -->|"bs_host_create()"| RT
```

### What Ships Inside `Blacksmith-SDK-<ver>.tar.gz`

```mermaid
flowchart TD
    ROOT["Blacksmith SDK (Installed to ~/Library/Application Support/Blacksmith/SDK/)"]
    INC["include/\n60 pure-C23 .h + 2 .hpp\n(zero Metal/AppKit/Win32)"]
    LIB["lib/\nblacksmith.bsmith · libbs_bellows.a\nblacksmith_vk_khronos.bsmith · pkgconfig"]
    SHR["share/\nblacksmith-sdk.mk · p_plugin_entry.{c,exp}\npatrons.conf · wine/bs_wine_patron_bridge.{h,c}"]
    BIN["bin/\nbs-patron-pack · bs-patron-winegen\nbs-source-audit"]
    DOC["docs/ & examples/\n7 Developer Guides + 2 Runnable Metal 4 Demos"]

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
