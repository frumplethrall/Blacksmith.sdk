/*
 * Blacksmith/sdk/share/p_plugin_entry.c
 * Shared pure-C23 standalone Patron `.patron` (`MH_BUNDLE`) entry shim.
 *
 * Compiled once per standalone Patron plugin with -DBS_PATRON_ENTRY_FN=<fn>
 * (and optional -DBS_PATRON_META_STEM / -DBS_PATRON_META_TITLE for static
 * read-only __TEXT,__bs_patron inspection without dlopen) and linked with
 * sdk/share/p_plugin_entry.exp so each drag-and-drop <name>.patron
 * exports strictly _bs_forge_plugin_get_abi_v1.
 */
#include "bs_forge_services_contract.h"

#include <stdint.h>

extern const bs_forge_services_contract_v1_t *BS_PATRON_ENTRY_FN(void);

#ifdef BS_PATRON_META_STEM
typedef struct bs_patron_meta_v1 {
    char     magic[8];
    uint32_t abi_version;
    uint32_t reserved;
    char     stem[32];
    char     display_name[96];
} bs_patron_meta_v1_t;

__attribute__((used, section("__TEXT,__bs_patron")))
static const bs_patron_meta_v1_t kBsPatronMeta = {
    .magic        = { 'B', 'S', 'P', 'A', 'T', 'R', 'N', '1' },
    .abi_version  = 1u,
    .reserved     = 0u,
    .stem         = BS_PATRON_META_STEM,
    .display_name = BS_PATRON_META_TITLE,
};
#endif

__attribute__((visibility("default")))
const bs_forge_services_contract_v1_t *bs_forge_plugin_get_abi_v1(void) {
    return BS_PATRON_ENTRY_FN();
}
