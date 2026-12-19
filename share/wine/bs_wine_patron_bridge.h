/*
 * Blacksmith SDK — Win32 / ARM64EC / i386 PE Patron Wine Bridge Client Runtime.
 *
 * Self-contained Win32 PE header (zero Blacksmith repo internal includes, zero
 * static inline functions). Compiled alongside bs_wine_patron_bridge.c into any
 * out-of-tree Patron's Windows PE DLL to bridge into macOS Shopkeep Ingress at
 * native ARM64EC / WoW64 speed with an automatic 64 KiB command batch ring.
 */
#ifndef BS_WINE_PATRON_BRIDGE_H
#define BS_WINE_PATRON_BRIDGE_H

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define BS_WPB_INGRESS_ABI_V1     1u
#define BS_WPB_GUEST_RPC_ABI_V1   1u
#define BS_WPB_OP_CORE_GET_UMA    33u
#define BS_WPB_OP_PATRON_BIND     100u
#define BS_WPB_OP_PATRON_CALL     101u
#define BS_WPB_OP_PATRON_BATCH    102u

#define BS_WPB_OK                 0
#define BS_WPB_ERR_INVALID        (-40)
#define BS_WPB_ERR_NOMEM          (-41)
#define BS_WPB_ERR_FULL           (-42)
#define BS_WPB_ERR_FAILED         (-43)
#define BS_WPB_ERR_MISSING_CAP    (-44)

#define BS_WPB_CAP_MAX            48u
#define BS_WPB_BATCH_CAP          65536u
#define BS_WPB_BATCH_ALIGN        8u

/* Matches BS_INGRESS_PTR_MASK_IN / BS_INGRESS_PTR_MASK_OUT in bs_shopkeep_ingress.h. */
#define BS_WPB_PTR_MASK_IN(q)     (1u << (uint32_t)(q))
#define BS_WPB_PTR_MASK_OUT(q)    (1u << (16u + (uint32_t)(q)))

/* Fixed-width wire PODs matching Blacksmith/wine/include/bs_wine_abi.h,
 * shopkeep/ingress/include/bs_shopkeep_ingress.h, and abi/bs_abi_guest_rpc.h. */
typedef struct bs_wpb_start_args {
    uint32_t abi_version;
    uint32_t windowed;
    uint32_t width;
    uint32_t height;
    uint32_t disable_vsync;
    uint32_t async_workers;
    uint32_t enable_profile;
    uint32_t uma_pool_bytes;
    char     window_title[128];
    char     display_state_path[256];
    char     pso_cache_path[512];
    uint64_t external_uma_ptr;
} bs_wpb_start_args_t;

_Static_assert(sizeof(bs_wpb_start_args_t) == 936u, "bs_wpb_start_args_t ABI size");

typedef struct bs_wpb_uma_info {
    uint64_t out_base_ptr;
    uint32_t out_byte_size;
    uint32_t reserved;
} bs_wpb_uma_info_t;

_Static_assert(sizeof(bs_wpb_uma_info_t) == 16u, "bs_wpb_uma_info_t ABI size");

typedef struct bs_wpb_patron_bind {
    char     cap_name[BS_WPB_CAP_MAX];
    uint32_t out_channel_id;
    uint32_t out_abi_version;
    uint32_t out_has_batch;
    uint32_t reserved;
} bs_wpb_patron_bind_t;

_Static_assert(sizeof(bs_wpb_patron_bind_t) == 64u, "bs_wpb_patron_bind_t ABI size");

typedef struct bs_wpb_patron_call {
    uint32_t channel_id;
    uint32_t sub_op;
    uint32_t in_len;
    uint32_t out_cap;
    uint64_t in_ptr;
    uint64_t out_ptr;
    uint32_t out_len;
    uint32_t ptr_mask;
} bs_wpb_patron_call_t;

_Static_assert(sizeof(bs_wpb_patron_call_t) == 40u, "bs_wpb_patron_call_t ABI size");

typedef struct bs_wpb_patron_batch {
    uint32_t channel_id;
    uint32_t stream_bytes;
    uint64_t stream_ptr;
    uint32_t flags;
    uint32_t reserved;
} bs_wpb_patron_batch_t;

_Static_assert(sizeof(bs_wpb_patron_batch_t) == 24u, "bs_wpb_patron_batch_t ABI size");

typedef struct bs_wpb_batch_hdr {
    uint32_t sub_op;
    uint32_t payload_bytes;
} bs_wpb_batch_hdr_t;

_Static_assert(sizeof(bs_wpb_batch_hdr_t) == 8u, "bs_wpb_batch_hdr_t ABI size");

/* Exact __cdecl signatures exported by bs_forge_ingress.dll. */
typedef int (*bs_wpb_c2_start_fn_t)(const bs_wpb_start_args_t *args);
typedef int (*bs_wpb_c2_dispatch_fn_t)(uint32_t op, void *args);

/* Optional Vulkan interop helpers exported by Blacksmith's vulkan-1.dll. */
typedef int (*bs_wpb_vk_resolve_image_fn_t)(uint64_t vk_image_or_view, uint32_t *out_slot,
                                            uint32_t *out_gen);
typedef int (*bs_wpb_vk_record_fx_fn_t)(void *vk_cmdbuf, const void *fx_encode_params);

typedef struct bs_wine_patron_client {
    CRITICAL_SECTION             cs;
    int                          cs_inited;
    HMODULE                      h_ingress;
    bs_wpb_c2_start_fn_t         p_start;
    bs_wpb_c2_dispatch_fn_t      p_dispatch;
    bs_wpb_vk_resolve_image_fn_t p_vk_resolve_image;
    bs_wpb_vk_record_fx_fn_t     p_vk_record_fx;
    volatile LONG                bound;
    uint32_t                     channel_id;
    uint32_t                     abi_version;
    uint32_t                     has_batch;
    uint32_t                     batch_used;
    uint8_t                      batch_buf[BS_WPB_BATCH_CAP];
} bs_wine_patron_client_t;

void bs_wine_patron_init(bs_wine_patron_client_t *c);
void bs_wine_patron_shutdown(bs_wine_patron_client_t *c, int process_terminating);
int  bs_wine_patron_bind(bs_wine_patron_client_t *c, const char *cap_name);
int  bs_wine_patron_batch_push(bs_wine_patron_client_t *c, uint32_t sub_op,
                               const void *payload, uint32_t payload_bytes);
int  bs_wine_patron_batch_flush(bs_wine_patron_client_t *c);
int  bs_wine_patron_call(bs_wine_patron_client_t *c, uint32_t sub_op,
                         const void *in_buf, uint32_t in_len,
                         void *out_buf, uint32_t out_cap,
                         uint32_t *out_len, uint32_t ptr_mask);
int  bs_wine_patron_get_uma(bs_wine_patron_client_t *c, uint64_t *out_base, uint32_t *out_bytes);
int  bs_wine_patron_bind_vk_interop(bs_wine_patron_client_t *c);
void  bs_wine_patron_copy(void *dst, const void *src, size_t n);
void  bs_wine_patron_zero(void *dst, size_t n);
void *bs_wine_patron_calloc(size_t count, size_t elem_size);
void  bs_wine_patron_free(void *ptr);

#ifdef __cplusplus
}
#endif

#endif /* BS_WINE_PATRON_BRIDGE_H */
