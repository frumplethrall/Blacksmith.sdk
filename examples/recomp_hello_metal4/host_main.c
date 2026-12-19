/*
 * Blacksmith SDK Example 1: Native Recomp Host Runner
 * Links solely against blacksmith.bsmith (zero Wine/Vulkan/ObjC).
 */
#include "bs_abi_handles.h"
#include "bs_shopkeep_host.h"
#include "bs_abi_polish_types.h"
#include "bs_forge_frame_contract.h"
#include "bs_forge_polish_contract.h"

#include <stdio.h>
#include <string.h>

typedef struct hello_service_v1 {
    uint32_t size;
    uint32_t abi_version;
    void    *ctx;
    int    (*render_frame)(void *ctx, uint64_t frame_n, bs_tex_id *out_dst_id);
} hello_service_v1_t;

typedef struct app_state {
    const hello_service_v1_t *hello;
    bs_tex_id                 dst_id;
} app_state_t;

static int on_tick(bs_host_t *host, void *user_ctx, uint64_t frame_idx, double dt_sec) {
    (void)host; (void)dt_sec;
    app_state_t *st = (app_state_t *)user_ctx;
    return (st->hello->render_frame(st->hello->ctx, frame_idx + 1ull, &st->dst_id) == BS_FORGE_OK) ? 0 : -1;
}

int main(int argc, char **argv) {
    const char *plugin_path = (argc > 1) ? argv[1] : "./recomp_hello.bsmith";

    bs_host_create_info_t hci;
    memset(&hci, 0, sizeof(hci));
    hci.size         = (uint32_t)sizeof(hci);
    hci.abi_version  = BS_HOST_ABI_VERSION;
    hci.width        = 640u;
    hci.height       = 480u;
    hci.window_mode  = BS_HOST_WINDOW_HEADLESS;
    hci.window_title = "Blacksmith Recomp Example";
    hci.renderer_tag = "RECOMP->MTL4";

    bs_host_t *host = bs_host_create(&hci);
    if (!host) { fprintf(stderr, "bs_host_create failed\n"); return 1; }

    const bs_forge_polish_service_v1_t *pol =
        (const bs_forge_polish_service_v1_t *)bs_host_lookup_service(host, BS_FORGE_SERVICE_POLISH_V1);
    if (pol && pol->vt && pol->vt->pfx_configure_stage) {
        bs_polish_pfx_stage_params_t tm;
        memset(&tm, 0, sizeof(tm));
        tm.tonemap.op = BS_POLISH_PFX_TONEMAP_ACES;
        tm.tonemap.exposure = 1.0f;
        tm.tonemap.white_point = 1.0f;
        (void)pol->vt->pfx_configure_stage(pol->polish, BS_POLISH_PFX_STAGE_TONEMAP, 1u, &tm);
    }

    uint32_t sid = 0u;
    if (bs_host_load_plugin(host, plugin_path, &sid) != BS_FORGE_OK) {
        fprintf(stderr, "bs_host_load_plugin(%s) failed\n", plugin_path);
        bs_host_destroy(host);
        return 1;
    }

    app_state_t st = {
        (const hello_service_v1_t *)bs_host_lookup_service(host, "recomp.hello.v1"),
        { 0ull },
    };
    bs_host_run_desc_t rdesc = { on_tick, &st, 2ull };
    int rc = bs_host_run(host, &rdesc);

    uint8_t px[64u * 64u * 4u];
    memset(px, 0, sizeof(px));
    const bs_forge_frame_service_v1_t *fsvc =
        (const bs_forge_frame_service_v1_t *)bs_host_lookup_service(host, BS_FORGE_SERVICE_FRAME_V1);
    int rb = (fsvc && fsvc->cmd && fsvc->vt && fsvc->vt->readback_texture)
        ? fsvc->vt->readback_texture(fsvc->cmd, st.dst_id, 0u, 0u, 0u, 64u, 64u, 64u * 4u, px, (uint32_t)sizeof(px))
        : BS_CORE_ERR_INVALID;
    bs_host_destroy(host);

    if (rc != BS_FORGE_OK || rb != BS_CORE_OK || px[0] == 0u || px[3] != 255u) {
        fprintf(stderr, "FAIL recomp_hello_metal4: rc=%d rb=%d px=(%u,%u,%u,%u)\n",
                rc, rb, px[0], px[1], px[2], px[3]);
        return 1;
    }
    printf("[PASS] sdk/examples/recomp_hello_metal4: C++20 plugin -> Smelter -> Metal 4 -> ACES RGBA=(%u,%u,%u,%u)\n",
           px[0], px[1], px[2], px[3]);
    return 0;
}
