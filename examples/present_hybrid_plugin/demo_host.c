/*
 * Blacksmith SDK Standalone Test Host for Option 2 Hybrid Presenter ("present.hybrid.v1")
 *
 * Links solely against blacksmith.bsmith (pure C23, zero Metal/ObjC/AppKit/Wine/legacy HAL).
 * Emits neutral shaders via "forge.shader.v1", assembles PSO via "forge.pso.v1", allocates
 * render targets via "forge.resource.v1", renders an animated scene through "forge.frame.v1" +
 * "forge.polish.v1" (ACES Tonemap), and presents every frame through present_hybrid.bsmith.
 *
 * Modes:
 *   --headless                     : Fast 12-frame CI + resize + IOSurface readback check
 *   --display N [--fullscreen]     : Live animated Metal 4 test on Display N (e.g. Display 2)
 *   --phase-test                   : Automated 3-phase verification (Hidden -> Active -> Hidden)
 *   --max-hz N                     : Optional scanout refresh cap (0 = uncapped/coalesced)
 */
#include "bs_present_hybrid.h"

#include "bs_forge.h"
#include "bs_shopkeep_host.h"
#include "bs_abi_polish_types.h"
#include "bs_abi_patron_services.h"
#include "bs_forge_display_contract.h"
#include "bs_forge_frame_contract.h"
#include "bs_forge_polish_contract.h"
#include "bs_forge_pso_contract.h"
#include "bs_forge_resource_contract.h"
#include "bs_forge_shader_contract.h"
#include "bs_forge_sync_contract.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

static const float kDemoOrangeRgba[4] = { 1.0f, 0.5f, 0.25f, 1.0f };

typedef struct demo_ctx {
    const bs_forge_resource_service_v1_t *res;
    const bs_forge_shader_service_v1_t   *shader;
    const bs_forge_pso_service_v1_t      *pso;
    const bs_forge_frame_service_v1_t    *frame;
    const bs_forge_display_service_v1_t  *disp;
    const bs_forge_sync_service_v1_t     *sync;
    const bs_forge_polish_service_v1_t   *polish;
    const bs_present_hybrid_service_v1_t *pres;
    struct bs_core_cmd_enc               *enc;

    bs_lib_id                             vs_lib;
    bs_lib_id                             fs_lib;
    bs_pso_id                             rpso;
    bs_tex_id                             src_tex;
    bs_tex_id                             dst_tex;
    uint32_t                              cur_w;
    uint32_t                              cur_h;

    int                                   headless;
    int                                   phase_test;
    int                                   phase;
    uint64_t                              t_start_ns;
    uint64_t                              phase_t0_ns;
    uint64_t                              phase_f0;
    double                                phase_ws0;
    uint64_t                              phase_ovl_pumps0;
    uint32_t                              headless_checked_64;
} demo_ctx_t;

static void print_wall_ts(const char *tag) {
    struct timespec ts;
    clock_gettime(CLOCK_REALTIME, &ts);
    struct tm lt;
    localtime_r(&ts.tv_sec, &lt);
    char buf[64];
    strftime(buf, sizeof(buf), "%Y-%m-%d %H:%M:%S", &lt);
    printf("%s=%s.%03ld\n", tag, buf, ts.tv_nsec / 1000000L);
    fflush(stdout);
}

static double ws_cpu_sec(void) {
    FILE *fp = popen("ps -A -o cputime=,comm= | awk '$NF ~ /WindowServer$/{print $1; exit}'", "r");
    if (!fp) return -1.0;
    char buf[64] = {0};
    (void)fgets(buf, sizeof(buf), fp);
    pclose(fp);
    int m = 0;
    double s = 0.0;
    return (sscanf(buf, "%d:%lf", &m, &s) == 2) ? (m * 60.0 + s) : -1.0;
}

static int demo_alloc_targets(demo_ctx_t *d, uint32_t w, uint32_t h) {
    if (d->cur_w == w && d->cur_h == h && BS_TEX_ID_IS_VALID(d->src_tex)) return 0;
    if (BS_TEX_ID_IS_VALID(d->src_tex) || BS_TEX_ID_IS_VALID(d->dst_tex)) {
        (void)d->sync->vt->wait_idle(d->sync->sync, 5000u);
        if (BS_TEX_ID_IS_VALID(d->src_tex)) d->res->vt->destroy_tex(d->res->res, d->src_tex, 0ull);
        if (BS_TEX_ID_IS_VALID(d->dst_tex)) d->res->vt->destroy_tex(d->res->res, d->dst_tex, 0ull);
        d->src_tex = (bs_tex_id){ 0ull };
        d->dst_tex = (bs_tex_id){ 0ull };
    }
    bs_core_texture_desc_t td;
    memset(&td, 0, sizeof(td));
    td.width        = w;
    td.height       = h;
    td.pixel_format = BS_CORE_FMT_BGRA8_UNORM;
    td.mip_levels   = 1u;
    td.sample_count = 1u;
    td.usage_flags  = 1u | 2u | 4u; /* ShaderRead | ShaderWrite | RenderTarget */
    d->src_tex = d->res->vt->create_tex(d->res->res, &td);
    d->dst_tex = d->res->vt->create_tex(d->res->res, &td);
    if (!BS_TEX_ID_IS_VALID(d->src_tex) || !BS_TEX_ID_IS_VALID(d->dst_tex)) return -1;
    d->cur_w = w;
    d->cur_h = h;
    return 0;
}

static int demo_init_pipeline(demo_ctx_t *d) {
    if (!d->res || !d->shader || !d->shader->smelter || !d->pso ||
        !d->frame || !d->frame->anvil || !d->frame->cmd || !d->frame->vt ||
        !d->disp || !d->sync) {
        return -1;
    }

    uint8_t *vs_air = (uint8_t *)calloc(1u, 65536u);
    uint8_t *fs_air = (uint8_t *)calloc(1u, 65536u);
    if (!vs_air || !fs_air) { free(vs_air); free(fs_air); return -1; }
    bs_smelter_mod_t *vmod = d->shader->vt->mod_create(d->shader->smelter);
    bs_smelter_mod_t *fmod = d->shader->vt->mod_create(d->shader->smelter);
    bs_smelter_artifact_t vart, fart;
    memset(&vart, 0, sizeof(vart));
    memset(&fart, 0, sizeof(fart));
    int vrc = (vmod && d->shader->vt->mod_add_fullscreen_vs(vmod, "vs_demo", 0.25f) == BS_SMELTER_OK)
        ? d->shader->vt->mod_emit_metallib(d->shader->smelter, vmod, vs_air, 65536u, &vart)
        : BS_SMELTER_ERR_INVALID;
    int frc = (fmod && d->shader->vt->mod_add_const_color_fs(fmod, "fs_demo", kDemoOrangeRgba) == BS_SMELTER_OK)
        ? d->shader->vt->mod_emit_metallib(d->shader->smelter, fmod, fs_air, 65536u, &fart)
        : BS_SMELTER_ERR_INVALID;
    d->shader->vt->mod_destroy(vmod);
    d->shader->vt->mod_destroy(fmod);
    if (vrc != BS_SMELTER_OK || frc != BS_SMELTER_OK) {
        free(vs_air); free(fs_air);
        return -1;
    }

    d->vs_lib = d->shader->vt->submit_lib(d->shader->shader, 1u, 0u, vs_air, vart.byte_len);
    d->fs_lib = d->shader->vt->submit_lib(d->shader->shader, 1u, 0u, fs_air, fart.byte_len);
    free(vs_air);
    free(fs_air);
    if (!BS_LIB_ID_IS_VALID(d->vs_lib) || !BS_LIB_ID_IS_VALID(d->fs_lib)) return -1;

    bs_core_pso_desc_t pso;
    memset(&pso, 0, sizeof(pso));
    pso.color_format     = BS_CORE_FMT_BGRA8_UNORM;
    pso.sample_count     = 1u;
    pso.color_write_mask = 0xFu;
    snprintf(pso.vs_entry, sizeof(pso.vs_entry), "vs_demo");
    snprintf(pso.fs_entry, sizeof(pso.fs_entry), "fs_demo");
    d->rpso = d->pso->vt->submit_pso(d->pso->shader, &pso, d->vs_lib, d->fs_lib, NULL, 0u, NULL, 0u);
    if (!BS_PSO_ID_IS_VALID(d->rpso)) return -1;
    d->pso->vt->flush_compiles(d->pso->shader);

    d->enc = d->frame->vt->enc_create(d->frame->cmd, 0u);
    if (!d->enc) return -1;
    return demo_alloc_targets(d, d->cur_w, d->cur_h);
}

static void demo_step_phases(demo_ctx_t *d, uint64_t frame_idx, int *out_stop) {
    if (!d->phase_test) return;
    uint64_t now = bs_forge_now_ns();
    if (d->t_start_ns == 0ull) d->t_start_ns = now;
    double total_s = (double)(now - d->t_start_ns) * 1e-9;

    /* 0.8s warm-up before Phase A so window/fullscreen transition settles */
    if (d->phase == 0 && total_s >= 0.8) {
        bs_present_hybrid_stats_t st;
        d->pres->get_stats(d->pres->ctx, &st);
        d->phase            = 1;
        d->phase_t0_ns      = now;
        d->phase_f0         = frame_idx;
        d->phase_ws0        = ws_cpu_sec();
        d->phase_ovl_pumps0 = st.overlay_pumps;
        print_wall_ts("PHASE_A_START");
    } else if (d->phase == 1 && (double)(now - d->phase_t0_ns) * 1e-9 >= 3.0) {
        double sec = (double)(now - d->phase_t0_ns) * 1e-9;
        double dws = ws_cpu_sec() - d->phase_ws0;
        bs_present_hybrid_stats_t st;
        d->pres->get_stats(d->pres->ctx, &st);
        print_wall_ts("PHASE_A_END");
        printf("PHASE_A_STATS frames=%llu fps=%.1f ws_cpu_s=%.3f ws_cpu_pct=%.1f%% ovl_vis=%u ovl_pumps=%llu\n",
               (unsigned long long)(frame_idx - d->phase_f0), (double)(frame_idx - d->phase_f0) / sec,
               dws, (dws / sec) * 100.0, st.overlay_visible,
               (unsigned long long)(st.overlay_pumps - d->phase_ovl_pumps0));
        fflush(stdout);

        /* Phase B: Activate transparent CAMetalLayer hook channel (Steam Shift+Tab simulation) */
        d->pres->set_overlay_active(d->pres->ctx, 1u);
        d->phase            = 2;
        d->phase_t0_ns      = now;
        d->phase_f0         = frame_idx;
        d->phase_ws0        = ws_cpu_sec();
        d->phase_ovl_pumps0 = st.overlay_pumps;
        print_wall_ts("PHASE_B_START");
    } else if (d->phase == 2 && (double)(now - d->phase_t0_ns) * 1e-9 >= 1.5) {
        double sec = (double)(now - d->phase_t0_ns) * 1e-9;
        double dws = ws_cpu_sec() - d->phase_ws0;
        bs_present_hybrid_stats_t st;
        d->pres->get_stats(d->pres->ctx, &st);
        print_wall_ts("PHASE_B_END");
        printf("PHASE_B_STATS frames=%llu fps=%.1f ws_cpu_s=%.3f ws_cpu_pct=%.1f%% ovl_vis=%u ovl_pumps=%llu\n",
               (unsigned long long)(frame_idx - d->phase_f0), (double)(frame_idx - d->phase_f0) / sec,
               dws, (dws / sec) * 100.0, st.overlay_visible,
               (unsigned long long)(st.overlay_pumps - d->phase_ovl_pumps0));
        fflush(stdout);

        /* Phase C: Deactivate & re-hide CAMetalLayer -> verify SID:0x0 drops straight back to 0 */
        d->pres->set_overlay_active(d->pres->ctx, 0u);
        d->phase            = 3;
        d->phase_t0_ns      = now;
        d->phase_f0         = frame_idx;
        d->phase_ws0        = ws_cpu_sec();
        d->phase_ovl_pumps0 = st.overlay_pumps;
        print_wall_ts("PHASE_C_START");
    } else if (d->phase == 3 && (double)(now - d->phase_t0_ns) * 1e-9 >= 2.0) {
        double sec = (double)(now - d->phase_t0_ns) * 1e-9;
        double dws = ws_cpu_sec() - d->phase_ws0;
        bs_present_hybrid_stats_t st;
        d->pres->get_stats(d->pres->ctx, &st);
        print_wall_ts("PHASE_C_END");
        printf("PHASE_C_STATS frames=%llu fps=%.1f ws_cpu_s=%.3f ws_cpu_pct=%.1f%% ovl_vis=%u ovl_pumps=%llu\n",
               (unsigned long long)(frame_idx - d->phase_f0), (double)(frame_idx - d->phase_f0) / sec,
               dws, (dws / sec) * 100.0, st.overlay_visible,
               (unsigned long long)(st.overlay_pumps - d->phase_ovl_pumps0));
        fflush(stdout);
        *out_stop = 1;
    }
}

static int demo_tick(bs_host_t *host, void *user_ctx, uint64_t frame_idx, double dt_sec) {
    (void)host; (void)dt_sec;
    demo_ctx_t *d = (demo_ctx_t *)user_ctx;
    uint64_t frame_n = frame_idx + 1ull;

    /* In headless CI mode, exercise dynamic ring resize halfway through (64x64 -> 128x96). */
    if (d->headless && frame_idx == 6ull) {
        if (demo_alloc_targets(d, 128u, 96u) != 0) return -1;
    }

    float t = (float)frame_idx * 0.045f;
    d->frame->vt->enc_begin(d->enc);

    /* Pass 1: Smooth animated background clear + sweeping Smelter amber-orange bar */
    bs_core_pass_desc_t pd;
    memset(&pd, 0, sizeof(pd));
    pd.load_action   = BS_CORE_LOAD_CLEAR;
    pd.store_action  = BS_CORE_STORE_STORE;
    pd.clear_rgba[0] = 0.06f + 0.05f * sinf(t);
    pd.clear_rgba[1] = 0.10f + 0.06f * sinf(t + 2.0f);
    pd.clear_rgba[2] = 0.18f + 0.10f * sinf(t + 4.0f);
    pd.clear_rgba[3] = 1.0f;
    bs_anvil_pass_ids_t pids;
    memset(&pids, 0, sizeof(pids));
    pids.color_requested = 1u;
    pids.color_id        = d->src_tex;
    (void)d->frame->vt->emit_begin_pass(d->frame->anvil, d->enc, &pd, NULL, &pids);

    uint32_t bar_w = (d->cur_w >= 8u) ? (d->cur_w / 6u) : d->cur_w;
    uint32_t max_x = (d->cur_w > bar_w) ? (d->cur_w - bar_w) : 0u;
    uint32_t bar_x = d->headless ? 0u : (uint32_t)((0.5f + 0.5f * sinf(t * 1.3f)) * (float)max_x);
    uint32_t sc_w  = d->headless ? d->cur_w : bar_w;

    bs_core_viewport_scissor_t vs;
    memset(&vs, 0, sizeof(vs));
    vs.vp_w    = (float)d->cur_w;
    vs.vp_h    = (float)d->cur_h;
    vs.vp_zfar = 1.0f;
    vs.sc_x    = bar_x;
    vs.sc_y    = 0u;
    vs.sc_w    = sc_w;
    vs.sc_h    = d->cur_h;
    d->frame->vt->enc_set_viewport_scissor(d->enc, &vs);

    bs_core_cmd_set_pso_ids_t sp;
    memset(&sp, 0, sizeof(sp));
    sp.pso_id = d->rpso;
    d->frame->vt->enc_set_pso(d->enc, &sp);

    bs_core_draw_t dr;
    memset(&dr, 0, sizeof(dr));
    dr.prim_type      = 3u;
    dr.vertex_count   = 3u;
    dr.instance_count = 1u;
    d->frame->vt->enc_draw(d->enc, &dr);
    (void)d->frame->vt->emit_end_pass(d->frame->anvil, d->enc);

    /* Pass 2: ACES Tonemap Post-FX via Anvil ("forge.frame.v1") */
    bs_tex_id present_tex = d->src_tex;
    if (d->polish && d->frame->vt->emit_polish_postfx) {
        bs_anvil_polish_pfx_ids_t pfx_ids;
        memset(&pfx_ids, 0, sizeof(pfx_ids));
        pfx_ids.src_color_id = d->src_tex;
        pfx_ids.dst_color_id = d->dst_tex;
        bs_polish_pfx_frame_desc_t fd;
        memset(&fd, 0, sizeof(fd));
        fd.width              = d->cur_w;
        fd.height             = d->cur_h;
        fd.src_mtl_fmt        = BS_CORE_FMT_BGRA8_UNORM;
        fd.dst_mtl_fmt        = BS_CORE_FMT_BGRA8_UNORM;
        fd.input_color_space  = BS_POLISH_PFX_SPACE_LINEAR_HDR;
        fd.output_color_space = BS_POLISH_PFX_SPACE_SRGB_PERCEPTUAL;
        fd.frame_index        = (uint32_t)frame_n;
        if (d->frame->vt->emit_polish_postfx(d->frame->anvil, d->enc, BS_POLISH_PFX_PHASE_COMBINED,
                                             &pfx_ids, &fd) == BS_ANVIL_OK) {
            present_tex = d->dst_tex;
        }
    }

    /* Pass 3: Option 2 Hybrid Presenter Plugin encodes Metal 4 -> bs_mem_iosurface_t blit */
    bs_present_hybrid_frame_t pf;
    memset(&pf, 0, sizeof(pf));
    pf.src_tex_id   = present_tex;
    pf.width        = d->cur_w;
    pf.height       = d->cur_h;
    pf.pixel_format = BS_CORE_FMT_BGRA8_UNORM;
    pf.frame_n      = frame_n;
    if (d->pres->encode_present(d->pres->ctx, d->enc, &pf) != BS_FORGE_OK) return -1;

    d->frame->vt->enc_end(d->enc);
    struct bs_core_cmd_enc *encs[1] = { d->enc };
    d->disp->vt->commit_encoders(d->disp->display, encs, 1u, frame_n);
    (void)bs_forge_sync_wait_frame_done(d->sync->sync, d->sync->vt, frame_n, 5000u);

    if (d->pres->flush_present(d->pres->ctx, frame_n) != BS_FORGE_OK) return -1;

    if (d->headless && frame_idx == 5ull) {
        uint8_t px[64u * 64u * 4u];
        memset(px, 0, sizeof(px));
        if (d->pres->readback_latest(d->pres->ctx, px, 64u * 4u, sizeof(px)) != BS_FORGE_OK ||
            px[2] == 0u || px[3] != 255u) { /* BGRA: R is px[2], A is px[3] */
            fprintf(stderr, "FAIL headless 64x64 readback BGRA=(%u,%u,%u,%u)\n", px[0], px[1], px[2], px[3]);
            return -1;
        }
        d->headless_checked_64 = 1u;
    }

    int stop = 0;
    demo_step_phases(d, frame_idx, &stop);
    return stop ? 1 : 0;
}

int main(int argc, char **argv) {
    const char *plugin_path = "./present_hybrid.bsmith";
    int headless     = 0;
    int phase_test   = 0;
    int fullscreen   = 0;
    uint32_t display = 2u;
    uint32_t max_hz  = 0u;
    uint32_t width   = 1280u;
    uint32_t height  = 720u;

    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "--headless") == 0)         { headless = 1; width = 64u; height = 64u; }
        else if (strcmp(argv[i], "--phase-test") == 0)  { phase_test = 1; }
        else if (strcmp(argv[i], "--fullscreen") == 0)  { fullscreen = 1; width = 2560u; height = 1440u; }
        else if (strcmp(argv[i], "--display") == 0 && i + 1 < argc) { display = (uint32_t)atoi(argv[++i]); }
        else if (strcmp(argv[i], "--max-hz") == 0 && i + 1 < argc)  { max_hz  = (uint32_t)atoi(argv[++i]); }
        else if (argv[i][0] != '-') { plugin_path = argv[i]; }
    }
    setenv("BS_OVERLAY_DISABLE_IPC", "1", 1);

    bs_host_create_info_t hci;
    memset(&hci, 0, sizeof(hci));
    hci.size             = (uint32_t)sizeof(hci);
    hci.abi_version      = BS_HOST_ABI_VERSION;
    hci.width            = width;
    hci.height           = height;
    hci.window_mode      = headless ? BS_HOST_WINDOW_HEADLESS : BS_HOST_WINDOW_EXTERNAL_PRESENT;
    hci.start_fullscreen = fullscreen ? 1u : 0u;
    hci.disable_vsync    = 1u;
    hci.target_display   = display;
    hci.window_title     = "Blacksmith Option 2 Hybrid Plugin Demo";
    hci.renderer_tag     = "HYBRID-IOSURF->MTL4";

    bs_host_t *host = bs_host_create(&hci);
    if (!host) { fprintf(stderr, "FAIL: bs_host_create\n"); return 1; }

    const char *ovl_patron = getenv("BLACKSMITH_OVERLAY_PATRON");
    if (ovl_patron && ovl_patron[0]) {
        (void)bs_host_load_plugin(host, ovl_patron, NULL);
    }
    const bs_forge_polish_service_v1_t *polish =
        (const bs_forge_polish_service_v1_t *)bs_host_lookup_service(host, BS_FORGE_SERVICE_POLISH_V1);
    if (polish && polish->vt && polish->vt->pfx_configure_stage) {
        bs_polish_pfx_stage_params_t tm;
        memset(&tm, 0, sizeof(tm));
        tm.tonemap.op          = BS_POLISH_PFX_TONEMAP_ACES;
        tm.tonemap.exposure    = 1.0f;
        tm.tonemap.white_point = 1.0f;
        (void)polish->vt->pfx_configure_stage(polish->polish, BS_POLISH_PFX_STAGE_TONEMAP, 1u, &tm);
    }

    uint32_t sid = 0u;
    if (bs_host_load_plugin(host, plugin_path, &sid) != BS_FORGE_OK) {
        fprintf(stderr, "FAIL: bs_host_load_plugin(%s)\n", plugin_path);
        bs_host_destroy(host);
        return 1;
    }

    const bs_present_hybrid_service_v1_t *pres =
        (const bs_present_hybrid_service_v1_t *)bs_host_lookup_service(host, BS_PRESENT_HYBRID_SERVICE_NAME);
    if (!pres || pres->abi_version != BS_PRESENT_HYBRID_ABI_V1) {
        fprintf(stderr, "FAIL: missing service %s\n", BS_PRESENT_HYBRID_SERVICE_NAME);
        bs_host_destroy(host);
        return 1;
    }
    pres->set_max_present_hz(pres->ctx, max_hz);

    demo_ctx_t d;
    memset(&d, 0, sizeof(d));
    d.res        = (const bs_forge_resource_service_v1_t *)bs_host_lookup_service(host, BS_FORGE_SERVICE_RESOURCE_V1);
    d.shader     = (const bs_forge_shader_service_v1_t *)bs_host_lookup_service(host, BS_FORGE_SERVICE_SHADER_V1);
    d.pso        = (const bs_forge_pso_service_v1_t *)bs_host_lookup_service(host, BS_FORGE_SERVICE_PSO_V1);
    d.frame      = (const bs_forge_frame_service_v1_t *)bs_host_lookup_service(host, BS_FORGE_SERVICE_FRAME_V1);
    d.disp       = (const bs_forge_display_service_v1_t *)bs_host_lookup_service(host, BS_FORGE_SERVICE_DISPLAY_V1);
    d.sync       = (const bs_forge_sync_service_v1_t *)bs_host_lookup_service(host, BS_FORGE_SERVICE_SYNC_V1);
    d.polish     = polish;
    d.pres       = pres;
    d.cur_w      = width;
    d.cur_h      = height;
    d.headless   = headless;
    d.phase_test = phase_test;

    if (demo_init_pipeline(&d) != 0) {
        fprintf(stderr, "FAIL: demo_init_pipeline\n");
        bs_host_destroy(host);
        return 1;
    }

    bs_host_run_desc_t rdesc = { demo_tick, &d, headless ? 12ull : (phase_test ? 0ull : 240ull) };
    int rc = bs_host_run(host, &rdesc);

    bs_present_hybrid_stats_t st;
    pres->get_stats(pres->ctx, &st);

    uint8_t px128[128u * 96u * 4u];
    int rb_ok = 1;
    if (headless) {
        memset(px128, 0, sizeof(px128));
        rb_ok = (pres->readback_latest(pres->ctx, px128, 128u * 4u, sizeof(px128)) == BS_FORGE_OK &&
                 px128[2] > 0u && px128[3] == 255u) ? 1 : 0;
    }

    (void)d.sync->vt->wait_idle(d.sync->sync, 5000u);
    if (BS_TEX_ID_IS_VALID(d.src_tex)) d.res->vt->destroy_tex(d.res->res, d.src_tex, 0ull);
    if (BS_TEX_ID_IS_VALID(d.dst_tex)) d.res->vt->destroy_tex(d.res->res, d.dst_tex, 0ull);
    if (BS_PSO_ID_IS_VALID(d.rpso))    d.pso->vt->destroy_pso(d.pso->shader, d.rpso, 0ull);
    if (BS_LIB_ID_IS_VALID(d.vs_lib))  d.shader->vt->destroy_lib(d.shader->shader, d.vs_lib, 0ull);
    if (BS_LIB_ID_IS_VALID(d.fs_lib))  d.shader->vt->destroy_lib(d.shader->shader, d.fs_lib, 0ull);
    if (d.enc)                         d.frame->vt->enc_destroy(d.enc);
    bs_host_destroy(host);

    if (rc != BS_FORGE_OK || !rb_ok || (headless && (!d.headless_checked_64 || st.ring_resizes != 2ull))) {
        fprintf(stderr, "FAIL present_hybrid_demo: rc=%d rb=%d chk64=%u resizes=%llu presented=%llu\n",
                rc, rb_ok, d.headless_checked_64, (unsigned long long)st.ring_resizes,
                (unsigned long long)st.frames_presented);
        return 1;
    }
    printf("[PASS] present_hybrid_demo: sid=0x%x encoded=%llu presented=%llu skipped=%llu resizes=%llu ring=%ux%u ovl_pumps=%llu ovl_vis=%u\n",
           sid, (unsigned long long)st.frames_encoded, (unsigned long long)st.frames_presented,
           (unsigned long long)st.frames_paced_skipped, (unsigned long long)st.ring_resizes,
           st.ring_w, st.ring_h, (unsigned long long)st.overlay_pumps, st.overlay_visible);
    return 0;
}
