// SPDX-License-Identifier: MIT
// Standalone tests for native gameplay mod hooks with simulated guest memory.
#include "recomp_types.h"

#include <stdint.h>
#include <stdio.h>
#include <string.h>

uint32_t g_eax, g_ecx, g_edx, g_esp, g_ebx, g_esi, g_edi, g_ebp;
uint32_t g_cur_func;
ptrdiff_t g_mem_base;

static uint8_t g_mem[0x00900000];

#define G_CAREER_RACE 0x00863470u
#define G_FORCE_LIGHTS 0x008A1BF0u
#define G_FLOW 0x008654A4u
#define G_S5_INFO 0x0086262Cu
#define CAREER_BASE 0x0085AD40u
#define C_NEVENTS 0x00007AFCu
#define C_EVENTS 0x00007B00u

#define CATCHUP_HOOK 0x0041774Bu
#define UNIQUE_VISUAL_HOOK 0x00515590u
#define DRAG_STEER_HOOK 0x00602A92u

void nfs_native_tick(void);
void nfs_native_hook(uint32_t va);

static int g_rubberband_mode;
static int g_unique_visuals;
static int g_fe_lights;
static int g_drag_steering;
static uint32_t g_last_flow;

#define CHECK(cond)                                                                                \
    do {                                                                                           \
        if (!(cond)) {                                                                             \
            fprintf(stderr, "check failed at line %d: %s\n", __LINE__, #cond);                     \
            return 1;                                                                              \
        }                                                                                          \
    } while (0)

int guest_is_readable(uint32_t va, uint32_t bytes) {
    return va <= sizeof(g_mem) && bytes <= sizeof(g_mem) - va;
}

void nfs_mods_tick_flow(uint32_t flow) {
    g_last_flow = flow;
}

int nfs_mods_rubberband_mode(void) {
    return g_rubberband_mode;
}

int nfs_mods_unique_visuals_enabled(void) {
    return g_unique_visuals;
}

int nfs_mods_fe_lights_enabled(void) {
    return g_fe_lights;
}

int nfs_mods_drag_steering_enabled(void) {
    return g_drag_steering;
}

static void putFloat(uint32_t va, float value) {
    uint32_t bits;
    memcpy(&bits, &value, sizeof(bits));
    MEM32(va) = bits;
}

static float getFloat(uint32_t va) {
    uint32_t bits = MEM32(va);
    float value;
    memcpy(&value, &bits, sizeof(value));
    return value;
}

static void reset(void) {
    memset(g_mem, 0, sizeof(g_mem));
    g_eax = g_ecx = g_edx = g_esp = g_ebx = g_esi = g_edi = g_ebp = 0;
    g_cur_func = 0;
    g_mem_base = (ptrdiff_t)(uintptr_t)g_mem;
    g_rubberband_mode = g_unique_visuals = g_fe_lights = g_drag_steering = 0;
    g_last_flow = 0xFFFFFFFFu;
}

int main(void) {
    const uint32_t driver = 0x00200000u;
    const uint32_t vehicle = 0x00200100u;
    const uint32_t pace = driver + 0x770u;
    const uint32_t boost = vehicle + 0x468u;
    reset();
    MEM32(G_CAREER_RACE) = 1;
    g_ebx = driver;
    MEM32(driver + 4) = vehicle;

    g_rubberband_mode = 0;
    putFloat(pace, 1.5f);
    putFloat(boost, 1.2f);
    nfs_native_hook(CATCHUP_HOOK);
    CHECK(getFloat(pace) == 1.5f && getFloat(boost) == 1.2f);

    g_rubberband_mode = 1;
    nfs_native_hook(CATCHUP_HOOK);
    CHECK(getFloat(pace) == 1.0f && getFloat(boost) == 1.0f);

    g_rubberband_mode = 1;
    putFloat(pace, 0.7f);
    putFloat(boost, 1.0f);
    nfs_native_hook(CATCHUP_HOOK);
    CHECK(getFloat(pace) == 0.7f && getFloat(boost) == 1.0f);

    g_rubberband_mode = 2;
    putFloat(pace, 0.7f);
    putFloat(boost, 1.2f);
    nfs_native_hook(CATCHUP_HOOK);
    CHECK(getFloat(pace) == 1.0f && getFloat(boost) == 1.0f);

    g_rubberband_mode = 2;
    MEM32(G_CAREER_RACE) = 0;
    putFloat(pace, 1.5f);
    putFloat(boost, 1.2f);
    nfs_native_hook(CATCHUP_HOOK);
    CHECK(getFloat(pace) == 1.5f && getFloat(boost) == 1.2f);

    reset();
    const uint32_t ebp = 0x00300000u;
    const uint32_t part = 0x00300100u;
    const uint32_t stage = 0x00300200u;
    const uint32_t record = CAREER_BASE + C_EVENTS;
    MEM32(G_S5_INFO) = stage;
    MEM32(stage + 0x28u) = 0x11223344u;
    MEM32(CAREER_BASE + C_NEVENTS) = 1;
    MEM32(record) = 0x11223344u;
    MEM8(record + 6u) = 1u;
    g_ebp = ebp;
    MEM8(ebp + 8u) = 4u;
    MEM32(ebp + 0x10u) = part;
    MEM8(part + 5u) = (uint8_t)(4u << 5);

    g_unique_visuals = 1;
    nfs_native_hook(UNIQUE_VISUAL_HOOK);
    CHECK((g_ebx & 1u) == 1u);

    g_ebx = 0;
    g_unique_visuals = 0;
    nfs_native_hook(UNIQUE_VISUAL_HOOK);
    CHECK(g_ebx == 0);

    MEM8(record + 6u) = 0u;
    g_ebx = 0;
    g_unique_visuals = 1;
    nfs_native_hook(UNIQUE_VISUAL_HOOK);
    CHECK(g_ebx == 0);

    reset();
    g_fe_lights = 1;
    MEM32(G_FLOW) = 3;
    nfs_native_tick();
    CHECK(MEM32(G_FORCE_LIGHTS) == 1 && g_last_flow == 3);

    g_fe_lights = 0;
    nfs_native_tick();
    CHECK(MEM32(G_FORCE_LIGHTS) == 0);

    g_fe_lights = 1;
    MEM32(G_FLOW) = 6;
    nfs_native_tick();
    CHECK(MEM32(G_FORCE_LIGHTS) == 0 && g_last_flow == 6);

    reset();
    MEM32(G_FORCE_LIGHTS) = 5;
    g_fe_lights = 1;
    MEM32(G_FLOW) = 3;
    nfs_native_tick();
    CHECK(MEM32(G_FORCE_LIGHTS) == 5);

    reset();
    g_drag_steering = 1;
    g_eax = 3;
    g_edi = 3;
    nfs_native_hook(DRAG_STEER_HOOK);
    CHECK(g_eax == 0);

    g_drag_steering = 0;
    g_eax = 3;
    g_edi = 3;
    nfs_native_hook(DRAG_STEER_HOOK);
    CHECK(g_eax == 3);

    g_drag_steering = 1;
    g_eax = 1;
    g_edi = 3;
    nfs_native_hook(DRAG_STEER_HOOK);
    CHECK(g_eax == 1);
    return 0;
}
