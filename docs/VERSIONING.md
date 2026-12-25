# Blacksmith Versioning Control

Blacksmith uses a strict **4-part versioning scheme (`M.A.F.P`)** designed for a modular binary plugin ecosystem (`blacksmith.bsmith`, Casts, Patrons, the standalone SDK, and `BlacksmithApp`). Unlike standard 3-part SemVer—which conflates reaching `1.0` product maturity with breaking an ABI—Blacksmith separates **maturity**, **ABI breaks**, **additive ABI features**, and **internal fixes** into four explicit positions.

---

## 1. The 4-Part Format (`M.A.F.P`)

| Position | Example | Name | What It Means | Compatibility Impact |
| :--- | :--- | :--- | :--- | :--- |
| **`M`** | **`1`.0.0.0** | **Maturity / Iteration** | Owner-declared *"feature complete"* for this iteration of the codebase, or a major architectural rewrite/refactor. Changes **only** when explicitly declared by the project owner. | Signals a major iteration milestone independently of incremental ABI evolution. |
| **`A`** | **0.`1`.0.0** | **ABI Generation (Removal / Break)** | Something was **removed** from (or incompatibly altered in) the public ABI. | **Breaking split.** Dependent layers (Patrons, Casts, SDK hosts, `BlacksmithApp`) rely on the ABI below them. Every version on `0.1.x.x` stays backwards-compatible with every other version on `0.1.x.x`; bumping to `0.2.0.0` is a clean split. |
| **`F`** | **0.1.`1`.0** | **ABI Feature Addition** | A new capability, exported symbol, appended struct tail field (gated by `.size`), doorway function pointer, or opcode was **added** to the ABI. | **Backwards-compatible.** Existing callers do not call the new feature and keep running unchanged. New callers that depend on the added feature declare `0.1.F.0` as their minimum required SDK version. |
| **`P`** | **0.1.0.`1`** | **Fix / Internal Change** | A bug fix, performance improvement, or internal implementation change—behavior may improve, but **intent, naming, signatures, and struct layouts do not change**. | **Drop-in compatible** in both directions within the same `M.A.F.*`. |

### Starting Baseline & Current Line
- **`0.1.0.0`** is the first ABI-guaranteed baseline (`M = 0`, `A = 1`, `F = 0`, `P = 0`); **`0.0.x.x`** is reserved exclusively for pre-ABI prototypes with no binary compatibility guarantee.
- Based on live git history since initial C2 (`C4 Option A` → `0.1`, `Patron-free SDK` → `0.2`, `.bsmith runtime` → `0.3`, `dynamic Guest RPC` → `0.4`, additive Universal Config / Windows GPU Temper / Self-Test / DXGI in `0.4.1.0`, Core readback sync fix in `0.4.1.1`, fallback Wine cap DLLs + unified host Vulkan ID pools & shared borrowed Khronos sessions in `0.4.2.0`, Anvil TBDR Kinds 1–6 + 6 Forge Frame doorways + lossy compression + legacy unpack in `0.4.3.0`, Priority 0 Kinds 1–5C hardening + additive streaming SHA-256 and non-mutating child environment Bellows exports in `0.4.4.0`, Kind 6A Wine synchronization, UnixLib, GDI bridge, and input/display driver hardening in `0.4.4.1`, Kind 6B-1 Core Vulkan Frontend memory safety, queue FIFO ordering, error propagation, and mesh shader export hardening in `0.4.4.2`, Kind 6B-2 Vulkan sync/Submit2/BindSparse, instance caps/pNext/debug callback teardown, RenderPass/PipelineCache/RT AS cache, Win32 WSI, and Darwin adapter hardening in `0.4.4.3`, Kind 4A Core stand-in-aware dual-handle PSO wait hardening in `0.4.4.4`, declarative Patron hotkeys (`manifest.conf`, unified `hotkeys.conf`, `BS_FORGE_EVENT_PATRON_HOTKEY`) in `0.4.5.0`, and promoted SDK ingress wire PODs (`bs_abi_ingress_wire.h`) plus clean LGPL Wine separation into `Blacksmith.vineyard` in `0.4.6.0`), **Blacksmith Forge (`frumplethrall/Blacksmith.forge`)** and **Blacksmith SDK (`frumplethrall/Blacksmith.sdk`)** currently stand at **`0.4.6.0` (`BS_ABI_GEN = 4`)**.
- Within any active `M.A.*.*` line, every additive feature bumps `F` (resetting `P` to `0`) and every fix or internal change bumps `P`.

---

## 2. Feature Freeze, Clean Split & 2-Generation Support Window

When a public ABI removal or incompatible layout change is unavoidable:

1. **Feature-freeze the previous line at the last version before the break:**
   - Suppose `0.1.17.55` is the final release on the `0.1` ABI line before a breaking removal.
   - That `0.1.17.*` branch and its `.bsmith` dylib are **feature-frozen**—no new ABI features (`F` stays permanently locked at `17`) and no feature updates are added to it.
2. **Clean split to the next ABI generation (`0.2.0.0`):**
   - Active development moves cleanly onto `0.2.0.0` (`F` and `P` reset to `0`).
   - Shopkeep rejects `0.1.x.x` Patrons **before `dlopen`** on a `0.2.0.0` runtime so mismatched binaries fail cleanly with a clear diagnostic instead of crashing at runtime.
3. **Major bug fixes remain supported during the freeze window:**
   - A feature freeze is **not** a bug-fix freeze. If `0.1.17.55` has a major or critical bug while still inside the support window, the fix ships on that frozen line as **`0.1.17.56`** (incrementing `P` only, with zero ABI additions or removals).
4. **2-ABI-Generation Support Window (Legacy / EOL Rule):**
   - Blacksmith maintains at most **two ABI generations** at any time: the active ABI generation (`A`) plus the immediately preceding feature-frozen generation (`A - 1`) for major bug fixes only.
   - Once two subsequent ABI generations have shipped (**`current_abi_gen - old_abi_gen >= 2`**), support for the older generation is **dropped completely** and it becomes **Legacy / End-of-Life forever**.

| Active Release Line | `0.1.x.x` Status | `0.2.x.x` Status | `0.3.x.x` Status |
| :--- | :--- | :--- | :--- |
| **`0.1.x.x`** | **Active** (features + fixes) | — | — |
| **`0.2.x.x`** | **Feature-Frozen** (major bug fixes only, e.g. `0.1.17.55` → `0.1.17.56`) | **Active** (features + fixes) | — |
| **`0.3.0.0`** | **Legacy / EOL Forever** (support dropped completely) | **Feature-Frozen** (major bug fixes only) | **Active** (features + fixes) |

---

## 3. Decision Table: Which Digit Changes?

| Change Description | Bump | Example |
| :--- | :--- | :--- |
| Owner declares this iteration feature-complete or launches a major rewrite | **`M`** (resets `A.F.P` per owner call) | `0.2.4.1` → `1.0.0.0` |
| Remove an exported symbol from `blacksmith.bsmith` or a contract header | **`A`** (feature-freeze old line; clean split) | `0.1.17.55` → `0.2.0.0` |
| Remove, reorder, resize, or change the meaning of an existing public struct field or enum value | **`A`** (clean split) | `0.1.4.2` → `0.2.0.0` |
| Change an existing public function signature or remove a capability/opcode contract | **`A`** (clean split) | `0.1.4.2` → `0.2.0.0` |
| Add a new exported C function, contract doorway pointer (appended at tail), or `.size`-gated tail struct field | **`F`** (`P` resets to `0`) | `0.1.0.3` → `0.1.1.0` |
| Add a new optional `manifest.conf` key, capability name, or Guest RPC opcode | **`F`** (`P` resets to `0`) | `0.1.1.0` → `0.1.2.0` |
| Fix a bug, GPU validation issue, memory leak, race condition, or crash with no ABI signature/layout change | **`P`** | `0.1.2.0` → `0.1.2.1` |
| Optimize performance or refactor internal box implementation while preserving ABI intent and naming | **`P`** | `0.1.2.1` → `0.1.2.2` |
| Fix a major/critical bug on the immediately preceding feature-frozen ABI line (`A - 1`) | **`P`** (on frozen branch only) | `0.1.17.55` → `0.1.17.56` |

---

## 4. macOS Platform Projections (Mach-O, `dyld` & `Info.plist`)

Apple's binary and bundle formats natively carry **3 numeric components**, not 4. Every Blacksmith-owned format stores the full canonical 4-part **`M.A.F.P`** verbatim, and projects deterministically onto macOS's 3-part fields:

### A. Mach-O Dylib Versions (`-current_version` / `-compatibility_version`)
Apple's `ld64` linker packs both versions into 32-bit `X.Y.Z` integers (`16` bits for `X`, `8` bits for `Y`, `8` bits for `Z`) and requires **`X >= 1`**. In addition, `dyld` only verifies `loaded.compatibility_version >= client.required_compatibility_version`—it never rejects a newer dylib by itself.

To enforce Blacksmith's clean ABI split reliably on macOS:
1. **Monotonic ABI Generation (`abi_gen >= 1`):** Each ABI generation maps to a strictly increasing positive integer (`0.1.*.*` → `abi_gen = 1`, `0.2.*.*` → `abi_gen = 2`, etc.).
2. **Mach-O Linker Flags (on all `.bsmith` and `.so` libraries):**
   - Keep stable `@rpath/blacksmith.bsmith` install names (frozen prior lines are archived release artifacts, not side-by-side renamed SONAMEs).
   - `-Wl,-current_version,<abi_gen>.<min(F,255)>.<min(P,255)>`
   - `-Wl,-compatibility_version,<abi_gen>.0.0`
   - Example: Blacksmith `0.1.17.55` (`abi_gen = 1`) stamps `current version 1.17.55, compatibility version 1.0.0`.
3. **Pre-`dlopen` ABI & Feature Gate (Shopkeep):**
   - Every `.patron` bundle declares `sdk_abi = 1` (the Forge v1 contract struct ABI) and `min_sdk_version = <M.A.F.P>` (e.g. `0.4.0.0`) in `Contents/Resources/manifest.conf`.
   - Before calling `dlopen`, Shopkeep verifies:
     - **Forge contract ABI match:** `manifest.sdk_abi == BS_FORGE_ABI_VERSION` (when non-zero).
     - **Exact ABI generation & minimum additive feature check (when `min_sdk_version` is present):** `host.maturity == req.maturity`, `host.abi == req.abi`, and `host.feature >= req.feature` (cleanly blocks a Patron built for a prior ABI split from loading onto a newer split, or a Patron requiring a newer additive feature from loading onto an older runtime, while allowing older `M.A.0.0` Patrons to run on `M.A.F.P`).

### B. Apple `Info.plist` Projection (`Blacksmith.app` & `.patron` Bundles)
Apple's bundle specification defines `CFBundleShortVersionString` as three period-separated integers and `CFBundleVersion` as one to three integers. To stay 100% Apple-spec compliant while preserving full 4-part traceability:

| `Info.plist` Key | Mapped Value | Example (`0.1.17.55`) |
| :--- | :--- | :--- |
| `CFBundleShortVersionString` | `M.A.F` | `0.1.17` |
| `CFBundleVersion` | `P` | `55` |
| `BSFullVersion` | `M.A.F.P` | `0.1.17.55` |

All Blacksmith-controlled surfaces—the canonical C version header, `blacksmith-sdk.pc`, `.patron` `manifest.conf`, Nibbler `.nibble` `manifest.json`, `BlacksmithApp` UI, and documentation—always display and store the full 4-part **`M.A.F.P`**.

---

## 5. Single Source of Truth & Ecosystem Scope

| Component | Versioning Rule | Current Baseline (from Git History) |
| :--- | :--- | :--- |
| **Blacksmith Forge (`frumplethrall/Blacksmith.forge`)** — Core, Runtime, Casts (`vol.bsmith`), Windowing, Profiler HUD | Single numeric source of truth in `abi/bs_abi_version.h`. `Makefile`, Mach-O linker flags, game window title bars (`<Game> — Running on <Patron> <Ver> · Blacksmith <Ver>`), Nibbler Profiler HUD, Nibbler `manifest.json`, and `bs_host_get_version()` all derive directly from it and are verified by `make audit`. | **`0.4.6.0`** (`BS_ABI_GEN = 4`) |
| **Blacksmith SDK (`frumplethrall/Blacksmith.sdk`)** | Tracks the matching `Blacksmith.forge` ABI and `bs_abi_version.h` payload (`blacksmith-sdk.pc`, `bs-patron-pack`, `blacksmith-source.json` `kind = "sdk"`). | **`0.4.6.0`** (`BS_ABI_GEN = 4`) |
| **Blacksmith App (`frumplethrall/Blacksmith`)** | Uses the same `M.A.F.P` policy for the desktop app itself, while querying the linked `blacksmith.bsmith` runtime version dynamically via `bs_host_get_version()` and checking `masterlist.json` for updates. | **`0.1.11.0`** |
| **Out-of-Tree Patrons (`frumplethrall/Blacksmith.<name>.patron`)** | Each Patron owns its own `M.A.F.P` package version plus `sdk_abi` and `min_sdk_version` declaring the Blacksmith ABI it requires. Guest/upstream specification versions (such as Vulkan `1.4`, FSR `3.1`, or DLSS `3.5`) are kept as descriptive metadata rather than conflated with the Patron's package version. | `vk`: **`0.2.3.3`** · `xess`/`fsr`/`dlss`: **`0.2.1.0`** · `display`: **`0.2.0.1`** · `vkd3d`: **`0.2.0.1`** · `dxvk`: **`0.1.1.2`** · `gdi`/`overlay`: **`0.1.1.0`** · `spotify`: **`0.2.0.0`** · `d3d8`: **`0.3.0.0`** |
| **Shelves (`frumplethrall/Blacksmith.shelves`)** | Shelves package third-party upstream payloads (`shelf_mono`) or storefront recipes (`shelf_steam`) and preserve upstream payload versions (e.g., Wine-Mono `11.3.0`). | `shelf_mono`: **`11.3.0`** · `shelf_steam`: **`1.0.0.0`** |
| **Blacksmith Vineyard (`frumplethrall/Blacksmith.vineyard`)** | Optional on-demand LGPL-2.1 Wine patch series, `wineblacksmith` driver, `darwin_msync`, `lsteamclient` builders, and `shelf_wine1123` tracking the target upstream Wine version. | **`11.23`** |
| **Internal Disk Cache Epochs** (`BS_SMELTER_CACHE_EPOCH`) | Independent monotonic integer used purely to invalidate compiled on-disk `.metallib` caches when internal compiler codegen changes without affecting public ABI compatibility. | Monotonic integer (`50`+) |

See [SOURCE_AND_MASTERLIST_SPEC.md](SOURCE_AND_MASTERLIST_SPEC.md) for how `masterlist.json` and `blacksmith-source.json` use these 4-part versions and `abi_gen` checks during 1-click updates.

---

## 6. Release & ABI-Split Checklist

- **Bug Fix / Internal Change (`P`):** Increment `P` in `abi/bs_abi_version.h`, rebuild `all sdk runtime`, and verify `make audit` + `MTL_DEBUG_LAYER=1 make test`.
- **Additive ABI Feature (`F`):** Append new exports/fields without modifying existing offsets or signatures, increment `F`, reset `P = 0`, update `api_index/*.md`, rebuild SDK/runtime, and verify `make audit` + tests.
- **Breaking ABI Removal (`A`):**
  1. Tag and archive the final release of the outgoing line (`M.(A-1).F.P`) as a **feature-frozen** maintenance branch (major bug fixes only, `P` bumps only).
  2. Mark generation `A - 2` (if present) as **Legacy / EOL forever** (`current_abi_gen - old_abi_gen >= 2`).
  3. On the main branch, increment `A`, increment `abi_gen`, reset `F = 0` and `P = 0`, remove the deprecated ABI items, update `BS_FORGE_ABI_VERSION` / contract docs, and verify `make audit` rejects old-ABI Patrons pre-`dlopen`.
- **Iteration Milestone (`M`):** Declared explicitly by the project owner; follow the ABI-split checklist if accompanied by an ABI clean slate, or preserve `abi_gen` if binary compatibility is intentionally retained across the milestone tag.
