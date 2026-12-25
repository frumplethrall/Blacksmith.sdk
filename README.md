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
    VIN["Blacksmith.vineyard\n(Optional Wine Driver & msync)"]
    APP["Native macOS App / Static Recomp\nor Blacksmith.app"]
    RT["Blacksmith Runtime\n(Sealed C23 Forge Doorways → Metal 4)"]

    FG -->|"sdk-payload"| SDK
    SDK -->|"blacksmith-sdk.mk"| PAT
    SDK -->|"wire ABI headers"| VIN
    SDK -->|"link @rpath/blacksmith.bsmith"| APP
    PAT -->|"Loaded from Patrons/"| RT
    VIN -->|"dlopen/dlsym wire ABI"| RT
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

- **Build & Packaging Tooling (`bin/` & `share/`):** `blacksmith-sdk.mk` enforces strict C23/C++20 build flags and sealed exports; `bs-patron-pack` signs and packages `.patron` bundles with manifest metadata; `bs-patron-winegen` generates PE bridge code; `bs-source-audit` validates and stamps release manifests.
- **Installation:** Provision the latest SDK archive from the **Developer** tab in [Blacksmith.app](https://github.com/frumplethrall/Blacksmith), or extract a release archive from [Releases](https://github.com/frumplethrall/Blacksmith.sdk/releases) into `~/Library/Application Support/Blacksmith/SDK/`.

---

## Developer Documentation (`docs/`)

| Guide | Scope |
| :--- | :--- |
| **[Architecture Overview](docs/ARCHITECTURE.md)** | Workshop box hierarchy, Metal 4 Core lanes, Spine engines, Forge doorways, Hardware Tempers, and runtime layout |
| **[Sealed SDK API Reference](docs/API_REFERENCE.md)** | Header-by-header reference and include matrix across the sealed C23 headers, Wine bridge tools, and shared Patron services |
| **[Native Recomp & Patron SDK Guide](docs/RECOMP_SDK_GUIDE.md)** | Integration guide for native macOS static recompilations, custom Metal 4 renderers, and out-of-tree `.patron` plugins |
| **[Wine Patron Bridge Guide](docs/WINE_PATRON_BRIDGE_GUIDE.md)** | Declarative PE DLL generation (`bs-patron-winegen`), batched call dispatch, and WoW64 pointer translation |
| **[Overlay Plugin & Companion IPC Guide](docs/OVERLAY_PLUGIN_GUIDE.md)** | In-process GPU/CPU overlay rendering and crash-isolated out-of-process companion IPC |
| **[Versioning Control](docs/VERSIONING.md)** | Versioning policy, ABI compatibility rules, and bundle metadata projections |
| **[Masterlist & Valid Source Spec](docs/SOURCE_AND_MASTERLIST_SPEC.md)** | `masterlist.json` and `blacksmith-source.json` schemas alongside local and CI `bs-source-audit` workflows |

---

## Packaging & Auditing (Maintainers)

`BlacksmithSDK` assembles strictly from a pre-compiled `Blacksmith.forge` payload (`make -C ../Blacksmith sdk-payload` locally, or fetched from `frumplethrall/Blacksmith.forge` Releases in CI):

```sh
make FORGE_PAYLOAD=../Blacksmith/build/sdk-payload  # Assemble build/sdk/ from a Forge payload
make audit                                          # Verify header isolation, tools, docs, examples, and out-of-tree patron build
make install                                        # Install into ~/Library/Application Support/Blacksmith/SDK/
make release                                        # Stage release archive and SHA-256 blacksmith-source.json
```

---

## Licensing

- **Blacksmith SDK (`frumplethrall/Blacksmith.sdk`):** [MIT License](LICENSE) — covers the SDK headers, build definitions, packaging and codegen tools, documentation, and example projects (packaged with `LICENSE` inside release archives).
- **Bundled Forge Engine Library (`lib/blacksmith.bsmith`):** Distributed from [frumplethrall/Blacksmith.forge](https://github.com/frumplethrall/Blacksmith.forge) under the [PolyForm Strict License 1.0.0](https://github.com/frumplethrall/Blacksmith.forge/blob/main/LICENSE) (shipped alongside `FORGE_LICENSE.txt` and `FORGE_NOTICE.txt` inside SDK archives; source-available, noncommercial; redistribution or commercial use requires author permission).
