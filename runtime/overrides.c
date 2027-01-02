// SPDX-License-Identifier: MIT
/*
 * overrides.c - guest functions replaced by hand-written C.
 *
 * Every entry needs a reason that is a fact about the hardware or the host,
 * not "it crashed": an override hides whatever the original did.
 *
 * Calling convention inside the lifted model: the caller has pushed a return
 * slot, arguments are at g_esp+4.., the body leaves its result in g_eax and
 * pops what `ret N` would (g_esp += 4 + N).
 */
#include <string.h>
#if !defined(_WIN32)
#include <dlfcn.h>
#endif
#include "recomp_types.h"
#include "decompress.h"
#include "nfs_runtime.h"

extern void nfs_ea_trax_reader_override(void);
extern int guest_is_readable(uint32_t va, uint32_t bytes);
extern void sub_00573840(void);

/* 0x006F5FC5: Cyrix detection.
 *   xor eax,eax; sahf; mov eax,5; mov ebx,2; div bl; lahf; cmp ah,2; ...
 * Cyrix parts leave the flags untouched across DIV, so AH reads back 2 (the
 * value SAHF loaded, plus the always-set bit 1); Intel/AMD do not. DIV's flags
 * are architecturally undefined and the lifter does not model them, so the
 * lifted probe always answers "Cyrix". The host is never a Cyrix: return 0. */
static void ov_is_cyrix(void) {
    g_eax = 0;
    g_esp += 4;
}

/* 0x0075CFD0: the static CRT memcpy/memmove(dst, src, n) (cdecl, returns dst).
 * It handles overlap by copying backward, and reaches its unrolled dword moves
 * through computed jumps into the middle of straight-line blocks (tables at
 * 0x75D11C, 0x75D268, 0x75D2B8...). Not every target is a lifted entry, so an
 * overlapping move with 8+ dwords stopped at "ITAIL unresolved 0x0075D27C".
 * Its contract is exactly the host memmove over guest memory. */
static void ov_crt_memmove(void) {
    uint32_t dst = MEM32(g_esp + 4), src = MEM32(g_esp + 8), n = MEM32(g_esp + 12);
    if (n) memmove((void *)ADDR(dst), (const void *)ADDR(src), n);
    g_eax = dst;
    g_esp += 4;
}

/* 0x00574670: container decompressor dispatcher (JDLZ/COMP/RAWW/HUFF).
 * The lifted body expands millions of guest-memory operations through the
 * JDLZ literal/backref loop (3.9M tokens on GlobalB.lzc), dominating the race
 * load spike. JDLZ, COMP and RAWW are pure byte loops with no game state, so
 * the host runs them in C over guest memory; HUFF still delegates to the
 * lifted decoder 0x00573840 because it shares game-resident tables.
 * Contract: cdecl (src @ esp+4, dst @ esp+8), result in eax, ret pops one
 * slot. `g_cur_func` is pinned to 0x00574670 during native work so crash and
 * profile traces keep the dispatcher name. */
static int ov_readable(uint32_t va, uint32_t len) {
    return len == 0 ||
           (va != 0 && (uint64_t)va + len <= 0x100000000ull && guest_is_readable(va, len));
}

static void ov_decompress(void) {
    const uint32_t stack = g_esp;
    const uint32_t src = MEM32(stack + 4);
    const uint32_t dst = MEM32(stack + 8);
    const uint32_t saved_cur = g_cur_func;
    uint32_t result = 0;

    if (src != 0 && dst != 0 && ov_readable(src, NFS_DECOMP_HEADER_SIZE)) {
        const uint8_t *host_src = (const uint8_t *)ADDR(src);
        const uint32_t magic = MEM32(src);
        const uint32_t hdr_out = MEM32(src + 8);
        const uint32_t hdr_len = MEM32(src + 12);
        g_cur_func = 0x00574670u;

        if (magic == NFS_DECOMP_MAGIC_JDLZ) {
            if (MEM8(src + 4) == 2u && ov_readable(src, NFS_DECOMP_JDLZ_HEADER_SIZE) &&
                hdr_len >= NFS_DECOMP_JDLZ_HEADER_SIZE && ov_readable(src, hdr_len) &&
                ov_readable(dst, hdr_out)) {
                size_t written = 0;
                if (nfs_decode_jdlz(host_src, hdr_len, (uint8_t *)ADDR(dst), hdr_out, &written) ==
                    NFS_DECOMP_OK)
                    result = (uint32_t)written;
            }
        } else if (magic == NFS_DECOMP_MAGIC_COMP) {
            if (hdr_len >= NFS_DECOMP_HEADER_SIZE && ov_readable(src, hdr_len) &&
                ov_readable(dst, hdr_out)) {
                size_t written = 0;
                if (nfs_decode_comp(host_src, hdr_len, (uint8_t *)ADDR(dst), hdr_out, &written) ==
                    NFS_DECOMP_OK)
                    result = (uint32_t)written;
            }
        } else if (magic == NFS_DECOMP_MAGIC_RAWW) {
            if (MEM8(src + 4) == 1u && hdr_out <= 0xFFFFFFFFu - NFS_DECOMP_HEADER_SIZE &&
                ov_readable(src, NFS_DECOMP_HEADER_SIZE + hdr_out) &&
                ov_readable(dst, hdr_out)) {
                size_t written = 0;
                if (nfs_decode_raww(host_src, NFS_DECOMP_HEADER_SIZE + hdr_out,
                                    (uint8_t *)ADDR(dst), hdr_out, &written) == NFS_DECOMP_OK)
                    result = (uint32_t)written;
            }
        } else if (magic == NFS_DECOMP_MAGIC_HUFF) {
            /* HUFF stores payload bytes (excluding the 0x10 header) at +12. */
            if (MEM8(src + 4) == 1u && hdr_len > 0 &&
                hdr_len <= 0xFFFFFFFFu - NFS_DECOMP_HEADER_SIZE &&
                ov_readable(src, NFS_DECOMP_HEADER_SIZE + hdr_len) &&
                ov_readable(dst, hdr_out)) {
                const uint32_t saved_ebx = g_ebx, saved_ebp = g_ebp;
                const uint32_t saved_esi = g_esi, saved_edi = g_edi;
                /* sub_00573840 takes eax = payload and its destination argument
                 * at [esp+4]; its ret pops the synthetic return address. */
                g_eax = src + NFS_DECOMP_HEADER_SIZE;
                g_esp = stack - 4u;
                MEM32(g_esp) = dst;
                g_esp = stack - 8u;
                MEM32(g_esp) = RECOMP_RETADDR;
                sub_00573840();
                g_ebx = saved_ebx;
                g_ebp = saved_ebp;
                g_esi = saved_esi;
                g_edi = saved_edi;
                result = hdr_out;
            }
        }
        g_cur_func = saved_cur;
    }
    g_eax = result;
    g_esp = stack + 4u;
}

/* Platform-specific guest overrides (e.g. Android Bleach Bypass gamma for
 * 0x005C68D0) live in linux/platform/overrides_linux.c and
 * android/platform/overrides_android.c. On desktop 0x005C68D0 runs its
 * original lifted body (gen/recomp_0029.c). */

static const struct { uint32_t va; nfs_override_fn fn; } k_overrides[] = {
    { 0x00574670u, ov_decompress },
    { 0x006F5FC5u, ov_is_cyrix },
    { 0x0072D18Du, nfs_ea_trax_reader_override },
    { 0x0075CFD0u, ov_crt_memmove },
};

extern nfs_override_fn nfs_platform_override_lookup(uint32_t va);
extern int nfs_platform_override_count(void);

nfs_override_fn nfs_override_lookup(uint32_t va) {
    for (unsigned i = 0; i < sizeof k_overrides / sizeof k_overrides[0]; i++)
        if (k_overrides[i].va == va) return k_overrides[i].fn;
    return nfs_platform_override_lookup(va);
}

int nfs_override_count(void) {
    return (int)(sizeof k_overrides / sizeof k_overrides[0]) + nfs_platform_override_count();
}
