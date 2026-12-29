// SPDX-License-Identifier: MIT
#pragma once
// Force-included only into locally generated C; Windows generation is untouched.
#include <time.h>
#define RECOMP_GENERATED_CODE
#include "recomp_types.h"
// The PC's six-resolution selector cannot describe Android display sizes.
// Intercept its entry for direct calls as well as dispatch calls; no x86 patch.
extern int nfs_guest_resolution(void);
// Regional car-existence filter: bypass when both disc car sets are installed
// (region = auto|all), so the other region's exclusive pair is not hidden.
extern int nfs_region_allow_all(void);
extern void nfs_fast_enter_critical(uint32_t address);
extern void nfs_fast_leave_critical(uint32_t address);
extern uint32_t nfs_fast_get_current_thread_id(void);
#undef RECOMP_ENTER
#define RECOMP_ENTER(va) do { \
    g_cur_func=(va); RECOMP_FLAGS_IN(); \
    if((va)==0x006F55DDu){ \
        _flag_a=(uint32_t)(ecx); _flag_b=4u; ecx=ecx+4u; \
        _cf=(uint32_t)((uint32_t)(ecx)<(uint32_t)_flag_a); _flag_k=FK_ADD; \
        nfs_fast_enter_critical(ecx); \
        eax=0; RECOMP_FLAGS_OUT(); esp+=4; RECOMP_RETURN(); \
    } \
    if((va)==0x006F55E8u){ \
        _flag_a=(uint32_t)(ecx); _flag_b=4u; ecx=ecx+4u; \
        _cf=(uint32_t)((uint32_t)(ecx)<(uint32_t)_flag_a); _flag_k=FK_ADD; \
        nfs_fast_leave_critical(ecx); \
        eax=0; RECOMP_FLAGS_OUT(); esp+=4; RECOMP_RETURN(); \
    } \
    if((va)==0x006F58C1u){ \
        const uint32_t arg0=MEM32(esp+4); \
        uint32_t result=0; \
        if(arg0==0u){ \
            result=(nfs_fast_get_current_thread_id()==MEM32(0x008AD40Cu))?1u:0u; \
        } else if(arg0==0xFFFFFFFFu){ \
            result=(eax&0xFFFFFF00u)|1u; \
        } else { \
            result=(nfs_fast_get_current_thread_id()==MEM32(arg0+8u))?1u:0u; \
        } \
        eax=result; esp+=4; RECOMP_RETURN(); \
    } \
    if((va)==0x005BF610u){ \
        RECOMP_REGS_OUT(); \
        if(nfs_guest_resolution()){RECOMP_REGS_IN();return;} \
        RECOMP_REGS_IN(); \
    } \
    if((va)==0x005022C0u){ \
        RECOMP_REGS_OUT(); \
        if(nfs_region_allow_all()){RECOMP_REGS_IN();return;} \
        RECOMP_REGS_IN(); \
    } \
} while(0)
static inline uint64_t nfs_guest_rdtsc(void) {
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    // A stable virtual 1 GHz counter, not an ARM hardware cycle counter.
    return (uint64_t)t.tv_sec * 1000000000ull + (uint64_t)t.tv_nsec;
}
#define __rdtsc() nfs_guest_rdtsc()
static inline void nfs_guest_cpuid(uint32_t leaf) {
    g_eax=g_ebx=g_ecx=g_edx=0;
    if (leaf==0) {
        g_eax=1; g_ebx=0x756e6547; g_edx=0x49656e69; g_ecx=0x6c65746e;
    } else if (leaf==1) {
        g_eax=0x00000663;
        // x87, TSC, CX8, CMOV, MMX, SSE, SSE2; no SSE3/AVX/3DNow.
        g_edx=((1u<<0)|(1u<<4)|(1u<<8)|(1u<<15)|(1u<<23)|(1u<<25)|(1u<<26)) & g_cpuid_edx1;
    } else if (leaf==0x80000000u) g_eax=0x80000001u;
}
#undef CPUID
#define CPUID(a,b,c,d) do { RECOMP_REGS_OUT(); nfs_guest_cpuid((a)); RECOMP_REGS_IN(); } while (0)
