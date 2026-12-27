// SPDX-License-Identifier: MIT
/*
 * native_hooks.c - hook sites for native gameplay mods.
 *
 * The lifted C calls recomp_hook() at VAs listed in config/hooks.txt. Sites
 * not owned by the widescreen table are dispatched here.
 */
#include "recomp_types.h"

#include <stdint.h>
#include <string.h>

extern int guest_is_readable(uint32_t va, uint32_t bytes);
extern int nfs_mods_rubberband_mode(void);

#define CATCHUP_HOOK      0x0041774Bu
#define G_CAREER_RACE     0x00863470u /* Career + 0x8730: career race being run */
#define DRV_VEHICLE       0x00000004u
#define DRV_PACE          0x00000770u /* AI driver: target speed factor M */
#define VEH_BOOST         0x00000468u /* vehicle: max(M, 1), power and grip */

static int readable_u32(uint32_t address) {
    return address && guest_is_readable(address, 4u);
}

static float read_float(uint32_t address) {
    uint32_t bits = MEM32(address);
    float value;
    memcpy(&value, &bits, sizeof(value));
    return value;
}

static void write_float(uint32_t address, float value) {
    uint32_t bits;
    memcpy(&bits, &value, sizeof(bits));
    MEM32(address) = bits;
}

static void apply_rubberband(void) {
    const int mode = nfs_mods_rubberband_mode();
    if (mode == 0)
        return;
    if (!readable_u32(G_CAREER_RACE) || MEM32(G_CAREER_RACE) == 0)
        return;
    const uint32_t driver = g_ebx;
    if (!readable_u32(driver) || !readable_u32(driver + DRV_VEHICLE) ||
        !readable_u32(driver + DRV_PACE))
        return;
    const uint32_t vehicle = MEM32(driver + DRV_VEHICLE);
    if (!readable_u32(vehicle) || !readable_u32(vehicle + VEH_BOOST))
        return;
    const float pace = read_float(driver + DRV_PACE);
    const float boost = read_float(vehicle + VEH_BOOST);
    if (mode == 2) {
        if (pace != 1.0f)
            write_float(driver + DRV_PACE, 1.0f);
        if (boost != 1.0f)
            write_float(vehicle + VEH_BOOST, 1.0f);
    } else {
        if (pace > 1.0f)
            write_float(driver + DRV_PACE, 1.0f);
        if (boost != 1.0f)
            write_float(vehicle + VEH_BOOST, 1.0f);
    }
}

void nfs_native_hook(uint32_t va) {
    if (va == CATCHUP_HOOK)
        apply_rubberband();
}
