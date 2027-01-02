// SPDX-License-Identifier: MIT
// Standalone tests for the 0x00574670 decompression override, with stubbed
// guest memory and the lifted HUFF decoder.
#include "decompress.h"
#include "nfs_runtime.h"
#include "recomp_types.h"

#include <stdint.h>
#include <stdio.h>
#include <string.h>

uint32_t g_eax, g_ecx, g_edx, g_esp, g_ebx, g_esi, g_edi, g_ebp;
uint32_t g_cur_func;
ptrdiff_t g_mem_base;

static uint8_t g_mem[0x00100000];

#define SRC 0x00010000u
#define DST 0x00020000u
#define STACK 0x00030000u

#define CHECK(cond)                                                                                \
    do {                                                                                           \
        if (!(cond)) {                                                                             \
            fprintf(stderr, "check failed at line %d: %s\n", __LINE__, #cond);                     \
            return 1;                                                                              \
        }                                                                                          \
    } while (0)

static int g_huff_calls;
static uint32_t g_huff_eax;
static uint32_t g_huff_esp;
static uint32_t g_huff_ret;
static uint32_t g_huff_arg;
static uint32_t g_huff_cur;
static uint8_t g_huff_fill[16];
static size_t g_huff_fill_len;

int guest_is_readable(uint32_t va, uint32_t bytes) {
    return va <= sizeof(g_mem) && bytes <= sizeof(g_mem) - va;
}

void nfs_ea_trax_reader_override(void) {}

nfs_override_fn nfs_platform_override_lookup(uint32_t va) {
    (void)va;
    return NULL;
}

int nfs_platform_override_count(void) {
    return 0;
}

void sub_00573840(void) {
    ++g_huff_calls;
    g_huff_eax = g_eax;
    g_huff_esp = g_esp;
    g_huff_ret = MEM32(g_esp);
    g_huff_arg = MEM32(g_esp + 4);
    g_huff_cur = g_cur_func;
    /* Perturb callee-saved registers to check the override restores them. */
    g_ebx ^= 0x11111111u;
    g_ebp ^= 0x22222222u;
    g_esi ^= 0x33333333u;
    g_edi ^= 0x44444444u;
    for (size_t i = 0; i < g_huff_fill_len; ++i)
        MEM8(g_huff_arg + i) = g_huff_fill[i];
    g_eax = 0xBADBAD00u; /* the caller ignores the decoder result */
    g_esp += 4u;         /* cdecl ret pops the synthetic return address */
}

static void put_le16_g(uint32_t va, uint16_t v) {
    MEM8(va) = (uint8_t)(v & 0xFFu);
    MEM8(va + 1) = (uint8_t)((v >> 8) & 0xFFu);
}

static void put_le32_g(uint32_t va, uint32_t v) {
    MEM8(va) = (uint8_t)(v & 0xFFu);
    MEM8(va + 1) = (uint8_t)((v >> 8) & 0xFFu);
    MEM8(va + 2) = (uint8_t)((v >> 16) & 0xFFu);
    MEM8(va + 3) = (uint8_t)((v >> 24) & 0xFFu);
}

static void write_bytes(uint32_t va, const uint8_t *bytes, size_t n) {
    for (size_t i = 0; i < n; ++i)
        MEM8(va + (uint32_t)i) = bytes[i];
}

static void write_magic(uint32_t va, const char magic[4]) {
    for (size_t i = 0; i < 4; ++i)
        MEM8(va + (uint32_t)i) = (uint8_t)magic[i];
}

static void setup(void) {
    memset(g_mem, 0, sizeof g_mem);
    g_eax = g_ecx = g_edx = g_ebx = g_esi = g_edi = g_ebp = 0;
    g_cur_func = 0;
    g_esp = STACK;
    g_mem_base = (ptrdiff_t)(uintptr_t)g_mem;
    g_huff_calls = 0;
    g_huff_eax = 0;
    g_huff_esp = 0;
    g_huff_ret = 0;
    g_huff_arg = 0;
    g_huff_cur = 0;
    g_huff_fill_len = 0;
    memset(g_huff_fill, 0, sizeof g_huff_fill);
}

static void arm_registers(void) {
    g_ebx = 0x11111111u;
    g_ebp = 0x22222222u;
    g_esi = 0x33333333u;
    g_edi = 0x44444444u;
    g_cur_func = 0xCAFEBABEu;
    g_eax = 0xFFFFFFFFu;
    g_ecx = 0xCCCCCCCCu;
    g_edx = 0xDDDDDDDDu;
}

static void call_override(nfs_override_fn fn, uint32_t src, uint32_t dst) {
    g_esp = STACK;
    put_le32_g(STACK, 0xDEADBEEFu);
    put_le32_g(STACK + 4, src);
    put_le32_g(STACK + 8, dst);
    fn();
}

static int check_registers_preserved(void) {
    CHECK(g_esp == STACK + 4u);
    CHECK(g_cur_func == 0xCAFEBABEu);
    CHECK(g_ebx == 0x11111111u);
    CHECK(g_ebp == 0x22222222u);
    CHECK(g_esi == 0x33333333u);
    CHECK(g_edi == 0x44444444u);
    return 0;
}

static void build_jdlz(uint32_t out_len, uint8_t f1, uint8_t f2, const uint8_t *payload,
                       size_t payload_len) {
    write_magic(SRC, "JDLZ");
    MEM8(SRC + 4) = 2;
    put_le16_g(SRC + 6, 0);
    put_le32_g(SRC + 8, out_len);
    put_le32_g(SRC + 12, (uint32_t)(NFS_DECOMP_JDLZ_HEADER_SIZE + payload_len));
    MEM8(SRC + 0x10) = f1;
    MEM8(SRC + 0x11) = f2;
    write_bytes(SRC + NFS_DECOMP_JDLZ_HEADER_SIZE, payload, payload_len);
}

static int test_lookup(void) {
    CHECK(nfs_override_lookup(0x00574670u) != NULL);
    CHECK(nfs_override_lookup(0x006F5FC5u) != NULL);
    CHECK(nfs_override_lookup(0x0075CFD0u) != NULL);
    CHECK(nfs_override_lookup(0x12345678u) == NULL);
    CHECK(nfs_override_count() >= 4);
    return 0;
}

static int test_jdlz_override(void) {
    nfs_override_fn fn = nfs_override_lookup(0x00574670u);
    setup();
    uint8_t payload[] = {'A', 'B', 'C'};
    build_jdlz(3, 0, 0, payload, sizeof payload);
    arm_registers();
    call_override(fn, SRC, DST);
    CHECK(g_eax == 3);
    CHECK(check_registers_preserved() == 0);
    CHECK(MEM8(DST) == 'A');
    CHECK(MEM8(DST + 1) == 'B');
    CHECK(MEM8(DST + 2) == 'C');

    // Malformed header (wrong version) returns 0 and leaves registers intact.
    setup();
    build_jdlz(3, 0, 0, payload, sizeof payload);
    MEM8(SRC + 4) = 1;
    arm_registers();
    call_override(fn, SRC, DST);
    CHECK(g_eax == 0);
    CHECK(check_registers_preserved() == 0);

    // Invalid backref stream returns 0.
    setup();
    uint8_t bad_stream[] = {0x00, 0x02};
    build_jdlz(5, 0x01, 0x01, bad_stream, sizeof bad_stream);
    arm_registers();
    call_override(fn, SRC, DST);
    CHECK(g_eax == 0);
    CHECK(check_registers_preserved() == 0);

    // Declared output size that would wrap the guest address space is rejected.
    setup();
    build_jdlz(0xFFFFFFF0u, 0, 0, payload, sizeof payload);
    arm_registers();
    call_override(fn, SRC, DST);
    CHECK(g_eax == 0);
    CHECK(check_registers_preserved() == 0);

    // NULL arguments return 0.
    setup();
    build_jdlz(3, 0, 0, payload, sizeof payload);
    arm_registers();
    call_override(fn, 0, DST);
    CHECK(g_eax == 0);
    CHECK(check_registers_preserved() == 0);
    arm_registers();
    call_override(fn, SRC, 0);
    CHECK(g_eax == 0);
    CHECK(check_registers_preserved() == 0);

    // Unknown magic returns 0.
    setup();
    write_magic(SRC, "NOPE");
    arm_registers();
    call_override(fn, SRC, DST);
    CHECK(g_eax == 0);
    CHECK(check_registers_preserved() == 0);

    return 0;
}

static int test_comp_override(void) {
    nfs_override_fn fn = nfs_override_lookup(0x00574670u);

    // Stored mode.
    setup();
    write_magic(SRC, "COMP");
    MEM8(SRC + 4) = 0;
    put_le16_g(SRC + 6, 1);
    put_le32_g(SRC + 8, 3);
    put_le32_g(SRC + 12, 0x13);
    uint8_t stored[] = {'x', 'y', 'z'};
    write_bytes(SRC + NFS_DECOMP_HEADER_SIZE, stored, sizeof stored);
    arm_registers();
    call_override(fn, SRC, DST);
    CHECK(g_eax == 3);
    CHECK(check_registers_preserved() == 0);
    CHECK(MEM8(DST) == 'x');
    CHECK(MEM8(DST + 1) == 'y');
    CHECK(MEM8(DST + 2) == 'z');

    // Compressed stream (version byte is ignored, like the original body).
    setup();
    write_magic(SRC, "COMP");
    MEM8(SRC + 4) = 0x7F;
    put_le16_g(SRC + 6, 0);
    put_le32_g(SRC + 8, 8);
    put_le32_g(SRC + 12, 0x16);
    uint8_t compressed[] = {0x04, 0x00, 'A', 'B', 0x03, 0x02};
    write_bytes(SRC + NFS_DECOMP_HEADER_SIZE, compressed, sizeof compressed);
    arm_registers();
    call_override(fn, SRC, DST);
    CHECK(g_eax == 8);
    CHECK(check_registers_preserved() == 0);
    const char expect[] = "ABABABAB";
    for (size_t i = 0; i < 8; ++i)
        CHECK(MEM8(DST + (uint32_t)i) == (uint8_t)expect[i]);

    return 0;
}

static int test_raww_override(void) {
    nfs_override_fn fn = nfs_override_lookup(0x00574670u);
    setup();
    write_magic(SRC, "RAWW");
    MEM8(SRC + 4) = 1;
    put_le16_g(SRC + 6, 0);
    put_le32_g(SRC + 8, 5);
    put_le32_g(SRC + 12, 5);
    uint8_t hello[] = {'h', 'e', 'l', 'l', 'o'};
    write_bytes(SRC + NFS_DECOMP_HEADER_SIZE, hello, sizeof hello);
    arm_registers();
    call_override(fn, SRC, DST);
    CHECK(g_eax == 5);
    CHECK(check_registers_preserved() == 0);
    for (size_t i = 0; i < 5; ++i)
        CHECK(MEM8(DST + (uint32_t)i) == hello[i]);

    // Wrong version returns 0.
    setup();
    write_magic(SRC, "RAWW");
    MEM8(SRC + 4) = 2;
    put_le32_g(SRC + 8, 5);
    write_bytes(SRC + NFS_DECOMP_HEADER_SIZE, hello, sizeof hello);
    arm_registers();
    call_override(fn, SRC, DST);
    CHECK(g_eax == 0);
    CHECK(check_registers_preserved() == 0);

    // Size that would wrap the guest address space is rejected.
    setup();
    write_magic(SRC, "RAWW");
    MEM8(SRC + 4) = 1;
    put_le32_g(SRC + 8, 0xFFFFFFF0u);
    arm_registers();
    call_override(fn, SRC, DST);
    CHECK(g_eax == 0);
    CHECK(check_registers_preserved() == 0);

    return 0;
}

static int test_huff_override(void) {
    nfs_override_fn fn = nfs_override_lookup(0x00574670u);
    setup();
    write_magic(SRC, "HUFF");
    MEM8(SRC + 4) = 1;
    put_le16_g(SRC + 6, 0);
    put_le32_g(SRC + 8, 5);
    put_le32_g(SRC + 12, 8);
    uint8_t payload[8] = {1, 2, 3, 4, 5, 6, 7, 8};
    write_bytes(SRC + NFS_DECOMP_HEADER_SIZE, payload, sizeof payload);
    g_huff_fill[0] = 0x10;
    g_huff_fill[1] = 0x20;
    g_huff_fill[2] = 0x30;
    g_huff_fill[3] = 0x40;
    g_huff_fill[4] = 0x50;
    g_huff_fill_len = 5;
    arm_registers();
    call_override(fn, SRC, DST);
    CHECK(g_huff_calls == 1);
    CHECK(g_huff_eax == SRC + NFS_DECOMP_HEADER_SIZE);
    CHECK(g_huff_esp == STACK - 8u);
    CHECK(g_huff_ret == RECOMP_RETADDR);
    CHECK(g_huff_arg == DST);
    CHECK(g_huff_cur == 0x00574670u);
    for (size_t i = 0; i < 5; ++i)
        CHECK(MEM8(DST + (uint32_t)i) == g_huff_fill[i]);
    CHECK(g_eax == 5);
    CHECK(check_registers_preserved() == 0);

    // Wrong version: decoder is not called, result is 0.
    setup();
    write_magic(SRC, "HUFF");
    MEM8(SRC + 4) = 2;
    put_le32_g(SRC + 8, 5);
    put_le32_g(SRC + 12, 8);
    write_bytes(SRC + NFS_DECOMP_HEADER_SIZE, payload, sizeof payload);
    arm_registers();
    call_override(fn, SRC, DST);
    CHECK(g_huff_calls == 0);
    CHECK(g_eax == 0);
    CHECK(check_registers_preserved() == 0);

    // Zero payload length: rejected before calling the lifted decoder.
    setup();
    write_magic(SRC, "HUFF");
    MEM8(SRC + 4) = 1;
    put_le32_g(SRC + 8, 5);
    put_le32_g(SRC + 12, 0);
    arm_registers();
    call_override(fn, SRC, DST);
    CHECK(g_huff_calls == 0);
    CHECK(g_eax == 0);
    CHECK(check_registers_preserved() == 0);

    // Payload length pointing outside readable guest memory: rejected.
    setup();
    write_magic(SRC, "HUFF");
    MEM8(SRC + 4) = 1;
    put_le32_g(SRC + 8, 5);
    put_le32_g(SRC + 12, 0x00200000u);
    arm_registers();
    call_override(fn, SRC, DST);
    CHECK(g_huff_calls == 0);
    CHECK(g_eax == 0);
    CHECK(check_registers_preserved() == 0);

    // Output size that would wrap the guest address space: rejected.
    setup();
    write_magic(SRC, "HUFF");
    MEM8(SRC + 4) = 1;
    put_le32_g(SRC + 8, 0xFFFFFFF0u);
    put_le32_g(SRC + 12, 8);
    write_bytes(SRC + NFS_DECOMP_HEADER_SIZE, payload, sizeof payload);
    arm_registers();
    call_override(fn, SRC, DST);
    CHECK(g_huff_calls == 0);
    CHECK(g_eax == 0);
    CHECK(check_registers_preserved() == 0);

    return 0;
}

int main(void) {
    if (test_lookup())
        return 1;
    if (test_jdlz_override())
        return 2;
    if (test_comp_override())
        return 3;
    if (test_raww_override())
        return 4;
    if (test_huff_override())
        return 5;
    return 0;
}
