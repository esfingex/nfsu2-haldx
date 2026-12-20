// SPDX-License-Identifier: MIT
// Linux-only guest overrides: none beyond the shared overrides.c table.
#include <stdint.h>
#include "recomp_types.h"
#include "nfs_runtime.h"

nfs_override_fn nfs_platform_override_lookup(uint32_t va) {
    (void)va;
    return 0;
}

int nfs_platform_override_count(void) {
    return 0;
}
