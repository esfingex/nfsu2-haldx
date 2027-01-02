// SPDX-License-Identifier: MIT
// Minimal host-side stand-in for pcrecomp's recomp_types.h used by the
// standalone EA Trax hook test (no lifted code or game assets required).
#pragma once

#include <stddef.h>
#include <stdint.h>

extern uint32_t g_eax, g_ecx, g_edx, g_esp, g_ebx, g_esi, g_edi, g_ebp;
extern uint32_t g_cur_func;
extern ptrdiff_t g_mem_base;

#ifndef RECOMP_RETADDR
#define RECOMP_RETADDR 0xDEAD0000u
#endif

#define ADDR(va) ((uintptr_t)(uint32_t)(va) + (uintptr_t)g_mem_base)
#define MEM8(addr) (*(uint8_t*)ADDR(addr))
#define MEM16(addr) (*(uint16_t*)ADDR(addr))
#define MEM32(addr) (*(uint32_t*)ADDR(addr))
