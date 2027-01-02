// SPDX-License-Identifier: MIT
// Standalone tests for the pure JDLZ/COMP/RAWW decoders (no game assets).
#include "decompress.h"

#include <cstdint>
#include <cstdio>
#include <cstring>
#include <initializer_list>
#include <vector>

#define CHECK(cond)                                                                                \
    do {                                                                                           \
        if (!(cond)) {                                                                             \
            std::fprintf(stderr, "check failed at line %d: %s\n", __LINE__, #cond);                \
            return 1;                                                                              \
        }                                                                                          \
    } while (0)

static void put_le16(std::vector<uint8_t> &buf, size_t off, uint16_t v) {
    buf[off] = (uint8_t)(v & 0xFFu);
    buf[off + 1] = (uint8_t)((v >> 8) & 0xFFu);
}

static void put_le32(std::vector<uint8_t> &buf, size_t off, uint32_t v) {
    buf[off] = (uint8_t)(v & 0xFFu);
    buf[off + 1] = (uint8_t)((v >> 8) & 0xFFu);
    buf[off + 2] = (uint8_t)((v >> 16) & 0xFFu);
    buf[off + 3] = (uint8_t)((v >> 24) & 0xFFu);
}

static std::vector<uint8_t> make_jdlz(uint32_t out_len, uint8_t flags1, uint8_t flags2,
                                      const std::vector<uint8_t> &payload) {
    std::vector<uint8_t> buf(NFS_DECOMP_JDLZ_HEADER_SIZE, 0);
    std::memcpy(buf.data(), "JDLZ", 4);
    buf[4] = 2;
    put_le32(buf, 8, out_len);
    put_le32(buf, 12, (uint32_t)(NFS_DECOMP_JDLZ_HEADER_SIZE + payload.size()));
    buf[0x10] = flags1;
    buf[0x11] = flags2;
    buf.insert(buf.end(), payload.begin(), payload.end());
    return buf;
}

static std::vector<uint8_t> make_jdlz(uint32_t out_len, uint8_t flags1, uint8_t flags2,
                                      std::initializer_list<uint8_t> payload) {
    return make_jdlz(out_len, flags1, flags2, std::vector<uint8_t>(payload));
}

static std::vector<uint8_t> make_comp(uint8_t version, uint16_t flags, uint32_t out_field,
                                      const std::vector<uint8_t> &payload) {
    std::vector<uint8_t> buf(NFS_DECOMP_HEADER_SIZE, 0);
    std::memcpy(buf.data(), "COMP", 4);
    buf[4] = version;
    put_le16(buf, 6, flags);
    put_le32(buf, 8, out_field);
    put_le32(buf, 12, (uint32_t)(NFS_DECOMP_HEADER_SIZE + payload.size()));
    buf.insert(buf.end(), payload.begin(), payload.end());
    return buf;
}

static std::vector<uint8_t> make_comp(uint8_t version, uint16_t flags, uint32_t out_field,
                                      std::initializer_list<uint8_t> payload) {
    return make_comp(version, flags, out_field, std::vector<uint8_t>(payload));
}

static std::vector<uint8_t> make_raww(uint8_t version, uint32_t size,
                                      const std::vector<uint8_t> &payload) {
    std::vector<uint8_t> buf(NFS_DECOMP_HEADER_SIZE, 0);
    std::memcpy(buf.data(), "RAWW", 4);
    buf[4] = version;
    put_le32(buf, 8, size);
    put_le32(buf, 12, (uint32_t)payload.size());
    buf.insert(buf.end(), payload.begin(), payload.end());
    return buf;
}

static int test_jdlz() {
    std::vector<uint8_t> dst;

    // Literals only. Bytes after comp_len are ignored, out_size may be NULL.
    {
        auto src = make_jdlz(3, 0x00, 0x00, {'A', 'B', 'C'});
        src.push_back(0xEE);
        dst.assign(3, 0);
        size_t out_size = 123;
        CHECK(nfs_decode_jdlz(src.data(), src.size(), dst.data(), dst.size(), &out_size) ==
              NFS_DECOMP_OK);
        CHECK(out_size == 3);
        CHECK(std::memcmp(dst.data(), "ABC", 3) == 0);
        dst.assign(3, 0);
        CHECK(nfs_decode_jdlz(src.data(), src.size(), dst.data(), dst.size(), nullptr) ==
              NFS_DECOMP_OK);
        CHECK(std::memcmp(dst.data(), "ABC", 3) == 0);
    }

    // Mode A backref with offset 1 (run of a repeated byte).
    {
        auto src = make_jdlz(6, 0x02, 0x01, {0x41, 0x00, 0x02});
        dst.assign(6, 0);
        size_t out_size = 0;
        CHECK(nfs_decode_jdlz(src.data(), src.size(), dst.data(), dst.size(), &out_size) ==
              NFS_DECOMP_OK);
        CHECK(out_size == 6);
        for (size_t i = 0; i < dst.size(); ++i)
            CHECK(dst[i] == 'A');
    }

    // Mode A backref with offset 3 and length 6 (overlapping copy).
    {
        auto src = make_jdlz(9, 0x08, 0x01, {'A', 'B', 'C', 0x02, 0x03});
        dst.assign(9, 0);
        size_t out_size = 0;
        CHECK(nfs_decode_jdlz(src.data(), src.size(), dst.data(), dst.size(), &out_size) ==
              NFS_DECOMP_OK);
        CHECK(out_size == 9);
        CHECK(std::memcmp(dst.data(), "ABCABCABC", 9) == 0);
    }

    // Mode A backref with offset 2 and length 5 (overlapping, offset > 1).
    {
        auto src = make_jdlz(7, 0x04, 0x01, {'A', 'B', 0x01, 0x02});
        dst.assign(7, 0);
        size_t out_size = 0;
        CHECK(nfs_decode_jdlz(src.data(), src.size(), dst.data(), dst.size(), &out_size) ==
              NFS_DECOMP_OK);
        CHECK(out_size == 7);
        CHECK(std::memcmp(dst.data(), "ABABABA", 7) == 0);
    }

    // Mode A backref with offset >= length (memcpy path) after a flag reload.
    {
        auto src = make_jdlz(13, 0x00, 0x01,
                             {'0', '1', '2', '3', '4', '5', '6', '7', 0x04, '8', '9', 0x07, 0x00});
        dst.assign(13, 0);
        size_t out_size = 0;
        CHECK(nfs_decode_jdlz(src.data(), src.size(), dst.data(), dst.size(), &out_size) ==
              NFS_DECOMP_OK);
        CHECK(out_size == 13);
        CHECK(std::memcmp(dst.data(), "0123456789234", 13) == 0);
    }

    // Mode B backref (offset = 0x11, length 3) with two flag reloads.
    {
        const uint8_t lits[17] = {'0', '1', '2', '3', '4', '5', '6', '7', '8',
                                  '9', 'A', 'B', 'C', 'D', 'E', 'F', 'G'};
        std::vector<uint8_t> payload(lits, lits + 8);
        payload.push_back(0x00); // reload for tokens 8..15: all literals
        payload.insert(payload.end(), lits + 8, lits + 16);
        payload.push_back(0x02); // reload for tokens 16..: literal then backref
        payload.push_back('G');
        payload.push_back(0x00); // mode B: offset 0x11
        payload.push_back(0x00); // length 3
        auto src = make_jdlz(20, 0x00, 0x00, payload);
        dst.assign(20, 0);
        size_t out_size = 0;
        CHECK(nfs_decode_jdlz(src.data(), src.size(), dst.data(), dst.size(), &out_size) ==
              NFS_DECOMP_OK);
        CHECK(out_size == 20);
        CHECK(std::memcmp(dst.data(), "0123456789ABCDEFG012", 20) == 0);
    }

    return 0;
}

static int test_jdlz_errors() {
    std::vector<uint8_t> dst(16, 0);

    {
        auto valid = make_jdlz(3, 0x00, 0x00, {'A', 'B', 'C'});
        size_t out_size = 99;
        CHECK(nfs_decode_jdlz(nullptr, valid.size(), dst.data(), dst.size(), &out_size) ==
              NFS_DECOMP_BAD_HEADER);
        CHECK(out_size == 0);
        CHECK(nfs_decode_jdlz(valid.data(), valid.size(), nullptr, dst.size(), &out_size) ==
              NFS_DECOMP_BAD_HEADER);
        CHECK(nfs_decode_jdlz(valid.data(), 0x11, dst.data(), dst.size(), &out_size) ==
              NFS_DECOMP_BAD_HEADER);

        auto bad_magic = valid;
        bad_magic[0] = 'X';
        CHECK(nfs_decode_jdlz(bad_magic.data(), bad_magic.size(), dst.data(), dst.size(),
                              &out_size) == NFS_DECOMP_BAD_HEADER);

        auto bad_version = valid;
        bad_version[4] = 1;
        CHECK(nfs_decode_jdlz(bad_version.data(), bad_version.size(), dst.data(), dst.size(),
                              &out_size) == NFS_DECOMP_BAD_HEADER);

        auto bad_len = valid;
        put_le32(bad_len, 12, 0x11);
        CHECK(nfs_decode_jdlz(bad_len.data(), bad_len.size(), dst.data(), dst.size(), &out_size) ==
              NFS_DECOMP_BAD_HEADER);

        auto truncated = valid;
        put_le32(truncated, 12, (uint32_t)truncated.size() + 1);
        CHECK(nfs_decode_jdlz(truncated.data(), truncated.size(), dst.data(), dst.size(),
                              &out_size) == NFS_DECOMP_TRUNCATED);

        auto too_small = make_jdlz(4, 0x00, 0x00, {1, 2, 3, 4});
        out_size = 77;
        CHECK(nfs_decode_jdlz(too_small.data(), too_small.size(), dst.data(), 3, &out_size) ==
              NFS_DECOMP_OUTPUT_TOO_SMALL);
        CHECK(out_size == 0);
    }

    // No payload while output_size asks for one byte: output not filled.
    {
        auto src = make_jdlz(1, 0x00, 0x00, {});
        size_t out_size = 0;
        CHECK(nfs_decode_jdlz(src.data(), src.size(), dst.data(), dst.size(), &out_size) ==
              NFS_DECOMP_TRUNCATED);
    }

    // Backref at the start references bytes before the output start.
    {
        auto src = make_jdlz(5, 0x01, 0x01, {0x00, 0x02});
        size_t out_size = 0;
        CHECK(nfs_decode_jdlz(src.data(), src.size(), dst.data(), dst.size(), &out_size) ==
              NFS_DECOMP_BAD_STREAM);
    }

    // Backref payload missing its second byte.
    {
        auto src = make_jdlz(5, 0x01, 0x01, {0x00});
        size_t out_size = 0;
        CHECK(nfs_decode_jdlz(src.data(), src.size(), dst.data(), dst.size(), &out_size) ==
              NFS_DECOMP_TRUNCATED);
    }

    // Eight literals exhaust the flag byte but the stream ends before reload.
    {
        auto src = make_jdlz(9, 0x00, 0x00, {'A', 'B', 'C', 'D', 'E', 'F', 'G', 'H'});
        size_t out_size = 0;
        CHECK(nfs_decode_jdlz(src.data(), src.size(), dst.data(), dst.size(), &out_size) ==
              NFS_DECOMP_TRUNCATED);
    }

    // Backref writes past the output capacity.
    {
        auto src = make_jdlz(3, 0x02, 0x01, {'A', 0x00, 0x02});
        size_t out_size = 0;
        CHECK(nfs_decode_jdlz(src.data(), src.size(), dst.data(), dst.size(), &out_size) ==
              NFS_DECOMP_OUTPUT_TOO_SMALL);
    }

    return 0;
}

static int test_comp() {
    std::vector<uint8_t> dst;

    // Stored mode (word at +6 == 1); version and +8 are not checked.
    {
        auto src = make_comp(0x55, 1, 0xDEADBEEFu, {'x', 'y', 'z'});
        dst.assign(4, 0xCC);
        size_t out_size = 0;
        CHECK(nfs_decode_comp(src.data(), src.size(), dst.data(), dst.size(), &out_size) ==
              NFS_DECOMP_OK);
        CHECK(out_size == 3);
        CHECK(std::memcmp(dst.data(), "xyz", 3) == 0);
        CHECK(dst[3] == 0xCC);
    }

    // Stored mode with an empty payload.
    {
        auto src = make_comp(0, 1, 0, {});
        uint8_t dummy = 0;
        size_t out_size = 9;
        CHECK(nfs_decode_comp(src.data(), src.size(), &dummy, 0, &out_size) == NFS_DECOMP_OK);
        CHECK(out_size == 0);
    }

    // Compressed payload: two literals + one backref repeating them.
    {
        auto src = make_comp(0, 0, 0, {0x04, 0x00, 'A', 'B', 0x03, 0x02});
        dst.assign(8, 0);
        size_t out_size = 0;
        CHECK(nfs_decode_comp(src.data(), src.size(), dst.data(), dst.size(), &out_size) ==
              NFS_DECOMP_OK);
        CHECK(out_size == 8);
        CHECK(std::memcmp(dst.data(), "ABABABAB", 8) == 0);
    }

    // 32 literals: exercises the 16-token group and mask reload.
    {
        std::vector<uint8_t> payload;
        payload.push_back(0x00);
        payload.push_back(0x00);
        for (int i = 0; i < 16; ++i)
            payload.push_back((uint8_t)(0x40 + i));
        payload.push_back(0x00);
        payload.push_back(0x00);
        for (int i = 0; i < 16; ++i)
            payload.push_back((uint8_t)(0x80 + i));
        auto src = make_comp(1, 0, 32, payload);
        dst.assign(32, 0);
        size_t out_size = 0;
        CHECK(nfs_decode_comp(src.data(), src.size(), dst.data(), dst.size(), &out_size) ==
              NFS_DECOMP_OK);
        CHECK(out_size == 32);
        for (int i = 0; i < 16; ++i) {
            CHECK(dst[(size_t)i] == (uint8_t)(0x40 + i));
            CHECK(dst[(size_t)(16 + i)] == (uint8_t)(0x80 + i));
        }
        // out_size may be NULL.
        dst.assign(32, 0);
        CHECK(nfs_decode_comp(src.data(), src.size(), dst.data(), dst.size(), nullptr) ==
              NFS_DECOMP_OK);
    }

    // Empty compressed payload returns zero bytes.
    {
        auto src = make_comp(0, 0, 123, {});
        uint8_t dummy = 0;
        size_t out_size = 9;
        CHECK(nfs_decode_comp(src.data(), src.size(), &dummy, 0, &out_size) == NFS_DECOMP_OK);
        CHECK(out_size == 0);
    }

    return 0;
}

static int test_comp_errors() {
    uint8_t buf[16] = {0};

    {
        auto valid = make_comp(0, 1, 0, {'a'});
        size_t out_size = 55;
        CHECK(nfs_decode_comp(nullptr, valid.size(), buf, sizeof(buf), &out_size) ==
              NFS_DECOMP_BAD_HEADER);
        CHECK(out_size == 0);
        CHECK(nfs_decode_comp(valid.data(), valid.size(), nullptr, sizeof(buf), &out_size) ==
              NFS_DECOMP_BAD_HEADER);
        CHECK(nfs_decode_comp(valid.data(), NFS_DECOMP_HEADER_SIZE - 1, buf, sizeof(buf),
                              &out_size) == NFS_DECOMP_BAD_HEADER);

        auto bad_magic = valid;
        bad_magic[0] = 'X';
        CHECK(nfs_decode_comp(bad_magic.data(), bad_magic.size(), buf, sizeof(buf), &out_size) ==
              NFS_DECOMP_BAD_HEADER);

        auto bad_len = valid;
        put_le32(bad_len, 12, NFS_DECOMP_HEADER_SIZE - 1);
        CHECK(nfs_decode_comp(bad_len.data(), bad_len.size(), buf, sizeof(buf), &out_size) ==
              NFS_DECOMP_BAD_HEADER);

        auto truncated = valid;
        put_le32(truncated, 12, (uint32_t)truncated.size() + 1);
        CHECK(nfs_decode_comp(truncated.data(), truncated.size(), buf, sizeof(buf), &out_size) ==
              NFS_DECOMP_TRUNCATED);

        auto stored_too_small = make_comp(0, 1, 0, {'a', 'b', 'c'});
        CHECK(nfs_decode_comp(stored_too_small.data(), stored_too_small.size(), buf, 2,
                              &out_size) == NFS_DECOMP_OUTPUT_TOO_SMALL);
    }

    // Compressed payload too short for a mask word.
    {
        auto src = make_comp(0, 0, 0, {0x00});
        size_t out_size = 0;
        CHECK(nfs_decode_comp(src.data(), src.size(), buf, sizeof(buf), &out_size) ==
              NFS_DECOMP_TRUNCATED);
    }

    // Mask selects a backref but no token bytes remain.
    {
        auto src = make_comp(0, 0, 0, {0x01, 0x00});
        size_t out_size = 0;
        CHECK(nfs_decode_comp(src.data(), src.size(), buf, sizeof(buf), &out_size) ==
              NFS_DECOMP_TRUNCATED);
    }

    // Backref with offset 0.
    {
        auto src = make_comp(0, 0, 0, {0x01, 0x00, 0x00, 0x00});
        size_t out_size = 0;
        CHECK(nfs_decode_comp(src.data(), src.size(), buf, sizeof(buf), &out_size) ==
              NFS_DECOMP_BAD_STREAM);
    }

    // Backref referencing before the start of the output.
    {
        auto src = make_comp(0, 0, 0, {0x01, 0x00, 0x00, 0x01});
        size_t out_size = 0;
        CHECK(nfs_decode_comp(src.data(), src.size(), buf, sizeof(buf), &out_size) ==
              NFS_DECOMP_BAD_STREAM);
    }

    // Literal with zero destination capacity.
    {
        auto src = make_comp(0, 0, 0, {0x00, 0x00, 'A'});
        size_t out_size = 0;
        CHECK(nfs_decode_comp(src.data(), src.size(), buf, 0, &out_size) ==
              NFS_DECOMP_OUTPUT_TOO_SMALL);
    }

    // Backref writes past the destination capacity.
    {
        auto src = make_comp(0, 0, 0, {0x02, 0x00, 'A', 0x00, 0x01});
        size_t out_size = 0;
        CHECK(nfs_decode_comp(src.data(), src.size(), buf, 3, &out_size) ==
              NFS_DECOMP_OUTPUT_TOO_SMALL);
    }

    return 0;
}

static int test_raww() {
    std::vector<uint8_t> dst;
    {
        auto src = make_raww(1, 5, {'h', 'e', 'l', 'l', 'o'});
        src.push_back(0xAA); // bytes after the declared payload are ignored
        dst.assign(6, 0xCC);
        size_t out_size = 0;
        CHECK(nfs_decode_raww(src.data(), src.size(), dst.data(), 5, &out_size) == NFS_DECOMP_OK);
        CHECK(out_size == 5);
        CHECK(std::memcmp(dst.data(), "hello", 5) == 0);
        CHECK(dst[5] == 0xCC);

        // out_size may be NULL.
        dst.assign(5, 0);
        CHECK(nfs_decode_raww(src.data(), src.size(), dst.data(), 5, nullptr) == NFS_DECOMP_OK);
        CHECK(std::memcmp(dst.data(), "hello", 5) == 0);
    }

    // Zero-sized payload.
    {
        auto src = make_raww(1, 0, {});
        uint8_t dummy = 0;
        size_t out_size = 7;
        CHECK(nfs_decode_raww(src.data(), src.size(), &dummy, 0, &out_size) == NFS_DECOMP_OK);
        CHECK(out_size == 0);
    }

    // Error cases.
    {
        auto valid = make_raww(1, 5, {'h', 'e', 'l', 'l', 'o'});
        uint8_t buf[8] = {0};
        size_t out_size = 44;
        CHECK(nfs_decode_raww(nullptr, valid.size(), buf, sizeof(buf), &out_size) ==
              NFS_DECOMP_BAD_HEADER);
        CHECK(out_size == 0);
        CHECK(nfs_decode_raww(valid.data(), valid.size(), nullptr, sizeof(buf), &out_size) ==
              NFS_DECOMP_BAD_HEADER);
        CHECK(nfs_decode_raww(valid.data(), NFS_DECOMP_HEADER_SIZE - 1, buf, sizeof(buf),
                              &out_size) == NFS_DECOMP_BAD_HEADER);

        auto bad_magic = valid;
        bad_magic[0] = 'X';
        CHECK(nfs_decode_raww(bad_magic.data(), bad_magic.size(), buf, sizeof(buf), &out_size) ==
              NFS_DECOMP_BAD_HEADER);

        auto bad_version = valid;
        bad_version[4] = 2;
        CHECK(nfs_decode_raww(bad_version.data(), bad_version.size(), buf, sizeof(buf),
                              &out_size) == NFS_DECOMP_BAD_HEADER);

        auto truncated = make_raww(1, 6, {'h', 'e', 'l', 'l', 'o'});
        CHECK(nfs_decode_raww(truncated.data(), truncated.size(), buf, sizeof(buf), &out_size) ==
              NFS_DECOMP_TRUNCATED);

        auto too_small = make_raww(1, 5, {'h', 'e', 'l', 'l', 'o'});
        CHECK(nfs_decode_raww(too_small.data(), too_small.size(), buf, 4, &out_size) ==
              NFS_DECOMP_OUTPUT_TOO_SMALL);
    }

    return 0;
}

static std::vector<uint8_t> make_header(const char magic[4], uint8_t version, uint16_t flags,
                                        uint32_t out_field, uint32_t stored_field) {
    std::vector<uint8_t> buf(NFS_DECOMP_HEADER_SIZE, 0);
    std::memcpy(buf.data(), magic, 4);
    buf[4] = version;
    put_le16(buf, 6, flags);
    put_le32(buf, 8, out_field);
    put_le32(buf, 12, stored_field);
    return buf;
}

static int test_header_and_dispatch() {
    // peek()
    {
        CHECK(nfs_decompress_peek(nullptr, 16) == NFS_DECOMP_FORMAT_NONE);
        std::vector<uint8_t> tiny(3, 0);
        CHECK(nfs_decompress_peek(tiny.data(), tiny.size()) == NFS_DECOMP_FORMAT_NONE);
        CHECK(nfs_decompress_peek(reinterpret_cast<const uint8_t *>("JDLZ"), 4) ==
              NFS_DECOMP_FORMAT_JDLZ);
        CHECK(nfs_decompress_peek(reinterpret_cast<const uint8_t *>("COMP"), 4) ==
              NFS_DECOMP_FORMAT_COMP);
        CHECK(nfs_decompress_peek(reinterpret_cast<const uint8_t *>("RAWW"), 4) ==
              NFS_DECOMP_FORMAT_RAWW);
        CHECK(nfs_decompress_peek(reinterpret_cast<const uint8_t *>("HUFF"), 4) ==
              NFS_DECOMP_FORMAT_HUFF);
        CHECK(nfs_decompress_peek(reinterpret_cast<const uint8_t *>("NOPE"), 4) ==
              NFS_DECOMP_FORMAT_NONE);
    }

    // parse_header() happy paths and field decoding.
    {
        auto jdlz = make_header("JDLZ", 2, 0x1234, 0x11223344, 0x55667788);
        jdlz.resize(NFS_DECOMP_JDLZ_HEADER_SIZE, 0);
        nfs_decompress_header hdr;
        CHECK(nfs_decompress_parse_header(jdlz.data(), jdlz.size(), &hdr) == NFS_DECOMP_OK);
        CHECK(hdr.format == NFS_DECOMP_FORMAT_JDLZ);
        CHECK(hdr.version == 2);
        CHECK(hdr.flags == 0x1234);
        CHECK(hdr.output_size == 0x11223344u);
        CHECK(hdr.stored_size == 0x55667788u);
        CHECK(nfs_decompress_parse_header(jdlz.data(), jdlz.size(), nullptr) == NFS_DECOMP_OK);

        auto comp = make_header("COMP", 0x77, 1, 0xCAFEBABE, 0x01020304);
        CHECK(nfs_decompress_parse_header(comp.data(), comp.size(), &hdr) == NFS_DECOMP_OK);
        CHECK(hdr.format == NFS_DECOMP_FORMAT_COMP);
        CHECK(hdr.version == 0x77);
        CHECK(hdr.flags == 1);
        CHECK(hdr.output_size == 0xCAFEBABEu);
        CHECK(hdr.stored_size == 0x01020304u);

        auto raww = make_header("RAWW", 1, 0, 0x10, 0x20);
        CHECK(nfs_decompress_parse_header(raww.data(), raww.size(), &hdr) == NFS_DECOMP_OK);
        CHECK(hdr.format == NFS_DECOMP_FORMAT_RAWW);
        CHECK(hdr.version == 1);

        auto huff = make_header("HUFF", 1, 0, 0x30, 0x40);
        CHECK(nfs_decompress_parse_header(huff.data(), huff.size(), &hdr) == NFS_DECOMP_OK);
        CHECK(hdr.format == NFS_DECOMP_FORMAT_HUFF);
    }

    // parse_header() error paths.
    {
        nfs_decompress_header hdr;
        std::memset(&hdr, 0xAA, sizeof hdr);
        auto jdlz_short = make_header("JDLZ", 2, 0, 0, 0);
        CHECK(nfs_decompress_parse_header(jdlz_short.data(), jdlz_short.size(), &hdr) ==
              NFS_DECOMP_TRUNCATED);
        CHECK(hdr.format == NFS_DECOMP_FORMAT_NONE);

        auto jdlz_badver = make_header("JDLZ", 1, 0, 0, 0);
        jdlz_badver.resize(NFS_DECOMP_JDLZ_HEADER_SIZE, 0);
        CHECK(nfs_decompress_parse_header(jdlz_badver.data(), jdlz_badver.size(), &hdr) ==
              NFS_DECOMP_BAD_HEADER);
        CHECK(hdr.format == NFS_DECOMP_FORMAT_NONE);

        auto raww_badver = make_header("RAWW", 2, 0, 0, 0);
        CHECK(nfs_decompress_parse_header(raww_badver.data(), raww_badver.size(), &hdr) ==
              NFS_DECOMP_BAD_HEADER);

        auto huff_badver = make_header("HUFF", 2, 0, 0, 0);
        CHECK(nfs_decompress_parse_header(huff_badver.data(), huff_badver.size(), &hdr) ==
              NFS_DECOMP_BAD_HEADER);

        auto unknown = make_header("NOPE", 1, 0, 0, 0);
        CHECK(nfs_decompress_parse_header(unknown.data(), unknown.size(), &hdr) ==
              NFS_DECOMP_BAD_HEADER);
        CHECK(nfs_decompress_parse_header(nullptr, 16, &hdr) == NFS_DECOMP_BAD_HEADER);
        CHECK(nfs_decompress_parse_header(unknown.data(), 8, &hdr) == NFS_DECOMP_BAD_HEADER);
    }

    // Dispatcher: each supported container, HUFF unsupported, unknown format.
    {
        uint8_t dst[32] = {0};
        nfs_decompress_format fmt = NFS_DECOMP_FORMAT_HUFF;
        size_t out_size = 99;

        auto jdlz = make_jdlz(3, 0, 0, {'A', 'B', 'C'});
        CHECK(nfs_decompress_buffer(jdlz.data(), jdlz.size(), dst, sizeof dst, &fmt,
                                    &out_size) == NFS_DECOMP_OK);
        CHECK(fmt == NFS_DECOMP_FORMAT_JDLZ);
        CHECK(out_size == 3);
        CHECK(std::memcmp(dst, "ABC", 3) == 0);

        auto comp = make_comp(0, 1, 0, {'x', 'y', 'z'});
        CHECK(nfs_decompress_buffer(comp.data(), comp.size(), dst, sizeof dst, &fmt,
                                    &out_size) == NFS_DECOMP_OK);
        CHECK(fmt == NFS_DECOMP_FORMAT_COMP);
        CHECK(out_size == 3);
        CHECK(std::memcmp(dst, "xyz", 3) == 0);

        auto raww = make_raww(1, 3, {'1', '2', '3'});
        CHECK(nfs_decompress_buffer(raww.data(), raww.size(), dst, sizeof dst, &fmt,
                                    &out_size) == NFS_DECOMP_OK);
        CHECK(fmt == NFS_DECOMP_FORMAT_RAWW);
        CHECK(out_size == 3);
        CHECK(std::memcmp(dst, "123", 3) == 0);

        // Dispatch accepts NULL optional out pointers.
        std::memset(dst, 0, sizeof dst);
        CHECK(nfs_decompress_buffer(raww.data(), raww.size(), dst, sizeof dst, nullptr,
                                    nullptr) == NFS_DECOMP_OK);
        CHECK(std::memcmp(dst, "123", 3) == 0);

        auto huff = make_header("HUFF", 1, 0, 8, 4);
        out_size = 7;
        CHECK(nfs_decompress_buffer(huff.data(), huff.size(), dst, sizeof dst, &fmt,
                                    &out_size) == NFS_DECOMP_UNSUPPORTED);
        CHECK(fmt == NFS_DECOMP_FORMAT_HUFF);
        CHECK(out_size == 0);

        auto unknown = make_header("NOPE", 1, 0, 0, 0);
        out_size = 7;
        CHECK(nfs_decompress_buffer(unknown.data(), unknown.size(), dst, sizeof dst, &fmt,
                                    &out_size) == NFS_DECOMP_BAD_HEADER);
        CHECK(fmt == NFS_DECOMP_FORMAT_NONE);
        CHECK(out_size == 0);

        CHECK(nfs_decompress_buffer(nullptr, 0, dst, sizeof dst, &fmt, &out_size) ==
              NFS_DECOMP_BAD_HEADER);
        CHECK(fmt == NFS_DECOMP_FORMAT_NONE);

        auto small = make_jdlz(4, 0, 0, {'A', 'B', 'C', 'D'});
        CHECK(nfs_decompress_buffer(small.data(), small.size(), dst, 3, &fmt, &out_size) ==
              NFS_DECOMP_OUTPUT_TOO_SMALL);
        CHECK(fmt == NFS_DECOMP_FORMAT_JDLZ);
    }

    return 0;
}

int main() {
    if (test_jdlz())
        return 1;
    if (test_jdlz_errors())
        return 2;
    if (test_comp())
        return 3;
    if (test_comp_errors())
        return 4;
    if (test_raww())
        return 5;
    if (test_header_and_dispatch())
        return 6;
    return 0;
}
