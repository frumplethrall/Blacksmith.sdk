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

/* Single-source display ingress opcodes & wire PODs from abi/bs_abi_ingress_wire.h. */
#define BS_WPB_OP_DISP_SURFACE    BS_INGRESS_OP_DISP_SURFACE
#define BS_WPB_OP_DISP_SWAPCHAIN  BS_INGRESS_OP_DISP_SWAPCHAIN
#define BS_WPB_OP_DISP_PRESENT    BS_INGRESS_OP_DISP_PRESENT
#define BS_WPB_OP_DISP_WAIT_CMDS  BS_INGRESS_OP_DISP_WAIT_CMDS
#define BS_WPB_OP_DISP_WAKE       BS_INGRESS_OP_DISP_WAKE

typedef bs_ingress_disp_surface_t   bs_wpb_disp_surface_t;
typedef bs_ingress_disp_swapchain_t bs_wpb_disp_swapchain_t;
typedef bs_ingress_disp_present_t   bs_wpb_disp_present_t;
typedef bs_ingress_disp_wait_t      bs_wpb_disp_wait_t;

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
