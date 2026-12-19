/*
 * Blacksmith SDK Example 1: External C++20 Native Recomp Plugin
 *
 * Demonstrates how an existing C++20 static recompilation (using std::vector
 * and standard C++ freely inside its own TU) plugs into Blacksmith's Metal 4
 * runtime via blacksmith.bsmith with ZERO Wine, FEX, Vulkan, ObjC,
 * or legacy slot-broker / HAL plumbing:
 *   - Exports strictly one pure-C23 symbol: bs_forge_plugin_get_abi_v1()
 *   - Lowers neutral shaders via "forge.shader.v1" -> Metal 4.0 AIR
 *   - Assembles render PSOs via "forge.pso.v1" and allocates textures via "forge.resource.v1"
 *   - Encodes draws & ACES Tonemap via "forge.frame.v1", commits via "forge.display.v1",
 *     and synchronizes via "forge.sync.v1"
 */
#include "bs_forge.h"
#include "bs_shopkeep_host.h"
#include "bs_abi_polish_types.h"
#include "bs_forge_display_contract.h"
#include "bs_forge_frame_contract.h"
#include "bs_forge_pso_contract.h"
#include "bs_forge_resource_contract.h"
#include "bs_forge_shader_contract.h"
#include "bs_forge_sync_contract.h"

#include <cstdio>
#include <cstring>
#include <vector>

namespace {

constexpr uint32_t kSubsysId  = 0x6201u;
constexpr uint32_t kTexWidth  = 64u;
constexpr uint32_t kTexHeight = 64u;
constexpr float    kOrangeRgba[4] = { 1.0f, 0.5f, 0.25f, 1.0f };

struct HelloServiceV1 {
    uint32_t size;
    uint32_t abi_version;
    void    *ctx;
    int    (*render_frame)(void *ctx, uint64_t frame_n, bs_tex_id *out_dst_id);
};

struct HelloCtx {
    const bs_forge_resource_service_v1_t *res    = nullptr;
    const bs_forge_shader_service_v1_t   *shader = nullptr;
    const bs_forge_pso_service_v1_t      *pso    = nullptr;
    const bs_forge_frame_service_v1_t    *frame  = nullptr;
    const bs_forge_display_service_v1_t  *disp   = nullptr;
    const bs_forge_sync_service_v1_t     *sync   = nullptr;
    struct bs_core_cmd_enc               *enc    = nullptr;
    bs_tex_id                             src_tex{ 0ull };
    bs_tex_id                             dst_tex{ 0ull };
    bs_lib_id                             vs_lib{ 0ull };
    bs_lib_id                             fs_lib{ 0ull };
    bs_pso_id                             rpso{ 0ull };
    HelloServiceV1                        pub{};
};

int render_frame(void *vctx, uint64_t frame_n, bs_tex_id *out_dst_id) {
    auto *c = static_cast<HelloCtx *>(vctx);

    c->frame->vt->enc_begin(c->enc);
    bs_core_pass_desc_t pd{};
    pd.load_action   = BS_CORE_LOAD_CLEAR;
    pd.store_action  = BS_CORE_STORE_STORE;
    pd.clear_rgba[3] = 1.0f;
    bs_anvil_pass_ids_t pids{};
    pids.color_requested = 1u;
    pids.color_id        = c->src_tex;
    (void)c->frame->vt->emit_begin_pass(c->frame->anvil, c->enc, &pd, nullptr, &pids);

    bs_core_viewport_scissor_t vs{};
    vs.vp_w = static_cast<float>(kTexWidth);
    vs.vp_h = static_cast<float>(kTexHeight);
    vs.vp_zfar = 1.0f;
    vs.sc_w = kTexWidth;
    vs.sc_h = kTexHeight;
    c->frame->vt->enc_set_viewport_scissor(c->enc, &vs);

    bs_core_cmd_set_pso_ids_t sp{};
    sp.pso_id = c->rpso;
    c->frame->vt->enc_set_pso(c->enc, &sp);

    bs_core_draw_t dr{};
    dr.prim_type = 3u;
    dr.vertex_count = 3u;
    dr.instance_count = 1u;
    c->frame->vt->enc_draw(c->enc, &dr);
    (void)c->frame->vt->emit_end_pass(c->frame->anvil, c->enc);

    if (c->frame->vt->emit_polish_postfx) {
        bs_anvil_polish_pfx_ids_t pfx_ids{};
        pfx_ids.src_color_id = c->src_tex;
        pfx_ids.dst_color_id = c->dst_tex;
        bs_polish_pfx_frame_desc_t fd{};
        fd.width              = kTexWidth;
        fd.height             = kTexHeight;
        fd.src_mtl_fmt        = BS_CORE_FMT_RGBA8_UNORM;
        fd.dst_mtl_fmt        = BS_CORE_FMT_RGBA8_UNORM;
        fd.input_color_space  = BS_POLISH_PFX_SPACE_LINEAR_HDR;
        fd.output_color_space = BS_POLISH_PFX_SPACE_SRGB_PERCEPTUAL;
        fd.frame_index        = static_cast<uint32_t>(frame_n);
        (void)c->frame->vt->emit_polish_postfx(
            c->frame->anvil, c->enc, BS_POLISH_PFX_PHASE_COMBINED, &pfx_ids, &fd);
    }

    c->frame->vt->enc_end(c->enc);
    struct bs_core_cmd_enc *encs[1] = { c->enc };
    c->disp->vt->commit_encoders(c->disp->display, encs, 1u, frame_n);
    (void)bs_forge_sync_wait_frame_done(c->sync->sync, c->sync->vt, frame_n, 5000u);
    if (out_dst_id) *out_dst_id = c->dst_tex;
    return BS_FORGE_OK;
}

void shutdown_plugin(void *vctx) {
    auto *c = static_cast<HelloCtx *>(vctx);
    if (!c) return;
    if (c->sync && c->sync->sync && c->sync->vt && c->sync->vt->wait_idle) {
        (void)c->sync->vt->wait_idle(c->sync->sync, 5000u);
    }
    if (c->enc && c->frame && c->frame->vt && c->frame->vt->enc_destroy) {
        c->frame->vt->enc_destroy(c->enc);
    }
    if (c->res && c->res->res && c->res->vt && c->res->vt->destroy_tex) {
        if (BS_TEX_ID_IS_VALID(c->src_tex)) c->res->vt->destroy_tex(c->res->res, c->src_tex, 0ull);
        if (BS_TEX_ID_IS_VALID(c->dst_tex)) c->res->vt->destroy_tex(c->res->res, c->dst_tex, 0ull);
    }
    if (c->pso && c->pso->shader && c->pso->vt && c->pso->vt->destroy_pso &&
        BS_PSO_ID_IS_VALID(c->rpso)) {
        c->pso->vt->destroy_pso(c->pso->shader, c->rpso, 0ull);
    }
    if (c->shader && c->shader->shader && c->shader->vt && c->shader->vt->destroy_lib) {
        if (BS_LIB_ID_IS_VALID(c->vs_lib)) c->shader->vt->destroy_lib(c->shader->shader, c->vs_lib, 0ull);
        if (BS_LIB_ID_IS_VALID(c->fs_lib)) c->shader->vt->destroy_lib(c->shader->shader, c->fs_lib, 0ull);
    }
    delete c;
}

int init_plugin(const bs_forge_services_v1_t *svc, void **out_ctx) {
    auto *c = new HelloCtx();
    c->res    = bs_forge_lookup_resource_v1(svc);
    c->shader = bs_forge_lookup_shader_v1(svc);
    c->pso    = bs_forge_lookup_pso_v1(svc);
    c->frame  = bs_forge_lookup_frame_v1(svc);
    c->disp   = bs_forge_lookup_display_v1(svc);
    c->sync   = bs_forge_lookup_sync_v1(svc);
    if (!c->res || !c->shader || !c->shader->smelter || !c->pso ||
        !c->frame || !c->frame->anvil || !c->frame->cmd || !c->frame->vt ||
        !c->disp || !c->sync) {
        shutdown_plugin(c);
        return BS_FORGE_ERR_NOENT;
    }

    if (const auto *wsvc = bs_host_lookup_window_v1(svc); wsvc && wsvc->set_hud_tags) {
        wsvc->set_hud_tags(wsvc->ctx, "RECOMP->MTL4", "Native");
    }

    /* Emit neutral VS+FS shaders directly to Metal 4.0 AIR binary using std::vector scratch buffers! */
    std::vector<uint8_t> vs_air(65536u), fs_air(65536u);
    bs_smelter_mod_t *vmod = c->shader->vt->mod_create(c->shader->smelter);
    bs_smelter_mod_t *fmod = c->shader->vt->mod_create(c->shader->smelter);
    bs_smelter_artifact_t vart{}, fart{};
    int vrc = (vmod && c->shader->vt->mod_add_fullscreen_vs(vmod, "vs_recomp", 0.25f) == BS_SMELTER_OK)
        ? c->shader->vt->mod_emit_metallib(c->shader->smelter, vmod, vs_air.data(), static_cast<uint32_t>(vs_air.size()), &vart)
        : BS_SMELTER_ERR_INVALID;
    int frc = (fmod && c->shader->vt->mod_add_const_color_fs(fmod, "fs_recomp", kOrangeRgba) == BS_SMELTER_OK)
        ? c->shader->vt->mod_emit_metallib(c->shader->smelter, fmod, fs_air.data(), static_cast<uint32_t>(fs_air.size()), &fart)
        : BS_SMELTER_ERR_INVALID;
    c->shader->vt->mod_destroy(vmod);
    c->shader->vt->mod_destroy(fmod);
    if (vrc != BS_SMELTER_OK || frc != BS_SMELTER_OK) {
        shutdown_plugin(c);
        return BS_FORGE_ERR_INVALID;
    }

    c->vs_lib = c->shader->vt->submit_lib(c->shader->shader, 1u, 0u, vs_air.data(), vart.byte_len);
    c->fs_lib = c->shader->vt->submit_lib(c->shader->shader, 1u, 0u, fs_air.data(), fart.byte_len);
    if (!BS_LIB_ID_IS_VALID(c->vs_lib) || !BS_LIB_ID_IS_VALID(c->fs_lib)) {
        shutdown_plugin(c);
        return BS_FORGE_ERR_INVALID;
    }

    bs_core_pso_desc_t pso{};
    pso.color_format = BS_CORE_FMT_RGBA8_UNORM;
    pso.sample_count = 1u;
    pso.color_write_mask = 0xFu;
    std::snprintf(pso.vs_entry, sizeof(pso.vs_entry), "vs_recomp");
    std::snprintf(pso.fs_entry, sizeof(pso.fs_entry), "fs_recomp");
    c->rpso = c->pso->vt->submit_pso(c->pso->shader, &pso, c->vs_lib, c->fs_lib, nullptr, 0u, nullptr, 0u);
    if (!BS_PSO_ID_IS_VALID(c->rpso)) { shutdown_plugin(c); return BS_FORGE_ERR_INVALID; }
    c->pso->vt->flush_compiles(c->pso->shader);

    bs_core_texture_desc_t td{};
    td.width = kTexWidth;
    td.height = kTexHeight;
    td.pixel_format = BS_CORE_FMT_RGBA8_UNORM;
    td.mip_levels = 1u;
    td.sample_count = 1u;
    td.usage_flags = 1u | 2u | 4u;
    c->src_tex = c->res->vt->create_tex(c->res->res, &td);
    c->dst_tex = c->res->vt->create_tex(c->res->res, &td);
    if (!BS_TEX_ID_IS_VALID(c->src_tex) || !BS_TEX_ID_IS_VALID(c->dst_tex)) {
        shutdown_plugin(c);
        return BS_FORGE_ERR_NOMEM;
    }

    c->enc = c->frame->vt->enc_create(c->frame->cmd, 0u);
    if (!c->enc) { shutdown_plugin(c); return BS_FORGE_ERR_NOMEM; }

    c->pub = { static_cast<uint32_t>(sizeof(HelloServiceV1)), 1u, c, render_frame };
    *out_ctx = c;
    return BS_FORGE_OK;
}

void *query_service(void *vctx, const char *name) {
    auto *c = static_cast<HelloCtx *>(vctx);
    return (c && name && std::strcmp(name, "recomp.hello.v1") == 0) ? &c->pub : nullptr;
}

const bs_forge_services_contract_v1_t kAbi = {
    static_cast<uint32_t>(sizeof(bs_forge_services_contract_v1_t)),
    BS_FORGE_ABI_VERSION,
    kSubsysId,
    "recomp.hello.v1",
    init_plugin,
    shutdown_plugin,
    nullptr,
    nullptr,
    query_service,
    BS_FORGE_PRIO_NORMAL,
    0u,
    "Recomp Hello Metal 4 Plugin",
};

} // namespace

extern "C" __attribute__((visibility("default")))
const bs_forge_services_contract_v1_t *bs_forge_plugin_get_abi_v1(void) {
    return &kAbi;
}
