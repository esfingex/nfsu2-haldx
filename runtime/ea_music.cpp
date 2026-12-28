// SPDX-License-Identifier: MIT
#include "ea_music.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <map>
#include <string>
#include <vector>

#ifdef NFS_HAVE_MPG123
#include <mpg123.h>
#endif

namespace nfsu2 {
#ifdef NFS_HAVE_MPG123
namespace {

constexpr size_t kMaxFrames = 50'000'000;
constexpr int kSongCount = 27;

uint16_t be16(const uint8_t* p) {
    return uint16_t(uint16_t(p[0]) << 8) | p[1];
}
uint32_t be32(const uint8_t* p) {
    return (uint32_t(p[0]) << 24) | (uint32_t(p[1]) << 16) | (uint32_t(p[2]) << 8) | p[3];
}
uint32_t le32(const uint8_t* p) {
    return uint32_t(p[0]) | (uint32_t(p[1]) << 8) | (uint32_t(p[2]) << 16) | (uint32_t(p[3]) << 24);
}
uint16_t le16(const uint8_t* p) {
    return uint16_t(p[0]) | (uint16_t(p[1]) << 8);
}

std::string lowerCopy(std::string value) {
    for (char& c : value)
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return value;
}

struct VivEntry {
    uint64_t offset = 0;
    uint64_t size = 0;
};

bool readBig4Directory(const std::filesystem::path& viv,
                       std::map<std::string, VivEntry>& entries, std::string& error) {
    std::ifstream file(viv, std::ios::binary);
    if (!file) {
        error = "cannot open SDATA/sdat.viv";
        return false;
    }
    uint8_t header[16]{};
    if (!file.read(reinterpret_cast<char*>(header), sizeof(header)) ||
        std::memcmp(header, "BIG4", 4) != 0) {
        error = "sdat.viv is not a BIG4 archive";
        return false;
    }
    const uint32_t count = be32(header + 8);
    const uint32_t dirLength = be32(header + 12);
    if (count > 4096 || dirLength < 16 || dirLength > 4u * 1024u * 1024u) {
        error = "invalid BIG4 directory";
        return false;
    }
    std::vector<uint8_t> dir(dirLength - 16);
    if (!file.read(reinterpret_cast<char*>(dir.data()), std::streamsize(dir.size()))) {
        error = "truncated BIG4 directory";
        return false;
    }
    size_t pos = 0;
    for (uint32_t i = 0; i < count; ++i) {
        if (pos + 8 > dir.size()) {
            error = "truncated BIG4 entry";
            return false;
        }
        VivEntry entry;
        entry.offset = be32(dir.data() + pos);
        entry.size = be32(dir.data() + pos + 4);
        pos += 8;
        const size_t end = [&] {
            for (size_t p = pos; p < dir.size(); ++p)
                if (dir[p] == 0)
                    return p;
            return dir.size();
        }();
        if (end == dir.size() && (end == pos || dir[end - 1] != 0)) {
            error = "unterminated BIG4 name";
            return false;
        }
        const std::string name(reinterpret_cast<const char*>(dir.data() + pos), end - pos);
        entries[lowerCopy(name)] = entry;
        pos = end + 1;
    }
    return true;
}

bool parseMpf(const std::vector<uint8_t>& b, std::array<int, kSongCount>& songStreams,
              std::vector<uint64_t>& streamOffsets, std::string& error) {
    if (b.size() < 0x40 || std::memcmp(b.data(), "xDFP", 4) != 0 || b[4] != 4) {
        error = "MusicSFx.mpf is not xDFP v4";
        return false;
    }
    const int eventCount = b[0x0f];
    const int nodeCount = int(le16(b.data() + 0x12));
    if (eventCount <= 0 || eventCount > 96 || nodeCount <= 0 || nodeCount > 4096 ||
        0x20 + size_t(nodeCount) * 2 > b.size()) {
        error = "invalid MusicSFx.mpf header";
        return false;
    }
    int tableStart = -1;
    for (size_t p = 0x20; p + 8 <= b.size(); p += 4) {
        if (le32(b.data() + p) * 4 == uint32_t(p + 8) &&
            le32(b.data() + p + 4) * 4 == uint32_t(b.size())) {
            tableStart = int(p + 8);
            break;
        }
    }
    if (tableStart < 0) {
        error = "MusicSFx.mpf sample table not found";
        return false;
    }
    const size_t streamCount = (b.size() - size_t(tableStart)) / 8;
    if (streamCount == 0 || streamCount > 256) {
        error = "invalid MusicSFx.mpf stream count";
        return false;
    }
    streamOffsets.resize(streamCount);
    for (size_t i = 0; i < streamCount; ++i)
        streamOffsets[i] = uint64_t(le32(b.data() + tableStart + i * 8)) * 0x80u;
    const size_t lastNode = size_t(le16(b.data() + 0x20 + (nodeCount - 1) * 2)) * 4;
    const size_t eventTable = lastNode + 0x14;
    if (eventTable > b.size()) {
        error = "MusicSFx.mpf event table out of range";
        return false;
    }
    auto eventStream = [&](int event) -> int {
        if (event < 0 || event >= eventCount || eventTable + size_t(event) * 2 + 2 > b.size())
            return -1;
        const size_t eventOffset = size_t(le16(b.data() + eventTable + size_t(event) * 2)) * 4;
        if (eventOffset + 0x20 > b.size())
            return -1;
        int node = int(le16(b.data() + eventOffset + 0x1c));
        for (int step = 0; step < 8 && node >= 0 && node < nodeCount; ++step) {
            const size_t no = size_t(le16(b.data() + 0x20 + size_t(node) * 2)) * 4;
            if (no + 0x14 > b.size())
                break;
            if (b[no + 7] == 4) {
                const int index = int(le16(b.data() + no)) - 1;
                if (index >= 0 && size_t(index) < streamCount)
                    return index;
                break;
            }
            if (b[no + 0x11] != 0x7f)
                break;
            node = b[no + 0x12];
        }
        return -1;
    };
    for (int song = 0; song < kSongCount; ++song)
        songStreams[song] = eventStream(song);
    return true;
}

struct BitReader {
    const uint8_t* data = nullptr;
    size_t size = 0;
    size_t bit = 0;
    size_t bitsRemaining() const { return size * 8 > bit ? size * 8 - bit : 0; }
    bool read(int count, uint32_t& value) {
        if (count < 0 || count > 32 || size_t(count) > bitsRemaining())
            return false;
        value = 0;
        for (int i = 0; i < count; ++i, ++bit) {
            value = (value << 1) | ((data[bit >> 3] >> (7 - (bit & 7))) & 1u);
        }
        return true;
    }
    bool skip(size_t count) {
        if (count > bitsRemaining())
            return false;
        bit += count;
        return true;
    }
    void alignByte() { bit = (bit + 7u) & ~size_t(7u); }
};

struct BitWriter {
    std::vector<uint8_t>& data;
    size_t bit = 0;
    BitWriter(std::vector<uint8_t>& bytes, size_t reserveBytes) : data(bytes) {
        data.assign(reserveBytes, 0);
    }
    void put(int count, uint32_t value) {
        for (int i = count - 1; i >= 0; --i, ++bit) {
            if ((value >> i) & 1u) {
                if ((bit >> 3) < data.size())
                    data[bit >> 3] |= uint8_t(0x80u >> (bit & 7));
            }
        }
    }
    void putBits(const uint8_t* source, int bitCount, size_t sourceBitOffset = 0) {
        for (int i = 0; i < bitCount; ++i) {
            const size_t at = sourceBitOffset + size_t(i);
            put(1, (source[at >> 3] >> (7 - (at & 7))) & 1u);
        }
    }
    void alignByte() {
        while (bit & 7u)
            put(1, 0);
    }
};

struct Granule {
    uint32_t vidx = 0, sridx = 0, cmode = 0, mext = 0;
    uint32_t scfsi[2]{};
    uint32_t mds[2]{};
    uint32_t o1[2]{};
    uint32_t o2[2]{};
    uint32_t gran = 0;
    int ch = 0;
    bool mpeg1 = false;
    int rate = 0;
    uint8_t data[2048]{};
    int dataBits = 0;
};

bool parseCommon(BitReader& r, Granule& g) {
    uint32_t vidx = 0, sridx = 0, cmode = 0, mext = 0;
    if (!r.read(2, vidx) || !r.read(2, sridx) || !r.read(2, cmode) || !r.read(2, mext))
        return false;
    if (vidx == 0 && sridx == 0 && cmode == 0 && mext == 0)
        return false;
    static const int kRate[4][4] = {
        {11025, 12000, 8000, -1},
        {-1, -1, -1, -1},
        {22050, 24000, 16000, -1},
        {44100, 48000, 32000, -1},
    };
    if (kRate[vidx][sridx] < 0)
        return false;
    g.vidx = vidx;
    g.sridx = sridx;
    g.cmode = cmode;
    g.mext = mext;
    g.mpeg1 = vidx == 3;
    g.rate = kRate[vidx][sridx];
    g.ch = cmode == 3 ? 1 : 2;
    uint32_t gran = 0;
    if (!r.read(1, gran))
        return false;
    g.gran = gran;
    if (g.mpeg1 && gran == 1) {
        for (int c = 0; c < g.ch; ++c)
            if (!r.read(4, g.scfsi[c]))
                return false;
    }
    const int other2Bits = g.mpeg1 ? 15 : 19;
    int totalBits = 0;
    for (int c = 0; c < g.ch; ++c) {
        if (!r.read(12, g.mds[c]) || !r.read(32, g.o1[c]) || !r.read(other2Bits, g.o2[c]))
            return false;
        totalBits += int(g.mds[c]);
    }
    if (totalBits > int(sizeof(g.data)) * 8)
        return false;
    std::memset(g.data, 0, sizeof(g.data));
    for (int i = 0; i < totalBits; ++i) {
        uint32_t bit = 0;
        if (!r.read(1, bit))
            return false;
        if (bit)
            g.data[size_t(i) >> 3] |= uint8_t(0x80u >> (i & 7));
    }
    g.dataBits = totalBits;
    r.alignByte();
    return true;
}

bool rebuildMpegFrame(const Granule& g0, const Granule& g1, std::vector<uint8_t>& frame,
                      std::string& error) {
    if (!g0.mpeg1 || !g1.mpeg1 || g0.gran != 0 || g1.gran != 1 || g0.ch != g1.ch ||
        g0.vidx != g1.vidx || g0.sridx != g1.sridx || g0.cmode != g1.cmode ||
        g0.mext != g1.mext) {
        error = "unsupported EALayer3 granule pair";
        return false;
    }
    const int frameSize = 144 * 320000 / g0.rate;
    if (frameSize <= 0 || frameSize > 4096) {
        error = "invalid EALayer3 frame size";
        return false;
    }
    BitWriter w(frame, size_t(frameSize));
    w.put(11, 0x7ff);
    w.put(2, g0.vidx);
    w.put(2, 1);       // Layer III
    w.put(1, 1);       // no CRC
    w.put(4, 14);      // 320 kbps
    w.put(2, g0.sridx);
    w.put(1, 0);       // padding
    w.put(1, 0);       // private
    w.put(2, g0.cmode);
    w.put(2, g0.mext);
    w.put(1, 1);       // copyrighted
    w.put(1, 1);       // original
    w.put(2, 0);       // emphasis
    w.put(9, 0);       // main_data_begin
    w.put(g0.ch == 1 ? 5 : 3, 0); // private bits
    for (int c = 0; c < g1.ch; ++c)
        w.put(4, g1.scfsi[c]);
    for (int c = 0; c < g0.ch; ++c) {
        w.put(12, g0.mds[c]);
        w.put(32, g0.o1[c]);
        w.put(15, g0.o2[c]);
    }
    for (int c = 0; c < g1.ch; ++c) {
        w.put(12, g1.mds[c]);
        w.put(32, g1.o1[c]);
        w.put(15, g1.o2[c]);
    }
    w.putBits(g0.data, g0.dataBits);
    w.putBits(g1.data, g1.dataBits);
    if (w.bit > size_t(frameSize) * 8u) {
        error = "EALayer3 rebuilt frame overflow";
        return false;
    }
    w.alignByte();
    return true;
}

struct Eal3Decoder {
    mpg123_handle* mp3 = nullptr;
    int channels = 0;
    uint32_t discard = 576 + 529;
    bool haveGranule0 = false;
    Granule g0;
    Granule g1;
    uint32_t rate = 0;
    DecodedAudio* output = nullptr;
    std::string* error = nullptr;
    bool failed = false;

    Eal3Decoder() = default;
    Eal3Decoder(const Eal3Decoder&) = delete;
    Eal3Decoder& operator=(const Eal3Decoder&) = delete;
    ~Eal3Decoder() {
        if (mp3) {
            mpg123_close(mp3);
            mpg123_delete(mp3);
        }
    }

    bool init(DecodedAudio& out, std::string& err) {
        output = &out;
        error = &err;
        static const int libraryInit = mpg123_init();
        if (libraryInit != MPG123_OK) {
            err = "mpg123_init failed";
            return false;
        }
        int mpgErr = 0;
        mp3 = mpg123_new(nullptr, &mpgErr);
        if (!mp3) {
            err = "mpg123_new failed";
            return false;
        }
        mpg123_param(mp3, MPG123_ADD_FLAGS, MPG123_QUIET, 0);
        mpg123_param(mp3, MPG123_REMOVE_FLAGS, MPG123_GAPLESS, 0);
        if (mpg123_open_feed(mp3) != MPG123_OK) {
            err = "mpg123_open_feed failed";
            return false;
        }
        return true;
    }

    void appendFrames(const int16_t* samples, size_t frames, int sourceChannels) {
        if (failed || frames == 0 || output == nullptr)
            return;
        size_t skip = std::min<size_t>(discard, frames);
        discard -= skip;
        if (skip == frames)
            return;
        const size_t take = frames - skip;
        if (output->frames > kMaxFrames - take) {
            failed = true;
            if (error)
                *error = "original music track is too long";
            return;
        }
        const size_t oldBytes = output->pcm.size();
        output->pcm.resize(oldBytes + take * 4u);
        auto* out = reinterpret_cast<int16_t*>(output->pcm.data() + oldBytes);
        for (size_t i = 0; i < take; ++i) {
            const size_t at = skip + i;
            if (sourceChannels >= 2) {
                out[i * 2] = samples[at * 2];
                out[i * 2 + 1] = samples[at * 2 + 1];
            } else {
                out[i * 2] = samples[at];
                out[i * 2 + 1] = samples[at];
            }
        }
        output->frames += uint32_t(take);
    }

    bool decodeMpegFrame(const Granule& a, const Granule& b) {
        std::vector<uint8_t> frame;
        std::string localError;
        if (!rebuildMpegFrame(a, b, frame, localError)) {
            failed = true;
            if (error)
                *error = localError;
            return false;
        }
        if (mpg123_feed(mp3, frame.data(), frame.size()) != MPG123_OK) {
            failed = true;
            if (error)
                *error = "mpg123_feed failed";
            return false;
        }
        std::vector<int16_t> pcm(4096 * 2);
        for (;;) {
            size_t done = 0;
            const int rc = mpg123_read(mp3, pcm.data(), pcm.size() * sizeof(int16_t), &done);
            if (rc == MPG123_NEW_FORMAT && done == 0)
                continue;
            if (rc != MPG123_OK && rc != MPG123_NEW_FORMAT && rc != MPG123_NEED_MORE)
                break;
            if (done > 0) {
                long outRate = 0;
                int outChannels = 0, encoding = 0;
                mpg123_getformat(mp3, &outRate, &outChannels, &encoding);
                if (outRate > 0 && outChannels > 0) {
                    if (rate == 0)
                        rate = uint32_t(outRate);
                    if (channels == 0)
                        channels = outChannels;
                    if (output && output->sample_rate == 0)
                        output->sample_rate = uint32_t(outRate);
                }
                const int ch = outChannels > 0 ? outChannels : channels > 0 ? channels : 2;
                appendFrames(pcm.data(), done / (size_t(ch) * sizeof(int16_t)), ch);
            }
            if (rc == MPG123_NEED_MORE || done < pcm.size() * sizeof(int16_t))
                break;
        }
        return !failed;
    }

    bool parseBlock(const uint8_t* payload, size_t length) {
        BitReader r{payload, length, 0};
        while (r.bitsRemaining() >= 8) {
            uint32_t flag = 0;
            if (!r.read(8, flag)) {
                failed = true;
                if (error)
                    *error = "truncated EALayer3 frame flag";
                return false;
            }
            if (flag != 0x00 && flag != 0xee)
                return true; // end of payload / padding
            if (flag == 0xee) {
                uint32_t offsetSamples = 0, pcmSamples = 0;
                if (!r.read(16, offsetSamples) || !r.read(16, pcmSamples)) {
                    failed = true;
                    if (error)
                        *error = "truncated EALayer3 PCM block";
                    return false;
                }
                (void)offsetSamples;
                if (channels == 0) {
                    failed = true;
                    if (error)
                        *error = "EALayer3 PCM block before audio format";
                    return false;
                }
                const size_t byteOffset = r.bit / 8;
                const size_t pcmBytes = size_t(pcmSamples) * size_t(channels) * 2u;
                if (byteOffset + pcmBytes > length) {
                    failed = true;
                    if (error)
                        *error = "EALayer3 PCM block out of range";
                    return false;
                }
                const uint8_t* source = payload + byteOffset;
                if (output && pcmSamples) {
                    const size_t oldBytes = output->pcm.size();
                    const size_t totalFrames = size_t(pcmSamples);
                    if (output->frames > kMaxFrames - totalFrames) {
                        failed = true;
                        if (error)
                            *error = "original music track is too long";
                        return false;
                    }
                    output->pcm.resize(oldBytes + totalFrames * 4u);
                    auto* out = reinterpret_cast<int16_t*>(output->pcm.data() + oldBytes);
                    for (size_t i = 0; i < totalFrames; ++i) {
                        const size_t base = i * size_t(channels) * 2u;
                        const int16_t left = static_cast<int16_t>(be16(source + base));
                        const int16_t right =
                            channels > 1 ? static_cast<int16_t>(be16(source + base + 2)) : left;
                        out[i * 2] = left;
                        out[i * 2 + 1] = right;
                    }
                    output->frames += uint32_t(totalFrames);
                    output->sample_rate = rate ? rate : output->sample_rate;
                }
                discard += pcmSamples;
                if (!r.skip(pcmBytes * 8u)) {
                    failed = true;
                    if (error)
                        *error = "truncated EALayer3 PCM samples";
                    return false;
                }
                continue;
            }
            Granule& g = haveGranule0 ? g1 : g0;
            g = Granule{};
            if (!parseCommon(r, g)) {
                // An empty frame is padding at the end of a block.
                return true;
            }
            channels = g.ch;
            rate = uint32_t(g.rate);
            if (!g.mpeg1) {
                failed = true;
                if (error)
                    *error = "unsupported non-MPEG1 EALayer3 frame";
                return false;
            }
            if (!haveGranule0) {
                if (g.gran != 0)
                    continue;
                haveGranule0 = true;
                continue;
            }
            haveGranule0 = false;
            if (g1.gran != 1) {
                g0 = g1;
                haveGranule0 = g0.gran == 0;
                continue;
            }
            if (!decodeMpegFrame(g0, g1))
                return false;
        }
        return !failed;
    }
};

} // namespace
#endif

bool decodeOriginalSoundtrack(const std::string& game_root, int track_index, DecodedAudio& output,
                              std::string& error) {
    output = {};
    error.clear();
#ifdef NFS_HAVE_MPG123
    if (track_index < 0 || track_index >= kSongCount) {
        error = "invalid soundtrack track index";
        return false;
    }
    if (game_root.empty()) {
        error = "game root is required for the original soundtrack";
        return false;
    }
    const std::filesystem::path vivPath = std::filesystem::path(game_root) / "SDATA" / "sdat.viv";
    std::map<std::string, VivEntry> entries;
    if (!readBig4Directory(vivPath, entries, error))
        return false;
    const auto musIt = entries.find("pfdata/musicsfx.mus");
    const auto mpfIt = entries.find("pfdata/musicsfx.mpf");
    if (musIt == entries.end() || mpfIt == entries.end()) {
        error = "MusicSFx entries not found in SDATA/sdat.viv";
        return false;
    }
    std::ifstream file(vivPath, std::ios::binary);
    if (!file) {
        error = "cannot reopen SDATA/sdat.viv";
        return false;
    }
    if (mpfIt->second.size > 1024u * 1024u) {
        error = "MusicSFx.mpf is too large";
        return false;
    }
    std::vector<uint8_t> mpf(size_t(mpfIt->second.size));
    file.seekg(std::streamoff(mpfIt->second.offset));
    if (!file.read(reinterpret_cast<char*>(mpf.data()), std::streamsize(mpf.size()))) {
        error = "cannot read MusicSFx.mpf";
        return false;
    }
    std::array<int, kSongCount> songStreams{};
    std::vector<uint64_t> streamOffsets;
    songStreams.fill(-1);
    if (!parseMpf(mpf, songStreams, streamOffsets, error))
        return false;
    const int stream = songStreams[size_t(track_index)];
    if (stream < 0 || size_t(stream) >= streamOffsets.size()) {
        error = "soundtrack stream mapping not found";
        return false;
    }
    const uint64_t begin = streamOffsets[size_t(stream)];
    const uint64_t end = size_t(stream + 1) < streamOffsets.size()
                             ? streamOffsets[size_t(stream) + 1]
                             : musIt->second.size;
    if (begin >= end || end > musIt->second.size) {
        error = "invalid soundtrack stream range";
        return false;
    }
    file.seekg(std::streamoff(musIt->second.offset + begin));
    uint64_t position = begin;
    Eal3Decoder decoder;
    if (!decoder.init(output, error))
        return false;
    std::vector<uint8_t> chunk;
    while (position + 8 <= end) {
        uint8_t header[8]{};
        if (!file.read(reinterpret_cast<char*>(header), 8)) {
            error = "truncated MusicSFx.mus chunk";
            return false;
        }
        const uint32_t chunkSize = le32(header + 4);
        if (std::memcmp(header, "SCEl", 4) == 0)
            break;
        if (chunkSize < 8 || position + chunkSize > end) {
            error = "invalid MusicSFx.mus chunk size";
            return false;
        }
        if (std::memcmp(header, "SCDl", 4) == 0) {
            if (chunkSize < 0x14) {
                error = "short SCDl chunk";
                return false;
            }
            const size_t bodySize = chunkSize - 8u;
            chunk.resize(bodySize);
            if (!file.read(reinterpret_cast<char*>(chunk.data()), std::streamsize(bodySize))) {
                error = "truncated SCDl chunk";
                return false;
            }
            if (!decoder.parseBlock(chunk.data() + 0x0c, bodySize - 0x0c)) {
                if (error.empty())
                    error = "EALayer3 decode failed";
                return false;
            }
        } else {
            file.seekg(std::streamoff(chunkSize - 8u), std::ios::cur);
        }
        position += chunkSize;
    }
    if (output.frames == 0 || output.pcm.empty()) {
        error = "soundtrack stream produced no audio";
        output = {};
        return false;
    }
    if (output.sample_rate == 0)
        output.sample_rate = decoder.rate ? decoder.rate : 32000;
    return true;
#else
    (void)game_root;
    (void)track_index;
    error = "libmpg123 support was not available at build time";
    return false;
#endif
}

} // namespace nfsu2
