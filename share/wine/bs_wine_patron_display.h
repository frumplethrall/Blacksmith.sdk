/*
 * Blacksmith SDK — Win32 / ARM64EC / i386 PE Patron Display & Hardware Input Bridge.
 *
 * Self-contained Win32 PE header (zero static inline functions, zero static
 * user32.dll imports, zero CRT relocations). Compiled alongside
 * bs_wine_patron_bridge.c and bs_wine_patron_display.c into any out-of-tree
 * Patron's Windows PE DLL to attach a game HWND to Blacksmith's display.patron
 * and wineblacksmith.so hardware input pipeline via bs_forge_ingress.dll.
 */
#ifndef BS_WINE_PATRON_DISPLAY_H
#define BS_WINE_PATRON_DISPLAY_H

#include "bs_wine_patron_bridge.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Exact ingress display op numbers matching shopkeep/ingress/include/bs_shopkeep_ingress.h. */
#define BS_WPB_OP_DISP_SURFACE    20u
#define BS_WPB_OP_DISP_SWAPCHAIN  21u
#define BS_WPB_OP_DISP_PRESENT    22u
#define BS_WPB_OP_DISP_WAIT_CMDS  27u
#define BS_WPB_OP_DISP_WAKE       28u

/* Fixed-width wire PODs matching bs_ingress_disp_{surface,swapchain,present,wait}_t. */
typedef struct bs_wpb_disp_surface {
    uint32_t hwnd;
    uint32_t facts;
} bs_wpb_disp_surface_t;

_Static_assert(sizeof(bs_wpb_disp_surface_t) == 8u, "bs_wpb_disp_surface_t ABI size");

typedef struct bs_wpb_disp_swapchain {
    uint32_t width;
    uint32_t height;
} bs_wpb_disp_swapchain_t;

_Static_assert(sizeof(bs_wpb_disp_swapchain_t) == 8u, "bs_wpb_disp_swapchain_t ABI size");

typedef struct bs_wpb_disp_present {
    uint32_t sdl_relative;
    uint32_t reserved;
} bs_wpb_disp_present_t;

_Static_assert(sizeof(bs_wpb_disp_present_t) == 8u, "bs_wpb_disp_present_t ABI size");

typedef struct bs_wpb_disp_wait {
    uint64_t out_cmds_ptr;
    uint32_t max_cmds;
    uint32_t timeout_ms;
    uint32_t out_count;
    uint32_t reserved;
} bs_wpb_disp_wait_t;

_Static_assert(sizeof(bs_wpb_disp_wait_t) == 24u, "bs_wpb_disp_wait_t ABI size");

/* Sealed opaque Win32 display & hardware input bridge handle. */
typedef struct bs_wpb_display bs_wpb_display_t;

typedef struct bs_wpb_display_desc {
    HWND        hwnd;           /* Focus/device HWND, or NULL for process EnumWindows discovery */
    uint32_t    width;          /* Initial backbuffer width (0 -> GetClientRect / 1280) */
    uint32_t    height;         /* Initial backbuffer height (0 -> GetClientRect / 720) */
    uint32_t    disable_vsync;  /* 1 = immediate / VSync off, 0 = VSync on */
    uint32_t    async_workers;  /* 0 = default host worker count */
    const char *fallback_title; /* Fallback window title if GetWindowTextA is empty */
} bs_wpb_display_desc_t;

bs_wpb_display_t *bs_wpb_display_create(const bs_wpb_display_desc_t *desc);
void              bs_wpb_display_resize(bs_wpb_display_t *disp, HWND hwnd,
                                        uint32_t width, uint32_t height,
                                        uint32_t disable_vsync);
void              bs_wpb_display_present(bs_wpb_display_t *disp, HWND override_hwnd);
void              bs_wpb_display_destroy(bs_wpb_display_t *disp);

#ifdef __cplusplus
}
#endif

#endif /* BS_WINE_PATRON_DISPLAY_H */
