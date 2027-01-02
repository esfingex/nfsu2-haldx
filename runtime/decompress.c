// SPDX-License-Identifier: MIT
/*
 * decompress.c - pure C decoders mirroring the guest bodies at 0x00573700
 * (JDLZ), 0x00574530 (COMP) and 0x005744F0 (RAWW), reached through the
 * dispatcher 0x00574670. All header fields are little-endian.
 */
#include "decompress.h"

#include <string.h>

static uint16_t read_le16(const uint8_t *p) {
    return (uint16_t)((uint16_t)p[0] | ((uint16_t)p[1] << 8));
}

static uint32_t read_le32(const uint8_t *p) {
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) |
           ((uint32_t)p[3] << 24);
}

nfs_decompress_format nfs_decompress_peek(const uint8_t *src, size_t src_size) {
    if (!src || src_size < 4)
        return NFS_DECOMP_FORMAT_NONE;
    switch (read_le32(src)) {
    case NFS_DECOMP_MAGIC_JDLZ:
        return NFS_DECOMP_FORMAT_JDLZ;
    case NFS_DECOMP_MAGIC_COMP:
        return NFS_DECOMP_FORMAT_COMP;
    case NFS_DECOMP_MAGIC_RAWW:
        return NFS_DECOMP_FORMAT_RAWW;
    case NFS_DECOMP_MAGIC_HUFF:
        return NFS_DECOMP_FORMAT_HUFF;
    default:
        return NFS_DECOMP_FORMAT_NONE;
    }
}

nfs_decompress_status nfs_decompress_parse_header(const uint8_t *src, size_t src_size,
                                                  nfs_decompress_header *out) {
    if (out) {
        out->format = NFS_DECOMP_FORMAT_NONE;
        out->version = 0;
        out->flags = 0;
        out->output_size = 0;
        out->stored_size = 0;
    }
    if (!src || src_size < NFS_DECOMP_HEADER_SIZE)
        return NFS_DECOMP_BAD_HEADER;
    nfs_decompress_format format = nfs_decompress_peek(src, src_size);
    if (format == NFS_DECOMP_FORMAT_NONE)
        return NFS_DECOMP_BAD_HEADER;
    if (format == NFS_DECOMP_FORMAT_JDLZ) {
        if (src_size < NFS_DECOMP_JDLZ_HEADER_SIZE)
            return NFS_DECOMP_TRUNCATED;
        if (src[4] != 2u)
            return NFS_DECOMP_BAD_HEADER;
    } else if (format == NFS_DECOMP_FORMAT_RAWW || format == NFS_DECOMP_FORMAT_HUFF) {
        if (src[4] != 1u)
            return NFS_DECOMP_BAD_HEADER;
    }
    if (out) {
        out->format = format;
        out->version = src[4];
        out->flags = read_le16(src + 6);
        out->output_size = read_le32(src + 8);
        out->stored_size = read_le32(src + 12);
    }
    return NFS_DECOMP_OK;
}

nfs_decompress_status nfs_decode_jdlz(const uint8_t *src, size_t src_size, uint8_t *dst,
                                      size_t dst_capacity, size_t *out_size) {
    size_t ignored = 0;
    if (!out_size)
        out_size = &ignored;
    *out_size = 0;
    if (!src || !dst || src_size < NFS_DECOMP_JDLZ_HEADER_SIZE)
        return NFS_DECOMP_BAD_HEADER;
    if (read_le32(src) != NFS_DECOMP_MAGIC_JDLZ || src[4] != 2u)
        return NFS_DECOMP_BAD_HEADER;
    uint32_t out_len = read_le32(src + 8);
    uint32_t comp_len = read_le32(src + 12);
    if (comp_len < NFS_DECOMP_JDLZ_HEADER_SIZE)
        return NFS_DECOMP_BAD_HEADER;
    if (comp_len > src_size)
        return NFS_DECOMP_TRUNCATED;
    if ((size_t)out_len > dst_capacity)
        return NFS_DECOMP_OUTPUT_TOO_SMALL;

    const uint8_t *in = src + NFS_DECOMP_JDLZ_HEADER_SIZE;
    const uint8_t *end = src + comp_len;
    uint8_t *out = dst;
    uint8_t *out_end = dst + out_len;
    uint32_t remaining = comp_len - NFS_DECOMP_JDLZ_HEADER_SIZE;
    uint32_t var1 = 0x100u | src[0x10];
    uint32_t var2 = 0x100u | src[0x11];

    while (remaining != 0) {
        if (var1 & 1u) {
            if (remaining < 2 || (size_t)(end - in) < 2)
                return NFS_DECOMP_TRUNCATED;
            uint8_t b0 = in[0], b1 = in[1];
            uint32_t len, offset;
            if (var2 & 1u) {
                len = ((((uint32_t)b0 & 0xF0u) << 4) | (uint32_t)b1) + 3u;
                offset = ((uint32_t)b0 & 0x0Fu) + 1u;
            } else {
                offset = ((((uint32_t)b0 & 0xE0u) << 3) | (uint32_t)b1) + 0x11u;
                len = ((uint32_t)b0 & 0x1Fu) + 3u;
            }
            in += 2;
            remaining -= 2;
            size_t written = (size_t)(out - dst);
            if (offset == 0 || offset > written)
                return NFS_DECOMP_BAD_STREAM;
            if (len > (size_t)(out_end - out))
                return NFS_DECOMP_OUTPUT_TOO_SMALL;
            const uint8_t *match = out - offset;
            if (offset >= len) {
                memcpy(out, match, len);
            } else if (offset == 1u) {
                memset(out, match[0], len);
            } else {
                for (uint32_t k = 0; k < len; ++k)
                    out[k] = match[k];
            }
            out += len;
            var2 >>= 1;
        } else {
            if (out < out_end) {
                if (in >= end)
                    return NFS_DECOMP_TRUNCATED;
                *out++ = *in++;
            }
            if (remaining == 0)
                return NFS_DECOMP_TRUNCATED;
            remaining -= 1;
        }
        var1 >>= 1;
        if (var1 == 1u) {
            if (in >= end || remaining == 0)
                return NFS_DECOMP_TRUNCATED;
            var1 = 0x100u | *in++;
            remaining -= 1;
        }
        if ((var2 & 0xFFFFu) == 1u) {
            if (in >= end || remaining == 0)
                return NFS_DECOMP_TRUNCATED;
            var2 = 0x100u | *in++;
            remaining -= 1;
        }
    }
    if (out != out_end)
        return NFS_DECOMP_TRUNCATED;
    *out_size = out_len;
    return NFS_DECOMP_OK;
}

nfs_decompress_status nfs_decode_comp(const uint8_t *src, size_t src_size, uint8_t *dst,
                                      size_t dst_capacity, size_t *out_size) {
    size_t ignored = 0;
    if (!out_size)
        out_size = &ignored;
    *out_size = 0;
    if (!src || !dst || src_size < NFS_DECOMP_HEADER_SIZE)
        return NFS_DECOMP_BAD_HEADER;
    if (read_le32(src) != NFS_DECOMP_MAGIC_COMP)
        return NFS_DECOMP_BAD_HEADER;
    uint32_t comp_len = read_le32(src + 12);
    if (comp_len < NFS_DECOMP_HEADER_SIZE)
        return NFS_DECOMP_BAD_HEADER;
    if (comp_len > src_size)
        return NFS_DECOMP_TRUNCATED;

    if (read_le16(src + 6) == 1u) {
        size_t n = (size_t)comp_len - NFS_DECOMP_HEADER_SIZE;
        if (n > dst_capacity)
            return NFS_DECOMP_OUTPUT_TOO_SMALL;
        if (n)
            memcpy(dst, src + NFS_DECOMP_HEADER_SIZE, n);
        *out_size = n;
        return NFS_DECOMP_OK;
    }

    const uint8_t *in = src + NFS_DECOMP_HEADER_SIZE;
    const uint8_t *end = src + comp_len;
    if (in == end)
        return NFS_DECOMP_OK;
    uint8_t *out = dst;
    uint8_t *out_end = dst + dst_capacity;
    uint32_t mask = 1;

    while (in != end) {
        if (mask == 1u) {
            if ((size_t)(end - in) < 2)
                return NFS_DECOMP_TRUNCATED;
            mask = (uint32_t)in[0] | ((uint32_t)in[1] << 8) | 0x10000u;
            in += 2;
        }
        unsigned group = ((size_t)(end - in) >= 0x20u) ? 16u : 1u;
        for (unsigned i = 0; i < group; ++i) {
            if (mask & 1u) {
                if ((size_t)(end - in) < 2)
                    return NFS_DECOMP_TRUNCATED;
                uint8_t b0 = in[0], b1 = in[1];
                in += 2;
                uint32_t offset = (((uint32_t)b0 & 0xF0u) << 4) | (uint32_t)b1;
                uint32_t len = 3u + ((uint32_t)b0 & 0x0Fu);
                size_t written = (size_t)(out - dst);
                if (offset == 0 || offset > written)
                    return NFS_DECOMP_BAD_STREAM;
                if (len > (size_t)(out_end - out))
                    return NFS_DECOMP_OUTPUT_TOO_SMALL;
                const uint8_t *match = out - offset;
                if (offset >= len) {
                    memcpy(out, match, len);
                } else if (offset == 1u) {
                    memset(out, match[0], len);
                } else {
                    for (uint32_t k = 0; k < len; ++k)
                        out[k] = match[k];
                }
                out += len;
            } else {
                if (in >= end)
                    return NFS_DECOMP_TRUNCATED;
                if (out >= out_end)
                    return NFS_DECOMP_OUTPUT_TOO_SMALL;
                *out++ = *in++;
            }
            mask >>= 1;
        }
    }
    *out_size = (size_t)(out - dst);
    return NFS_DECOMP_OK;
}

nfs_decompress_status nfs_decode_raww(const uint8_t *src, size_t src_size, uint8_t *dst,
                                      size_t dst_capacity, size_t *out_size) {
    size_t ignored = 0;
    if (!out_size)
        out_size = &ignored;
    *out_size = 0;
    if (!src || !dst || src_size < NFS_DECOMP_HEADER_SIZE)
        return NFS_DECOMP_BAD_HEADER;
    if (read_le32(src) != NFS_DECOMP_MAGIC_RAWW || src[4] != 1u)
        return NFS_DECOMP_BAD_HEADER;
    uint32_t size = read_le32(src + 8);
    if ((size_t)size > src_size - NFS_DECOMP_HEADER_SIZE)
        return NFS_DECOMP_TRUNCATED;
    if ((size_t)size > dst_capacity)
        return NFS_DECOMP_OUTPUT_TOO_SMALL;
    if (size)
        memcpy(dst, src + NFS_DECOMP_HEADER_SIZE, size);
    *out_size = size;
    return NFS_DECOMP_OK;
}

nfs_decompress_status nfs_decompress_buffer(const uint8_t *src, size_t src_size, uint8_t *dst,
                                            size_t dst_capacity,
                                            nfs_decompress_format *out_format,
                                            size_t *out_size) {
    if (out_format)
        *out_format = NFS_DECOMP_FORMAT_NONE;
    if (out_size)
        *out_size = 0;
    nfs_decompress_format format = nfs_decompress_peek(src, src_size);
    if (out_format)
        *out_format = format;
    switch (format) {
    case NFS_DECOMP_FORMAT_JDLZ:
        return nfs_decode_jdlz(src, src_size, dst, dst_capacity, out_size);
    case NFS_DECOMP_FORMAT_COMP:
        return nfs_decode_comp(src, src_size, dst, dst_capacity, out_size);
    case NFS_DECOMP_FORMAT_RAWW:
        return nfs_decode_raww(src, src_size, dst, dst_capacity, out_size);
    case NFS_DECOMP_FORMAT_HUFF:
        return NFS_DECOMP_UNSUPPORTED;
    default:
        return NFS_DECOMP_BAD_HEADER;
    }
}
