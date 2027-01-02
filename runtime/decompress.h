// SPDX-License-Identifier: MIT
/*
 * decompress.h - pure buffer decoders for the EA compression formats handled
 * by the guest dispatcher 0x00574670 (JDLZ, COMP and RAWW).
 *
 * The decoders take host pointers and never touch guest globals. The guest
 * override validates guest memory and delegates HUFF to the lifted decoder
 * 0x00573840 (which shares tables with the rest of the game code).
 *
 * Every decoder expects the header plus payload in one contiguous buffer and
 * writes at most `dst_capacity` bytes. On success `*out_size` receives the
 * format's documented return value:
 *   JDLZ: declared decompressed size (header +8), output must fill it exactly.
 *   COMP: stored mode returns length-0x10; compressed mode returns bytes written.
 *   RAWW: copied size (header +8).
 */
#ifndef NFS_DECOMPRESS_H
#define NFS_DECOMPRESS_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define NFS_DECOMP_HEADER_SIZE 0x10u
#define NFS_DECOMP_JDLZ_HEADER_SIZE 0x12u
#define NFS_DECOMP_MAGIC_JDLZ 0x5A4C444Au /* "JDLZ" */
#define NFS_DECOMP_MAGIC_HUFF 0x46465548u /* "HUFF" */
#define NFS_DECOMP_MAGIC_RAWW 0x57574152u /* "RAWW" */
#define NFS_DECOMP_MAGIC_COMP 0x504D4F43u /* "COMP" */

typedef enum {
    NFS_DECOMP_OK = 0,
    NFS_DECOMP_BAD_HEADER = 1,
    NFS_DECOMP_TRUNCATED = 2,
    NFS_DECOMP_BAD_STREAM = 3,
    NFS_DECOMP_OUTPUT_TOO_SMALL = 4,
    NFS_DECOMP_UNSUPPORTED = 5,
} nfs_decompress_status;

typedef enum {
    NFS_DECOMP_FORMAT_NONE = 0,
    NFS_DECOMP_FORMAT_JDLZ,
    NFS_DECOMP_FORMAT_COMP,
    NFS_DECOMP_FORMAT_RAWW,
    NFS_DECOMP_FORMAT_HUFF,
} nfs_decompress_format;

typedef struct {
    nfs_decompress_format format;
    uint8_t version;
    uint16_t flags;      /* COMP type at +6 (1 = stored) */
    uint32_t output_size; /* header +8 */
    uint32_t stored_size; /* header +12 (compressed length for JDLZ/COMP) */
} nfs_decompress_header;

/* Format from the 4-byte magic, or NONE when the buffer is too short/unknown. */
nfs_decompress_format nfs_decompress_peek(const uint8_t *src, size_t src_size);

/* Parse and validate the common header. JDLZ requires version 2 and the two
 * flag bytes at +0x10/+0x11; RAWW/HUFF require version 1; COMP (like the game
 * decoder) accepts the magic without checking its version byte. */
nfs_decompress_status nfs_decompress_parse_header(const uint8_t *src, size_t src_size,
                                                  nfs_decompress_header *out);

nfs_decompress_status nfs_decode_jdlz(const uint8_t *src, size_t src_size, uint8_t *dst,
                                      size_t dst_capacity, size_t *out_size);
nfs_decompress_status nfs_decode_comp(const uint8_t *src, size_t src_size, uint8_t *dst,
                                      size_t dst_capacity, size_t *out_size);
nfs_decompress_status nfs_decode_raww(const uint8_t *src, size_t src_size, uint8_t *dst,
                                      size_t dst_capacity, size_t *out_size);

/* Dispatch JDLZ/COMP/RAWW by magic. HUFF is reported as
 * NFS_DECOMP_UNSUPPORTED (out_format still tells the caller which format). */
nfs_decompress_status nfs_decompress_buffer(const uint8_t *src, size_t src_size, uint8_t *dst,
                                            size_t dst_capacity,
                                            nfs_decompress_format *out_format,
                                            size_t *out_size);

#ifdef __cplusplus
}
#endif

#endif /* NFS_DECOMPRESS_H */
