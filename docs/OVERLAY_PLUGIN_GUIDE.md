# Blacksmith Overlay Plugin & Companion IPC Guide

Blacksmith supports a unified, z-ordered overlay system powered by the optional **`overlay.patron`** plugin (`"overlay.v1"`, Patron ID `90`, maintained in [`frumplethrall/Blacksmith.overlay.patron`](https://github.com/frumplethrall/Blacksmith.overlay.patron) and built strictly against the Blacksmith SDK). Blacksmith boots and renders fine without `overlay.patron` installed, though installing it unlocks both:

- **In-process overlay plugins** — GPU-drawn HUDs, ImGui debuggers, and zero-latency widgets running inside the host process.
- **Out-of-process companion apps** — External tools like BlishHUD, WeMod, DPS meters, Swift/AppKit utilities, Electron apps, and Rust tools running in their own separate OS process.

### Why Overlays Live Inside Blacksmith's Window
On macOS, when a game enters a **native Full Screen Space**, ordinary floating desktop windows from other apps get pushed to another Space and vanish behind the game. Blacksmith solves this by hosting up to `16` z-ordered CoreAnimation overlay layers (`BS_WINDOW_MAX_OVERLAYS`, with `14` surface slots available to `overlay.patron` alongside the built-in Profiler HUD) **directly inside the game's `NSWindow` layer tree** (`bs_window_overlay.h`). Every overlay stays crisp and visible in both windowed and native Full Screen modes, anchored cleanly to the game's aspect-fitted picture rectangle (`bs_window_get_picture_rect`).

---

## How the Two Paths Share One Compositor

```mermaid
flowchart LR
    INPROC["In-Process Plugin (.dylib / static)\np_overlay_plugin_v1_t"]
    COMP["Companion App (BlishHUD / WeMod / Swift / Electron)\nlibp_overlay_client.dylib"]
    WINE["Wine WS_EX_LAYERED Topmost HWND\n(BS_INGRESS_OP_OVERLAY_*)"]
    OVL["overlay.patron (overlay.v1)\n14 Surfaces + Input Arbiter + kqueue IPC"]
    WIN["host.window.v1 -> bs_window_overlay\n16 Z-Ordered CoreAnimation Layers"]
    GAME["Game / Recomp / display.patron"]

    INPROC --> OVL
    COMP -. "AF_UNIX + SCM_RIGHTS shm" .-> OVL
    WINE --> OVL
    OVL --> WIN
    OVL -. "BS_FORGE_CONSUMED (claims input)\nBS_FORGE_OK (passes through)" .-> GAME
```

### Choosing the Right Path

| Need | In-Process Plugin (`bs_abi_patron_services.h`) | Out-of-Process Companion (`p_overlay_client.h` from `overlay.patron`) |
| :--- | :--- | :--- |
| **Packaging** | `.dylib` exporting `p_overlay_plugin_get_abi_v1` (or statically registered) | Separate process linking **only** `libp_overlay_client.dylib` |
| **Runtime Dependencies** | `blacksmith.bsmith` | `/usr/lib/libSystem.B.dylib` **only** (zero Metal, ObjC, AppKit, or Forge) |
| **Surface Types** | CPU BGRA (`P_OVL_SURFACE_CPU_BGRA`), Metal 4 texture (`P_OVL_SURFACE_GPU_TEX`), external `IOSurface`, or transparent `CAMetalLayer` | Double-buffered `SCM_RIGHTS` shared-memory BGRA8 copied into a server `bs_mem_iosurface_t` |
| **Crash Isolation** | Shares host address space | **Full OS process isolation** — if the companion crashes or gets `SIGKILL`, overlays vanish cleanly with zero impact on the game |
| **Best Fit** | Metal 4 GPU overlays, ImGui/frame debuggers, ultra-low-latency widgets | BlishHUD, WeMod trainers, Electron/Swift/C#/Rust external tools |

---

## How Input Arbitration Works (`enum p_overlay_input_mode`)

Because `overlay.patron` registers with `BS_FORGE_PRIO_OVERLAY`, Forge always gives overlays first look at mouse, keyboard, and gamepad events in descending `z_order`. Each overlay picks one of three simple input modes—and can switch between them live at any time:

1. **Click-through HUD (`P_OVL_INPUT_PASSTHROUGH = 0`):**
   - Every mouse click, key press, scroll, and controller button passes straight through to the game (`BS_FORGE_OK`).
   - Use this for passive readouts: DPS meters, split timers, minimaps, and track/song banners.
2. **Clickable Widgets (`P_OVL_INPUT_HITTEST = 1`, BlishHUD style):**
   - Register up to `32` picture-relative `p_ovl_rect_t` rectangles (`P_OVL_MAX_HIT_RECTS`) using `set_hit_rects()`.
   - Pointer clicks, moves, and scroll events **inside** a hit rectangle go to your overlay and return `BS_FORGE_CONSUMED` so the game never receives a stray click.
   - Pointer events **outside** all hit rectangles pass straight to the game.
   - Keyboard and gamepad input stay routed to the game unless you temporarily switch to `P_OVL_INPUT_MODAL` (for example, while the user types into a search box).
3. **Modal Menu (`P_OVL_INPUT_MODAL = 2`, WeMod / Steam Overlay style):**
   - Captures all mouse, keyboard, and gamepad events (`BS_FORGE_CONSUMED`).
   - Automatically tells `"host.window.v1"` (`overlay_set_interactive(..., 1)`) to release FPS relative-mouse capture (`GCMouse`) and show the macOS cursor. Switching back to `PASSTHROUGH`/`HITTEST` (or hiding/destroying the overlay) smoothly hands mouse capture back to the game.

---

## Path 1: Writing an In-Process Overlay Plugin (`bs_abi_patron_services.h`)

An in-process overlay plugin exports a single C symbol named `p_overlay_plugin_get_abi_v1` (`P_OVERLAY_PLUGIN_EXPORT_SYMBOL`) returning a `const p_overlay_plugin_v1_t *`. When loaded, `overlay.patron` calls your `init(ovl, &ctx)` and hands you the `"overlay.v1"` service table (`p_overlay_service_v1_t`):

```c
#include "bs_abi_patron_services.h"

static void my_on_input(void *ctx, uint32_t oid, const p_overlay_input_t *ev) {
    (void)ctx; (void)oid;
    if (ev->kind == P_OVL_INP_HOST && ev->input.event_type == BS_INPUT_EVENT_MOUSEDOWN) {
        /* Handle click at picture-relative (ev->pic_x, ev->pic_y) */
    }
}

static int my_init(const p_overlay_service_v1_t *ovl, void **out_ctx) {
    p_overlay_create_desc_t d = {
        .size         = (uint32_t)sizeof(d),
        .surface_kind = P_OVL_SURFACE_CPU_BGRA, /* or P_OVL_SURFACE_GPU_TEX */
        .anchor       = BS_OVERLAY_ANCHOR_CUSTOM_RECT,
        .z_order      = 80,
        .width        = 256u,
        .height       = 96u,
        .input_mode   = P_OVL_INPUT_HITTEST,
        .opacity      = 0.92f,
        .name         = "my_widget",
    };

    uint32_t oid = 0u;
    if (ovl->create_overlay(ovl->ctx, &d, my_on_input, my_ctx, &oid) != P_OVL_OK) {
        return P_OVL_ERR_STATE;
    }
    ovl->set_custom_rect(ovl->ctx, oid, 24.0f, 24.0f, 256.0f, 96.0f);

    /* Only clicks inside this rectangle are swallowed by the widget */
    p_ovl_rect_t hit = { 24.0f, 24.0f, 256.0f, 96.0f };
    ovl->set_hit_rects(ovl->ctx, oid, &hit, 1u);

    /* Draw top-down BGRA8 pixels and present */
    p_overlay_frame_map_t map = {0};
    if (ovl->lock_cpu_frame(ovl->ctx, oid, &map) == P_OVL_OK) {
        /* Fill map.pixels (height rows, map.pitch bytes per row) */
        ovl->present_cpu_frame(ovl->ctx, oid);
    }

    *out_ctx = my_ctx;
    return P_OVL_OK;
}
```

### Drawing With Metal 4 (`P_OVL_SURFACE_GPU_TEX`)
Want to draw your overlay on the GPU (for example, Dear ImGui or vector charts)? Create the overlay with `P_OVL_SURFACE_GPU_TEX`. Behind the scenes, `overlay.patron` allocates double-buffered Bellows `bs_mem_iosurface_t` surfaces and wraps each as a Metal 4 texture through `"forge.resource.v1"` (`create_tex_from_iosurface`). Each frame:
1. Call `ovl->get_gpu_texture(ovl->ctx, oid, &tex)` to get the current back-buffer `bs_tex_id` (`tex.tex_id`).
2. Render into `tex.tex_id` using `"forge.frame.v1"` (Anvil).
3. Call `ovl->present_gpu_frame(ovl->ctx, oid)` to swap it onto the window's CoreAnimation layer.

### Loading & Running the Example
Load an in-process plugin from a host with `ovl->load_plugin(ovl->ctx, "./liboverlay_widget.dylib")` or register a statically linked one with `ovl->register_plugin()`. You can build and run the complete example from the `overlay.patron` repo:

```sh
make -C /path/to/overlay.patron/examples/overlay_inproc_widget BLACKSMITH_SDK="$HOME/Library/Application Support/Blacksmith/SDK" run
```

---

## Path 2: Writing an Out-of-Process Companion App (`p_overlay_client.h`)

Companion apps live in their own process and link solely against **`libp_overlay_client.dylib`** (built by the `overlay.patron` repo against Blacksmith SDK's `libbs_bellows.a`—pulling in zero Apple UI/Metal frameworks).

### Step 1 — Find Running Blacksmith Sessions
```c
p_ovl_cli_session_t sessions[8];
uint32_t n = p_ovl_cli_list_sessions(NULL, sessions, 8u);
```
Session sockets live in macOS's private per-user temporary directory (`_CS_DARWIN_USER_TEMP_DIR` + `/blacksmith-overlays`, `0700` permissions; override with `BS_OVERLAY_DIR`). `p_ovl_cli_list_sessions()` automatically skips stale sockets whose host PID has already exited.

### Step 2 — Connect and Create a Double-Buffered Surface
```c
p_ovl_cli_t *cli = p_ovl_cli_connect(sessions[0].sock_path);
p_ovl_cli_create_desc_t desc = {
    .width      = 320u,
    .height     = 180u,
    .anchor     = P_OVL_CLI_ANCHOR_CUSTOM_RECT,
    .input_mode = P_OVL_CLI_INPUT_HITTEST,
    .z_order    = 120,
    .opacity    = 0.95f,
    .name       = "blish_companion",
};
uint32_t oid = 0u;
p_ovl_cli_create_overlay(cli, &desc, &oid);
```
Under the hood, the client creates an anonymous unlinked shared-memory buffer (`0600`) holding two BGRA8 frames and passes its file descriptor once over `AF_UNIX` via kernel `SCM_RIGHTS`—no deprecated global `IOSurface` IDs and no cross-user exposure.

### Step 3 — Draw and Present (Dirty-Rect Aware, Zero Stall)
```c
uint32_t pitch = 0u, w = 0u, h = 0u;
void *pixels = p_ovl_cli_lock_pixels(cli, oid, &pitch, &w, &h);
if (pixels) {
    /* Render BGRA8 UI into pixels ... */
    p_ovl_cli_present(cli, oid, 0u, 0u, w, h); /* or just the dirty sub-rectangle */
}
```

### Step 4 — Register Hit Rects & Receive Events Over `kqueue`
```c
p_ovl_cli_rect_t rects[1] = { { 80.0f, 80.0f, 320.0f, 180.0f } };
p_ovl_cli_set_hit_rects(cli, oid, rects, 1u);

p_ovl_cli_event_t ev;
if (p_ovl_cli_poll_event(cli, &ev, 16u /* ms */) == 1) {
    /* Handle mouse, scroll, keyboard, gamepad, or viewport resize events */
}
```

### Automatic Crash & Hang Protection
`overlay.patron` runs its IPC server on a dedicated `kqueue` thread and sends input events non-blockingly (`MSG_DONTWAIT` + `SO_NOSIGPIPE`). A frozen or crashing companion app can **never** stall or crash the game. The instant a companion disconnects or dies from `SIGKILL`, the kernel fires `EV_EOF`, and `overlay.patron` immediately unmaps its shared memory, removes every overlay it owned, and releases any active `P_OVL_INPUT_MODAL` capture lock.

Run the two-process companion demo from the `overlay.patron` repo:

```sh
make -C /path/to/overlay.patron/examples/overlay_companion_ipc BLACKSMITH_SDK="$HOME/Library/Application Support/Blacksmith/SDK" run
```

---

## Automatic Win32 `WS_EX_LAYERED` Integration (Wine)

When a Windows game or trainer running under Blacksmith's Wine runtime (`shopkeep/ingress/` + `wineblacksmith.so`) creates a layered topmost window (`WS_EX_LAYERED | WS_EX_TOPMOST`):
- All `BS_INGRESS_OP_OVERLAY_*` opcodes (`BS_INGRESS_OP_OVERLAY_CREATE`, `BS_INGRESS_OP_OVERLAY_PRESENT_IOSURFACE`, `BS_INGRESS_OP_OVERLAY_UPLOAD_BGRA`, `BS_INGRESS_OP_OVERLAY_SET_RECT`, `BS_INGRESS_OP_OVERLAY_SET_INTERACTIVE`, `BS_INGRESS_OP_OVERLAY_SET_VISIBLE`, `BS_INGRESS_OP_OVERLAY_DESTROY`) forward automatically to `"overlay.v1"`.
- Click-through `WS_EX_TRANSPARENT` windows map cleanly to `P_OVL_INPUT_PASSTHROUGH`.
- In launcher-only (`BS_INGRESS_WINDOW_GDI_ONLY`) or headless sessions where no full game window exists yet, layered windows fall back smoothly to native GDI desktop windows.

---

## Further Reading

- [ARCHITECTURE.md](ARCHITECTURE.md) — Workshop layer model and declarative `BS_FORGE_CONSUMED` event priority.
- [RECOMP_SDK_GUIDE.md](RECOMP_SDK_GUIDE.md) — Building standalone `.patron` bundles and native macOS hosts.
- [API_REFERENCE.md](API_REFERENCE.md) — Complete SDK header & `"overlay.v1"` service reference.
