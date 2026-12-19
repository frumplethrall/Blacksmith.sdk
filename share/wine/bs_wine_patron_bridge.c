/*
 * Blacksmith SDK — Win32 / ARM64EC / i386 PE Patron Wine Bridge Client Runtime.
 *
 * Compiled with -std=c23 -fno-builtin -Wall -Wextra -Werror alongside generated
 * Patron PE DLL sources. Uses explicit byte helpers (zero CRT memcpy/memset
 * relocations on ARM64EC), binds once to bs_forge_ingress.dll, idempotently
 * ensures the macOS ingress runtime is running, and batches fire-and-forget
 * packets into a 64 KiB ring automatically flushed before any synchronous call.
 */
#include "bs_wine_patron_bridge.h"

void bs_wine_patron_copy(void *dst, const void *src, size_t n) {
    if (!dst || !src || n == 0u) return;
    volatile uint8_t       *d = (volatile uint8_t *)dst;
    const volatile uint8_t *s = (const volatile uint8_t *)src;
    for (size_t i = 0u; i < n; i++) d[i] = s[i];
}

void bs_wine_patron_zero(void *dst, size_t n) {
    if (!dst || n == 0u) return;
    volatile uint8_t *d = (volatile uint8_t *)dst;
    for (size_t i = 0u; i < n; i++) d[i] = 0u;
}

void *bs_wine_patron_calloc(size_t count, size_t elem_size) {
    if (count == 0u || elem_size == 0u) return NULL;
    if (count > ((size_t)-1) / elem_size) return NULL;
    HANDLE heap = GetProcessHeap();
    if (!heap) return NULL;
    return HeapAlloc(heap, HEAP_ZERO_MEMORY, count * elem_size);
}

void bs_wine_patron_free(void *ptr) {
    if (!ptr) return;
    HANDLE heap = GetProcessHeap();
    if (heap) (void)HeapFree(heap, 0u, ptr);
}

static size_t wpb_strnlen(const char *s, size_t max_len) {
    size_t n = 0u;
    while (s && n < max_len && s[n] != '\0') n++;
    return n;
}

void bs_wine_patron_init(bs_wine_patron_client_t *c) {
    if (!c) return;
    bs_wine_patron_zero(c, sizeof(*c));
    InitializeCriticalSection(&c->cs);
    c->cs_inited = 1;
}

static int wpb_flush_locked(bs_wine_patron_client_t *c) {
    if (!c || c->batch_used == 0u) return BS_WPB_OK;
    if (!c->p_dispatch || c->channel_id == 0u) {
        c->batch_used = 0u;
        return BS_WPB_ERR_INVALID;
    }
    bs_wpb_patron_batch_t bt;
    bs_wine_patron_zero(&bt, sizeof(bt));
    bt.channel_id   = c->channel_id;
    bt.stream_bytes = c->batch_used;
    bt.stream_ptr   = (uint64_t)(uintptr_t)c->batch_buf;
    c->batch_used   = 0u;
    return c->p_dispatch(BS_WPB_OP_PATRON_BATCH, &bt);
}

void bs_wine_patron_shutdown(bs_wine_patron_client_t *c, int process_terminating) {
    if (!c || !c->cs_inited) return;
    EnterCriticalSection(&c->cs);
    if (c->bound && c->batch_used > 0u) {
        (void)wpb_flush_locked(c);
    }
    c->bound      = 0;
    c->channel_id = 0u;
    LeaveCriticalSection(&c->cs);
    if (!process_terminating) {
        DeleteCriticalSection(&c->cs);
        c->cs_inited = 0;
    }
}

int bs_wine_patron_bind(bs_wine_patron_client_t *c, const char *cap_name) {
    if (!c || !c->cs_inited || !cap_name || !cap_name[0]) return BS_WPB_ERR_INVALID;
    if (InterlockedCompareExchange(&c->bound, 0, 0) != 0) return BS_WPB_OK;

    EnterCriticalSection(&c->cs);
    if (c->bound) {
        LeaveCriticalSection(&c->cs);
        return BS_WPB_OK;
    }
    if (!c->h_ingress) {
        c->h_ingress = GetModuleHandleA("bs_forge_ingress.dll");
        if (!c->h_ingress) c->h_ingress = LoadLibraryA("bs_forge_ingress.dll");
    }
    if (!c->h_ingress) {
        LeaveCriticalSection(&c->cs);
        return BS_WPB_ERR_FAILED;
    }
    if (!c->p_start) {
        c->p_start = (bs_wpb_c2_start_fn_t)(void *)GetProcAddress(c->h_ingress, "bs_c2_start");
    }
    if (!c->p_dispatch) {
        c->p_dispatch = (bs_wpb_c2_dispatch_fn_t)(void *)GetProcAddress(c->h_ingress, "bs_c2_dispatch");
    }
    if (!c->p_start || !c->p_dispatch) {
        LeaveCriticalSection(&c->cs);
        return BS_WPB_ERR_FAILED;
    }

    /* Idempotently ensure ingress runtime is running (keeps FULL if Vulkan started first). */
    bs_wpb_start_args_t sa;
    bs_wine_patron_zero(&sa, sizeof(sa));
    sa.abi_version   = BS_WPB_INGRESS_ABI_V1;
    sa.windowed      = 0u; /* Headless baseline; Vulkan upgrades to FULL in place if needed. */
    sa.width         = 640u;
    sa.height        = 480u;
    sa.async_workers = 2u;
    if (c->p_start(&sa) != 0) {
        LeaveCriticalSection(&c->cs);
        return BS_WPB_ERR_FAILED;
    }

    bs_wpb_patron_bind_t pb;
    bs_wine_patron_zero(&pb, sizeof(pb));
    size_t nlen = wpb_strnlen(cap_name, BS_WPB_CAP_MAX - 1u);
    if (nlen == 0u) {
        LeaveCriticalSection(&c->cs);
        return BS_WPB_ERR_INVALID;
    }
    bs_wine_patron_copy(pb.cap_name, cap_name, nlen);
    pb.cap_name[nlen] = '\0';

    int rc = c->p_dispatch(BS_WPB_OP_PATRON_BIND, &pb);
    if (rc == BS_WPB_OK && pb.out_channel_id != 0u) {
        c->channel_id  = pb.out_channel_id;
        c->abi_version = pb.out_abi_version;
        c->has_batch   = pb.out_has_batch;
        InterlockedExchange(&c->bound, 1);
    }
    LeaveCriticalSection(&c->cs);
    return (rc == BS_WPB_OK && pb.out_channel_id != 0u) ? BS_WPB_OK : rc;
}

int bs_wine_patron_batch_push(bs_wine_patron_client_t *c, uint32_t sub_op,
                              const void *payload, uint32_t payload_bytes) {
    if (!c || !c->cs_inited || sub_op == 0u) return BS_WPB_ERR_INVALID;
    if (payload_bytes > 0u && !payload) return BS_WPB_ERR_INVALID;
    uint32_t aligned = (payload_bytes + (BS_WPB_BATCH_ALIGN - 1u)) & ~(BS_WPB_BATCH_ALIGN - 1u);
    uint32_t need    = (uint32_t)sizeof(bs_wpb_batch_hdr_t) + aligned;
    if (need > BS_WPB_BATCH_CAP) return BS_WPB_ERR_INVALID;

    EnterCriticalSection(&c->cs);
    if (!c->bound || c->channel_id == 0u) {
        LeaveCriticalSection(&c->cs);
        return BS_WPB_ERR_INVALID;
    }
    int rc = BS_WPB_OK;
    if (c->batch_used + need > BS_WPB_BATCH_CAP) {
        rc = wpb_flush_locked(c);
        if (rc != BS_WPB_OK) {
            LeaveCriticalSection(&c->cs);
            return rc;
        }
    }
    bs_wpb_batch_hdr_t hdr;
    hdr.sub_op        = sub_op;
    hdr.payload_bytes = payload_bytes;
    bs_wine_patron_copy(c->batch_buf + c->batch_used, &hdr, sizeof(hdr));
    c->batch_used += (uint32_t)sizeof(hdr);
    if (payload_bytes > 0u) {
        bs_wine_patron_copy(c->batch_buf + c->batch_used, payload, payload_bytes);
    }
    if (aligned > payload_bytes) {
        bs_wine_patron_zero(c->batch_buf + c->batch_used + payload_bytes, aligned - payload_bytes);
    }
    c->batch_used += aligned;
    LeaveCriticalSection(&c->cs);
    return BS_WPB_OK;
}

int bs_wine_patron_batch_flush(bs_wine_patron_client_t *c) {
    if (!c || !c->cs_inited) return BS_WPB_ERR_INVALID;
    EnterCriticalSection(&c->cs);
    int rc = wpb_flush_locked(c);
    LeaveCriticalSection(&c->cs);
    return rc;
}

int bs_wine_patron_call(bs_wine_patron_client_t *c, uint32_t sub_op,
                        const void *in_buf, uint32_t in_len,
                        void *out_buf, uint32_t out_cap,
                        uint32_t *out_len, uint32_t ptr_mask) {
    if (out_len) *out_len = 0u;
    if (!c || !c->cs_inited || sub_op == 0u) return BS_WPB_ERR_INVALID;

    /* Preserve strict ordering: flush any queued batch commands before a sync/flush call. */
    EnterCriticalSection(&c->cs);
    if (!c->bound || !c->p_dispatch || c->channel_id == 0u) {
        LeaveCriticalSection(&c->cs);
        return BS_WPB_ERR_INVALID;
    }
    if (c->batch_used > 0u) {
        int frc = wpb_flush_locked(c);
        if (frc != BS_WPB_OK) {
            LeaveCriticalSection(&c->cs);
            return frc;
        }
    }
    bs_wpb_c2_dispatch_fn_t disp = c->p_dispatch;
    uint32_t ch = c->channel_id;
    LeaveCriticalSection(&c->cs);

    bs_wpb_patron_call_t pc;
    bs_wine_patron_zero(&pc, sizeof(pc));
    pc.channel_id = ch;
    pc.sub_op     = sub_op;
    pc.in_len     = in_len;
    pc.out_cap    = out_cap;
    pc.in_ptr     = (uint64_t)(uintptr_t)in_buf;
    pc.out_ptr    = (uint64_t)(uintptr_t)out_buf;
    pc.ptr_mask   = ptr_mask;

    int rc = disp(BS_WPB_OP_PATRON_CALL, &pc);
    if (out_len) *out_len = pc.out_len;
    return rc;
}

int bs_wine_patron_get_uma(bs_wine_patron_client_t *c, uint64_t *out_base, uint32_t *out_bytes) {
    if (out_base)  *out_base  = 0ull;
    if (out_bytes) *out_bytes = 0u;
    if (!c || !c->cs_inited || !c->p_dispatch) return BS_WPB_ERR_INVALID;

    bs_wpb_uma_info_t ui;
    bs_wine_patron_zero(&ui, sizeof(ui));
    int rc = c->p_dispatch(BS_WPB_OP_CORE_GET_UMA, &ui);
    if (rc == BS_WPB_OK) {
        if (out_base)  *out_base  = ui.out_base_ptr;
        if (out_bytes) *out_bytes = ui.out_byte_size;
    }
    return rc;
}

int bs_wine_patron_bind_vk_interop(bs_wine_patron_client_t *c) {
    if (!c || !c->cs_inited) return BS_WPB_ERR_INVALID;
    EnterCriticalSection(&c->cs);
    HMODULE hvk = GetModuleHandleA("vulkan-1.dll");
    if (!hvk) hvk = LoadLibraryA("vulkan-1.dll");
    if (hvk) {
        c->p_vk_resolve_image = (bs_wpb_vk_resolve_image_fn_t)(void *)GetProcAddress(
            hvk, "bs_vk_pe_resolve_image");
        c->p_vk_record_fx = (bs_wpb_vk_record_fx_fn_t)(void *)GetProcAddress(
            hvk, "bs_vk_pe_record_fx_encode");
    }
    int ok = (c->p_vk_resolve_image != NULL && c->p_vk_record_fx != NULL) ? 1 : 0;
    LeaveCriticalSection(&c->cs);
    return ok ? BS_WPB_OK : BS_WPB_ERR_FAILED;
}
