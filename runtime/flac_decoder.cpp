// SPDX-License-Identifier: MIT
#include "flac_decoder.h"

#include <algorithm>
#include <cctype>
#include <cstring>
#include <limits>

#ifdef NFS_HAVE_FLAC
#include <FLAC/stream_decoder.h>
#endif

namespace nfsu2 {

#ifdef NFS_HAVE_FLAC
namespace {

constexpr uint32_t kMaxFrames = 50'000'000; // ~19 min at 44.1 kHz stereo

std::string lowerCopy(std::string value) {
    for (char& c : value)
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return value;
}

std::string trimCopy(std::string value) {
    size_t start = 0;
    while (start < value.size() && std::isspace(static_cast<unsigned char>(value[start])))
        ++start;
    size_t end = value.size();
    while (end > start && std::isspace(static_cast<unsigned char>(value[end - 1])))
        --end;
    return value.substr(start, end - start);
}

void parseComments(const FLAC__StreamMetadata_VorbisComment& comments, FlacMetadata& metadata) {
    for (uint32_t i = 0; i < comments.num_comments; ++i) {
        const auto& entry = comments.comments[i];
        if (!entry.entry || !entry.length)
            continue;
        std::string text(reinterpret_cast<const char*>(entry.entry), entry.length);
        const size_t equals = text.find('=');
        if (equals == std::string::npos)
            continue;
        const std::string key = lowerCopy(trimCopy(text.substr(0, equals)));
        const std::string value = trimCopy(text.substr(equals + 1));
        if (key == "title" && metadata.title.empty())
            metadata.title = value;
        else if (key == "artist" && metadata.artist.empty())
            metadata.artist = value;
        else if (key == "album" && metadata.album.empty())
            metadata.album = value;
        else if (key == "tracknumber" && metadata.track_number.empty())
            metadata.track_number = value;
    }
}

struct DecodeState {
    DecodedAudio* output = nullptr;
    FlacMetadata* metadata = nullptr;
    std::string* error = nullptr;
    uint32_t channels = 0;
    uint32_t bits = 0;
    uint32_t rate = 0;
    bool failed = false;
};

void setError(DecodeState& state, const std::string& message) {
    if (!state.failed && state.error != nullptr)
        *state.error = message;
    state.failed = true;
}

void metadataCallback(const FLAC__StreamDecoder* decoder, const FLAC__StreamMetadata* metadata,
                      void* clientData) {
    (void)decoder;
    auto& state = *static_cast<DecodeState*>(clientData);
    if (metadata->type == FLAC__METADATA_TYPE_VORBIS_COMMENT) {
        if (state.metadata != nullptr)
            parseComments(metadata->data.vorbis_comment, *state.metadata);
        return;
    }
    if (metadata->type != FLAC__METADATA_TYPE_STREAMINFO)
        return;
    const auto& info = metadata->data.stream_info;
    if (info.channels != 1 && info.channels != 2) {
        setError(state, "FLAC must be mono or stereo");
        return;
    }
    if (info.sample_rate < 8000 || info.sample_rate > 192000) {
        setError(state, "FLAC sample rate out of range");
        return;
    }
    if (info.bits_per_sample < 8 || info.bits_per_sample > 32) {
        setError(state, "FLAC bit depth out of range");
        return;
    }
    if (info.total_samples != 0 && info.total_samples > kMaxFrames) {
        setError(state, "FLAC track is too long");
        return;
    }
    state.channels = info.channels;
    state.bits = info.bits_per_sample;
    state.rate = info.sample_rate;
    if (state.output != nullptr)
        state.output->sample_rate = info.sample_rate;
    if (state.metadata != nullptr) {
        state.metadata->sample_rate = info.sample_rate;
        state.metadata->channels = info.channels;
        state.metadata->bits_per_sample = info.bits_per_sample;
    }
}

FLAC__StreamDecoderWriteStatus writeCallback(const FLAC__StreamDecoder* decoder,
                                             const FLAC__Frame* frame,
                                             const FLAC__int32* const buffer[],
                                             void* clientData) {
    (void)decoder;
    auto& state = *static_cast<DecodeState*>(clientData);
    if (state.failed || frame == nullptr || buffer == nullptr || state.output == nullptr)
        return FLAC__STREAM_DECODER_WRITE_STATUS_ABORT;
    const uint32_t frames = frame->header.blocksize;
    const uint32_t channels = frame->header.channels;
    const uint32_t bits = frame->header.bits_per_sample;
    const uint32_t rate = frame->header.sample_rate;
    if (channels != 1 && channels != 2) {
        setError(state, "FLAC must be mono or stereo");
        return FLAC__STREAM_DECODER_WRITE_STATUS_ABORT;
    }
    if (bits < 8 || bits > 32) {
        setError(state, "FLAC bit depth out of range");
        return FLAC__STREAM_DECODER_WRITE_STATUS_ABORT;
    }
    if (rate < 8000 || rate > 192000) {
        setError(state, "FLAC sample rate out of range");
        return FLAC__STREAM_DECODER_WRITE_STATUS_ABORT;
    }
    if (state.output->sample_rate == 0)
        state.output->sample_rate = rate;
    if (state.output->sample_rate != rate || state.channels != channels ||
        state.bits != bits) {
        setError(state, "FLAC stream format changed between frames");
        return FLAC__STREAM_DECODER_WRITE_STATUS_ABORT;
    }
    if (state.output->frames > kMaxFrames - frames) {
        setError(state, "FLAC track is too long");
        return FLAC__STREAM_DECODER_WRITE_STATUS_ABORT;
    }
    for (uint32_t channel = 0; channel < channels; ++channel) {
        if (buffer[channel] == nullptr) {
            setError(state, "FLAC missing channel samples");
            return FLAC__STREAM_DECODER_WRITE_STATUS_ABORT;
        }
    }
    auto convert = [bits](FLAC__int32 sample) -> int16_t {
        int32_t value = sample;
        if (bits > 16)
            value >>= (bits - 16);
        else if (bits < 16)
            value <<= (16 - bits);
        value = std::clamp(value, int32_t(-32768), int32_t(32767));
        return static_cast<int16_t>(value);
    };
    const size_t oldBytes = state.output->pcm.size();
    state.output->pcm.resize(oldBytes + size_t(frames) * 4u);
    auto* out = reinterpret_cast<int16_t*>(state.output->pcm.data() + oldBytes);
    for (uint32_t i = 0; i < frames; ++i) {
        const int16_t left = convert(buffer[0][i]);
        const int16_t right = channels == 2 ? convert(buffer[1][i]) : left;
        out[size_t(i) * 2u] = left;
        out[size_t(i) * 2u + 1u] = right;
    }
    state.output->frames += frames;
    return FLAC__STREAM_DECODER_WRITE_STATUS_CONTINUE;
}

void errorCallback(const FLAC__StreamDecoder* decoder, FLAC__StreamDecoderErrorStatus status,
                   void* clientData) {
    (void)decoder;
    auto& state = *static_cast<DecodeState*>(clientData);
    const char* text = FLAC__StreamDecoderErrorStatusString[status];
    setError(state, text ? text : "FLAC decode error");
}

} // namespace
#endif

bool readFlacMetadata(const std::string& path, FlacMetadata& metadata, std::string& error) {
    metadata = {};
    error.clear();
#ifdef NFS_HAVE_FLAC
    FLAC__StreamDecoder* decoder = FLAC__stream_decoder_new();
    if (!decoder) {
        error = "cannot create FLAC decoder";
        return false;
    }
    FLAC__stream_decoder_set_metadata_respond(decoder, FLAC__METADATA_TYPE_VORBIS_COMMENT);
    DecodeState state;
    state.metadata = &metadata;
    state.error = &error;
    const FLAC__StreamDecoderInitStatus init = FLAC__stream_decoder_init_file(
        decoder, path.c_str(), writeCallback, metadataCallback, errorCallback, &state);
    if (init != FLAC__STREAM_DECODER_INIT_STATUS_OK) {
        error = FLAC__StreamDecoderInitStatusString[init];
        FLAC__stream_decoder_delete(decoder);
        return false;
    }
    const FLAC__bool ok = FLAC__stream_decoder_process_until_end_of_metadata(decoder);
    FLAC__stream_decoder_finish(decoder);
    FLAC__stream_decoder_delete(decoder);
    if (!ok || state.failed || metadata.sample_rate == 0) {
        if (error.empty())
            error = "cannot read FLAC metadata";
        metadata = {};
        return false;
    }
    return true;
#else
    (void)path;
    error = "libFLAC support was not available at build time";
    return false;
#endif
}

bool decodeFlacFile(const std::string& path, DecodedAudio& output, std::string& error) {
    output = {};
    error.clear();
#ifdef NFS_HAVE_FLAC
    FLAC__StreamDecoder* decoder = FLAC__stream_decoder_new();
    if (!decoder) {
        error = "cannot create FLAC decoder";
        return false;
    }
    DecodeState state;
    state.output = &output;
    state.error = &error;
    const FLAC__StreamDecoderInitStatus init = FLAC__stream_decoder_init_file(
        decoder, path.c_str(), writeCallback, metadataCallback, errorCallback, &state);
    if (init != FLAC__STREAM_DECODER_INIT_STATUS_OK) {
        error = FLAC__StreamDecoderInitStatusString[init];
        FLAC__stream_decoder_delete(decoder);
        return false;
    }
    const FLAC__bool ok = FLAC__stream_decoder_process_until_end_of_stream(decoder);
    const FLAC__StreamDecoderState endState = FLAC__stream_decoder_get_state(decoder);
    FLAC__stream_decoder_finish(decoder);
    FLAC__stream_decoder_delete(decoder);
    if (!ok || state.failed || endState != FLAC__STREAM_DECODER_END_OF_STREAM) {
        if (error.empty())
            error = "FLAC decode failed";
        output = {};
        return false;
    }
    if (output.frames == 0 || output.pcm.empty()) {
        error = "FLAC contains no audio frames";
        output = {};
        return false;
    }
    return true;
#else
    (void)path;
    error = "libFLAC support was not available at build time";
    return false;
#endif
}

} // namespace nfsu2
