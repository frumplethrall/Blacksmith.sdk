/*
 * Blacksmith SDK Standalone Plugin: Option 2 Hybrid Presenter ("present.hybrid.v1")
 *
 * Pure-C23 sealed service ABI (ZERO Metal, Objective-C, AppKit, IOSurface, or Wine headers).
 * Combines:
 *   - Zero-copy 3-slot bs_mem_iosurface_t game scanout onto host.window.v1's coalesced
 *     non-Metal CALayer (0 macOS WindowServer SID:0x0 kernel faults)
 *   - Demand-gated transparent CAMetalLayer hook channel (kept hidden=YES when idle for
 *     0 SID:0x0 faults; unhides and pumps <=60 Hz via "forge.display.v1"::pump_overlay_metal_layer
 *     only while Steam Overlay or an explicit overlay hook is active).
 */
#ifndef BS_PRESENT_HYBRID_H
#define BS_PRESENT_HYBRID_H

#include "bs_abi_handles.h"

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define BS_PRESENT_HYBRID_SERVICE_ID    0x6210u
#define BS_PRESENT_HYBRID_SERVICE_NAME "present.hybrid.v1"
#define BS_PRESENT_HYBRID_ABI_V1       1u

struct bs_core_cmd_enc;

typedef struct bs_present_hybrid_frame {
    bs_tex_id src_tex_id;
    uint32_t  width;
    uint32_t  height;
    uint32_t  pixel_format; /* 0 -> BS_CORE_FMT_BGRA8_UNORM */
    uint32_t  reserved;
    uint64_t  frame_n;
} bs_present_hybrid_frame_t;

typedef struct bs_present_hybrid_stats {
    uint64_t frames_encoded;
    uint64_t frames_presented;
    uint64_t frames_paced_skipped;
    uint64_t ring_resizes;
    uint64_t overlay_pumps;
    uint32_t ring_w;
    uint32_t ring_h;
    uint32_t overlay_visible;
    uint32_t max_present_hz;
    uint32_t overlay_max_hz;
} bs_present_hybrid_stats_t;

typedef struct bs_present_hybrid_service_v1 {
    uint32_t size;
    uint32_t abi_version; /* BS_PRESENT_HYBRID_ABI_V1 */
    void    *ctx;

    /* Encode blit from caller's rendered Metal 4 texture into the next free
     * bs_mem_iosurface_t ring slot on the caller's open Option A command encoder. */
    int  (*encode_present)(void *ctx, struct bs_core_cmd_enc *enc,
                           const bs_present_hybrid_frame_t *frame);

    /* Publish the completed frame's bs_mem_iosurface_t onto host.window.v1 and
     * step the demand-gated hidden-when-idle CAMetalLayer hook channel. */
    int  (*flush_present)(void *ctx, uint64_t completed_frame_n);

    /* Explicitly activate (1) or hide (0) the transparent CAMetalLayer hook channel. */
    void (*set_overlay_active)(void *ctx, uint32_t active);

    /* Cap game scanout commit rate in Hz (0 = uncapped / coalesced on Thread 0). */
    void (*set_max_present_hz)(void *ctx, uint32_t max_hz);

    /* Cap active overlay CAMetalLayer pump rate in Hz (0 -> default 60 Hz). */
    void (*set_overlay_max_hz)(void *ctx, uint32_t max_hz);

    /* Snapshot atomic presenter telemetry. */
    void (*get_stats)(const void *ctx, bs_present_hybrid_stats_t *out_stats);

    /* Read back the most recently presented bs_mem_iosurface_t (CPU verification). */
    int  (*readback_latest)(void *ctx, void *dst_pixels, uint32_t dst_pitch, uint32_t dst_bytes);
} bs_present_hybrid_service_v1_t;

#ifdef __cplusplus
}
#endif

#endif /* BS_PRESENT_HYBRID_H */
