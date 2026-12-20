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
    bs_wpb_c2_dispatch_fn_t    p_dispatch;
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
