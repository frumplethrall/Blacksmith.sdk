/*
 * Blacksmith SDK — Win32 / ARM64EC / i386 PE Patron Display & Hardware Input Bridge.
 *
 * Bridges any Win32 Patron swapchain/device onto Blacksmith's display.patron +
 * wineblacksmith.so hardware input pipeline via bs_forge_ingress.dll with zero
 * static user32.dll imports and zero CRT memory/heap relocations.
 */
#include "bs_wine_patron_display.h"
#include "bs_abi_display_cmd_wire.h"

#ifndef MOUSEEVENTF_MOVE_NOCOALESCE
#define MOUSEEVENTF_MOVE_NOCOALESCE 0x2000u
#endif

typedef BOOL  (WINAPI *wpb_enum_windows_fn_t)(WNDENUMPROC, LPARAM);
typedef DWORD (WINAPI *wpb_get_win_pid_fn_t)(HWND, LPDWORD);
typedef BOOL  (WINAPI *wpb_get_client_rect_fn_t)(HWND, LPRECT);
typedef int   (WINAPI *wpb_get_win_text_a_fn_t)(HWND, LPSTR, int);
typedef BOOL  (WINAPI *wpb_is_win_visible_fn_t)(HWND);
typedef BOOL  (WINAPI *wpb_is_window_fn_t)(HWND);
typedef HWND  (WINAPI *wpb_get_window_fn_t)(HWND, UINT);
typedef HWND  (WINAPI *wpb_get_fg_win_fn_t)(void);
typedef HWND  (WINAPI *wpb_get_active_win_fn_t)(void);
typedef LONG  (WINAPI *wpb_get_win_long_a_fn_t)(HWND, int);
typedef HWND  (WINAPI *wpb_get_ancestor_fn_t)(HWND, UINT);
typedef BOOL  (WINAPI *wpb_post_msg_w_fn_t)(HWND, UINT, WPARAM, LPARAM);
typedef UINT  (WINAPI *wpb_send_input_fn_t)(UINT, LPINPUT, int);
typedef BOOL  (WINAPI *wpb_set_cursor_pos_fn_t)(int, int);
typedef BOOL  (WINAPI *wpb_client_to_screen_fn_t)(HWND, LPPOINT);
typedef BOOL  (WINAPI *wpb_set_fg_win_fn_t)(HWND);
typedef HWND  (WINAPI *wpb_set_focus_fn_t)(HWND);
typedef int   (*wpb_sdl_get_rel_mouse_fn_t)(void);

typedef struct wpb_u32_fb {
    int                       inited;
    HWND                      surface;
    HWND                      top;
    wpb_is_window_fn_t        pIsWindow;
    wpb_get_ancestor_fn_t     pGetAncestor;
    wpb_post_msg_w_fn_t       pPostMessageW;
    wpb_send_input_fn_t       pSendInput;
    wpb_set_cursor_pos_fn_t   pSetCursorPos;
    wpb_client_to_screen_fn_t pClientToScreen;
    wpb_set_fg_win_fn_t       pSetForegroundWindow;
    wpb_set_focus_fn_t        pSetFocus;
} wpb_u32_fb_t;

struct bs_wpb_display {
    bs_wpb_ingress_dispatch_fn_t p_dispatch;
    wpb_sdl_get_rel_mouse_fn_t p_sdl_rel;
    HWND                       hwnd;
    uint32_t                   width;
    uint32_t                   height;
    int                        headless;
    int                        attached;
    volatile LONG              stop;
    HANDLE                     wait_thread;
    wpb_u32_fb_t               fb;
};

static void wpb_copy_cstr(char *dst, size_t cap, const char *src) {
    if (!dst || cap == 0u) return;
    size_t i = 0u;
    if (src) {
        while (i + 1u < cap && src[i] != '\0') { dst[i] = src[i]; i++; }
    }
    dst[i] = '\0';
}

static int wpb_is_headless_env(void) {
    char hl[16];
    bs_wine_patron_zero(hl, sizeof(hl));
    return (GetEnvironmentVariableA("BLACKSMITH_HEADLESS", hl, (DWORD)sizeof(hl)) > 0u &&
            hl[0] == '1' && hl[1] == '\0') ? 1 : 0;
}

static void wpb_resolve_dims_and_title(HWND hwnd, uint32_t *io_w, uint32_t *io_h,
                                       char *title, size_t cap, const char *fallback) {
    wpb_copy_cstr(title, cap, (fallback && fallback[0]) ? fallback : "Blacksmith");
    if (!hwnd) return;
    HMODULE u32 = GetModuleHandleA("user32.dll");
    if (!u32) u32 = LoadLibraryA("user32.dll");
    if (!u32) return;
    if (io_w && io_h && (*io_w == 0u || *io_h == 0u)) {
        wpb_get_client_rect_fn_t p_rc = (wpb_get_client_rect_fn_t)(void *)GetProcAddress(u32, "GetClientRect");
        RECT rc;
        bs_wine_patron_zero(&rc, sizeof(rc));
        if (p_rc && p_rc(hwnd, &rc)) {
            if (*io_w == 0u && rc.right > rc.left) *io_w = (uint32_t)(rc.right - rc.left);
            if (*io_h == 0u && rc.bottom > rc.top) *io_h = (uint32_t)(rc.bottom - rc.top);
        }
    }
    if (title && cap > 1u) {
        wpb_get_win_text_a_fn_t p_txt = (wpb_get_win_text_a_fn_t)(void *)GetProcAddress(u32, "GetWindowTextA");
        char tmp[128];
        bs_wine_patron_zero(tmp, sizeof(tmp));
        if (p_txt && p_txt(hwnd, tmp, (int)sizeof(tmp)) > 0 && tmp[0] != '\0') wpb_copy_cstr(title, cap, tmp);
    }
}

typedef struct wpb_enum_ctx {
    DWORD                    pid;
    uint32_t                 want_w;
    uint32_t                 want_h;
    HWND                     fg;
    HWND                     active;
    HWND                     best;
    int32_t                  best_score;
    int64_t                  best_area;
    wpb_get_win_pid_fn_t     pGetPid;
    wpb_get_client_rect_fn_t pGetClientRect;
    wpb_is_win_visible_fn_t  pIsVisible;
    wpb_get_window_fn_t      pGetWindow;
    wpb_get_win_long_a_fn_t  pGetLongA;
    wpb_get_win_text_a_fn_t  pGetTextA;
} wpb_enum_ctx_t;

static BOOL CALLBACK wpb_enum_hwnd_cb(HWND hwnd, LPARAM lp) {
    wpb_enum_ctx_t *c = (wpb_enum_ctx_t *)(uintptr_t)lp;
    DWORD pid = 0u;
    (void)c->pGetPid(hwnd, &pid);
    if (pid != c->pid) return TRUE;
    RECT rc;
    bs_wine_patron_zero(&rc, sizeof(rc));
    uint32_t cw = 0u, ch = 0u;
    if (c->pGetClientRect && c->pGetClientRect(hwnd, &rc)) {
        if (rc.right > rc.left) cw = (uint32_t)(rc.right - rc.left);
        if (rc.bottom > rc.top) ch = (uint32_t)(rc.bottom - rc.top);
    }
    int32_t score = 0;
    if (c->want_w > 0u && c->want_h > 0u && cw == c->want_w && ch == c->want_h) score += 10000;
    else if (cw >= 64u && ch >= 64u) score += 1000;
    else if (cw == 0u || ch == 0u) score -= 1000;
    if (c->pIsVisible && c->pIsVisible(hwnd)) score += 500;
    if (hwnd == c->fg || hwnd == c->active) score += 300;
    if (c->pGetWindow && c->pGetWindow(hwnd, GW_OWNER) == NULL) score += 100;
    if (c->pGetLongA && (c->pGetLongA(hwnd, GWL_EXSTYLE) & WS_EX_TOOLWINDOW) != 0) score -= 500;
    if (c->pGetTextA) {
        char title[16];
        bs_wine_patron_zero(title, sizeof(title));
        if (c->pGetTextA(hwnd, title, (int)sizeof(title)) > 0 && title[0] != '\0') score += 50;
    }
    int64_t area = (int64_t)cw * (int64_t)ch;
    if (!c->best || score > c->best_score || (score == c->best_score && area > c->best_area)) {
        c->best = hwnd;
        c->best_score = score;
        c->best_area = area;
    }
    return TRUE;
}

static HWND wpb_find_process_hwnd(uint32_t want_w, uint32_t want_h) {
    HMODULE u32 = GetModuleHandleA("user32.dll");
    if (!u32) return NULL;
    wpb_enum_windows_fn_t p_enum = (wpb_enum_windows_fn_t)(void *)GetProcAddress(u32, "EnumWindows");
    wpb_get_win_pid_fn_t  p_pid  = (wpb_get_win_pid_fn_t)(void *)GetProcAddress(u32, "GetWindowThreadProcessId");
    if (!p_enum || !p_pid) return NULL;
    wpb_get_fg_win_fn_t     p_fg  = (wpb_get_fg_win_fn_t)(void *)GetProcAddress(u32, "GetForegroundWindow");
    wpb_get_active_win_fn_t p_act = (wpb_get_active_win_fn_t)(void *)GetProcAddress(u32, "GetActiveWindow");
    wpb_enum_ctx_t ctx;
    bs_wine_patron_zero(&ctx, sizeof(ctx));
    ctx.pid            = GetCurrentProcessId();
    ctx.want_w         = want_w;
    ctx.want_h         = want_h;
    ctx.fg             = p_fg ? p_fg() : NULL;
    ctx.active         = p_act ? p_act() : NULL;
    ctx.pGetPid        = p_pid;
    ctx.pGetClientRect = (wpb_get_client_rect_fn_t)(void *)GetProcAddress(u32, "GetClientRect");
    ctx.pIsVisible     = (wpb_is_win_visible_fn_t)(void *)GetProcAddress(u32, "IsWindowVisible");
    ctx.pGetWindow     = (wpb_get_window_fn_t)(void *)GetProcAddress(u32, "GetWindow");
    ctx.pGetLongA      = (wpb_get_win_long_a_fn_t)(void *)GetProcAddress(u32, "GetWindowLongA");
    ctx.pGetTextA      = (wpb_get_win_text_a_fn_t)(void *)GetProcAddress(u32, "GetWindowTextA");
    (void)p_enum(wpb_enum_hwnd_cb, (LPARAM)(uintptr_t)&ctx);
    return ctx.best;
}

static void wpb_fb_init(wpb_u32_fb_t *fb) {
    if (fb->inited) return;
    fb->inited = 1;
    HMODULE u32 = GetModuleHandleA("user32.dll");
    if (!u32) u32 = LoadLibraryA("user32.dll");
    if (!u32) return;
    fb->pIsWindow            = (wpb_is_window_fn_t)(void *)GetProcAddress(u32, "IsWindow");
    fb->pGetAncestor         = (wpb_get_ancestor_fn_t)(void *)GetProcAddress(u32, "GetAncestor");
    fb->pPostMessageW        = (wpb_post_msg_w_fn_t)(void *)GetProcAddress(u32, "PostMessageW");
    fb->pSendInput           = (wpb_send_input_fn_t)(void *)GetProcAddress(u32, "SendInput");
    fb->pSetCursorPos        = (wpb_set_cursor_pos_fn_t)(void *)GetProcAddress(u32, "SetCursorPos");
    fb->pClientToScreen      = (wpb_client_to_screen_fn_t)(void *)GetProcAddress(u32, "ClientToScreen");
    fb->pSetForegroundWindow = (wpb_set_fg_win_fn_t)(void *)GetProcAddress(u32, "SetForegroundWindow");
    fb->pSetFocus            = (wpb_set_focus_fn_t)(void *)GetProcAddress(u32, "SetFocus");
}

static void wpb_fb_attach(wpb_u32_fb_t *fb, const bs_display_cmd_t *c) {
    HWND h = (HWND)(intptr_t)(int32_t)c->a;
    if (!h) return;
    HWND root = fb->pGetAncestor ? fb->pGetAncestor(h, GA_ROOT) : h;
    fb->surface = h;
    fb->top     = (root && (!fb->pIsWindow || fb->pIsWindow(root))) ? root : h;
}

static void wpb_fb_send_key(wpb_u32_fb_t *fb, const bs_display_cmd_t *c) {
    if (!fb->pSendInput) return;
    INPUT in;
    bs_wine_patron_zero(&in, sizeof(in));
    in.type = INPUT_KEYBOARD;
    in.ki.wVk = (WORD)c->a;
    in.ki.wScan = (WORD)c->b;
    in.ki.dwFlags = (DWORD)c->c;
    (void)fb->pSendInput(1u, &in, (int)sizeof(in));
}

static void wpb_fb_post_key(wpb_u32_fb_t *fb, const bs_display_cmd_t *c) {
    if (fb->surface && fb->pPostMessageW) {
        (void)fb->pPostMessageW(fb->surface, (UINT)c->a, (WPARAM)c->b, (LPARAM)(DWORD)c->c);
    }
}

static void wpb_fb_send_mouse(wpb_u32_fb_t *fb, const bs_display_cmd_t *c) {
    if (!fb->pSendInput) return;
    INPUT in;
    bs_wine_patron_zero(&in, sizeof(in));
    in.type = INPUT_MOUSE;
    in.mi.dx = (LONG)c->x;
    in.mi.dy = (LONG)c->y;
    in.mi.mouseData = (DWORD)c->b;
    in.mi.dwFlags = (DWORD)c->a;
    (void)fb->pSendInput(1u, &in, (int)sizeof(in));
}

static void wpb_fb_send_raw_mouse(wpb_u32_fb_t *fb, const bs_display_cmd_t *c) {
    if (!fb->pSendInput) return;
    INPUT in;
    bs_wine_patron_zero(&in, sizeof(in));
    in.type = INPUT_MOUSE;
    in.mi.dx = (LONG)c->x;
    in.mi.dy = (LONG)c->y;
    in.mi.dwFlags = MOUSEEVENTF_MOVE | MOUSEEVENTF_MOVE_NOCOALESCE;
    (void)fb->pSendInput(1u, &in, (int)sizeof(in));
}

static void wpb_fb_cursor_to(wpb_u32_fb_t *fb, const bs_display_cmd_t *c) {
    POINT pt = { (LONG)c->x, (LONG)c->y };
    if (fb->surface && fb->pClientToScreen && fb->pSetCursorPos && fb->pClientToScreen(fb->surface, &pt)) {
        (void)fb->pSetCursorPos((int)pt.x, (int)pt.y);
    }
}

static void wpb_fb_post_input(wpb_u32_fb_t *fb, const bs_display_cmd_t *c) {
    if (fb->surface && fb->pPostMessageW) {
        (void)fb->pPostMessageW(fb->surface, (UINT)c->a, (WPARAM)c->b, MAKELPARAM(c->x, c->y));
    }
}

static void wpb_fb_post_wheel(wpb_u32_fb_t *fb, const bs_display_cmd_t *c) {
    if (!fb->surface || !fb->pPostMessageW) return;
    POINT pt = { (LONG)c->x, (LONG)c->y };
    if (fb->pClientToScreen) (void)fb->pClientToScreen(fb->surface, &pt);
    (void)fb->pPostMessageW(fb->surface, WM_MOUSEWHEEL, (WPARAM)c->b, MAKELPARAM(pt.x, pt.y));
}

static void wpb_fb_post_top(wpb_u32_fb_t *fb, const bs_display_cmd_t *c) {
    HWND t = fb->top ? fb->top : fb->surface;
    if (t && fb->pPostMessageW) (void)fb->pPostMessageW(t, (UINT)c->a, (WPARAM)c->b, (LPARAM)(DWORD)c->c);
}

static void wpb_fb_set_fg(wpb_u32_fb_t *fb, const bs_display_cmd_t *c) {
    (void)c;
    HWND t = fb->top ? fb->top : fb->surface;
    if (t && fb->pSetForegroundWindow) (void)fb->pSetForegroundWindow(t);
}

static void wpb_fb_set_focus(wpb_u32_fb_t *fb, const bs_display_cmd_t *c) {
    (void)c;
    if (fb->surface && fb->pSetFocus) (void)fb->pSetFocus(fb->surface);
}

typedef void (*wpb_fb_op_fn_t)(wpb_u32_fb_t *fb, const bs_display_cmd_t *c);

static const wpb_fb_op_fn_t kWpbFbOps[] = {
    [BS_DISPLAY_OP_ATTACH]         = wpb_fb_attach,
    [BS_DISPLAY_OP_SEND_KEY]       = wpb_fb_send_key,
    [BS_DISPLAY_OP_POST_KEY]       = wpb_fb_post_key,
    [BS_DISPLAY_OP_SEND_MOUSE]     = wpb_fb_send_mouse,
    [BS_DISPLAY_OP_CURSOR_TO]      = wpb_fb_cursor_to,
    [BS_DISPLAY_OP_POST_INPUT]     = wpb_fb_post_input,
    [BS_DISPLAY_OP_POST_INPUT_RAW] = wpb_fb_post_key,
    [BS_DISPLAY_OP_POST_WHEEL]     = wpb_fb_post_wheel,
    [BS_DISPLAY_OP_POST_TOP]       = wpb_fb_post_top,
    [BS_DISPLAY_OP_SET_FOREGROUND] = wpb_fb_set_fg,
    [BS_DISPLAY_OP_SET_FOCUS]      = wpb_fb_set_focus,
    [BS_DISPLAY_OP_SEND_RAW_MOUSE] = wpb_fb_send_raw_mouse,
};

static void wpb_fb_run_cmds(wpb_u32_fb_t *fb, const bs_display_cmd_t *cmds, uint32_t count) {
    wpb_fb_init(fb);
    uint32_t n_ops = (uint32_t)(sizeof(kWpbFbOps) / sizeof(kWpbFbOps[0]));
    for (uint32_t i = 0u; i < count; i++) {
        uint32_t op = cmds[i].op;
        if (op < n_ops && kWpbFbOps[op]) kWpbFbOps[op](fb, &cmds[i]);
    }
}

static DWORD WINAPI wpb_wait_thread_main(LPVOID arg) {
    bs_wpb_display_t *d = (bs_wpb_display_t *)arg;
    if (!d || !d->p_dispatch) return 0u;
    (void)SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_HIGHEST);
    bs_display_cmd_t cmds[64];
    while (InterlockedCompareExchange(&d->stop, 0, 0) == 0) {
        bs_wpb_disp_wait_t dw;
        bs_wine_patron_zero(&dw, sizeof(dw));
        dw.out_cmds_ptr = (uint64_t)(uintptr_t)cmds;
        dw.max_cmds     = 64u;
        dw.timeout_ms   = 0xFFFFFFFFu;
        int rc = d->p_dispatch(BS_WPB_OP_DISP_WAIT_CMDS, &dw);
        if (rc != BS_WPB_OK) break;
        if (dw.out_count > 0u) {
            wpb_fb_run_cmds(&d->fb, cmds, (dw.out_count <= 64u) ? dw.out_count : 64u);
        }
    }
    return 0u;
}

static void wpb_attach_hwnd(bs_wpb_display_t *d, HWND hwnd) {
    if (!d || !d->p_dispatch || !hwnd) return;
    d->hwnd = hwnd;
    uint32_t facts = d->headless ? BS_DISPLAY_FACT_HEADLESS : 0u;
    if (GetModuleHandleA("winemac.drv") || GetModuleHandleA("winemac.dll")) facts |= BS_DISPLAY_FACT_WINEMAC;
    HMODULE sdl = GetModuleHandleA("SDL2.dll");
    if (sdl) {
        facts |= BS_DISPLAY_FACT_SDL;
        d->p_sdl_rel = (wpb_sdl_get_rel_mouse_fn_t)(void *)GetProcAddress(sdl, "SDL_GetRelativeMouseMode");
    }
    bs_wpb_disp_surface_t sa = { (uint32_t)(uintptr_t)hwnd, facts };
    (void)d->p_dispatch(BS_WPB_OP_DISP_SURFACE, &sa);
    bs_wpb_disp_swapchain_t sc = { d->width, d->height };
    (void)d->p_dispatch(BS_WPB_OP_DISP_SWAPCHAIN, &sc);
    d->attached = 1;
    if (!d->wait_thread) {
        (void)InterlockedExchange(&d->stop, 0);
        d->wait_thread = CreateThread(NULL, 0u, wpb_wait_thread_main, d, 0u, NULL);
    }
}

static void wpb_upgrade_windowed(HMODULE h_ing, HWND hwnd, const bs_wpb_display_desc_t *desc,
                                 uint32_t w, uint32_t h) {
    bs_wpb_ingress_start_fn_t p_start =
        (bs_wpb_ingress_start_fn_t)(void *)GetProcAddress(h_ing, BS_INGRESS_PE_SYM_START);
    if (!p_start) return;
    bs_wpb_start_args_t sa;
    bs_wine_patron_zero(&sa, sizeof(sa));
    sa.abi_version   = BS_WPB_INGRESS_ABI_V1;
    sa.windowed      = BS_INGRESS_WINDOW_FULL;
    sa.width         = w ? w : 1280u;
    sa.height        = h ? h : 720u;
    sa.disable_vsync = desc->disable_vsync ? 1u : 0u;
    sa.async_workers = desc->async_workers;
    uint32_t dw = w, dh = h;
    wpb_resolve_dims_and_title(hwnd, &dw, &dh, sa.window_title, sizeof(sa.window_title), desc->fallback_title);
    (void)p_start(&sa);
}

bs_wpb_display_t *bs_wpb_display_create(const bs_wpb_display_desc_t *desc) {
    bs_wpb_display_desc_t empty;
    bs_wine_patron_zero(&empty, sizeof(empty));
    const bs_wpb_display_desc_t *cfg = desc ? desc : &empty;
    bs_wpb_display_t *d = (bs_wpb_display_t *)bs_wine_patron_calloc(1u, sizeof(*d));
    if (!d) return NULL;
    d->headless = wpb_is_headless_env();
    d->width    = cfg->width  ? cfg->width  : 1280u;
    d->height   = cfg->height ? cfg->height : 720u;
    HWND hwnd = cfg->hwnd ? cfg->hwnd : wpb_find_process_hwnd(cfg->width, cfg->height);
    HMODULE h_ing = GetModuleHandleA(BS_INGRESS_PE_DLL_NAME);
    if (!h_ing) h_ing = LoadLibraryA(BS_INGRESS_PE_DLL_NAME);
    if (!h_ing) return d;
    if (!d->headless) wpb_upgrade_windowed(h_ing, hwnd, cfg, d->width, d->height);
    d->p_dispatch = (bs_wpb_ingress_dispatch_fn_t)(void *)GetProcAddress(h_ing, BS_INGRESS_PE_SYM_DISPATCH);
    if (d->p_dispatch && hwnd) wpb_attach_hwnd(d, hwnd);
    return d;
}

void bs_wpb_display_resize(bs_wpb_display_t *d, HWND hwnd, uint32_t w, uint32_t h, uint32_t disable_vsync) {
    (void)disable_vsync;
    if (!d) return;
    if (w > 0u) d->width  = w;
    if (h > 0u) d->height = h;
    if (!d->p_dispatch) return;
    if (hwnd && hwnd != d->hwnd) { wpb_attach_hwnd(d, hwnd); return; }
    if (!d->attached) {
        HWND found = hwnd ? hwnd : wpb_find_process_hwnd(d->width, d->height);
        if (found) wpb_attach_hwnd(d, found);
        return;
    }
    bs_wpb_disp_swapchain_t sc = { d->width, d->height };
    (void)d->p_dispatch(BS_WPB_OP_DISP_SWAPCHAIN, &sc);
}

void bs_wpb_display_present(bs_wpb_display_t *d, HWND override_hwnd) {
    if (!d || !d->p_dispatch) return;
    if (override_hwnd && override_hwnd != d->hwnd) {
        wpb_attach_hwnd(d, override_hwnd);
    } else if (!d->attached) {
        HWND found = wpb_find_process_hwnd(d->width, d->height);
        if (!found) return;
        wpb_attach_hwnd(d, found);
    }
    bs_wpb_disp_present_t pa = {
        d->p_sdl_rel ? (uint32_t)d->p_sdl_rel() : BS_DISPLAY_SDL_REL_UNKNOWN, 0u
    };
    (void)d->p_dispatch(BS_WPB_OP_DISP_PRESENT, &pa);
}

void bs_wpb_display_destroy(bs_wpb_display_t *d) {
    if (!d) return;
    (void)InterlockedExchange(&d->stop, 1);
    if (d->wait_thread) {
        if (d->p_dispatch) (void)d->p_dispatch(BS_WPB_OP_DISP_WAKE, NULL);
        DWORD wr = WaitForSingleObject(d->wait_thread, 2000u);
        CloseHandle(d->wait_thread);
        d->wait_thread = NULL;
        if (wr != WAIT_OBJECT_0) return;
    }
    bs_wine_patron_free(d);
}
