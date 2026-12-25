# Blacksmith C4 Sealed SDK API Reference

`SDK/include/` ships **56 pure-C23 `.h` headers** (C++20-compatible via `extern "C"`, zero `static inline` functions) plus **2 grandfathered C++20 `.hpp` headers** (`bs_bellows_mem_cpp.hpp`, `bs_smelter_ops_cpp.hpp`). None of them leak Objective-C, Metal, AppKit, Foundation, IOSurface, GameController, AudioToolbox, Vulkan, Win32, or Patron-private internals—so you can include them cleanly from plain C23, C++20, Swift, or Rust FFI. Win32/ARM64EC/i386 PE bridge headers stay isolated under `SDK/share/wine/`.

For architectural context, start with [ARCHITECTURE.md](ARCHITECTURE.md); for step-by-step tutorials, see [RECOMP_SDK_GUIDE.md](RECOMP_SDK_GUIDE.md), [WINE_PATRON_BRIDGE_GUIDE.md](WINE_PATRON_BRIDGE_GUIDE.md), [OVERLAY_PLUGIN_GUIDE.md](OVERLAY_PLUGIN_GUIDE.md), [VERSIONING.md](VERSIONING.md), and [SOURCE_AND_MASTERLIST_SPEC.md](SOURCE_AND_MASTERLIST_SPEC.md). (If you are working inside `frumplethrall/Blacksmith.forge`, `API_INDEX.md` routes internal box-private symbols as well.)

---

## Quick Include Matrix: Which Headers Should I Use?

Blacksmith keeps a clean line between **Host apps** (which boot the runtime and own the macOS window) and **`.patron` plugins** (which plug into Forge without knowing how the host booted):

| If you are building... | Link against | Safe headers to include | Avoid including |
| :--- | :--- | :--- | :--- |
| **An out-of-tree `<name>.patron` plugin** (`MH_BUNDLE`) | `@rpath/blacksmith.bsmith` | `bs_forge_services_contract.h`, `bs_forge_runtime_contract.h`, the 11 `bs_forge_*_contract.h` doorways, `bs_abi_*.h`, `bs_core_abi.h`, `bs_bellows_*.h`, `bs_nibbler.h` | `bs_shopkeep_*.h`, `bs_forge.h`, `bs_core.h`, `bs_window*.h`, or calling direct Spine/Cast C functions (`bs_anvil_*`, `bs_tongs_*`, `bs_smelter_*`, `bs_cast_vol_*`)—always go through Forge's doorways |
| **A native macOS host, static recomp, or desktop app** (like `BlacksmithApp`) | `@rpath/blacksmith.bsmith` | Everything above **plus** `bs_shopkeep_host.h`, `bs_shopkeep_patron_manifest.h`, `bs_shopkeep_policy.h`, `bs_shopkeep_hotkeys.h`, `bs_shopkeep_version.h`, `bs_forge.h`, `bs_core.h`, `bs_window.h`, `bs_window_overlay.h`, `bs_nibbler_contract.h`, and Spine/Cast host headers | Private internal headers from `Blacksmith.forge` |
| **A zero-framework companion tool** (like `libp_overlay_client.dylib`) | `libbs_bellows.a` + `/usr/lib/libSystem.B.dylib` | `bs_bellows_*.h`, `bs_abi_*.h` | `blacksmith.bsmith` or any Forge/Core/Window header |
| **A Patron's Windows PE Wine bridge DLL** (`arm64ec` / `i386` / `x64`) | `SDK/share/wine/bs_wine_patron_bridge.c` (compiled with `BS_PE_CFLAGS`) | `bs_wine_patron_bridge.h` (from `SDK/share/wine/`) + generated `<prefix>_wine_pe.c` | Any macOS header under `SDK/include/` or Blacksmith's source repo |
| **A C++20 game or plugin** | `@rpath/blacksmith.bsmith` | Any pure-C23 `.h` header above (all wrapped in `extern "C"`), while keeping standard C++20 STL (`std::vector`, `std::string`) internally | The two grandfathered `.hpp` headers—those exist strictly for Smelter and `vk.patron`'s SPIR-V kit until their C23 rewrite |

---

## 1. Host Runtime, Manifest Inspector, Policy, Hotkeys & Versioning (Host / App Only)

**Headers (5):** `bs_shopkeep_host.h`, `bs_shopkeep_patron_manifest.h`, `bs_shopkeep_policy.h`, `bs_shopkeep_hotkeys.h`, `bs_shopkeep_version.h`
**Library:** `blacksmith.bsmith`

Shopkeep is the **startup coordinator** of Blacksmith. Native macOS apps, static recompilations, and `BlacksmithApp` use `bs_shopkeep_host.h` to boot a completely Wine/Vulkan/Patron-free runtime (`bs_window` + `bs_core` + `bs_forge` + Profiler HUD), run the Thread-0 macOS AppKit loop without blocking rendering, and optionally load `.patron` / `.bsmith` plugins from disk.

The two companion headers (`bs_shopkeep_patron_manifest.h` and `bs_shopkeep_policy.h`) are **zero-`dlopen`** inspection tools—meaning a launcher or desktop UI can list installed `.patron` bundles, read their display names, versions, `provides`/`requires` capabilities, and apply `patrons.conf` load order or `!disabled` rules without ever executing untrusted plugin code.

```c
#include "bs_shopkeep_host.h"
#include "bs_shopkeep_patron_manifest.h"
#include "bs_shopkeep_policy.h"

/* Inspect an installed .patron bundle statically (zero dlopen) */
bs_patron_manifest_t mf = {0};
if (bs_shopkeep_patron_inspect(vk_patron_path, &mf) == BS_PATRON_MANIFEST_OK) {
    /* mf.stem == "vk", mf.display_name, mf.version, mf.provides[], mf.requires[] */
}

/* Boot a windowed host, load Patrons, run frames, and fence callbacks before teardown */
bs_host_create_info_t info = {
    .size         = (uint32_t)sizeof(info),
    .abi_version  = BS_HOST_ABI_VERSION,
    .width        = 1280u,
    .height       = 720u,
    .window_mode  = BS_HOST_WINDOW_FULL,
    .window_title = "Blacksmith Host",
    .patrons_dir  = patrons_dir, /* e.g. <app_data>/Patrons via bs_shopkeep_app_data_dir() */
};
bs_host_t *host = bs_host_create(&info);
if (host) {
    bs_host_run_desc_t run = { .tick_fn = my_tick, .user_ctx = nullptr, .max_frames = 0u };
    (void)bs_host_run(host, &run);
    bs_host_fence_callbacks(host, 2000u);
    bs_host_destroy(host);
}
```

| Header | Key Symbols | What it does |
| :--- | :--- | :--- |
| `bs_shopkeep_host.h` | `bs_host_t`, `bs_host_create_info_t`, `BS_HOST_ABI_VERSION`, `BS_HOST_WINDOW_HEADLESS`, `BS_HOST_WINDOW_FULL`, `BS_HOST_WINDOW_EXTERNAL_PRESENT`, `bs_host_create`, `bs_host_fence_callbacks`, `bs_host_destroy`, `bs_host_shutdown_non_appkit` | Boots and tears down the Wine/Vulkan/Patron-free runtime in strict DAG order, with a callback fence to drain in-flight window/present callbacks cleanly before teardown. |
| `bs_shopkeep_host.h` | `bs_host_run_desc_t`, `bs_host_tick_fn_t`, `bs_host_run`, `bs_host_request_quit`, `bs_host_enable_window`, `bs_host_ensure_app_loop`, `bs_host_inject_input`, `bs_host_inject_gamepad` | Drives macOS Thread-0 AppKit while ticking your worker thread each frame, promotes headless hosts to a live window without restarting Core, and injects synthetic keyboard/mouse/gamepad events. |
| `bs_shopkeep_host.h` | `bs_host_register_contract`, `bs_host_load_plugin`, `bs_host_load_patrons_dir`, `bs_host_load_casts_dir`, `bs_host_load_authority_file`, `bs_host_set_patron_authority`, `bs_host_is_patron_disabled`, `bs_host_lookup_service`, `bs_host_resolve_capability`, `bs_host_list_capabilities` | Registers static contracts or loads dynamic `.patron`/`.bsmith`/`.dylib` plugins (`BS_HOST_PLUGIN_EXPORT_SYMBOL`), applies `patrons.conf` load priority, and resolves winning capabilities across all 4 domains. |
| `bs_shopkeep_host.h` | `bs_host_get_forge`, `bs_host_get_core`, `bs_host_get_nibbler`, `bs_host_get_anvil`, `bs_host_get_display_metrics`, `bs_host_get_temper_profile`, `bs_host_get_uma_pool`, `bs_host_ensure_uma_pool`, `bs_host_set_external_uma_pool`, `bs_host_lookup_window_v1`, `bs_host_lookup_frame_v1` | Accesses host-owned runtime objects, live display metrics, resolved Hardware Temper profile (`bs_host_create_info_t.temper_override`), lazy or caller-owned 16 KiB-aligned UMA pools, and ABI-checked doorways. |
| `bs_shopkeep_patron_manifest.h` | `bs_patron_manifest_t`, `bs_patron_scan_cb_t`, `bs_shopkeep_patron_inspect`, `bs_shopkeep_patron_scan_dir`, `bs_shopkeep_patron_resolve_exec`, `BS_PATRON_MANIFEST_OK`, `BS_PATRON_WINE_MAX_DLLS`, `BS_PATRON_WINE_NAME_MAX`, `bs_patron_wine_spec_t`, `bs_shopkeep_patron_inspect_wine` | Statically reads `<name>.patron/Contents/Resources/manifest.conf` (Mach-O `"BSPATRN1"` fallback), resolves bundle executables, and inspects bundled `wine/{arm64ec,x64,i386}` PE DLLs + `wine_*` staging rules without `dlopen`. |
| `bs_shopkeep_policy.h` | `bs_shopkeep_policy_t`, `bs_shopkeep_policy_create`, `bs_shopkeep_policy_destroy`, `bs_shopkeep_policy_load_file`, `bs_shopkeep_policy_normalize`, `bs_shopkeep_policy_is_disabled`, `bs_shopkeep_policy_rank`, `bs_shopkeep_policy_get_pin`, `bs_shopkeep_policy_resolve_path`, `bs_shopkeep_app_data_dir` | Parses `patrons.conf`, normalizes `.patron`/`.bsmith`/`.dylib` stems, evaluates `!disabled` rules, ranks Patron authority, queries per-capability `cap:` pins, and resolves the App Data Root. |
| `bs_shopkeep_hotkeys.h` | `BS_HOTKEYS_OK`, `bs_shopkeep_hotkeys_defaults`, `bs_shopkeep_hotkeys_resolve_path`, `bs_shopkeep_hotkeys_load_file`, `bs_shopkeep_hotkeys_save_file`, `bs_shopkeep_hotkeys_parse_spec`, `bs_shopkeep_hotkeys_format_spec`, `bs_shopkeep_hotkeys_format_display` | Conflict-checked dynamic Nibbler & HUD hotkey persistence (`hotkeys.conf`), parser, and macOS glyph/ASCII formatter shared by `bs_host` and `BlacksmithApp`. |
| `bs_shopkeep_version.h` | `bs_shopkeep_version_parse`, `bs_shopkeep_version_format`, `bs_shopkeep_version_check_compat`, `bs_shopkeep_version_support_state` | Strict 4-part `M.A.F.P` parser/formatter, pre-`dlopen` ABI split & minimum feature floor checker, and 2-generation maintenance-window classifier. |

---

## 2. Forge Plugin Desk, Patron-Safe Runtime & 11 Direct Doorways

**Headers (14):** `bs_forge_services_contract.h`, `bs_forge_runtime_contract.h`, `bs_forge_{resource,shader,pso,binding,frame,display,sync,polish,window,audio,temper}_contract.h` (**Patron-safe**), plus `bs_forge.h` (**Host-only**)
**Library:** `blacksmith.bsmith`

Forge is the **front desk** between plugins and Blacksmith's engines. When Shopkeep loads a Patron, Forge hands its `init()` function a `const bs_forge_services_v1_t *svc` pointer. From there, your Patron looks up whichever of Forge's **11 direct const-table doorways** it needs—once at startup—and calls straight into the owning box underneath with **zero wrapper overhead and zero per-call lookups**.

Forge also runs Blacksmith's **4-domain capability registry** (`BS_CAP_DOMAIN_CAST`, `BS_CAP_DOMAIN_POLISH`, `BS_CAP_DOMAIN_DRIVER`, `BS_CAP_DOMAIN_FEATURE`), automatically picking the winning provider by `(priority DESC, impl_version DESC)` while honoring user overrides in `patrons.conf`, and routes input/window/gamepad events in descending `event_priority` order (halting as soon as a higher-priority Patron like `overlay.patron` returns `BS_FORGE_CONSUMED`).

```c
#include "bs_forge_services_contract.h"
#include "bs_forge_runtime_contract.h"
#include "bs_forge_resource_contract.h"
#include "bs_forge_frame_contract.h"

/* Inside a Patron's init(): look up doorways once and load env config declaratively */
typedef struct my_cfg {
    int      enable_cache;
    uint32_t max_threads;
} my_cfg_t;

static const bs_forge_env_spec_t kEnvSpecs[] = {
    { "MY_PATRON_CACHE",   BS_FORGE_ENV_BOOL, offsetof(my_cfg_t, enable_cache), sizeof(int),      1u, 0u,  nullptr },
    { "MY_PATRON_THREADS", BS_FORGE_ENV_U32,  offsetof(my_cfg_t, max_threads),  sizeof(uint32_t), 4u, 16u, nullptr },
};

static int my_patron_init(const bs_forge_services_v1_t *svc, void **out_ctx) {
    const bs_forge_resource_service_v1_t *res   = bs_forge_lookup_resource_v1(svc);
    const bs_forge_frame_service_v1_t    *frame = bs_forge_lookup_frame_v1(svc);
    if (!res || !frame) return BS_FORGE_ERR_NOENT;

    my_cfg_t cfg = {0};
    bs_forge_env_load_table(&cfg, sizeof(cfg), kEnvSpecs, 2u);
    *out_ctx = make_my_ctx(res, frame, &cfg);
    return BS_FORGE_OK;
}
```

### Core Plugin Contract & Helpers

| Header | Scope | Key Symbols | What it does |
| :--- | :--- | :--- | :--- |
| `bs_forge_services_contract.h` | Patron-safe | `bs_forge_services_contract_v1_t`, `bs_forge_services_v1_t`, `BS_FORGE_ABI_VERSION`, `BS_FORGE_OK`, `BS_FORGE_CONSUMED`, `BS_FORGE_PRIO_OVERLAY`, `BS_FORGE_PRIO_NORMAL`, `BS_FORGE_EVENT_WINDOW`, `BS_FORGE_EVENT_INPUT`, `BS_FORGE_EVENT_GAMEPAD`, `BS_FORGE_EVENT_HOTKEY` | Defines the plugin lifecycle (`init`, `shutdown`, `on_event`, `on_async_job`, `query_service`), event priority tiers, and standard host/input/hotkey event kinds. |
| `bs_forge_services_contract.h` | Patron-safe | `BS_CAP_DOMAIN_CAST`, `BS_CAP_DOMAIN_POLISH`, `BS_CAP_DOMAIN_DRIVER`, `BS_CAP_DOMAIN_FEATURE`, `BS_CAP_PRIO_BUILTIN`, `BS_CAP_PRIO_DROPIN`, `BS_CAP_PRIO_OVERRIDE`, `BS_CAP_VERSION`, `bs_cap_desc_v1_t`, `bs_cap_info_v1_t` | Registers and resolves drag-and-drop capability providers (e.g. `"driver.vk"`, `"polish.fsr"`, `"cast.vol"`, `"feature.overlay"`) deterministically by priority and semantic version. |
| `bs_forge_runtime_contract.h` | Patron-safe | `bs_forge_lookup_resource_v1`, `bs_forge_lookup_shader_v1`, `bs_forge_lookup_pso_v1`, `bs_forge_lookup_frame_v1`, `bs_forge_lookup_display_v1`, `bs_forge_lookup_sync_v1`, `bs_forge_lookup_polish_v1`, `bs_forge_lookup_window_v1`, `bs_forge_lookup_audio_v1`, `bs_forge_lookup_temper_v1`, `bs_forge_lookup_nibbler_v1` | ABI- and size-checked doorway lookup helpers for every boot-published Forge service plus `"forge.nibbler.v1"`. |
| `bs_forge_runtime_contract.h` | Patron-safe | `bs_forge_frame_create_anvil_v1`, `bs_forge_frame_create_cast_vol_v1`, `bs_forge_binding_create_tongs_v1`, `bs_forge_shader_create_smelter_v1`, `bs_forge_sync_wait_frame_done`, `bs_forge_env_load_table`, `bs_forge_env_bool`, `bs_forge_env_u32`, `bs_forge_cpu_topology`, `bs_forge_now_ns`, `bs_forge_now_ms` | Lets Patrons create private Anvil/Tongs/Smelter/Volumetric-Cast instances via Forge (zero direct Spine/Cast symbol imports), parse env config cleanly, query Apple Silicon P-core topology, and read monotonic clocks. |
| `bs_forge.h` | Host-only | `bs_forge_t`, `bs_forge_create`, `bs_forge_destroy`, `bs_forge_register_contract`, `bs_forge_register_capability`, `bs_forge_resolve_capability`, `bs_forge_list_capabilities`, `bs_forge_set_patron_authority`, `bs_forge_set_cap_authority`, `bs_forge_submit_async`, `bs_forge_flush_async` | Low-level Forge host management, P-core async worker pool, and Patron authority controls used by Shopkeep and custom hosts. |

### The 11 Direct Const-Table Doorways (All Patron-Safe)

| Header | Service Name | Key Symbols | What it does |
| :--- | :--- | :--- | :--- |
| `bs_forge_resource_contract.h` | `"forge.resource.v1"` | `BS_FORGE_SERVICE_RESOURCE_V1`, `bs_forge_resource_service_v1_t`, `bs_forge_resource_contract_v1_t`, `bs_forge_resource_resolve_v1` | **Patrons' sole GPU-memory doorway:** allocates buffers, textures, views, `IOSurface`-backed textures, samplers, placement/sparse heaps, dynamic bindless tables, VRS rate maps, RT acceleration structures, async IO handles, and Metal 4 ML tensors, plus live host UMA pool queries (`get_uma_pool`), CPU readbacks, and hardware caps. |
| `bs_forge_shader_contract.h` | `"forge.shader.v1"` | `BS_FORGE_SERVICE_SHADER_V1`, `bs_forge_shader_service_v1_t`, `bs_forge_shader_contract_v1_t`, `bs_forge_shader_resolve_v1` | Compiles neutral shader modules and **22** built-in parameterized utility kernels straight into binary Apple Metal 4 AIR `.metallib` bytes via Smelter, and submits/destroys AIR libraries in `core_shader`. |
| `bs_forge_pso_contract.h` | `"forge.pso.v1"` | `BS_FORGE_SERVICE_PSO_V1`, `bs_forge_pso_service_v1_t`, `bs_forge_pso_contract_v1_t`, `bs_forge_pso_resolve_v1` | Compiles and caches render, mesh, compute, linked, stitched, TBDR tile, multiview, RT function-table, and Metal 4 ML pipelines plus depth-stencil states in `core_shader`. |
| `bs_forge_binding_contract.h` | *(via `create_tongs_v1`)* | `BS_FORGE_BINDING_CONTRACT_ABI_V1`, `bs_forge_binding_contract_v1_t`, `bs_forge_binding_resolve_v1` | Plans Metal Tier-2 Argument Buffer layouts, manages static + per-recording-stream ring descriptor heaps, flat GPU pointer tables, and batched descriptor writes through Tongs. |
| `bs_forge_frame_contract.h` | `"forge.frame.v1"` | `BS_FORGE_SERVICE_FRAME_V1`, `bs_forge_frame_service_v1_t`, `bs_forge_frame_contract_v1_t`, `bs_forge_frame_resolve_v1` | **GPU timeline & encoding doorway:** records render passes (with TBDR pass-signature fusion), barriers, blits, deferred clears, placement heaps, MetalFX/Post-FX execution, and direct/indirect/mesh/compute/RT/ML commands through Anvil + `core_command`. |
| `bs_forge_display_contract.h` | `"forge.display.v1"` | `BS_FORGE_SERVICE_DISPLAY_V1`, `bs_forge_display_service_v1_t`, `bs_forge_display_contract_v1_t`, `bs_forge_display_resolve_v1` | Resizes `CAMetalLayer`, presents frames (`present_copy` / `present_flip`), commits graphics/compute command queues, runs GPU captures, and exports texture inspection snapshots via `core_display`. |
| `bs_forge_sync_contract.h` | `"forge.sync.v1"` | `BS_FORGE_SERVICE_SYNC_V1`, `bs_forge_sync_service_v1_t`, `bs_forge_sync_contract_v1_t`, `bs_forge_sync_resolve_v1` | Polls or kernel-waits on monotonic graphics/compute completion serials with zero spinning and manages `bs_event_id` GPU/CPU events via `core_sync`. |
| `bs_forge_polish_contract.h` | `"forge.polish.v1"` | `BS_FORGE_SERVICE_POLISH_V1`, `bs_forge_polish_service_v1_t`, `bs_forge_polish_contract_v1_t`, `bs_forge_polish_resolve_v1` | Creates MetalFX scalers, computes Halton jitter/render sizes, and configures Two-Lane Post-FX stages (ACES/AgX tonemap, CAS, `.cube` 3D LUTs, Bloom/SMAA/MBlur, SDR→EDR, bypass). **Execution** goes through `"forge.frame.v1"` so passes stay ordered on Anvil's timeline. |
| `bs_forge_window_contract.h` | `"host.window.v1"` | `BS_FORGE_SERVICE_WINDOW_V1`, `BS_FORGE_WINDOW_CONTRACT_ABI_V1`, `bs_forge_window_service_v1_t` | Tell-Don't-Ask host window, live display metrics, cursor/clip/relative-mouse, fullscreen toggle, Profiler HUD tags, 4-player gamepad + `CoreHaptics` rumble, IOSurface scanout, and z-ordered overlay slots. |
| `bs_forge_audio_contract.h` | `"forge.audio.v1"` | `BS_FORGE_SERVICE_AUDIO_V1`, `bs_forge_audio_service_v1_t`, `bs_forge_audio_contract_v1_t`, `bs_forge_audio_resolve_v1` | Opens lock-free SPSC CoreAudio PCM output streams (`BS_AUDIO_FMT_F32`/`BS_AUDIO_FMT_S16`), pushes frames, adjusts volume/pause, queries A/V-sync queue depth, and supports headless `NULL`-sink testing. |
| `bs_forge_temper_contract.h` | `"forge.temper.v1"` | `BS_FORGE_SERVICE_TEMPER_V1`, `bs_forge_temper_t`, `bs_forge_temper_service_v1_t`, `bs_forge_temper_contract_v1_t`, `bs_forge_temper_resolve_v1` | Exposes the resolved Apple Silicon **Hardware Temper** (`bs_temper_profile_t`), feature fences (`query_feature`/`has_feature`), buffer/texture clamps (`clamp_buffer_bytes`/`validate_tex_dims`), `recommend_workers`, preset catalog (`list_presets`), and `format_summary`. |

---

## 3. Spine & Casts Headers (Shared Types & Host Direct APIs)

**Headers (6):** `bs_smelter.h`, `bs_tongs.h`, `bs_anvil.h`, `bs_anvil_cast_contract.h`, `bs_cast_vol.h`, plus grandfathered C++20 `bs_smelter_ops_cpp.hpp`
**Library:** `blacksmith.bsmith`

These headers define the data structures and host-side APIs for Blacksmith's three Apple Silicon rendering engines (**Smelter**, **Tongs**, **Anvil**) and optional scene passes (**Casts**). External `.patron` plugins include these headers for their struct/enum types (`bs_smelter_artifact_t`, `bs_tongs_binding_decl_t`, `bs_anvil_pass_ids_t`, `bs_cast_vol_service_v1_t`), while calling the actual operations through Forge's doorways (`"forge.shader.v1"`, `bs_forge_binding_contract.h`, `"forge.frame.v1"`, and `"cast.vol"`).

| Header | Key Symbols | What it does |
| :--- | :--- | :--- |
| `bs_smelter.h` | `bs_smelter_ctx_t`, `bs_smelter_mod_t`, `bs_smelter_artifact_t`, `bs_smelter_util_kind_t`, `bs_smelter_util_cfg_t`, `BS_SMELTER_CACHE_EPOCH`, `BS_SMELTER_FS_FLAG_DISCARD`, `BS_SMELTER_COMPILE_FLAG_AUTO_EARLY_Z`, `BS_SMELTER_ROBUST_UBO` | Guest-blind shader compiler targeting Apple Metal 4.0/4.1 AIR 2.8/2.9 across all 14 stages, with SSA VS+FS linking, post-opt TBDR flags, robustness guards, and **22** built-in parameterized utility kernels (`BS_SMELTER_UTIL_NOOP_GFX` through `BS_SMELTER_UTIL_REPACK_TEX`). |
| `bs_tongs.h` | `bs_tongs_t`, `bs_tongs_stream_t`, `bs_tongs_binding_decl_t`, `bs_tongs_layout_plan_t`, `bs_tongs_entry_t`, `BS_TONGS_KIND_BUFFER`, `BS_TONGS_KIND_TEXTURE`, `BS_TONGS_KIND_BINDLESS_TEX`, `bs_tongs_plan_layout` | Plans Metal Tier-2 Argument Buffer layouts, owns guard-filled UMA descriptor heaps and static/flat GPU tables, and gives parallel threads lock-free per-stream ring slices with a 128-entry pass cache and 64-entry auto-flushing batch writer. |
| `bs_anvil.h` | `bs_anvil_t`, `bs_anvil_stream_t`, `bs_anvil_pass_ids_t`, `bs_anvil_blit_ids_t`, `bs_anvil_polish_fx_ids_t`, `bs_anvil_polish_pfx_ids_t`, `bs_anvil_pass_sig_can_fuse`, `bs_anvil_tile_budget_fits_for`, `bs_anvil_merge_streams` | Apple Silicon TBDR render graph and sole owner of GPU timeline order: fuses matching `bs_pass_sig_t` passes within Tile-SRAM/TVB budgets, folds deferred clears, performs O(1) P3b texture swaps, manages transient placement heaps, and merges parallel streams in submission order. |
| `bs_anvil_cast_contract.h` | `BS_ANVIL_CAST_CONTRACT_ABI_V1`, `bs_anvil_cast_tex_desc_t`, `bs_anvil_cast_copy_t`, `bs_anvil_cast_contract_v1_t`, `bs_anvil_cast_get_contract_v1` | Minimal sealed contract allowing optional Casts to query format facts, request Anvil-owned Option A buffers/textures, and emit timeline-ordered copies with zero Core or Metal headers. |
| `bs_cast_vol.h` | `bs_cast_vol_t`, `bs_cast_vol_entry_t`, `bs_cast_vol_desc_t`, `bs_cast_vol_shadow_info_t`, `bs_cast_vol_service_v1_t`, `BS_CAST_VOL_CAP_NAME`, `BS_CAST_VOL_SERVICE_NAME`, `BS_CAST_VOL_DEFAULT_SCRATCH_SZ` | Volumetric & block-compressed storage aliasing Cast (`vol.bsmith`, capability `"cast.vol"`): allocates writable `RG32Uint`/`RGBA32Uint` shadow volumes for compute writes to `BC`/`ETC2`/`ASTC` textures and syncs dirty mips bidirectionally through a 2 MiB Anvil scratch buffer. |
| `bs_smelter_ops_cpp.hpp` | *(Grandfathered C++20)* `bs::mir::Module`, `bs::mir::Builder`, `bs::mir::TypeId`, `bs::mir::ValueId` | Internal neutral SSA shader data-builder shared strictly between Smelter and grandfathered C++20 shader frontends (like `vk.patron`'s SPIR-V kit) until their C23 rewrite. Contains zero compiler passes; do not use in new C23 code. |

---

## 4. Core Lifecycle & Window Shell

**Headers (4):** `bs_core_abi.h` (**Patron-safe**), plus `bs_core.h`, `bs_window.h`, `bs_window_overlay.h` (**Host-only**)
**Library:** `blacksmith.bsmith`

`bs_core_abi.h` holds the plain-C23 descriptor structs and live Apple GPU hardware capability structures (`bs_core_caps_t`, `bs_core_hw_scope_t`, `bs_core_texture_desc_t`, `bs_core_pso_desc_t`) passed across Forge doorways. The other three headers (`bs_core.h`, `bs_window.h`, `bs_window_overlay.h`) are low-level Host-only APIs used by `bs_host_t` or custom hosts that manage their own Metal 4 Core and Thread-0 macOS window directly.

| Header | Scope | Key Symbols | What it does |
| :--- | :--- | :--- | :--- |
| `bs_core_abi.h` | Patron-safe | `bs_core_caps_t`, `bs_core_hw_scope_t`, `bs_core_texture_desc_t`, `bs_core_pso_desc_t`, `bs_core_res_health_t`, `bs_core_sync_stats_t`, `BS_CORE_LIB_FLAG_AIR_BINARY`, `BS_CORE_HW_FEAT_BC_COMPRESSION`, `BS_POLISH_QUAL_QUALITY` | Shared pure-C23 Core descriptor PODs, dynamic Apple1–Apple11+ hardware scope/feature flags, AIR library flags, and MetalFX quality/normalization constants used across Forge doorways. |
| `bs_core.h` | Host-only | `bs_core_t`, `bs_core_create_info_t`, `bs_core_create`, `bs_core_destroy`, `bs_core_get_caps`, `bs_core_apply_temper_fence`, `bs_core_get_stats`, `bs_core_attach_display`, `bs_core_request_stop`, `bs_core_flush_contracts`, `bs_core_set_nibbler_mode`, `bs_core_get_nibbler` | Boots and tears down the Metal 4 Core device and all 6 lanes (`bs_core_get_sync_lane` .. `bs_core_get_display_lane`), queries live GPU caps, applies downward Temper fences, and supports attaching a `CAMetalLayer` onto a headless Core. |
| `bs_window.h` | Host-only | `bs_window_t`, `bs_window_create_info_t`, `bs_window_create`, `bs_window_destroy`, `bs_window_get_metal_layer`, `bs_window_present_iosurface`, `bs_window_set_fullscreen`, `bs_window_set_cursor_clip`, `bs_window_get_gamepad_state`, `bs_window_set_gamepad_rumble`, `bs_window_run_loop`, `bs_window_post_quit` | Pure-C23 facade over Blacksmith's Swift AppKit shell: Thread-0 `NSWindow`, `CAMetalLayer`/IOSurface scanout, raw `GCMouse`, 4-player `GCController`/`CoreHaptics`, and `CFRunLoop`-safe wakeups. |
| `bs_window_overlay.h` | Host-only | `bs_window_hud_snapshot_t`, `bs_window_overlay_create`, `bs_window_overlay_destroy`, `bs_window_overlay_get_metal_layer`, `bs_window_overlay_present_iosurface`, `bs_window_overlay_update_hud`, `bs_window_overlay_set_visible`, `bs_window_overlay_set_interactive`, `bs_window_get_picture_rect` | Hosts up to `16` z-ordered CoreAnimation overlay layers (`BS_WINDOW_MAX_OVERLAYS`) and the CoreText Profiler HUD directly inside `bs_window_t` so overlays stay visible in macOS Full Screen Spaces. |

---

## 5. Bellows: macOS OS Calls, Tracked Host Memory, IOSurface, IPC & Audio

**Headers (10):** `bs_bellows_mem_ops.h`, `bs_bellows_mem_scratch.h`, `bs_bellows_iosurface.h`, `bs_bellows_lock.h`, `bs_bellows_futex.h`, `bs_bellows_hash.h`, `bs_bellows_os.h`, `bs_bellows_ipc.h`, `bs_bellows_audio.h` (**Patron-safe**), plus grandfathered C++20 `bs_bellows_mem_cpp.hpp`
**Libraries:** `blacksmith.bsmith` (all symbols); `libbs_bellows.a` (standalone archive for zero-framework companion tools)

Bellows is Blacksmith's **single Darwin/macOS operating-system layer**—zero Metal, zero Objective-C, and zero POSIX header pollution. Every box inside Blacksmith (and any Patron that wants macOS-tuned primitives without pulling in `<pthread.h>`, `<sys/socket.h>`, or `<AudioToolbox/AudioToolbox.h>`) uses Bellows for priority-donating locks, zero-spin waits, tracked CPU memory, crash-safe file writes, `kqueue` sockets/processes, raw `IOSurface`s, and lock-free CoreAudio.

```c
#include "bs_bellows_mem_ops.h"
#include "bs_bellows_audio.h"
#include "bs_bellows_hash.h"

/* Tracked host allocation + hardware CRC-32 + real-time CoreAudio stream */
bs_mem_t *mem = bs_mem_host_ctx_create();
float *pcm = (float *)bs_mem_host_calloc(mem, 1024u, sizeof(float));
uint32_t crc = bs_hash_crc32_bytes(BS_HASH_CRC32_SEED, pcm, 1024u * sizeof(float));
(void)crc;

bs_audio_stream_desc_t ad = { .sample_rate = 48000u, .channels = 2u, .fmt = BS_AUDIO_FMT_F32 };
bs_audio_stream_t *stream = bs_audio_stream_create(&ad);
if (stream) {
    bs_audio_stream_set_volume(stream, 0.75f);
    (void)bs_audio_stream_push(stream, pcm, 512u);
    bs_audio_stream_destroy(stream);
}
bs_mem_host_free(mem, pcm);
bs_mem_host_ctx_destroy(mem);
```

| Header | Key Symbols | What it does |
| :--- | :--- | :--- |
| `bs_bellows_mem_ops.h` | `bs_mem_t`, `bs_mem_host_stats_t`, `bs_mem_host_ctx_create`, `bs_mem_host_ctx_destroy`, `bs_mem_host_get_stats`, `bs_mem_host_alloc`, `bs_mem_host_calloc`, `bs_mem_host_realloc`, `bs_mem_host_free`, `bs_mem_host_vm_alloc`, `bs_mem_copy`, `bs_mem_zero`, `bs_mem_fill`, `bs_mem_cmp`, `bs_mem_find` | Tracked aligned CPU allocations, 16 KiB Apple Silicon page-aligned VM pools, and destination-capacity-checked byte operations with live/peak/copy byte counters. |
| `bs_bellows_mem_scratch.h` | `bs_scratch_pool_t`, `bs_scratch_pool_create`, `bs_scratch_pool_destroy`, `bs_scratch_pool_alloc` | Per-instance, per-thread 2 MiB host scratch bump pool (up to 512 KiB/alloc, zero mutable globals) for short-lived temporary buffers without heap churn. |
| `bs_bellows_iosurface.h` | `bs_mem_iosurface_t`, `BS_IOSURF_FMT_RGBA8`, `BS_IOSURF_FMT_BGRA8`, `BS_IOSURF_FMT_RGBA16F`, `bs_mem_iosurface_create`, `bs_mem_iosurface_from_mach_port`, `bs_mem_iosurface_create_mach_port`, `bs_mem_iosurface_lock`, `bs_mem_iosurface_unlock`, `bs_mem_iosurface_get_info`, `bs_mem_iosurface_destroy` | Kernel-backed zero-copy Darwin `IOSurface` buffers with sRGB/EDR color-space tagging, CPU pixel locking, and Mach-port IPC (wrap into Metal via `"forge.resource.v1"`). |
| `bs_bellows_lock.h` & `bs_bellows_futex.h` | `bs_lock_t`, `BS_LOCK_INIT`, `bs_lock_lock`, `bs_lock_trylock`, `bs_lock_unlock`, `bs_rwlock_t`, `bs_rwlock_create`, `bs_waitword_t`, `BS_WAITWORD_INIT`, `bs_waitword_wait`, `bs_waitword_wake_one`, `bs_waitword_wake_all`, `BS_FUTEX_INFINITE` | 4-byte zero-init priority-donating `os_unfair_lock` mutexes, opaque reader-writer locks, and 8-byte zero-spin Darwin EventCount futexes (~0.7 ns uncontended wake). |
| `bs_bellows_hash.h` | `BS_HASH_FNV32_SEED`, `BS_HASH_FNV64_SEED`, `BS_HASH_CRC32_SEED`, `BS_HASH_SHA256_LEN`, `bs_sha256_ctx_t`, `bs_hash_fnv64_bytes`, `bs_hash_fnv64_u64`, `bs_hash128_bytes`, `bs_hash_fast64`, `bs_hash_crc32_bytes`, `bs_hash_sha256`, `bs_hash_sha256_init`, `bs_hash_sha256_update`, `bs_hash_sha256_final` | Single-owner streaming FNV-1a (32/64/128-bit), fast ARM64 in-memory hashes, ARM64 hardware IEEE CRC-32, and one-shot or streaming CommonCrypto SHA-256 digests. |
| `bs_bellows_os.h` | `bs_os_uptime_ns`, `bs_os_getenv`, `bs_os_env_build_merged`, `bs_os_env_free`, `bs_os_cpu_topology`, `bs_os_hw_info_t`, `bs_os_query_hw_info`, `bs_os_thread_spawn`, `bs_os_thread_set_qos`, `bs_os_dir_scan`, `bs_os_stat`, `bs_os_write_file_atomic`, `bs_os_file_open`, `bs_os_dl_open`, `bs_os_dl_sym`, `bs_os_proc_spawn`, `bs_os_proc_wait`, `bs_os_deflate_raw`, `bs_os_inflate_raw` | Complete macOS OS layer: monotonic clocks, non-mutating child env builders, Apple Silicon hardware/CPU-cluster sysctl probe, QoS threads, atomic file writes, sorted directory scans, dynamic library loading, `posix_spawn`/`kqueue` child processes, and raw RFC 1951 DEFLATE/INFLATE. |
| `bs_bellows_ipc.h` | `bs_ipc_listener_t`, `bs_ipc_conn_t`, `bs_ipc_poller_t`, `bs_ipc_shm_t`, `bs_ipc_listen`, `bs_ipc_accept`, `bs_ipc_connect`, `bs_ipc_send_all`, `bs_ipc_send_nonblock`, `bs_ipc_recv_all`, `bs_ipc_poller_create`, `bs_ipc_poller_wait`, `bs_ipc_shm_create`, `bs_ipc_shm_map_fd` | Local `AF_UNIX` stream sockets with `SCM_RIGHTS` file-descriptor passing, `kqueue` + wakeup-pipe multiplexing, and unlinked fd-backed shared memory for companion apps. |
| `bs_bellows_audio.h` | `bs_audio_stream_t`, `bs_audio_stream_desc_t`, `bs_audio_stats_t`, `BS_AUDIO_FMT_F32`, `BS_AUDIO_FMT_S16`, `BS_AUDIO_FLAG_NULL_SINK`, `bs_audio_stream_create`, `bs_audio_stream_destroy`, `bs_audio_stream_push`, `bs_audio_stream_pull_f32`, `bs_audio_stream_flush`, `bs_audio_stream_set_paused`, `bs_audio_stream_set_volume`, `bs_audio_stream_get_stats` | Real-time CoreAudio DefaultOutput streams backed by a lock-free power-of-two SPSC ring buffer (zero locks or allocations on the audio callback thread). Patrons call this same engine through `"forge.audio.v1"`. |
| `bs_bellows_mem_cpp.hpp` | *(Grandfathered C++20)* `bs_mem::Vec`, `bs_mem::Unique`, `bs_mem::Shared`, `bs_mem::StrView` | Zero-STL C++20 container templates routed 100% through `bs_bellows_mem_ops.h`. Grandfathered strictly for Smelter and `vk.patron`'s SPIR-V kit; external C++20 apps should use standard C++ STL instead. |

---

## 6. Nibbler: Lock-Free Logging, Latency Profiler & `.nibble` Archives

**Headers (2):** `bs_nibbler.h` (**Patron-safe**), `bs_nibbler_contract.h` (**Host/Internal**)
**Library:** `blacksmith.bsmith`

Nibbler keeps diagnostics off the critical rendering path. Hot threads emit a fixed 64-byte record into a lock-free **4,096-slot MPSC ring** (backed by a 128-slot lossless overflow coalescing table so fault storms never drop errors). One background efficiency-core thread (`QOS_CLASS_UTILITY`) drains the ring, maintains p50/p95/p99 latency histograms and 60-frame leak/thrash watchdogs, publishes lock-free Profiler HUD snapshots, and commits everything into a single crash-safe PKZIP 2.0 **`.nibble`** archive (readable with `/usr/bin/unzip` or `bs_nibbler_archive_read_open`).

> **Important:** All tag strings passed to `bs_nibbler_fault`, `bs_nibbler_station_end`, and `bs_nibbler_add_counter` (`domain`, `reason`, `op`, `station`, `name`) must be static `.rodata` string literals or `__func__`, because formatting happens asynchronously on the E-core thread.

```c
#include "bs_forge_runtime_contract.h"
#include "bs_nibbler.h"

/* Inside a Patron: log a warning, time an operation, and attach a capture file to .nibble */
bs_nibbler_t *nib = bs_forge_lookup_nibbler_v1(svc);

bs_nibbler_fault(nib, "patron.demo", BS_NIB_LEVEL_WARN, "slow_shader",
                 __func__, slot, gen, BS_NIB_FMT_U32, "stage", stage_id);

uint64_t t0 = bs_nibbler_station_begin(nib);
run_heavy_work();
bs_nibbler_station_end(nib, "patron.demo", "heavy_work", 2000u /* us */, t0, slot, gen, __func__);
bs_nibbler_add_counter(nib, "patron.demo", "jobs_completed", 1ull);

/* Tuck diagnostic JSON straight into the active session's .nibble ZIP archive */
const char *summary = "{\"ok\":true}\n";
(void)bs_nibbler_archive_write_session_entry(nib, "demo/summary.json", summary, 12u);
```

| Header | Key Symbols | What it does |
| :--- | :--- | :--- |
| `bs_nibbler.h` | `bs_nibbler_t`, `BS_NIB_LEVEL_ERROR`, `BS_NIB_LEVEL_WARN`, `BS_NIB_LEVEL_INFO`, `BS_NIB_FMT_HEX`, `bs_nibbler_fault`, `bs_nibbler_fault_ex`, `bs_nibbler_station_begin`, `bs_nibbler_station_end`, `bs_nibbler_add_counter` | Zero-allocation lock-free telemetry taps for errors/warnings/info, latency dwell histograms, and named counters (exits in one atomic load when `BS_NIBBLER_OFF`). |
| `bs_nibbler.h` | `BS_NIBBLER_OFF`, `BS_NIBBLER_PROFILE`, `BS_NIBBLER_CAPTURE`, `bs_nibbler_set_mode`, `bs_nibbler_get_mode`, `bs_nibbler_flush`, `bs_nibbler_get_stats`, `bs_nibbler_get_station_stats`, `bs_nibbler_get_counter_stats`, `bs_nibbler_publish_hud_snapshot`, `bs_nibbler_read_hud_snapshot` | Three-mode runtime control (Off / HUD-only / Full Capture), flush barrier, per-domain/station/counter readouts, and lock-free seqlock Profiler HUD snapshots (`bs_hud_snapshot_t`). |
| `bs_nibbler.h` | `bs_nibbler_archive_t`, `bs_nibbler_archive_open`, `bs_nibbler_archive_add_bytes`, `bs_nibbler_archive_add_file`, `bs_nibbler_archive_ingest_dir`, `bs_nibbler_archive_commit`, `bs_nibbler_archive_read_open`, `bs_nibbler_archive_extract`, `bs_nibbler_archive_write_session_entry`, `bs_nibbler_archive_ingest_session_dir`, `bs_nibbler_archive_get_session_path` | Crash-safe PKZIP 2.0 `.nibble` archive writer (DEFLATE + STORE fallback, hardware CRC-32, EOCD rewrite on every commit), verifying reader, and thread-safe session-archive helpers for Patrons. |
| `bs_nibbler.h` | `bs_nibble128_t`, `bs_nibble128_reset`, `bs_nibble128_set`, `bs_nibble128_mismatch_mask`, `bs_nibble2b64_t`, `bs_nibble2b64_mismatch_mask` | Bit-packed 32-slot × 4-bit texture-kind and 32-slot × 2-bit data-type contract matchers for O(1) shader binding validation. |
| `bs_nibbler_contract.h` | `BS_NIBBLER_TAP_CONTRACT_ABI_V1`, `bs_nibbler_tap_contract_v1_t`, `bs_nibbler_get_tap_contract_v1` | Sealed write-only tap + HUD snapshot pull vtable injected by Shopkeep into lower boxes (zero constructors/destructors). |

---

## 7. Shared ABI Headers: Handles, Formats, Wire Protocols & Patron Services (All Patron-Safe)

**Headers (17):** Every `bs_abi_*.h` header is **header-only pure C23** with zero functions, zero state, and zero Metal/OS includes.
**Libraries:** `blacksmith.bsmith` (host & capability registry); `blacksmith_vk_khronos.bsmith` (zero-framework Khronos wire factory exporting strictly `_bs_vk_khronos_get_factory_v1`); `libp_overlay_client.dylib` (shipped by external `overlay.patron`).

Because all 17 `bs_abi_*.h` headers are pure data definitions, any host, Wine shim, or external `.patron` plugin can share GPU handles, Hardware Temper profiles, 4-part version constants, pixel formats, input events, Guest RPC vtables, and cross-Patron service vtables without ever coupling to another repository's source code.

```c
#include "bs_abi_handles.h"
#include "bs_abi_patron_services.h"

/* Check an opaque GPU handle (raw == 0 is always invalid) */
if (!BS_TEX_ID_IS_VALID(color_tex)) return -1;

/* Borrow Vulkan from vk.patron cleanly via Forge without including vk.patron's repo */
const p_vk_service_v1_t *vk =
    (const p_vk_service_v1_t *)svc->lookup_service(svc->host_ctx, P_VK_SERVICE_NAME);
p_vk_khronos_bridge_v1_t bridge = {0};
if (vk && vk->get_khronos_bridge(vk->ctx, &bridge) == BS_FORGE_OK) {
    /* dxvk.patron and vkd3d.patron use bridge.create_borrowed_instance(...) here */
}
```

### GPU Handles, Hardware Limits, Formats & Post-FX Types

| Header | Key Symbols | What it does |
| :--- | :--- | :--- |
| `bs_abi_handles.h` | `bs_buf_id`, `bs_tex_id`, `bs_smp_id`, `bs_heap_id`, `bs_lib_id`, `bs_pso_id`, `bs_cpso_id`, `bs_ds_id`, `bs_event_id`, `bs_as_id`, `bs_fx_id`, `bs_tensor_id`, `BS_ID_IS_VALID`, `BS_PSO_ID_TBDR_LANE` | 64-bit generation-tagged opaque GPU object handles (`raw == 0` invalid) catching use-after-free automatically, plus immutable 8-bit TBDR lane hints stamped into `bs_pso_id` for zero-lookup HSR sorting. |
| `bs_abi_pass_sig.h` | `BS_ABI_MAX_COLOR_ATTS`, `bs_pass_sig_t` | Shared render-pass attachment signature (color/depth/stencil formats, sample count, rasterization flag, 64-bit hash) used by Anvil to fuse compatible passes in on-chip Tile SRAM. |
| `bs_abi_binding.h` | `BS_ABI_MAX_ARG_BUFS`, `BS_ABI_MAX_ARG_TEXS`, `BS_ABI_MAX_ARG_SMPS`, `BS_ABI_MAX_VTX_ATTRS`, `BS_ABI_MAX_VTX_BINDS`, `bs_spec_const_t`, `BS_SPEC_UINT32`, `BS_SPEC_FLOAT` | Verified Apple Metal 4 hardware slot ceilings (`31` buffers, `128` textures, `16` samplers, `31` vertex attrs/layouts) and scalar shader specialization-constant payloads. |
| `bs_abi_formats.h` | `BS_PIXEL_FORMAT_LIST`, `bs_pixel_format_t`, `bs_pixel_fmt_info_t`, `BS_VERTEX_FORMAT_LIST`, `bs_vertex_format_t`, `bs_blend_factor_t`, `bs_compare_func_t`, `bs_load_op_t`, `bs_store_op_t`, `bs_stage_bits_t` | Single-source-of-truth X-macro pixel/vertex format fact tables (byte sizes, block dimensions, data types, flags) and guest-neutral pipeline state enums. |
| `bs_abi_polish_types.h` | `bs_polish_pfx_stage_params_t`, `bs_polish_pfx_frame_desc_t`, `bs_polish_pfx_exec_plan_t`, `bs_polish_pfx_stats_t`, `bs_polish_pfx_takeover_desc_t` | Fixed-size pure-C23 descriptors for Two-Lane Post-FX (Bloom, SMAA, Motion Blur, CAS, ACES/AgX tonemapping, `.cube` 3D LUTs, EDR boost, FrameGen phase split, and automatic takeovers). |
| `bs_abi_temper.h` | `BS_TEMPER_ABI_VERSION`, `bs_temper_profile_t`, `bs_temper_preset_info_t`, `bs_temper_feature_t`, `bs_temper_exec_mode_t`, `BS_TEMPER_MODE_NATIVE_HW`, `BS_TEMPER_MODE_SW_EMULATE`, `BS_TEMPER_MODE_UNSUPPORTED`, `BS_TEMPER_FEAT_RAYTRACING_HW`, `BS_TEMPER_FEAT_TENSOR_NEURAL`, `BS_TEMPER_TEX_DIM_2D` | Shared Apple Silicon Hardware Temper profile, 24 feature-fence IDs (`BS_TEMPER_FEAT_BIT`), execution-path modes, CPU cluster descriptors, and preset catalog metadata. |
| `bs_abi_version.h` | `BS_VER_MATURITY`, `BS_VER_ABI`, `BS_VER_FEATURE`, `BS_VER_FIX`, `BS_VER_STRING`, `BS_ABI_GEN`, `BS_ABI_SUPPORT_WINDOW`, `BS_VER_PACK4`, `bs_version_t`, `bs_version_info_t`, `bs_version_compat_t`, `bs_version_support_t` | Single source of truth for Blacksmith's 4-part `M.A.F.P` version, Mach-O `BS_ABI_GEN`, 2-generation maintenance window, and ABI compatibility/lifecycle enums. |

### Window, Display, HUD & Wire Protocol Types

| Header | Key Symbols | What it does |
| :--- | :--- | :--- |
| `bs_abi_window_types.h` | `bs_window_event_t`, `bs_input_event_t`, `bs_gamepad_state_t`, `bs_gamepad_event_t`, `BS_GAMEPAD_MAX_PLAYERS`, `bs_cursor_snapshot_t`, `bs_overlay_desc_t`, `BS_WINDOW_MAX_OVERLAYS`, `bs_window_rect_t`, `BS_WINDOW_HOTKEY_HUD_TOGGLE`, `BS_WINDOW_HOTKEY_NIBBLER_CAPTURE`, `BS_WINDOW_HOTKEY_FRAME_CAPTURE` | Window, keyboard, mouse/raw-mouse, 4-player gamepad, cursor, overlay descriptor, and `Ctrl+Cmd+H/P/L/K` hotkey payloads delivered across Forge without including `bs_window.h`. |
| `bs_abi_display_metrics.h`, `bs_abi_display_cmd_wire.h`, `bs_abi_display_state_wire.h`, `bs_abi_hud_snapshot.h` | `bs_display_metrics_t`, `bs_display_cmd_t`, `bs_display_state_file_t`, `BS_DISPLAY_MAX_MODES`, `bs_hud_snapshot_t`, `BS_HUD_GRAPH_SAMPLES` | Live host display geometry, display/input wire packets for Wine/`display.patron`, atomic `BSDP` v2 display-mode files (`EnumDisplaySettings`), and the 128-sample Profiler HUD telemetry snapshot. |
| `bs_abi_gpu_wire.h` & `bs_abi_ingress_wire.h` | `bs_core_rt_build_desc_t`, `bs_core_rt_instance_t`, `bs_core_fx_desc_t`, `bs_core_tensor_desc_t`, `bs_core_ml_pso_desc_t`, `bs_core_io_load_buf_t`, `p_gdi_flush_desc_t`, `p_gdi_blit_desc_t` | Architecture-safe wire payloads for hardware Ray Tracing, MetalFX, Metal 4 ML tensors, async storage IO, and GDI flushes/blits. |
| `bs_abi_vk_wire.h` | `VK_KIND_SUBMIT_CMDBUF`, `VK_KIND_PRESENT`, `vk_nibbler_event_pkt_t`, `BS_BDA_VA_BASE`, `BS_VK_BORROWED_ABI_V1`, `BS_VK_KHRONOS_FACTORY_SYM`, `bs_vk_khronos_factory_v1_t`, `VK_RPC_CAP_NAME`, `VK_RPC_OP_REC_CREATE`, `VK_RPC_OP_MAP_BUF_UMA`, `VK_RPC_OP_READBACK_TEX` | Shared Vulkan 1.4 binary command stream, dynamic `"guest.rpc.vk"` RPC sub-ops (`1001..1008`), RT serialization headers, BDA virtual-address layout, transform-feedback opcodes, and borrowed Khronos bridge factory (`blacksmith_vk_khronos.bsmith`). |
| `bs_abi_guest_rpc.h` | `BS_GUEST_RPC_ABI_V1`, `BS_GUEST_RPC_CAP_PREFIX`, `BS_GUEST_RPC_BATCH_MAGIC`, `BS_GUEST_RPC_BATCH_HDR_ALIGN`, `bs_guest_rpc_batch_hdr_t`, `bs_guest_rpc_call_fn_t`, `bs_guest_rpc_batch_fn_t`, `bs_guest_rpc_service_v1_t` | Generic out-of-tree Patron Guest RPC service vtable (`"guest.rpc.<name>"`) and 8-byte-aligned command batch header dispatched in O(1) by Shopkeep Ingress (`BS_INGRESS_OP_PATRON_BIND`/`CALL`/`BATCH`). |

### Shared Cross-Patron Service Vtables (`bs_abi_patron_services.h`)

External Patrons advertise and consume these 4 standard service vtables via Forge's capability registry without ever including each other's source trees (upscalers such as `xess.patron`, `fsr.patron`, and `dlss.patron` own their own headers and expose Guest RPC channels via `"guest.rpc.<name>"`):

| Service / Capability | Key Symbols | Implemented By |
| :--- | :--- | :--- |
| **`"display.v1"` (`driver.display`)** | `P_DISPLAY_PATRON_ID`, `P_DISPLAY_SERVICE_NAME`, `p_display_service_v1_t`, `p_display_cmd_cb_t` | External `display.patron` (display mode & surface state). |
| **`"gdi.v1"` (`driver.gdi`)** | `P_GDI_PATRON_ID`, `P_GDI_SERVICE_NAME`, `p_gdi_service_v1_t`, `p_gdi_surface_info_t`, `p_gdi_present_cb_t` | External `gdi.patron` (Win32 GDI surface flushes & blits). |
| **`"vk.v1"` (`driver.vk`)** | `P_VK_PATRON_ID`, `P_VK_SERVICE_NAME`, `p_vk_service_v1_t`, `p_vk_khronos_bridge_v1_t`, `P_VK_KHRONOS_BRIDGE_ABI_V1`, `p_vk_rec_ctx_t` | External `vk.patron` (Vulkan 1.4 driver + borrowed Khronos bridge consumed by `dxvk.patron` and `vkd3d.patron`). |
| **`"overlay.v1"` (`feature.overlay`)** | `P_OVERLAY_PATRON_ID`, `P_OVERLAY_SERVICE_NAME`, `p_overlay_service_v1_t`, `p_overlay_plugin_v1_t`, `P_OVERLAY_PLUGIN_EXPORT_SYMBOL`, `P_OVL_SURFACE_CPU_BGRA`, `P_OVL_SURFACE_GPU_TEX`, `P_OVL_INPUT_PASSTHROUGH`, `P_OVL_INPUT_HITTEST`, `P_OVL_INPUT_MODAL` | External `overlay.patron` (z-ordered in-process plugins + `kqueue`/`SCM_RIGHTS` companion IPC). Companion apps link `overlay.patron`'s `libp_overlay_client.dylib` (`p_overlay_client.h`: `p_ovl_cli_*`). |

---

## 8. Patron Wine Bridge Runtime, Codegen, Release Auditing & Build Fragment (`SDK/share/wine/`, `SDK/bin/`)

**Files:** `SDK/share/wine/bs_wine_patron_bridge.h`, `SDK/share/wine/bs_wine_patron_bridge.c`, `SDK/share/wine/bs_wine_patron_display.h`, `SDK/share/wine/bs_wine_patron_display.c`, `SDK/bin/bs-patron-winegen`, `SDK/bin/bs-patron-pack`, `SDK/bin/bs-source-audit`, `SDK/share/blacksmith-sdk.mk`

These components live outside `SDK/include/` so macOS/C23 SDK headers stay 100% Win32-free while giving out-of-tree Patrons a complete, zero-boilerplate Wine PE bridge and verified GitHub Release stamping (see [WINE_PATRON_BRIDGE_GUIDE.md](WINE_PATRON_BRIDGE_GUIDE.md) and [SOURCE_AND_MASTERLIST_SPEC.md](SOURCE_AND_MASTERLIST_SPEC.md)).

| Component | Key Symbols / Variables | What it does |
| :--- | :--- | :--- |
| `share/wine/bs_wine_patron_bridge.h` + `.c` | `bs_wine_patron_client_t`, `BS_WPB_BATCH_CAP`, `BS_WPB_OK`, `BS_WPB_PTR_MASK_IN`, `BS_WPB_PTR_MASK_OUT`, `bs_wine_patron_init`, `bs_wine_patron_shutdown`, `bs_wine_patron_bind`, `bs_wine_patron_batch_push`, `bs_wine_patron_batch_flush`, `bs_wine_patron_call`, `bs_wine_patron_get_uma`, `bs_wine_patron_bind_vk_interop`, `bs_wpb_vk_resolve_image_fn_t`, `bs_wpb_vk_record_fx_fn_t`, `bs_wine_patron_copy`, `bs_wine_patron_zero`, `bs_wine_patron_calloc`, `bs_wine_patron_free` | Self-contained Win32/ARM64EC/i386 PE client runtime (zero `static inline`, zero CRT `memcpy`/`memset`/`calloc`/`free` relocs) handling `bs_forge_ingress.dll` bind-once, 64 KiB command batching, bidirectional WoW64 `ptr_mask` (`0..15` in, `16..31` out), auto-flush ordering, UMA queries, zero-CRT Win32 heap helpers, and optional `vulkan-1.dll` interop (`"bs_vk_pe_resolve_image"`, `"bs_vk_pe_record_fx_encode"`). |
| `share/wine/bs_wine_patron_display.h` + `.c` | `bs_wpb_display_t`, `bs_wpb_display_desc_t`, `BS_WPB_OP_DISP_SURFACE`, `BS_WPB_OP_DISP_SWAPCHAIN`, `BS_WPB_OP_DISP_PRESENT`, `BS_WPB_OP_DISP_WAIT_CMDS`, `BS_WPB_OP_DISP_WAKE`, `bs_wpb_display_create`, `bs_wpb_display_resize`, `bs_wpb_display_present`, `bs_wpb_display_destroy` | Sealed opaque Win32/ARM64EC/i386 PE Display & Hardware Input client (zero static `user32.dll` imports, zero CRT relocs) attaching a game `HWND` to Forge's `"driver.display"` (`"display.v1"`) service and `wineblacksmith.so` via `bs_forge_ingress.dll` with a `THREAD_PRIORITY_HIGHEST` input waiter thread. |
| `bin/bs-patron-winegen` | `--out-dir <dir>`, `--self-test` | Parses a declarative `wine_bridge.conf` and emits `<prefix>_wine_{pe.c,pe.def,host.h,host.c,manifest.conf}` with 8-byte pointer-first packing, `_Static_assert` cross-arch size locks, automatic `ptr_mask`, and an O(1) table-driven macOS host dispatcher. |
| `bin/bs-patron-pack` | `--wine-dir <dir>`, `--wine-conf <file>`, `--min-sdk <M.A.F.P>` | Packs and signs `<name>.patron` (`MH_BUNDLE`) with `manifest.conf` (4-part version + `min_sdk_version`) and embeds optional `arm64ec/`/`x64/`/`i386/` `.dll` files and `*.json` certs prior to `codesign`. |
| `bin/bs-source-audit` | `--check-source`, `--masterlist`, `--patron-manifest`, `--stamp-release`, `--require-sha256` | Validates `blacksmith-source.json` and `masterlist.json` schemas, verifies Patron `manifest.conf` parity, and stamps live SHA-256 checksums and exact tag URLs onto GitHub Release manifests. |
| `share/blacksmith-sdk.mk` | `BS_SDK_VERSION`, `BS_SDK_ABI_GEN`, `BS_PATRON_MIN_SDK`, `BS_SDK_PACK`, `BS_SDK_WINEGEN`, `BS_SDK_SOURCE_AUDIT`, `BS_SDK_WINE_INCDIR`, `BS_SDK_WINE_BRIDGE_C`, `BS_SDK_WINE_DISPLAY_C`, `BS_PE_EC_CC`, `BS_PE_X64_CC`, `BS_PE_I386_CC`, `BS_PE_CFLAGS`, `BS_PE_EC_LDFLAGS`, `BS_PE_X64_LDFLAGS`, `BS_PE_I386_LDFLAGS` | Out-of-tree Makefile fragment exposing SDK version/ABI variables, `BS_PATRON_MIN_SDK` (Patron minimum SDK floor from `blacksmith-source.json`), `bs-patron-pack`/`bs-patron-winegen`/`bs-source-audit`, and strict `-std=c23 -fno-builtin -Wall -Wextra -Werror` macOS + MinGW PE build flags. |
