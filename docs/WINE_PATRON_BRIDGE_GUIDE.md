# Out-of-Tree Patron Wine Bridge Guide

This guide shows how any independent `<name>.patron` repository can expose a **Windows `.dll`** to Wine games running under Blacksmith—getting the exact same native **ARM64EC** fast-forward speed, **64 KiB command batch ring**, **32-bit i386 WoW64 pointer translation (`ptr_mask`)**, zero-copy UMA access, and automatic Steam prefix staging/unwind used by Blacksmith's Vulkan bridge—with **zero `DllMain` boilerplate, zero `.def` files, zero ARM64EC assembly, and zero edits to Blacksmith**.

See [ARCHITECTURE.md](ARCHITECTURE.md) for the workshop layer model, [RECOMP_SDK_GUIDE.md](RECOMP_SDK_GUIDE.md) for general `.patron` development, [API_REFERENCE.md](API_REFERENCE.md) for symbol references, and [SOURCE_AND_MASTERLIST_SPEC.md](SOURCE_AND_MASTERLIST_SPEC.md) for GitHub Release manifest stamping.

---

## How It Works

Instead of hardcoding new ingress opcodes inside Blacksmith for every plugin, Shopkeep Ingress provides three generic Guest RPC opcodes (`BS_INGRESS_OP_PATRON_BIND`, `BS_INGRESS_OP_PATRON_CALL`, `BS_INGRESS_OP_PATRON_BATCH`) backed by a 64-slot lock-free atomic channel table:

```mermaid
flowchart LR
    EXE["Windows Game (.exe)\n64-bit x64 or 32-bit i386"]
    PEDLL["Generated <dll>.dll\n(ARM64EC native / i386 WoW64)\n64 KiB Batch Ring"]
    INGDLL["bs_forge_ingress.dll\n(__wine_unix_call)"]
    UX["bs_forge_ingress.so\nWoW64 ptr_mask xlat + O(1) channel"]
    PAT["Your <name>.patron (macOS arm64)\nTyped C23 handlers + Forge doorways"]

    EXE --> PEDLL
    PEDLL --> INGDLL
    INGDLL --> UX
    UX --> PAT
```

1. **Bind once, dispatch in O(1):** On the first call into your DLL, the SDK runtime (`bs_wine_patron_bridge.c`) loads `bs_forge_ingress.dll`, idempotently starts the ingress runtime if needed, and resolves your Patron's Forge capability (`"guest.rpc.<name>"`) into a small integer channel ID (`1..64`). Every subsequent call uses that integer ID with zero string lookups and zero locks on the hot path.
2. **Automatic 64 KiB Guest Command Batch Ring:** Functions declared as `batch` pack into a 64 KiB ring buffer in guest memory (`BS_WPB_BATCH_CAP`) and flush automatically when full, before any `flush`/`sync` call, or on DLL detach—turning hundreds of small calls into a single Wine UnixLib transition.
3. **Automatic bidirectional 32-bit WoW64 `ptr_mask` translation:** Bits `0..15` (`BS_WPB_PTR_MASK_IN(q)` / `BS_INGRESS_PTR_MASK_IN(q)`) flag 64-bit guest pointer slots inside `in_ptr` to translate `guest32 -> host64` out of Wine's `0x8000000000` guest window on a scratch copy without mutating the guest struct. Bits `16..31` (`BS_WPB_PTR_MASK_OUT(q)` / `BS_INGRESS_PTR_MASK_OUT(q)`) flag 64-bit host pointer slots inside `out_ptr` (such as mapped UMA addresses) to translate `host64 -> guest32` on return, failing closed (returning `BS_WPB_ERR_FAILED` and zeroing output) if the host pointer lies outside the 32-bit guest aperture.
4. **Automatic staging & unwind:** `bs-patron-pack` embeds your compiled `arm64ec/` and `i386/` DLLs inside `<name>.patron/Contents/Resources/wine/<arch>/` and records `wine_*` rules in `manifest.conf` before `codesign`. At game launch, `bin/bs_shopkeep_runner` stages enabled Patron DLLs into `system32/` and `syswow64/`, appends `WINEDLLOVERRIDES`, backs up any stock DLL, and unwinds everything cleanly on exit.

> **Why `SDK/share/wine/` instead of `SDK/include/`?** `SDK/include/` stays 100% free of Win32/Wine headers (enforced by Gate A24). The Win32 PE runtime (`bs_wine_patron_bridge.h` and `bs_wine_patron_bridge.c`) lives in `SDK/share/wine/` and is included automatically via `BS_PE_CFLAGS`.

---

## Step 1 — Declare Your DLL Surface (`wine_bridge.conf`)

Write a small declarative config naming the Windows DLL, its `"guest.rpc.<name>"` Forge capability, target architectures, override policy, and exported functions:

```ini
# wine_bridge.conf
dll        = bs_demo_bridge.dll
capability = guest.rpc.demo_bridge
arches     = arm64ec,i386
override   = native

# mode  sub_op  ExportName(args...) -> return_type
batch   1  DemoAccumAdd(in delta i32) -> void
flush   2  DemoAccumGet() -> i64
sync    3  DemoXorTransform(in_buf src ptr, in len u32, out_buf dst ptr, in key u32, out checksum u32) -> u32
```

### Configuration Keys

| Key | Default | Meaning |
| :--- | :--- | :--- |
| `dll` | *(required)* | Target Windows DLL filename (e.g., `my_api.dll`, lowercase, no path separators). |
| `capability` | *(required)* | Forge capability name (`1..47` chars, conventionally `"guest.rpc.<name>"`, `BS_GUEST_RPC_CAP_PREFIX`). |
| `arches` | `arm64ec,i386` | Target PE architectures to build (`arm64ec`, `x64`, `i386`). |
| `override` | `native` | Wine DLL override written to `WINEDLLOVERRIDES`: `native`, `builtin`, `native,builtin`, or `builtin,native`. |
| `if_present` | *(empty)* | Optional comma-separated filenames in the game directory; if set, `bin/bs_shopkeep_runner` only stages this DLL when at least one marker file exists next to the game `.exe`. |
| `call_conv` | `cdecl` | Win32 calling convention on exported DLL functions: `cdecl` or `stdcall` (`WINAPI`). |
| `prefix` | *(DLL stem)* | C identifier prefix for generated filenames, wire structs, and `p_<prefix>_wine_*` symbols. |
| `copy` | `0` | Set `copy = 1` to force physical file copies instead of symlinks when staging into the Wine prefix. |

### Function Modes, Directions & Types

- **Modes:**
  - `batch`: Fire-and-forget; appends an 8-byte-aligned packet into the 64 KiB client ring. Must return `void` and take only `in` scalar arguments (no `out`, `in_buf`, or `out_buf` pointers).
  - `flush`: Flushes any pending batched calls first, then invokes the macOS Patron synchronously.
  - `sync`: Flushes any pending batched calls (guaranteeing strict in-order execution), then invokes the macOS Patron synchronously with full support for `in_buf`, `out_buf`, `out`, and scalar return values.
- **Sub-op IDs:** Unique integers in `1..65535` (dispatched via an O(1) function-pointer table on the macOS host side).
- **Directions:** `in` (scalar input), `out` (scalar output pointer), `in_buf` (read-only guest pointer, type must be `ptr`), `out_buf` (writable guest pointer, type must be `ptr`). Up to 16 input pointer arguments per function (bits `0..15` of `ptr_mask`; bits `16..31` are reserved for `BS_WPB_PTR_MASK_OUT` host-to-guest output pointers).
- **Scalar types:** `i32` (`int32_t`), `u32` (`uint32_t`), `i64` (`int64_t`), `u64` (`uint64_t`), `f32` (`float`), `f64` (`double`), plus `void` for return types. Both sides emit explicit tail padding and `_Static_assert(sizeof(...) == N)` checks so 32-bit i386 PE, 64-bit ARM64EC PE, and 64-bit macOS arm64 layouts are guaranteed identical at compile time.

---

## Step 2 — Generate the Bridge (`bs-patron-winegen`)

Run `bs-patron-winegen` (exposed as `BS_SDK_WINEGEN` in `blacksmith-sdk.mk`):

```sh
"$HOME/Library/Application Support/Blacksmith/SDK/bin/bs-patron-winegen" wine_bridge.conf --out-dir gen
```

This generates **5 files** under `gen/`:

1. **`<prefix>_wine_pe.c`** — Complete Win32/ARM64EC/i386 DLL source (`DllMain`, bind-once, batch push, sync/flush call packing, `ptr_mask`, and `_Static_assert` wire checks).
2. **`<prefix>_wine_pe.def`** — `EXPORTS` definition file for clean ARM64EC fast-forward and unmangled i386 exports.
3. **`<prefix>_wine_host.h`** — Pure-C23 macOS header (zero `static inline`) defining `P_<PREFIX>_WINE_CAP_NAME`, `p_<prefix>_wine_ops_t`, `p_<prefix>_wine_rpc_t`, and `p_<prefix>_wine_init_rpc()`.
4. **`<prefix>_wine_host.c`** — Pure-C23 macOS Guest RPC dispatcher implementing `bs_guest_rpc_service_v1_t::call` and `exec_batch` via an O(1) table-driven function-pointer array.
5. **`<prefix>_wine_manifest.conf`** — Ready-to-embed `wine_dlls`, `wine_override`, `wine_if_present`, and `wine_copy` keys consumed by `bs-patron-pack --wine-conf`.

---

## Step 3 — Implement Your macOS Patron Handlers

Your macOS Patron only writes normal typed C23 functions and registers `&ctx->rpc.service` in Forge's capability registry:

```c
#include "bs_bellows_mem_ops.h"
#include "bs_forge_services_contract.h"
#include "bs_demo_bridge_wine_host.h"

#include <stddef.h>
#include <stdint.h>

typedef struct p_demo_ctx {
    p_bs_demo_bridge_wine_rpc_t rpc;
    int64_t                     accum;
} p_demo_ctx_t;

static int demo_accum_add(void *ctx, int32_t delta) {
    ((p_demo_ctx_t *)ctx)->accum += (int64_t)delta;
    return BS_FORGE_OK;
}

static int demo_accum_get(void *ctx, int64_t *out_ret) {
    *out_ret = ((p_demo_ctx_t *)ctx)->accum;
    return BS_FORGE_OK;
}

static int demo_xor_transform(void *ctx, const void *src, uint32_t len, void *dst,
                              uint32_t key, uint32_t *checksum, uint32_t *out_ret) {
    (void)ctx;
    if (!src || !dst || len == 0u || len > 65536u) return BS_FORGE_ERR_INVALID;
    const uint8_t *in_b  = (const uint8_t *)src;
    uint8_t       *out_b = (uint8_t *)dst;
    uint32_t       sum   = 0u;
    for (uint32_t i = 0u; i < len; i++) {
        uint8_t v = (uint8_t)(in_b[i] ^ (uint8_t)(key & 0xFFu));
        out_b[i] = v;
        sum += (uint32_t)v;
    }
    *checksum = sum;
    *out_ret  = len;
    return BS_FORGE_OK;
}

static int demo_init(const bs_forge_services_v1_t *svc, void **out_ctx) {
    if (!svc || !out_ctx) return BS_FORGE_ERR_INVALID;
    p_demo_ctx_t *c = (p_demo_ctx_t *)bs_mem_host_calloc(NULL, 1u, sizeof(*c));
    if (!c) return BS_FORGE_ERR_NOMEM;

    static const p_bs_demo_bridge_wine_ops_t kOps = {
        .DemoAccumAdd     = demo_accum_add,
        .DemoAccumGet     = demo_accum_get,
        .DemoXorTransform = demo_xor_transform,
    };
    p_bs_demo_bridge_wine_init_rpc(&c->rpc, &kOps, c);

    bs_cap_desc_v1_t cap = {
        .size          = (uint32_t)sizeof(bs_cap_desc_v1_t),
        .domain        = BS_CAP_DOMAIN_FEATURE, /* BS_CAP_DOMAIN_ANY resolves all domains */
        .cap_name      = P_BS_DEMO_BRIDGE_WINE_CAP_NAME,
        .provider_name = "demo_bridge.1.0",
        .impl_version  = BS_CAP_VERSION(1u, 0u, 0u),
        .priority      = BS_CAP_PRIO_DROPIN,
        .abi_version   = BS_GUEST_RPC_ABI_V1,
        .service_ptr   = &c->rpc.service,
    };
    int rc = svc->register_capability(svc->host_ctx, svc->self_service_id, &cap);
    if (rc != BS_FORGE_OK) {
        bs_mem_host_free(NULL, c);
        return rc;
    }
    *out_ctx = c;
    return BS_FORGE_OK;
}

static void demo_shutdown(void *ctx) { bs_mem_host_free(NULL, ctx); }

static const bs_forge_services_contract_v1_t kDemoContract = {
    .size           = (uint32_t)sizeof(bs_forge_services_contract_v1_t),
    .abi_version    = BS_FORGE_ABI_VERSION,
    .service_id     = 0u,
    .name           = "demo_bridge.v1",
    .init           = demo_init,
    .shutdown       = demo_shutdown,
    .event_priority = BS_FORGE_PRIO_NORMAL,
    .display_name   = "Demo Wine Bridge Patron",
};

const bs_forge_services_contract_v1_t *p_demo_bridge_get_contract_v1(void) {
    return &kDemoContract;
}
```

Inside your handlers you can use all 11 Forge doorways (`"forge.resource.v1"`, `"forge.shader.v1"`, `"forge.frame.v1"`, `"forge.temper.v1"`, `"forge.audio.v1"`, etc.) exactly like any other Patron.

---

## Step 4 — Build & Pack With `blacksmith-sdk.mk`

`blacksmith-sdk.mk` automatically discovers `arm64ec-w64-mingw32-gcc` (`BS_PE_EC_CC`), `x86_64-w64-mingw32-gcc` (`BS_PE_X64_CC`), and `i686-w64-mingw32-gcc` (`BS_PE_I386_CC`) and supplies strict `-std=c23 -fno-builtin -Wall -Wextra -Werror` flags (`BS_PE_CFLAGS`) plus the exact ARM64EC (`BS_PE_EC_LDFLAGS`) and i386 (`BS_PE_I386_LDFLAGS`) linker flags:

```makefile
BLACKSMITH_SDK ?= $(HOME)/Library/Application Support/Blacksmith/SDK
_BS_SP         := $(subst ,, )
include $(subst $(_BS_SP),\$(_BS_SP),$(BLACKSMITH_SDK))/share/blacksmith-sdk.mk

GEN := build/gen

all: build/demo_bridge.patron

$(GEN)/bs_demo_bridge_wine_pe.c $(GEN)/bs_demo_bridge_wine_pe.def \
$(GEN)/bs_demo_bridge_wine_host.h $(GEN)/bs_demo_bridge_wine_host.c \
$(GEN)/bs_demo_bridge_wine_manifest.conf: wine_bridge.conf
	$(BS_SDK_WINEGEN) $< --out-dir $(GEN)

build/obj/demo_patron.o: src/demo_patron.c $(GEN)/bs_demo_bridge_wine_host.h
	@mkdir -p build/obj
	$(BS_CC) $(BS_PATRON_CFLAGS) -I$(GEN) -c $< -o $@

build/obj/demo_host.o: $(GEN)/bs_demo_bridge_wine_host.c $(GEN)/bs_demo_bridge_wine_host.h
	@mkdir -p build/obj
	$(BS_CC) $(BS_PATRON_CFLAGS) -I$(GEN) -c $< -o $@

build/obj/p_entry.o: $(BS_SDK_ENTRY_C)
	@mkdir -p build/obj
	$(BS_CC) $(BS_PATRON_CFLAGS) -DBS_PATRON_ENTRY_FN=p_demo_bridge_get_contract_v1 \
		-DBS_PATRON_META_STEM='"demo_bridge"' \
		-DBS_PATRON_META_TITLE='"Demo Wine Bridge Patron"' -c $< -o $@

build/obj/demo_bridge.bin: build/obj/demo_patron.o build/obj/demo_host.o build/obj/p_entry.o
	$(BS_CC) $(BS_PATRON_LDFLAGS) -o $@ $^ $(BS_SDK_HOST_LIB)

build/wine/arm64ec/bs_demo_bridge.dll: $(GEN)/bs_demo_bridge_wine_pe.c $(BS_SDK_WINE_BRIDGE_C) $(GEN)/bs_demo_bridge_wine_pe.def
	@mkdir -p build/wine/arm64ec
	$(BS_PE_EC_CC) $(BS_PE_CFLAGS) $(BS_PE_EC_LDFLAGS) $^ -o $@

build/wine/i386/bs_demo_bridge.dll: $(GEN)/bs_demo_bridge_wine_pe.c $(BS_SDK_WINE_BRIDGE_C) $(GEN)/bs_demo_bridge_wine_pe.def
	@mkdir -p build/wine/i386
	$(BS_PE_I386_CC) $(BS_PE_CFLAGS) $(BS_PE_I386_LDFLAGS) $^ -o $@

build/demo_bridge.patron: build/obj/demo_bridge.bin \
                          build/wine/arm64ec/bs_demo_bridge.dll \
                          build/wine/i386/bs_demo_bridge.dll \
                          $(GEN)/bs_demo_bridge_wine_manifest.conf
	$(BS_SDK_PACK) --name demo_bridge --bin build/obj/demo_bridge.bin --out $@ \
		--title "Demo Wine Bridge Patron" --version 0.1.0.0 --min-sdk $(BS_SDK_VERSION) \
		--provides "guest.rpc.demo_bridge" \
		--wine-dir build/wine --wine-conf $(GEN)/bs_demo_bridge_wine_manifest.conf
```

Drop `build/demo_bridge.patron` into `~/Library/Application Support/Blacksmith/Patrons/`—or publish it on GitHub Releases with a `blacksmith-source.json` manifest so users can install and update it with one click.

---

## How Pre-Launch Staging & Unwind Work

When Steam or `bin/bs_shopkeep_runner` launches a Windows game, every bundled `.patron` Wine payload is planned inside Blacksmith's single unified launch planner alongside non-Patron platform Shelves:

1. **Zero-`dlopen` inspection:** `bs_shopkeep_patron_inspect_wine()` reads each `.patron` bundle's `Contents/Resources/manifest.conf` into `bs_patron_wine_spec_t` (including `bs_patron_wine_cap_rule_t`, `bs_patron_wine_aux_rule_t`, and `bs_patron_wine_alias_t`) and probes `Contents/Resources/wine/{arm64ec,x64,i386}/` without loading any code.
2. **Manifest staging rules (`manifest.conf` / `--wine-conf`):**
   - `wine_dlls = a.dll, b.dll` — Unconditional DLLs staged from `wine/{arm64ec,x64,i386}/`.
   - `wine_cap_dll = <cap> : <dll1>, <dll2>` — Capability-arbitrated DLLs staged only when this Patron wins `<cap>` under `patrons.conf` pins (`cap:<cap> = <stem>`) and load-order rank across all enabled installed Patrons.
   - `wine_fallback_cap_dll = <cap> : <dll1>, <dll2>` — Fallback capability-arbitrated DLLs staged in Pass 4 only for architectures where no primary or `wine_aux_dll` provider staged `<dll>` (still promoted to Pass 0/1 when explicitly pinned via `cap:<cap> = <stem>` in `patrons.conf`).
   - `wine_aux_dll = <dll> : <cap1>, <cap2>` — Co-staged helper DLL (such as `dxgi.dll`) staged whenever any listed capability is won by any active Patron or Shelf.
   - `wine_dll_alias = <dst.dll> : <src.dll>` — Maps a staged prefix filename to another bundled DLL in `wine/<arch>/` (e.g., `nvngx_dlss.dll : _nvngx.dll`).
   - `wine_requires_staged = <dep.dll>` — Per-architecture fail-closed dependency gate (e.g., `vulkan-1.dll`): 64-bit and 32-bit DLLs only stage when `<dep.dll>` is already staged for that architecture.
   - `wine_cert = <name>.json` — Optional Authenticode root certificate JSON bundled at `Contents/Resources/wine/<name>.json` and seeded atomically into `system.reg` (backed up and restored on exit).
   - `wine_gate = dlss` / `wine_if_present = <file1>,<file2>` — Optional feature gate or game-directory marker filter; disabled Patrons (`-stem` / `!stem` in `patrons.conf`) are skipped completely.
   - `wine_override = native | builtin | disabled | native,builtin | builtin,native` and `wine_copy = 0 | 1`.
3. **Architecture-matched staging:** `arm64ec/<dll>` (falling back to `x64/<dll>`) stages into `drive_c/windows/system32/`, and `i386/<dll>` stages into `drive_c/windows/syswow64/`. Any pre-existing stock DLL is backed up automatically.
4. **Automatic `WINEDLLOVERRIDES`:** Appends `<dll_base>=<mode>` (e.g. `bs_demo_bridge=n`, plus `winevulkan=d` whenever `vulkan-1.dll` is staged) into the launched process's `WINEDLLOVERRIDES`.
5. **Clean unwind on exit:** When the game exits (or receives `SIGTERM`/`SIGINT`), `bin/bs_shopkeep_runner` removes the staged DLLs and restores any backed-up stock DLLs and registry files so the Wine prefix stays spotless.

---

## Advanced: Zero-Copy UMA & Vulkan Interop

If you hand-write custom logic alongside `bs_wine_patron_bridge.h` in a PE DLL, two extra runtime helpers are built in:

- **Zero-copy UMA pool (`bs_wine_patron_get_uma`):** Queries Blacksmith's shared 16 KiB-aligned UMA pool (`out_base`, `out_bytes`) for high-throughput bulk uploads without copying across the Wine boundary.
- **Vulkan image & command-buffer interop (`bs_wine_patron_bind_vk_interop`):** Binds Blacksmith's `vulkan-1.dll` interop entry points (`bs_vk_pe_resolve_image(uint64_t vk_image_or_view, uint32_t *out_slot, uint32_t *out_gen)` via `c->p_vk_resolve_image` and `bs_vk_pe_record_fx_encode(void *vk_cmdbuf, const void *fx_encode_params)` via `c->p_vk_record_fx`) so upscalers, frame-gen layers, or graphics plugins can resolve a guest `VkImage`/`VkImageView` into its `(slot, gen)` host handle or record `bs_core_fx_encode_t` ops onto an active Vulkan command buffer.
- **Win32 Display & Hardware Input (`bs_wine_patron_display.h` + `BS_SDK_WINE_DISPLAY_C`):** Graphics Patrons with a Win32 swapchain/device call `bs_wpb_display_create()`, `bs_wpb_display_resize()`, `bs_wpb_display_present()`, and `bs_wpb_display_destroy()` instead of re-implementing `HWND` discovery, `BS_INGRESS_WINDOW_FULL` upgrade via `BS_INGRESS_PE_SYM_START`, Forge `"display.v1"` surface/present routing, or a `THREAD_PRIORITY_HIGHEST` `BS_WPB_OP_DISP_WAIT_CMDS` input waiter thread.
- **Zero CRT memory/heap relocs on ARM64EC:** Use `bs_wine_patron_copy()`, `bs_wine_patron_zero()`, `bs_wine_patron_calloc()`, and `bs_wine_patron_free()` (backed by Win32 `GetProcessHeap()` / `HeapAlloc` / `HeapFree`) inside PE code instead of `memcpy`/`memset`/`calloc`/`free` so compiled ARM64EC object files remain 100% free of CRT memory and heap relocations under `-fno-builtin`.

---

## Verification Checklist

Before shipping your Patron bundle:

- `codesign --verify --deep --strict build/<name>.patron` passes cleanly (signing covers both `Contents/MacOS/<name>` and `Contents/Resources/wine/*/*.dll`).
- `otool -hv build/<name>.patron/Contents/MacOS/<name>` reports `MH_BUNDLE`, `nm -gU` exports strictly `_bs_forge_plugin_get_abi_v1`, and `otool -L` links only `@rpath/blacksmith.bsmith` + `/usr/lib/*`.
- `arm64ec-w64-mingw32-nm -u` on your compiled PE `.o` files shows zero `memcpy`/`memset`/`memmove` references.
- Both 64-bit (`x64` → `arm64ec/` DLL) and 32-bit (`i386` → `i386/` DLL) test `.exe`s pass through `bin/bs_shopkeep_runner` under `MTL_DEBUG_LAYER=1` with zero Metal API validation warnings, and `system32/` + `syswow64/` are clean after exit.
- `$(BS_SDK_SOURCE_AUDIT) --check-source blacksmith-source.json --patron-manifest build/<name>.patron/Contents/Resources/manifest.conf` passes cleanly (4-part version and `min_sdk_version` in sync).
