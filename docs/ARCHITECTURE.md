# Blacksmith Architecture Overview

Blacksmith is a modular **Apple Silicon Metal 4 runtime platform** for macOS. Whether you are building a native macOS static recompilation of a classic game, writing a custom Metal 4 renderer, or plugging in Windows graphics drivers like Vulkan, DXVK, or VKD3D-Proton, Blacksmith handles the hard Apple Silicon plumbing once—so every plugin and application benefits from the same fast path.

Out of the box, **Blacksmith Forge** (`frumplethrall/Blacksmith.forge`) is **completely independent of Wine, FEX, Vulkan, Direct3D, Win32, optional plugins, the standalone SDK repo, and desktop app UI**. It boots, opens a macOS window, compiles shaders, renders Metal 4 frames, plays real-time CoreAudio, and shuts down cleanly with **zero plugins installed**. All optional plugins (called **Patrons**, packaged as `<name>.patron` bundles), declarative **Shelves** (`frumplethrall/Blacksmith.shelves`), the **SDK** (`frumplethrall/Blacksmith.sdk`), and the desktop app (**Blacksmith**, `frumplethrall/Blacksmith`) live in their own separate git repositories and follow a strict one-way build graph.

---

## The Workshop Model: How the Layers Fit Together

Think of Blacksmith as a stack of small, single-purpose **boxes** where calls only ever flow **downward**. No box reaches into another box's private structs, and every cross-box call passes through a pure-C23 header with opaque handles and zero global mutable state.

```mermaid
flowchart TD
    APP["Native App / Static Recomp / BlacksmithApp"]
    ING["Shopkeep Ingress (Wine & FEX In-Process Bridge)"]
    HOST["Shopkeep Host (blacksmith.bsmith)"]
    OVL["External overlay.patron (In-Proc Plugins + kqueue IPC)"]
    PAT["External .patron Plugins (11 repos: vk, dxvk, vkd3d, d3d8, display, gdi, xess, fsr, dlss, spotify)"]
    FORGE["Forge (Plugin Desk, Capability Registry & 11 Direct Doorways)"]
    SPINE["Spine & Casts (Smelter, Tongs, Anvil, vol.bsmith)"]
    WIN["Window Shell (Swift AppKit, Overlays, Raw Mouse, Gamepads)"]
    CORE["Core (6 Metal 4 Lanes) + Nibbler + Bellows + abi"]
    COMP["External Companion App (BlishHUD, WeMod, Swift, Electron)"]

    APP --> HOST
    ING --> HOST
    ING -. "dynamic load (.patron)" .-> PAT
    HOST --> FORGE
    HOST --> WIN
    HOST --> CORE
    HOST -. "dynamic load (.patron)" .-> OVL
    COMP -. "AF_UNIX + SCM_RIGHTS shm" .-> OVL
    OVL --> FORGE
    PAT --> FORGE
    FORGE --> SPINE
    FORGE --> CORE
    SPINE --> CORE
```

### 1. Foundation (`abi/`, `bellows/`, `nibbler/`)
These three pure-C23 boxes sit at the bottom and never touch Metal or AppKit:
- **`abi/` (Shared vocabulary — 17 headers):** Header-only C23 types with zero functions and zero state—64-bit opaque GPU handles (`bs_tex_id`, `bs_buf_id`, `bs_pso_id`), Apple Metal 4 hardware limits, Hardware-Family Temper profiles (`bs_abi_temper.h`), 4-part versioning (`bs_abi_version.h`), pixel/vertex format tables, window/input/gamepad structs, wire protocols, generic Patron Guest RPC vtables (`bs_abi_guest_rpc.h`), and shared Patron service vtables (`bs_abi_patron_services.h`).
- **`bellows/` (All macOS OS calls):** The only box in Blacksmith allowed to call Darwin/POSIX APIs—priority-donating `os_unfair_lock` mutexes (`bs_lock_t`), zero-spin futex waitwords (`bs_waitword_t`), FNV-1a/CRC-32/SHA-256 hashing, tracked CPU host memory (`bs_mem_host_alloc`), raw Darwin `IOSurface` buffers, atomic file I/O, `posix_spawn`/`kqueue` child processes, local `AF_UNIX`/`kqueue` IPC, and lock-free CoreAudio PCM output.
- **`nibbler/` (Lock-free logging & `.nibble` archives):** Hot render threads never format strings or touch disk—they drop a single 64-byte binary record into a lock-free 4,096-slot MPSC ring (with a 128-slot lossless overflow table). One background efficiency-core thread drains the ring, tracks latency histograms and leak/thrash watchdogs, publishes lock-free Profiler HUD snapshots (`bs_hud_snapshot_t`), and commits everything into a crash-safe PKZIP 2.0 **`.nibble`** archive.

### 2. Metal 4 Executors & Window Shell (`core/`, `window/`)
These are the only two boxes in Blacksmith that talk directly to Apple's graphics and UI frameworks:
- **`core/` (6 Metal 4 lanes):** Written in plain manual-retain-count Objective-C (`.m`) and pure C23 (`.c`), with zero C++ and zero Objective-C types ever crossing a header. Inside Core, calls flow strictly one way:
  1. `core_sync` — GPU/CPU completion serials (`MTLSharedEvent`), kernel waits, `bs_event_id` events, dynamic geometric-slab handle pools (up to `2^28` handles), and `MTL4CounterHeap` GPU profiling.
  2. `core_resource` — All GPU memory (`MTLBuffer`, `MTLTexture`, `MTLHeap`, `MTLResidencySet`, bindless tables, view pools, VRS rate maps, sparse heaps, ray-tracing acceleration structures, async Metal IO, and Metal 4 ML tensors), plus live Apple1–Apple11+ hardware capability probing.
  3. `core_shader` — Pre-compiled Apple AIR `.metallib` library loading (zero runtime MSL text compilation), P-core async pipeline compilation, SHA-256 deduplication, sharded `MTL4Archive` disk caches, and reflection/pass-signature extraction.
  4. `core_command` — Per-stream Metal 4 encoders (`MTL4CommandBuffer` + `MTL4ArgumentTable`), lazy PSO binding, TBDR pass coalescing, GPU-encoded Indirect Command Buffers (ICBs), and synchronous readbacks.
  5. `core_polish` — Sole `<MetalFX/MetalFX.h>` owner (Spatial, Temporal, Temporal-Denoised, Frame Interpolation) plus the built-in Two-Lane Post-FX engine (Bloom/SMAA/MBlur pyramids and single-pass/tile-SRAM CAS, ACES/AgX/Neutral tonemapping, `.cube` 3D LUTs, and EDR boost).
  6. `core_display` — `CAMetalLayer`, 8-chamber IOSurface/private flip magazine, async presenter, graphics/compute queue commits, GPU capture, and texture inspection/snapshots.
- **`window/` (7 Swift modules behind pure-C23 headers):** Manages macOS `NSWindow`s on Thread 0, up to 16 z-ordered CoreAnimation overlay slots (including the Profiler HUD), unaccelerated hardware `GCMouse` input, up to 4 `GCController` + `CoreHaptics` gamepads, and normal desktop bitmap windows for GDI/launchers.

### 3. Rendering Spine & Optional Casts (`smelter/`, `tongs/`, `anvil/`, `casts/`)
These engines turn raw Metal 4 primitives into high-performance Apple Silicon rendering—without knowing anything about Vulkan, Direct3D, or Wine:
- **Smelter (`smelter/`):** Guest-blind, Metal-blind shader compiler that optimizes, verifies, links, and emits binary Apple Metal 4.0/4.1 AIR `.metallib` bytes from neutral shader modules—plus **22** built-in parameterized utility kernels (blits, clears, resolves, indirect clamps, index widening, YCbCr, RT helpers). Guest bytecode decoders (such as SPIR-V) live privately inside their own external Patron.
- **Tongs (`tongs/`):** Plans and packs Metal Tier-2 Argument Buffers onto unified-memory heaps. Each parallel recording thread gets its own disjoint, lock-free slice of the frame ring (`bs_tongs_stream_t`), a 128-entry pass cache, and a 64-entry auto-flushing batch writer.
- **Anvil (`anvil/`):** Apple Silicon's Tile-Based Deferred Renderer (TBDR) keeps active pixels in fast on-chip Tile SRAM. Anvil owns GPU timeline order so passes stay on-chip: it fuses adjacent passes with matching `bs_pass_sig_t` signatures, checks Tile-SRAM and tiler-vertex-buffer budgets, folds redundant clears, turns whole-texture copies into O(1) handle swaps, manages transient placement heaps, merges parallel recording streams in submission order, and schedules every MetalFX and Post-FX pass.
- **Casts (`casts/`):** Optional scene passes plugged strictly onto Anvil (`bs_anvil_cast_contract.h`, zero Core headers). Ships the volumetric block-compressed storage aliasing Cast (`vol.bsmith`, capability `"cast.vol"`), which lets compute shaders write `BC`/`ETC2`/`ASTC` blocks through Anvil-owned writable `RG32Uint`/`RGBA32Uint` shadow volumes synced in 2 MiB chunks.

### 4. Forge, Shopkeep & Out-of-Tree Patrons (`forge/`, `shopkeep/`)
- **Forge (`forge/`):** The plugin front desk (`bs_forge_services_contract.h`), Patron-safe runtime helpers (`bs_forge_runtime_contract.h`), unified 4-domain capability registry (`BS_CAP_DOMAIN_CAST`, `BS_CAP_DOMAIN_POLISH`, `BS_CAP_DOMAIN_DRIVER`, `BS_CAP_DOMAIN_FEATURE`), and **11 direct const-table doorways** (`shader`, `pso`, `binding`, `frame`, `sync`, `display`, `polish`, `resource`, `window`, `audio`, `temper`). Doorways resolve once at boot straight to the owning box underneath—zero forwarding wrappers and zero per-call lookups.
- **Shopkeep (`shopkeep/`):** The composition root—the only layer that constructs and destroys boxes in strict DAG order.
  - `shopkeep/host/` builds **`blacksmith.bsmith`**, the Wine/Vulkan/Patron-free host runtime (`bs_host_t`) linked by native apps, static recomps, and external `BlacksmithApp`.
  - `shopkeep/ingress/` bridges Wine/FEX Windows PE shims into loaded Patrons over a 64-bit in-process opcode ABI (including generic O(1) out-of-tree Guest RPC channels `BS_INGRESS_OP_PATRON_BIND`/`CALL`/`BATCH` with automatic WoW64 `ptr_mask` translation), returning `BS_INGRESS_ERR_MISSING_CAP` cleanly if a requested Patron is absent.
  - `shopkeep/runner/` provides pure-C23 pre-launch tooling: `patrons.conf` load authority, zero-`dlopen` `.patron` manifest and bundled Wine DLL inspection (`bs_shopkeep_patron_inspect_wine`), seek-based Windows `.exe` architecture/API probing (x86/x64/ARM64/ARM64EC, D3D8–D3D12, Vulkan, delay-load imports), pre-launch capability gap checks, declarative `Shelves/`, atomic Wine `.reg` updates, automatic `.patron` PE DLL staging/unwind, and direct Steam/Wine launching.
- **External Patrons (11 independent `frumplethrall/Blacksmith.<name>.patron` repos):** Optional Apple `MH_BUNDLE` drop-in plugins (`vk`, `dxvk`, `vkd3d`, `d3d8`, `display`, `gdi`, `overlay`, `spotify`, `dlss`, `fsr`, `xess`) installed into `~/Library/Application Support/Blacksmith/Patrons/`. Because Blacksmith runs with zero Patrons by default, users install only the drivers and features they want, and pre-launch checks warn clearly if a game needs a Patron that is missing or disabled.
- **App-Support Live Runtime & Standalone SDK (`frumplethrall/Blacksmith.sdk`):** `Blacksmith.app` stays thin and signed in `/Applications/Blacksmith.app`, while the live game runtime (`Runtime/`), optional developer SDK (`SDK/`), Patrons (`Patrons/`), Shelves (`Shelves/`), Scene Casts (`Casts/`), and locally patched Wine 11.23 (`Runners/`) all install and update cleanly inside `~/Library/Application Support/Blacksmith/`.

---

## Five Design Rules That Keep Blacksmith Fast and Stable

### 1. Strict Memory Ownership — Without Fighting External C++ Code
Inside Blacksmith's own libraries, 100% of CPU memory flows through Bellows (`bs_mem_host_alloc`) and 100% of GPU memory flows through `core_resource` (`"forge.resource.v1"`). That gives one unified set of memory counters and frame-paced GPU retirement with zero leaks.

**For your own external C++20/Rust/Swift game or plugin:** you do **not** have to replace `std::vector`, `std::string`, or `new`/`delete`. Because `blacksmith.bsmith` exposes a pure-C23 ABI, use whatever host allocator your codebase already uses internally, pass plain pointers across the C boundary, and allocate GPU buffers, textures, heaps, and shared `IOSurface`s through `"forge.resource.v1"`.

### 2. Opaque Handles, Dynamic Hardware Scope & Hardware Tempers
Every GPU resource crosses the boundary as a tiny 64-bit generation-tagged handle (`bs_tex_id`, `bs_buf_id`, `bs_pso_id`, `bs_event_id`)—never a raw Objective-C pointer or caller-chosen slot integer. Destroying a resource bumps its slot generation so stale handles are caught immediately.

Below Patrons, Blacksmith never hardcodes guest binding slots or single-generation GPU limits. At boot, Bellows and Core probe the exact Apple Silicon chip (`Apple7`–`Apple11+`), CPU core clusters (`Super`/`Performance`/`Efficiency`), unified RAM, and live Metal 4 limits, and Forge publishes that snapshot as a **Hardware Temper** (`"forge.temper.v1"`, `bs_temper_profile_t`). Developers can also set `BLACKSMITH_TEMPER` (or `bs_host_create_info_t.temper_override`) to a built-in chip preset (`apple_m1`..`apple_m5_max`, `family:apple8`) or a custom `.temper` file to **clamp downward** for testing—Core, Anvil, Tongs, Forge workers, and Patrons all enforce those lower buffer, texture, tile-SRAM, worker, and feature fences at runtime while never allowing an override to inflate past real hardware.

### 3. Why `"forge.polish.v1"` Separates Setup From Execution
Patrons create MetalFX scalers and configure Post-FX stages (tonemapping, CAS sharpening, `.cube` 3D LUTs) through `"forge.polish.v1"`, but **execute** them through `"forge.frame.v1"` (Anvil). Keeping every GPU pass inside Anvil guarantees MetalFX and Post-FX barriers stay ordered with surrounding render passes and never break TBDR scheduling.

### 4. Thread-0 `CFRunLoop` Safety & Zero-Spin Synchronization
macOS requires AppKit UI calls on Thread 0. Calling `dispatch_sync(dispatch_get_main_queue(), ...)` deadlocks inside hosts that pump a raw `CFRunLoop` (like Wine), so `window/` always dispatches Thread-0 work with `CFRunLoopPerformBlock` + `CFRunLoopWakeUp`. Everywhere else, Blacksmith bans polling loops (`usleep`/`nanosleep`) and pairs `bs_lock_t` (XNU turnstile priority donation) with `bs_waitword_t` (zero-spin futex), `MTLSharedEvent`, and `kqueue`.

### 5. Declarative Event Priority (`BS_FORGE_CONSUMED`)
When a user clicks, types, or presses a controller button, Forge delivers `BS_FORGE_EVENT_INPUT`, `BS_FORGE_EVENT_GAMEPAD`, and `BS_FORGE_EVENT_WINDOW` in descending `event_priority` order (`BS_FORGE_PRIO_OVERLAY` > `BS_FORGE_PRIO_NORMAL` > `BS_FORGE_PRIO_FALLBACK`). As soon as a higher-priority Patron returns `BS_FORGE_CONSUMED`, dispatch stops—so an interactive overlay cleanly captures clicks without ever leaking stray shots or menu inputs into the game behind it, no matter what order plugins were loaded.

### 6. Automated Verification (28 Forge Audit Gates + Standalone SDK Audit)
Every build invariant above—memory exclusivity, zero mutable globals, zero header `static inline`, acyclic call graphs, zero runtime MSL, zero Clang `RetainCount` leaks across Core `.m`, live `API_INDEX.md` symbol checks, `.bsmith` code signatures, zero in-tree App/Patrons/SDK fences, and `blacksmith-source.json` schema parity—is verified automatically by `make audit` across **28 hard gates** in `Blacksmith.forge`, while `Blacksmith.sdk` runs its own standalone audit covering all 7 zero-rot guides, runnable examples, and out-of-tree `/tmp` `.patron` builds before functional tests run.

---

## Further Reading

- [RECOMP_SDK_GUIDE.md](RECOMP_SDK_GUIDE.md) — Step-by-step guide to building native macOS static recomps, custom renderers, and out-of-tree `.patron` plugins.
- [WINE_PATRON_BRIDGE_GUIDE.md](WINE_PATRON_BRIDGE_GUIDE.md) — Zero-boilerplate declarative Wine/ARM64EC/i386 PE bridging (`bs-patron-winegen`) for out-of-tree `.patron` plugins.
- [OVERLAY_PLUGIN_GUIDE.md](OVERLAY_PLUGIN_GUIDE.md) — Building in-process overlay widgets and crash-isolated out-of-process companion apps (BlishHUD, WeMod, Swift, Electron).
- [API_REFERENCE.md](API_REFERENCE.md) — Complete feature-by-feature reference for all 56 headers in `SDK/include/` and `SDK/share/wine/`.
- [VERSIONING.md](VERSIONING.md) — Strict 4-part `M.A.F.P` versioning, ABI splits, feature freezes, and the 2-generation maintenance window.
- [SOURCE_AND_MASTERLIST_SPEC.md](SOURCE_AND_MASTERLIST_SPEC.md) — Official Masterlist, `blacksmith-source.json` valid-source markers, and `bs-source-audit` release stamping.
