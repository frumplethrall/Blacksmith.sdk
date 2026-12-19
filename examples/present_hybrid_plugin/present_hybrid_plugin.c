/*
 * Blacksmith SDK Standalone Plugin: Option 2 Hybrid Presentation (.bsmith)
 *
 * Pure-C23 dynamic Forge subsystem plugin linking solely against blacksmith.bsmith:
 *   - Exports strictly one symbol: bs_forge_plugin_get_abi_v1()
 *   - Allocates 3-slot IOSurface ring via Bellows bs_mem_iosurface_* and wraps Option A
 *     Metal 4 backing textures via "forge.resource.v1" (0 legacy slot-broker leases)
 *   - Presents game frames via "host.window.v1"::present_game_iosurface (0 SID:0x0)
 *   - Hosts a demand-gated transparent BS_OVERLAY_KIND_METAL_LAYER kept hidden=YES when
 *     inactive (0 SID:0x0) and pumped <=60 Hz via "forge.display.v1"::pump_overlay_metal_layer
 *     only when Steam Overlay (BOverlayNeedsPresent) or set_overlay_active(1) is active.
 *   - Zero mutable globals; zero ObjC/Metal/AppKit/IOSurface/legacy-HAL headers.
 */
#include "bs_present_hybrid.h"

#include "bs_forge.h"
#include "bs_shopkeep_host.h"
#include "bs_bellows_iosurface.h"
#include "bs_bellows_lock.h"
#include "bs_forge_display_contract.h"
#include "bs_forge_frame_contract.h"
#include "bs_forge_resource_contract.h"
#include "bs_forge_sync_contract.h"

#include <dlfcn.h>
#include <stdlib.h>
#include <string.h>

#define HYBRID_RING_SLOTS          3u
#define HYBRID_STEAM_PROBE_NS      66000000ull /* <=15 Hz off-hot-path Steam probe */
#define HYBRID_DEFAULT_OVL_MAX_HZ  60u
#define HYBRID_FMT_RGBA16_FLOAT    115u        /* MTLPixelFormatRGBA16Float (EDR) */

typedef struct hybrid_ctx {
    const bs_host_window_service_v1_t    *wsvc;
    const bs_forge_resource_service_v1_t *res;
    const bs_forge_display_service_v1_t  *disp;
    const bs_forge_sync_service_v1_t     *sync;
    const bs_forge_frame_service_v1_t    *frame;
    bs_lock_t                             lock;

    /* 3-slot bs_mem_iosurface_t + Option A Metal 4 texture ring */
    bs_mem_iosurface_t                   *ring_surf[HYBRID_RING_SLOTS];
    bs_tex_id                             ring_tex[HYBRID_RING_SLOTS];
    uint32_t                              ring_w;
    uint32_t                              ring_h;
    uint32_t                              ring_fmt;
    uint32_t                              ring_cursor;
    int32_t                               pending_slot;
    uint64_t                              pending_frame;
    int32_t                               latest_slot;

    /* Scanout pacing */
    uint32_t                              max_present_hz;
    uint64_t                              last_present_ns;

    /* Demand-gated transparent CAMetalLayer hook channel (hidden when idle) */
    bs_overlay_id_t                       ovl_id;
    void                                 *ovl_metal_layer;
    int                                 (*steam_needs_present)(void);
    uint64_t                              last_steam_probe_ns;
    uint32_t                              steam_probe_cached;
    uint32_t                              overlay_forced_active;
    uint32_t                              overlay_visible;
    uint32_t                              overlay_max_hz;
    uint64_t                              last_ovl_pump_ns;

    /* Telemetry */
    uint64_t                              frames_encoded;
    uint64_t                              frames_presented;
    uint64_t                              frames_paced_skipped;
    uint64_t                              ring_resizes;
    uint64_t                              overlay_pumps;

    bs_present_hybrid_service_v1_t        pub;
} hybrid_ctx_t;

static void hybrid_ring_release_locked(hybrid_ctx_t *c) {
    if (!c) return;
    if (c->sync && c->sync->sync && c->sync->vt && c->sync->vt->wait_idle) {
        (void)c->sync->vt->wait_idle(c->sync->sync, 5000u);
    }
    for (uint32_t i = 0u; i < HYBRID_RING_SLOTS; i++) {
        if (BS_TEX_ID_IS_VALID(c->ring_tex[i])) {
            if (c->res && c->res->res && c->res->vt && c->res->vt->destroy_tex) {
                c->res->vt->destroy_tex(c->res->res, c->ring_tex[i], 0ull);
            }
            c->ring_tex[i] = (bs_tex_id){ 0ull };
        }
        if (c->ring_surf[i]) {
            bs_mem_iosurface_destroy(c->ring_surf[i]);
            c->ring_surf[i] = NULL;
        }
    }
    c->ring_w        = 0u;
    c->ring_h        = 0u;
    c->ring_fmt      = 0u;
    c->ring_cursor   = 0u;
    c->pending_slot  = -1;
    c->pending_frame = 0ull;
    c->latest_slot   = -1;
}

static int hybrid_ring_ensure_locked(hybrid_ctx_t *c, uint32_t w, uint32_t h, uint32_t fmt) {
    if (w == 0u || h == 0u) return BS_FORGE_ERR_INVALID;
    uint32_t eff_fmt = fmt ? fmt : BS_CORE_FMT_BGRA8_UNORM;
    if (c->ring_w == w && c->ring_h == h && c->ring_fmt == eff_fmt && c->ring_surf[0] != NULL) {
        return BS_FORGE_OK;
    }

    hybrid_ring_release_locked(c);
    for (uint32_t i = 0u; i < HYBRID_RING_SLOTS; i++) {
        bs_mem_iosurface_t *s = bs_mem_iosurface_create(NULL, w, h, eff_fmt);
        if (!s) {
            hybrid_ring_release_locked(c);
            return BS_FORGE_ERR_NOMEM;
        }
        bs_core_texture_desc_t td;
        memset(&td, 0, sizeof(td));
        td.width        = w;
        td.height       = h;
        td.pixel_format = eff_fmt;
        td.mip_levels   = 1u;
        td.sample_count = 1u;
        td.usage_flags  = 1u | 4u; /* ShaderRead | RenderTarget (blit destination) */
        bs_tex_id tid = c->res->vt->create_tex_from_iosurface(
            c->res->res, &td, bs_mem_iosurface_ref(s));
        if (!BS_TEX_ID_IS_VALID(tid)) {
            bs_mem_iosurface_destroy(s);
            hybrid_ring_release_locked(c);
            return BS_FORGE_ERR_NOMEM;
        }
        c->ring_surf[i] = s;
        c->ring_tex[i]  = tid;
    }

    c->ring_w   = w;
    c->ring_h   = h;
    c->ring_fmt = eff_fmt;
    c->ring_resizes++;
    return BS_FORGE_OK;
}

static void hybrid_overlay_init(hybrid_ctx_t *c) {
    if (!c || !c->wsvc || !c->wsvc->has_window || !c->wsvc->has_window(c->wsvc->ctx)) return;
    if (!c->wsvc->overlay_create || !c->wsvc->overlay_set_visible || !c->wsvc->overlay_get_metal_layer) {
        return;
    }
    bs_overlay_desc_t od;
    memset(&od, 0, sizeof(od));
    od.kind    = BS_OVERLAY_KIND_METAL_LAYER;
    od.anchor  = BS_OVERLAY_ANCHOR_FULL_PICTURE;
    od.z_order = 100;
    od.name    = "present_hybrid_metal_hook";
    c->ovl_id = c->wsvc->overlay_create(c->wsvc->ctx, &od);
    if (c->ovl_id != 0u) {
        /* Critical for macOS 27.2.1: keep CAMetalLayer hidden while idle -> 0 SID:0x0 faults. */
        c->wsvc->overlay_set_visible(c->wsvc->ctx, c->ovl_id, 0u);
        c->ovl_metal_layer = c->wsvc->overlay_get_metal_layer(c->wsvc->ctx, c->ovl_id);
        c->overlay_visible = 0u;
    }
}

static void hybrid_overlay_step(hybrid_ctx_t *c, uint64_t now_ns) {
    if (!c || c->ovl_id == 0u || !c->ovl_metal_layer || !c->wsvc || !c->disp) return;

    uint32_t want_active = __atomic_load_n(&c->overlay_forced_active, __ATOMIC_ACQUIRE);
    if (!want_active && c->steam_needs_present) {
        if (c->last_steam_probe_ns == 0ull || (now_ns - c->last_steam_probe_ns) >= HYBRID_STEAM_PROBE_NS) {
            c->last_steam_probe_ns = now_ns;
            c->steam_probe_cached  = c->steam_needs_present() ? 1u : 0u;
        }
        want_active = c->steam_probe_cached;
    }

    if (want_active) {
        if (!c->overlay_visible) {
            c->wsvc->overlay_set_visible(c->wsvc->ctx, c->ovl_id, 1u);
            c->overlay_visible  = 1u;
            c->last_ovl_pump_ns = 0ull;
        }
        uint64_t hz = c->overlay_max_hz ? (uint64_t)c->overlay_max_hz : (uint64_t)HYBRID_DEFAULT_OVL_MAX_HZ;
        uint64_t interval_ns = 1000000000ull / hz;
        if (c->last_ovl_pump_ns == 0ull || (now_ns - c->last_ovl_pump_ns) >= interval_ns) {
            c->last_ovl_pump_ns = now_ns;
            if (c->disp->vt->pump_overlay_metal_layer &&
                c->disp->vt->pump_overlay_metal_layer(c->disp->display, c->ovl_metal_layer) == BS_CORE_OK) {
                c->overlay_pumps++;
            }
        }
        return;
    }

    if (c->overlay_visible) {
        /* Clear once so stale overlay pixels never flash on re-open, then hide -> 0 SID:0x0. */
        if (c->disp->vt->pump_overlay_metal_layer &&
            c->disp->vt->pump_overlay_metal_layer(c->disp->display, c->ovl_metal_layer) == BS_CORE_OK) {
            c->overlay_pumps++;
        }
        c->wsvc->overlay_set_visible(c->wsvc->ctx, c->ovl_id, 0u);
        c->overlay_visible = 0u;
    }
}

static int hybrid_encode_present(void *vctx, struct bs_core_cmd_enc *enc,
                                 const bs_present_hybrid_frame_t *frame) {
    hybrid_ctx_t *c = (hybrid_ctx_t *)vctx;
    if (!c || !enc || !frame || !BS_TEX_ID_IS_VALID(frame->src_tex_id) ||
        frame->width == 0u || frame->height == 0u) {
        return BS_FORGE_ERR_INVALID;
    }

    bs_lock_lock(&c->lock);
    int rc = hybrid_ring_ensure_locked(c, frame->width, frame->height, frame->pixel_format);
    if (rc != BS_FORGE_OK) {
        bs_lock_unlock(&c->lock);
        return rc;
    }
    uint32_t slot_idx = c->ring_cursor;
    c->ring_cursor = (c->ring_cursor + 1u) % HYBRID_RING_SLOTS;
    uint32_t rw = c->ring_w;
    uint32_t rh = c->ring_h;

    bs_core_blit_copy_t bd;
    memset(&bd, 0, sizeof(bd));
    bd.copy_kind = 3u; /* tex -> tex */
    bd.width     = rw;
    bd.height    = rh;
    bs_anvil_blit_ids_t bids;
    memset(&bids, 0, sizeof(bids));
    bids.src_tex = frame->src_tex_id;
    bids.dst_tex = c->ring_tex[slot_idx];
    (void)c->frame->vt->emit_blit_copy(c->frame->anvil, enc, &bids, &bd);

    c->pending_slot  = (int32_t)slot_idx;
    c->pending_frame = frame->frame_n;
    c->frames_encoded++;
    bs_lock_unlock(&c->lock);
    return BS_FORGE_OK;
}

static int hybrid_flush_present(void *vctx, uint64_t completed_frame_n) {
    hybrid_ctx_t *c = (hybrid_ctx_t *)vctx;
    if (!c) return BS_FORGE_ERR_INVALID;

    uint64_t now_ns = bs_forge_now_ns();
    void    *surf_ref = NULL;
    uint32_t rw = 0u, rh = 0u, is_edr = 0u;
    int      should_present = 0;

    bs_lock_lock(&c->lock);
    if (c->pending_slot >= 0 && c->pending_slot < (int32_t)HYBRID_RING_SLOTS &&
        completed_frame_n >= c->pending_frame && c->ring_surf[c->pending_slot]) {
        int32_t idx = c->pending_slot;
        c->pending_slot = -1;
        c->latest_slot  = idx;

        uint32_t cap_hz = c->max_present_hz;
        int paced_skip = 0;
        if (cap_hz > 0u && c->last_present_ns != 0ull) {
            uint64_t min_dt = 1000000000ull / (uint64_t)cap_hz;
            if ((now_ns - c->last_present_ns) < min_dt) {
                paced_skip = 1;
            }
        }
        if (paced_skip) {
            c->frames_paced_skipped++;
        } else {
            c->last_present_ns = now_ns;
            c->frames_presented++;
            surf_ref       = bs_mem_iosurface_ref(c->ring_surf[idx]);
            rw             = c->ring_w;
            rh             = c->ring_h;
            is_edr         = (c->ring_fmt == HYBRID_FMT_RGBA16_FLOAT) ? 1u : 0u;
            should_present = 1;
        }
    }
    bs_lock_unlock(&c->lock);

    if (should_present) {
        if (surf_ref && c->wsvc && c->wsvc->present_game_iosurface &&
            c->wsvc->has_window && c->wsvc->has_window(c->wsvc->ctx)) {
            c->wsvc->present_game_iosurface(c->wsvc->ctx, surf_ref, rw, rh, is_edr);
        }
        if (c->disp && c->disp->display && c->disp->vt && c->disp->vt->present_flip) {
            c->disp->vt->present_flip(c->disp->display, NULL);
        }
    }

    bs_lock_lock(&c->lock);
    hybrid_overlay_step(c, now_ns);
    bs_lock_unlock(&c->lock);
    return BS_FORGE_OK;
}

static void hybrid_set_overlay_active(void *vctx, uint32_t active) {
    hybrid_ctx_t *c = (hybrid_ctx_t *)vctx;
    if (!c) return;
    __atomic_store_n(&c->overlay_forced_active, active ? 1u : 0u, __ATOMIC_RELEASE);
    bs_lock_lock(&c->lock);
    hybrid_overlay_step(c, bs_forge_now_ns());
    bs_lock_unlock(&c->lock);
}

static void hybrid_set_max_present_hz(void *vctx, uint32_t max_hz) {
    hybrid_ctx_t *c = (hybrid_ctx_t *)vctx;
    if (!c) return;
    bs_lock_lock(&c->lock);
    c->max_present_hz = max_hz;
    bs_lock_unlock(&c->lock);
}

static void hybrid_set_overlay_max_hz(void *vctx, uint32_t max_hz) {
    hybrid_ctx_t *c = (hybrid_ctx_t *)vctx;
    if (!c) return;
    bs_lock_lock(&c->lock);
    c->overlay_max_hz = max_hz ? max_hz : HYBRID_DEFAULT_OVL_MAX_HZ;
    bs_lock_unlock(&c->lock);
}

static void hybrid_get_stats(const void *vctx, bs_present_hybrid_stats_t *out_stats) {
    if (!out_stats) return;
    memset(out_stats, 0, sizeof(*out_stats));
    hybrid_ctx_t *c = (hybrid_ctx_t *)vctx;
    if (!c) return;
    bs_lock_lock(&c->lock);
    out_stats->frames_encoded       = c->frames_encoded;
    out_stats->frames_presented     = c->frames_presented;
    out_stats->frames_paced_skipped = c->frames_paced_skipped;
    out_stats->ring_resizes         = c->ring_resizes;
    out_stats->overlay_pumps        = c->overlay_pumps;
    out_stats->ring_w               = c->ring_w;
    out_stats->ring_h               = c->ring_h;
    out_stats->overlay_visible      = c->overlay_visible;
    out_stats->max_present_hz       = c->max_present_hz;
    out_stats->overlay_max_hz       = c->overlay_max_hz;
    bs_lock_unlock(&c->lock);
}

static int hybrid_readback_latest(void *vctx, void *dst_pixels, uint32_t dst_pitch, uint32_t dst_bytes) {
    hybrid_ctx_t *c = (hybrid_ctx_t *)vctx;
    if (!c || !dst_pixels || dst_pitch == 0u || dst_bytes == 0u) return BS_FORGE_ERR_INVALID;

    bs_lock_lock(&c->lock);
    int32_t idx = c->latest_slot;
    if (idx < 0 || idx >= (int32_t)HYBRID_RING_SLOTS || !c->ring_surf[idx]) {
        bs_lock_unlock(&c->lock);
        return BS_FORGE_ERR_NOENT;
    }
    uint32_t rw = 0u, rh = 0u, spitch = 0u;
    bs_mem_iosurface_get_info(c->ring_surf[idx], &rw, &rh, &spitch);
    if (rw == 0u || rh == 0u || (uint64_t)dst_pitch * (uint64_t)rh > (uint64_t)dst_bytes) {
        bs_lock_unlock(&c->lock);
        return BS_FORGE_ERR_INVALID;
    }
    uint32_t lock_pitch = 0u;
    const uint8_t *src = (const uint8_t *)bs_mem_iosurface_lock(c->ring_surf[idx], 1u, &lock_pitch);
    if (!src) {
        bs_lock_unlock(&c->lock);
        return BS_FORGE_ERR_INVALID;
    }
    uint32_t row_bytes = (dst_pitch < lock_pitch) ? dst_pitch : lock_pitch;
    for (uint32_t y = 0u; y < rh; y++) {
        memcpy((uint8_t *)dst_pixels + (size_t)y * (size_t)dst_pitch,
               src + (size_t)y * (size_t)lock_pitch,
               (size_t)row_bytes);
    }
    bs_mem_iosurface_unlock(c->ring_surf[idx], 1u);
    bs_lock_unlock(&c->lock);
    return BS_FORGE_OK;
}

static void hybrid_shutdown(void *vctx) {
    hybrid_ctx_t *c = (hybrid_ctx_t *)vctx;
    if (!c) return;
    bs_lock_lock(&c->lock);
    hybrid_ring_release_locked(c);
    bs_overlay_id_t oid = c->ovl_id;
    c->ovl_id          = 0u;
    c->ovl_metal_layer = NULL;
    c->overlay_visible = 0u;
    bs_lock_unlock(&c->lock);

    if (oid != 0u && c->wsvc && c->wsvc->overlay_destroy) {
        c->wsvc->overlay_destroy(c->wsvc->ctx, oid);
    }
    free(c);
}

static int hybrid_init(const bs_forge_services_v1_t *svc, void **out_ctx) {
    if (!svc || !out_ctx) return BS_FORGE_ERR_INVALID;
    hybrid_ctx_t *c = (hybrid_ctx_t *)calloc(1u, sizeof(*c));
    if (!c) return BS_FORGE_ERR_NOMEM;

    c->wsvc           = bs_host_lookup_window_v1(svc);
    c->res            = bs_forge_lookup_resource_v1(svc);
    c->disp           = bs_forge_lookup_display_v1(svc);
    c->sync           = bs_forge_lookup_sync_v1(svc);
    c->frame          = bs_forge_lookup_frame_v1(svc);
    c->lock           = (bs_lock_t)BS_LOCK_INIT;
    c->pending_slot   = -1;
    c->latest_slot    = -1;
    c->overlay_max_hz = HYBRID_DEFAULT_OVL_MAX_HZ;
    c->steam_needs_present = (int (*)(void))dlsym(RTLD_DEFAULT, "BOverlayNeedsPresent");

    if (!c->res || !c->disp || !c->sync || !c->frame || !c->frame->anvil || !c->frame->vt) {
        hybrid_shutdown(c);
        return BS_FORGE_ERR_NOENT;
    }

    hybrid_overlay_init(c);

    c->pub.size               = (uint32_t)sizeof(c->pub);
    c->pub.abi_version        = BS_PRESENT_HYBRID_ABI_V1;
    c->pub.ctx                = c;
    c->pub.encode_present     = hybrid_encode_present;
    c->pub.flush_present      = hybrid_flush_present;
    c->pub.set_overlay_active = hybrid_set_overlay_active;
    c->pub.set_max_present_hz = hybrid_set_max_present_hz;
    c->pub.set_overlay_max_hz = hybrid_set_overlay_max_hz;
    c->pub.get_stats          = hybrid_get_stats;
    c->pub.readback_latest    = hybrid_readback_latest;

    *out_ctx = c;
    return BS_FORGE_OK;
}

static void *hybrid_query_service(void *vctx, const char *name) {
    hybrid_ctx_t *c = (hybrid_ctx_t *)vctx;
    return (c && name && strcmp(name, BS_PRESENT_HYBRID_SERVICE_NAME) == 0) ? &c->pub : NULL;
}

static const bs_forge_services_contract_v1_t kHybridPresentAbi = {
    .size          = (uint32_t)sizeof(bs_forge_services_contract_v1_t),
    .abi_version   = BS_FORGE_ABI_VERSION,
    .service_id     = BS_PRESENT_HYBRID_SERVICE_ID,
    .name          = BS_PRESENT_HYBRID_SERVICE_NAME,
    .init          = hybrid_init,
    .shutdown      = hybrid_shutdown,
    .on_event      = NULL,
    .on_async_job  = NULL,
    .query_service = hybrid_query_service,
};

__attribute__((visibility("default")))
const bs_forge_services_contract_v1_t *bs_forge_plugin_get_abi_v1(void) {
    return &kHybridPresentAbi;
}
