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
extern void nfs_mods_tick_flow(uint32_t flow);
extern int nfs_mods_rubberband_mode(void);
extern int nfs_mods_unique_visuals_enabled(void);
extern int nfs_mods_fe_lights_enabled(void);
extern int nfs_mods_drag_steering_enabled(void);

#define CATCHUP_HOOK      0x0041774Bu
#define G_CAREER_RACE     0x00863470u /* Career + 0x8730: career race being run */
#define DRV_VEHICLE       0x00000004u
#define DRV_PACE          0x00000770u /* AI driver: target speed factor M */
#define VEH_BOOST         0x00000468u /* vehicle: max(M, 1), power and grip */

#define UNIQUE_VISUAL_HOOK 0x00515590u
#define CAREER_BASE       0x0085AD40u
#define C_NEVENTS         0x00007AFCu
#define C_EVENTS          0x00007B00u
#define C_MAXEVENTS       0x00000181u
#define G_S5_INFO         0x0086262Cu
#define SI_FINAL          0x00000028u
#define PART_LEVEL        5u
#define LEVEL_UNIQUE      4u
#define F_STAGE           4u

#define G_FORCE_LIGHTS    0x008A1BF0u /* debug force flags ORed by 0x615630 (bit 0 headlights) */
#define G_FLOW            0x008654A4u
#define FLOW_FRONTEND     3u

#define DRAG_STEER_HOOK   0x00602A92u /* cmp player mode, 3 before Player_SwitchToDragController */
#define PLAYER_MODE_DRAG  3u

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

static int caleb_beaten(void) {
    if (!readable_u32(G_S5_INFO))
        return 0;
    const uint32_t stage_info = MEM32(G_S5_INFO);
    if (!stage_info || !guest_is_readable(stage_info, SI_FINAL + 4u))
        return 0;
    const uint32_t final_event = MEM32(stage_info + SI_FINAL);
    if (!final_event || !readable_u32(CAREER_BASE + C_NEVENTS))
        return 0;
    const uint32_t event_count = MEM32(CAREER_BASE + C_NEVENTS);
    if (event_count > C_MAXEVENTS)
        return 0;
    for (uint32_t i = 0; i < event_count; ++i) {
        const uint32_t record = CAREER_BASE + C_EVENTS + 8u * i;
        if (!guest_is_readable(record, 8u))
            return 0;
        if (MEM32(record) == final_event)
            return MEM8(record + 6u) == 1u;
    }
    return 0;
}

static void apply_unique_visuals(void) {
    if (!nfs_mods_unique_visuals_enabled())
        return;
    if ((g_ebx & 0xFFu) != 0)
        return;
    const uint32_t ebp = g_ebp;
    if (!guest_is_readable(ebp + 8u, 12u))
        return;
    if ((MEM8(ebp + 8u) & F_STAGE) == 0)
        return;
    const uint32_t part = MEM32(ebp + 0x10u);
    if (!part || !guest_is_readable(part, PART_LEVEL + 1u))
        return;
    if (((MEM8(part + PART_LEVEL) >> 5) & 7u) != LEVEL_UNIQUE)
        return;
    if (!caleb_beaten())
        return;
    g_ebx |= 1u;
}

static void tick_fe_lights(void) {
    static int owned = 0;
    if (!readable_u32(G_FORCE_LIGHTS))
        return;
    const int want = nfs_mods_fe_lights_enabled() && readable_u32(G_FLOW) &&
                     MEM32(G_FLOW) == FLOW_FRONTEND;
    if (want) {
        if (MEM32(G_FORCE_LIGHTS) == 0) {
            MEM32(G_FORCE_LIGHTS) = 1;
            owned = 1;
        }
    } else if (owned) {
        MEM32(G_FORCE_LIGHTS) = 0;
        owned = 0;
    }
}

static void apply_drag_steering(void) {
    if (!nfs_mods_drag_steering_enabled())
        return;
    if (g_eax == PLAYER_MODE_DRAG && g_edi == PLAYER_MODE_DRAG)
        g_eax = 0; /* make the mode==drag branch fail: keep controller type 1 */
}

void nfs_native_tick(void) {
    const uint32_t flow = readable_u32(G_FLOW) ? MEM32(G_FLOW) : 0xffffffffu;
    nfs_mods_tick_flow(flow);
    tick_fe_lights();
}

void nfs_native_hook(uint32_t va) {
    if (va == CATCHUP_HOOK)
        apply_rubberband();
    else if (va == UNIQUE_VISUAL_HOOK)
        apply_unique_visuals();
    else if (va == DRAG_STEER_HOOK)
        apply_drag_steering();
}
