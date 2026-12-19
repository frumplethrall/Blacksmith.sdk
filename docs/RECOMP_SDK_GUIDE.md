# Native Recompilation & Patron SDK Guide

This guide walks step by step through building two things against the standalone **Blacksmith SDK**:
1. **A native macOS app or static recompilation** (such as an N64, GameCube, PS2, Xbox 360, or Win32 static port) running directly on Apple Silicon Metal 4—with **zero Wine, FEX, Vulkan loader, GDI, or Objective-C**.
2. **An out-of-tree `<name>.patron` drop-in plugin** (`MH_BUNDLE`) that plugs into Blacksmith at runtime without access to Blacksmith's source tree.

See [ARCHITECTURE.md](ARCHITECTURE.md) for how the layers fit together and [API_REFERENCE.md](API_REFERENCE.md) for the complete list of SDK headers.

---

## 1. Installing or Building the SDK (`frumplethrall/Blacksmith.sdk`)

Most developers install the pre-built **`Blacksmith-SDK-<ver>.tar.gz`** with one click from **08 DEVELOPER** in [Blacksmith.app](https://github.com/frumplethrall/Blacksmith) (or download it from `frumplethrall/Blacksmith.sdk` Releases). To build the SDK locally from source:

```sh
# 1. From Blacksmith.forge (Blacksmith/): build the Core SDK payload + pre-compiled runtime
make sdk-payload runtime

# 2. From Blacksmith.sdk (BlacksmithSDK/): package, audit, and install the standalone SDK
make FORGE_PAYLOAD=../Blacksmith/build/sdk-payload audit install
```

### What Ships Inside the SDK (`build/sdk/` or `~/Library/Application Support/Blacksmith/SDK/`)
- **`include/`** — **56** pure-C23 `.h` headers (C++20-compatible via `extern "C"`, zero `static inline`, zero Metal/ObjC/AppKit/Win32/Patron headers, including `bs_abi_guest_rpc.h`, `bs_abi_version.h`, `bs_shopkeep_hotkeys.h`, and `bs_shopkeep_version.h`) plus **2** grandfathered C++20 `.hpp` headers (`bs_bellows_mem_cpp.hpp`, `bs_smelter_ops_cpp.hpp`).
- **`lib/blacksmith.bsmith`** — Signed Mach-O `MH_DYLIB` containing the complete Wine/Vulkan/Patron-free Blacksmith runtime (`bs_host`, `bs_forge`, `bs_core`, `bs_window`, `bellows/`, `nibbler/`, `smelter/`, `tongs/`, `anvil/`, `casts/`, plus Shopkeep's `.patron` manifest/Wine inspector, `patrons.conf`, hotkey, and 4-part version APIs).
- **`lib/libbs_bellows.a`** — Standalone Bellows archive for zero-framework companion tools (such as `overlay.patron`'s `libp_overlay_client.dylib`).
- **`lib/blacksmith_vk_khronos.bsmith`** — Optional zero-framework Khronos Vulkan wire bridge (`/usr/lib/libSystem.B.dylib` only, single export `_bs_vk_khronos_get_factory_v1`) used by external Vulkan/DXVK/VKD3D Patron repositories.
- **`lib/pkgconfig/blacksmith-sdk.pc`** — Standard `pkg-config` file for external build systems.
- **`share/blacksmith-sdk.mk`, `share/p_plugin_entry.c`, `share/p_plugin_entry.exp`, `share/patrons.conf`, `bin/bs-patron-pack`, `bin/bs-source-audit`** — Everything needed to compile, sign, bundle, and publish a verified `<name>.patron` release (including optional `--wine-dir` / `--wine-conf` PE DLL embedding and `blacksmith-source.json` SHA-256 stamping).
- **`share/wine/bs_wine_patron_bridge.{h,c}` and `bin/bs-patron-winegen`** — Self-contained Win32/ARM64EC/i386 PE client runtime (kept out of `include/` so `SDK/include/` stays 100% Win32-free) and declarative `wine_bridge.conf` generator for out-of-tree Wine bridges.
- **`docs/` and `examples/`** — All **7** developer guides (`ARCHITECTURE.md`, `RECOMP_SDK_GUIDE.md`, `WINE_PATRON_BRIDGE_GUIDE.md`, `OVERLAY_PLUGIN_GUIDE.md`, `API_REFERENCE.md`, `VERSIONING.md`, `SOURCE_AND_MASTERLIST_SPEC.md`) and two runnable Patron-free examples (`recomp_hello_metal4` and `present_hybrid_plugin`).

> **Note for desktop apps (like `Blacksmith`):** External macOS apps link strictly `@rpath/blacksmith.bsmith` from `Blacksmith.sdk` (zero static `.a` archives) while downloading and updating the live game runtime (`Blacksmith.forge`), Patrons, Shelves, Casts, and Dev SDK inside `~/Library/Application Support/Blacksmith/`.

---

## 2. Two Ways to Plug Into Blacksmith

Whether you are shipping a single native executable or a drop-in plugin, both implement the exact same C23 contract (`bs_forge_services_contract_v1_t` in `bs_forge_services_contract.h`):

1. **Statically linked inside your app:** Link your game executable directly against `blacksmith.bsmith` and call `bs_host_register_contract(host, my_recomp_get_abi_v1())`.
2. **Dynamically loaded `.patron` (`MH_BUNDLE`) or `.bsmith` module:** Export one C function named `bs_forge_plugin_get_abi_v1` (`BS_HOST_PLUGIN_EXPORT_SYMBOL`) returning `const bs_forge_services_contract_v1_t *`. Pack drop-in Patrons with `bs-patron-pack` (creating `<name>.patron/Contents/{Info.plist,MacOS/<name>,Resources/manifest.conf}`), and load them with `bs_host_load_plugin(host, "./my.patron", &sid)` or automatically from a directory with `bs_host_load_patrons_dir()`.

When your app exits, `bs_host_destroy()` always tears down in strict reverse order: your plugin's `shutdown()` runs first, Forge/Core/Window shut down next, and `dlclose()` runs last—so no background job or window callback can ever jump into unloaded code.

---

## 3. Booting the Host & Running the Main Loop (`bs_shopkeep_host.h`)

A native host app opens a macOS window, optionally loads Patrons, and starts the frame loop in about 15 lines of C:

```c
#include "bs_shopkeep_host.h"

static int my_frame_tick(bs_host_t *host, void *ctx, uint64_t frame_idx, double dt_sec) {
    (void)host; (void)ctx; (void)dt_sec;
    /* Render one frame; return 0 to keep running, >0 to quit cleanly, <0 on error */
    return (frame_idx >= 120ull) ? 1 : 0;
}

int main(void) {
    bs_host_create_info_t hci = {
        .size         = (uint32_t)sizeof(hci),
        .abi_version  = BS_HOST_ABI_VERSION,
        .width        = 1280u,
        .height       = 720u,
        .window_mode  = BS_HOST_WINDOW_FULL, /* or HEADLESS / EXTERNAL_PRESENT */
        .window_title = "My Static Recomp",
        .renderer_tag = "RECOMP->MTL4",      /* displayed in the built-in Profiler HUD */
    };

    bs_host_t *host = bs_host_create(&hci);
    if (!host) return 1;

    /* Optionally load drop-in Patrons (e.g., overlay.patron) or your game plugin */
    (void)bs_host_load_plugin(host, "./recomp_hello.bsmith", NULL);

    bs_host_run_desc_t run = { .tick_fn = my_frame_tick, .user_ctx = NULL, .max_frames = 0ull };
    (void)bs_host_run(host, &run);

    /* Quiesce any in-flight window/event callbacks before destroying the host */
    bs_host_fence_callbacks(host, 2000u);
    bs_host_destroy(host);
    return 0;
}
```

In windowed mode, `bs_host_run()` runs macOS AppKit on Thread 0 while calling your `tick_fn` on a dedicated worker thread—keeping window resizing, keyboard/mouse input, and `CFRunLoop` events silky smooth without manual AppKit thread marshaling. Call `bs_host_request_quit(host)` (or return `> 0` from `tick_fn`) to exit cleanly.

---

## 4. Looking Up Forge's 11 Direct Doorways (`bs_forge_runtime_contract.h`)

Inside your plugin's `init(const bs_forge_services_v1_t *svc, void **out_ctx)`, include `bs_forge_runtime_contract.h` and the specific `bs_forge_*_contract.h` headers you need, then look up the direct const-table doorways once and save the pointers in your context struct:

```c
const bs_forge_resource_service_v1_t *res    = bs_forge_lookup_resource_v1(svc);
const bs_forge_shader_service_v1_t   *shader = bs_forge_lookup_shader_v1(svc);
const bs_forge_pso_service_v1_t      *pso    = bs_forge_lookup_pso_v1(svc);
const bs_forge_frame_service_v1_t    *frame  = bs_forge_lookup_frame_v1(svc);
const bs_forge_display_service_v1_t  *disp   = bs_forge_lookup_display_v1(svc);
const bs_forge_sync_service_v1_t     *sync   = bs_forge_lookup_sync_v1(svc);
const bs_forge_polish_service_v1_t   *polish = bs_forge_lookup_polish_v1(svc);
const bs_forge_window_service_v1_t   *win    = bs_forge_lookup_window_v1(svc);
const bs_forge_audio_service_v1_t    *audio  = bs_forge_lookup_audio_v1(svc);
const bs_forge_temper_service_v1_t   *temper = bs_forge_lookup_temper_v1(svc);
bs_nibbler_t                         *nib    = bs_forge_lookup_nibbler_v1(svc);
```

Every `create_*` and `submit_*` call hands back an opaque 64-bit generation-tagged handle (`bs_tex_id`, `bs_buf_id`, `bs_lib_id`, `bs_pso_id`, `bs_event_id`)—no manual slot numbering and no raw Metal pointers.

### Adapting to Any Apple Silicon Mac with Hardware Tempers (`"forge.temper.v1"`)

Rather than hardcoding buffer caps, texture sizes, or worker counts for one Mac, ask `"forge.temper.v1"` once at startup. Every query honors both live hardware probing and downward developer overrides (`BLACKSMITH_TEMPER=apple_m1`, `family:apple8`, or a `.temper` file via `bs_host_create_info_t.temper_override`):

```c
#include "bs_forge_temper_contract.h"

const bs_forge_temper_service_v1_t *temper = bs_forge_lookup_temper_v1(svc);
if (temper && temper->vt) {
    /* Clamp allocations, check texture limits, size worker pools, and gate optional features */
    uint64_t max_buf = temper->vt->clamp_buffer_bytes(temper->temper, 256ull << 20);
    int      ok_2d   = temper->vt->validate_tex_dims(temper->temper, BS_TEMPER_TEX_DIM_2D, w, h, 1u);
    uint32_t workers = temper->vt->recommend_workers(temper->temper, 0u);
    bs_temper_exec_mode_t rt_mode = temper->vt->query_feature(temper->temper, BS_TEMPER_FEAT_RAYTRACING_HW);
    (void)max_buf; (void)ok_2d; (void)workers; (void)rt_mode;
}
```

Want to verify your plugin or game on an older Apple Silicon chip from an M5 Mac? Run with `BLACKSMITH_TEMPER=apple_m1` (17 built-in presets `apple_m1`..`apple_m5_max`) or point `BLACKSMITH_TEMPER=/path/to/custom.temper` at a key/value file (`base = apple_m3_max`, `max_buffer_bytes = 67108864`, `max_tex_dim_2d = 8192`, `fence_off = mesh_shaders`). Overrides clamp strictly downward—they can never inflate memory, core counts, or features past the real host.

---

## 5. Compiling Shaders & Building Pipelines (`"forge.shader.v1"`, `"forge.pso.v1"`)

Blacksmith compiles shaders straight into **binary Apple Metal 4 AIR (`.metallib`)**—never generating Metal Shading Language (MSL) source strings at runtime. For quick shaders or bring-up, Smelter provides pure-C23 builders (`mod_add_fullscreen_vs`, `mod_add_const_color_fs`) and 22 built-in utility kernels (`get_util_air`):

```c
bs_smelter_mod_t *vmod = shader->vt->mod_create(shader->smelter);
bs_smelter_mod_t *fmod = shader->vt->mod_create(shader->smelter);
const float orange[4] = { 1.0f, 0.5f, 0.25f, 1.0f };
shader->vt->mod_add_fullscreen_vs(vmod, "vs_recomp", 0.25f);
shader->vt->mod_add_const_color_fs(fmod, "fs_recomp", orange);

bs_smelter_artifact_t vart = {0}, fart = {0};
shader->vt->mod_emit_metallib(shader->smelter, vmod, vs_buf, vs_cap, &vart);
shader->vt->mod_emit_metallib(shader->smelter, fmod, fs_buf, fs_cap, &fart);
shader->vt->mod_destroy(vmod);
shader->vt->mod_destroy(fmod);

/* Core enforces binary AIR libraries (BS_CORE_LIB_FLAG_AIR_BINARY) */
bs_lib_id vs_lib = shader->vt->submit_lib(
    shader->shader, BS_CORE_LIB_FLAG_AIR_BINARY, 0u, vs_buf, vart.byte_len);
bs_lib_id fs_lib = shader->vt->submit_lib(
    shader->shader, BS_CORE_LIB_FLAG_AIR_BINARY, 0u, fs_buf, fart.byte_len);
```

Next, assemble the render pipeline with `pso->vt->submit_pso(pso->shader, &pso_desc, vs_lib, fs_lib, NULL, 0u, NULL, 0u)` (setting `pso_desc.vs_entry = "vs_recomp"` and `pso_desc.fs_entry = "fs_recomp"`), and call `pso->vt->flush_compiles(pso->shader)` if you want it ready immediately before the first draw.

---

## 6. Drawing, Descriptors, Upscaling, Post-FX & Audio

Every GPU and audio feature is reachable strictly through Forge's doorways (zero direct Spine, Cast, or Core imports in Patrons):

- **GPU Resources (`"forge.resource.v1"`):** Allocate buffers (`create_buf`, `update_buf`), textures (`create_tex`, `create_tex_from_iosurface`, `update_tex`), samplers, placement or sparse heaps (`create_heap`, `create_tex_on_heap`), and CPU readbacks (`readback_tex_cpu`).
- **Render Passes & Draws (`"forge.frame.v1"`):** Create a per-thread encoder with `frame->vt->enc_create(frame->cmd, 0u)` (or borrow `frame->vt->enc_primary(frame->cmd)`). Record passes, barriers, blits, and deferred clears through `emit_begin_pass`, `emit_end_pass`, `emit_barrier`, `emit_blit_copy`, and `stream_defer_clear`; encode viewports, PSOs, and draws via `enc_set_viewport_scissor`, `enc_set_pso`, and `enc_draw`.
- **Tier-2 Argument Buffers (`bs_forge_binding_contract.h`):** Call `bs_forge_binding_resolve_v1()` + `bs_forge_binding_create_tongs_v1(svc, &cfg)` to plan Argument Buffer layouts (`plan_layout`), allocate static or lock-free per-stream ring slices (`alloc_static` / `stream_alloc`), and batch writes (`stream_writer_begin` / `stream_writer_flush`).
- **MetalFX Upscaling & Frame Generation (`"forge.polish.v1"` + `"forge.frame.v1"`):** Query render resolutions and Halton jitter (`calc_render_size`, `halton_jitter`) and create scalers (`fx_create`) on `"forge.polish.v1"`, then execute them in timeline order on `"forge.frame.v1"` (`emit_polish_fx` / `stream_rec_polish_fx`).
- **Two-Lane Post-FX (`"forge.polish.v1"` + `"forge.frame.v1"`):** Configure ACES/AgX tonemapping, CAS sharpening, Bloom/SMAA/MBlur, or `.cube` 3D LUTs on `"forge.polish.v1"` (`pfx_configure_stage`, `pfx_load_cube_lut_text`), then run them in-graph through `"forge.frame.v1"` (`emit_polish_postfx`).
- **Present & Sync (`"forge.display.v1"` + `"forge.sync.v1"`):** Present a texture with `disp->vt->present_copy(disp->display, enc, tex_id, frame_n)` (or `present_flip`), submit encoders with `disp->vt->commit_encoders()`, and wait for completion without spinning via `bs_forge_sync_wait_frame_done(sync->sync, sync->vt, frame_n, 5000u)`.
- **Real-Time CoreAudio (`"forge.audio.v1"`):** Open a lock-free SPSC stream (`BS_AUDIO_FMT_F32` or `BS_AUDIO_FMT_S16`) via `audio->vt->create_stream`, push frames with `push_frames`, control gain/pause with `set_volume`/`set_paused`, and check `queued_frames` for audio/video sync (pass `BS_AUDIO_FLAG_NULL_SINK` for deterministic headless tests).

---

## 7. Input: Raw Mouse, Keyboard & 4-Player Gamepads

Implement `on_event(void *ctx, uint32_t event_kind, const void *body, uint32_t len)` on your `bs_forge_services_contract_v1_t`:

- **`BS_FORGE_EVENT_WINDOW` (`bs_window_event_t`):** Window resize, focus gained/lost, and close requests.
- **`BS_FORGE_EVENT_INPUT` (`bs_input_event_t`):** Keyboard (`BS_INPUT_EVENT_KEYDOWN` / `BS_INPUT_EVENT_KEYUP`), pointer moves/clicks/scroll (`BS_INPUT_EVENT_MOUSEMOVE`, `BS_INPUT_EVENT_MOUSEDOWN`, `BS_INPUT_EVENT_MOUSEUP`, `BS_INPUT_EVENT_MOUSEWHEEL`), and unaccelerated hardware `GCMouse` deltas (`BS_INPUT_EVENT_RAW_MOUSEDELTA`).
- **`BS_FORGE_EVENT_GAMEPAD` (`bs_gamepad_event_t`):** Controller connect/disconnect (`BS_GAMEPAD_EVENT_CONNECTED`, `BS_GAMEPAD_EVENT_DISCONNECTED`) and live snapshots (`BS_GAMEPAD_EVENT_STATE`) for up to 4 players (`BS_GAMEPAD_MAX_PLAYERS`), with normalized sticks, triggers, and `BS_GAMEPAD_BTN_*` bitmasks.
- **Polling, Rumble & Window Controls (`"host.window.v1"`):** Call `win->get_gamepad_state(win->ctx, player, &state)`, trigger `CoreHaptics` rumble with `win->set_gamepad_rumble(win->ctx, player, low, high, ms)`, toggle mouse lock (`set_cursor_clip`), toggle native macOS Full Screen (`set_fullscreen`), or update the Profiler HUD tags (`set_hud_tags`).

---

## 8. Building an Out-of-Tree `.patron` Bundle or Native Host

Include `$(BLACKSMITH_SDK)/share/blacksmith-sdk.mk` in your external repo's `Makefile`—zero access to Blacksmith's source tree is required:

```makefile
BLACKSMITH_SDK ?= $(HOME)/Library/Application Support/Blacksmith/SDK
_BS_SP         := $(subst ,, )
include $(subst $(_BS_SP),\$(_BS_SP),$(BLACKSMITH_SDK))/share/blacksmith-sdk.mk

# 1. Build a drop-in <name>.patron (MH_BUNDLE) exporting strictly _bs_forge_plugin_get_abi_v1
build/obj/entry.o: $(BS_SDK_ENTRY_C_MK)
	$(BS_CC) $(BS_PATRON_CFLAGS) -DBS_PATRON_ENTRY_FN=p_my_get_contract_v1 \
		-DBS_PATRON_META_STEM='"my"' -DBS_PATRON_META_TITLE='"My Patron"' -c "$<" -o $@

build/my.patron/Contents/MacOS/my: build/obj/my_core.o build/obj/entry.o $(BS_SDK_HOST_LIB_MK)
	$(BS_CC) $(BS_PATRON_LDFLAGS) -o build/obj/my.bin build/obj/my_core.o build/obj/entry.o "$(BS_SDK_HOST_LIB)"
	"$(BS_SDK_PACK)" --name "my" --bin build/obj/my.bin --out build/my.patron \
		--title "My Patron" --version "0.1.0.0" --min-sdk "$(BS_SDK_VERSION)" --provides "feature.my"

# 2. Build a standalone native host executable linking @rpath/blacksmith.bsmith
build/my_host: src/host_main.c $(BS_SDK_HOST_LIB_MK)
	$(BS_CC) $(BS_HOST_CFLAGS) src/host_main.c $(BS_HOST_LDFLAGS) -o $@
```

### Adding a Windows Wine Bridge DLL to Your `.patron`
If Windows games running under Wine should call directly into your Patron through a custom `.dll` (with native ARM64EC fast-forward dispatch, a 64 KiB batch ring, automatic 32-bit i386 WoW64 pointer translation, and automatic Steam prefix staging/unwind), add a declarative `wine_bridge.conf`, generate the bridge with `BS_SDK_WINEGEN`, compile the PE DLLs with `BS_PE_EC_CC`/`BS_PE_I386_CC` + `BS_SDK_WINE_BRIDGE_C`, and pass `--wine-dir` and `--wine-conf` to `BS_SDK_PACK`. See [WINE_PATRON_BRIDGE_GUIDE.md](WINE_PATRON_BRIDGE_GUIDE.md) for the full step-by-step walkthrough.

### Quick Audit Checklist for Every `.patron` Bundle
Before testing on GPU, check that your bundle stays clean:
- `otool -hv build/my.patron/Contents/MacOS/my` reports **`MH_BUNDLE`**.
- `nm -gU` exports **strictly** `_bs_forge_plugin_get_abi_v1`.
- `otool -L` links **only** `@rpath/blacksmith.bsmith` and `/usr/lib/*` (zero Apple frameworks, zero legacy non-system `.dylib`s).
- `nm -u` imports zero internal `_bs_{core,host,ingress,window,anvil,tongs,cast,smelter}_*` symbols.
- `nm -m` shows zero mutable global variables in `__DATA,__data` / `__DATA,__bss`.
- `codesign --verify --deep --strict build/my.patron` passes cleanly.
- `$(BS_SDK_SOURCE_AUDIT) --check-source blacksmith-source.json --patron-manifest build/my.patron/Contents/Resources/manifest.conf` passes cleanly (see [SOURCE_AND_MASTERLIST_SPEC.md](SOURCE_AND_MASTERLIST_SPEC.md) & [VERSIONING.md](VERSIONING.md)).

---

## 9. Using C++20 STL & Running the Two SDK Examples

External plugins and apps do **not** need `-fno-builtin` or `bs_bellows_mem_cpp.hpp`. Inside your own `.cpp` files you can freely use `std::vector`, `std::string`, `std::unordered_map`, and standard C++20; just keep your exported entry point `extern "C"`.

`Blacksmith.sdk` ships two complete runnable examples under `examples/` (pass `SDK_DIR="$HOME/Library/Application Support/Blacksmith/SDK"` to test against an installed SDK):

1. **C++20 Native Recomp + ACES Tonemap (`examples/recomp_hello_metal4`):**
   Compiles a C++20 plugin (`recomp_plugin.cpp`, using `std::vector` and `new`/`delete`), emits neutral vertex/fragment shaders via Smelter, renders a Metal 4 pass, runs built-in ACES Tonemap Post-FX via Anvil, and verifies the readback pixels from a pure-C23 host (`host_main.c`).
   ```sh
   make -C examples/recomp_hello_metal4 run
   ```
2. **External Zero-Copy IOSurface Hybrid Presenter (`examples/present_hybrid_plugin`):**
   Demonstrates `BS_HOST_WINDOW_EXTERNAL_PRESENT`: a pure-C23 presenter plugin (`present_hybrid_plugin.c`) manages a 3-slot `bs_mem_iosurface_t` ring wrapped as Metal 4 textures via `"forge.resource.v1"`, presents directly onto the host window's coalesced `CALayer`, and keeps a transparent `BS_OVERLAY_KIND_METAL_LAYER` hidden until active.
   ```sh
   make -C examples/present_hybrid_plugin run
   ```
   Pass `--display 1` (or `--display 2 --fullscreen`) to `./present_hybrid_demo` for a live animated Metal 4 window.
