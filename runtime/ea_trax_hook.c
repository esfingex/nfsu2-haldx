// SPDX-License-Identifier: MIT
/*
 * ea_trax_hook.c - native EA Trax integration for custom music.
 *
 * The game starts a song through sub_004580E0 (wrapped at link time with
 * --wrap=sub_004580E0) and feeds its mixer through the stream reader
 * sub_0072D18D (overridden via the guest override table). Mapped FLAC tracks
 * replace the reader output for the game's own music stream, keeping the
 * game's playlist order, pause, FE/IG split and Music Volume sliders intact.
 * Missing or undecodable tracks leave the original reader output untouched
 * when fallback_original=1, so the game's own EALayer3 track plays.
 *
 * The reader discovery and the game music addresses follow the MIT-licensed
 * reference implementation th0mk/nfsu2-web runtime/radio.c
 * (Copyright (c) 2026 th0mk, https://github.com/th0mk/nfsu2-web).
 */
#include "ea_trax_music.h"
#include "recomp_types.h"

#include <stdint.h>
#include <string.h>

#define TRAX_START_INDEX 8u
#define GAME_MUSIC_VOLUME 0x0083aa34u
#define MENU_MUSIC_VOLUME 0x0083aa30u
#define G_FLOW 0x008654a4u
#define MIXER_RATE 0x008b44c6u
#define MIXER_RATE_MIN 11025u
#define MIXER_RATE_MAX 48000u
#define MIXER_INPUT_COUNT 0x008b47f8u
#define MIXER_INPUTS 0x008b4a00u
#define INPUT_SIZE 0x5cu
#define INPUT_KIND 0u
#define INPUT_READER 0x40u
#define INPUT_READER_TAIL 0x44u
#define INPUT_GAINS 0x1cu
#define READER_FN 0x0072d18du
#define READER_SPEED 0x1cu
#define MIXER_MAX_INPUTS 64u
#define MIXER_MAX_FRAMES 4096u
#define MUSIC_INPUTS 2u
#define MUSIC_STREAM 0x18u
#define STREAM_HANDLES 0x008b44deu
#define STREAM_TABLE 0x008b4068u
#define STREAM_VOICE 4u
#define VOICE_COUNT 0x008b460cu
#define VOICE_TABLE 0x008b466cu
#define VOICE_SIZE 0x90u
#define VOICE_CHANNELS 4u
#define VOICE_CHANNEL_N 0x23u
#define VOICE_ALIVE 0x6du
#define SOUND_GROUPS_OWNER 0x0082b974u
#define OWNER_SONG_GROUPS 0x17cu

extern int guest_is_readable(uint32_t va, uint32_t bytes);
extern void sub_0072D18D(void);
extern void __real_sub_004580E0(void);

static int readable(uint32_t va, uint32_t len) {
    return va != 0 && len != 0 && guest_is_readable(va, len);
}

static float readFloat(uint32_t va) {
    uint32_t bits = MEM32(va);
    float value;
    memcpy(&value, &bits, sizeof(value));
    return value;
}

static int musicSideForReader(uint32_t wanted, int* pausedOut) {
    if (!wanted || !readable(wanted, READER_SPEED + 4u) || MEM32(wanted) != READER_FN)
        return -1;
    if (!readable(MIXER_INPUT_COUNT, 1u) || !readable(MIXER_INPUTS, 4u))
        return -1;
    uint32_t inputs = MEM8(MIXER_INPUT_COUNT);
    uint32_t first = MEM32(MIXER_INPUTS);
    if (inputs > MIXER_MAX_INPUTS)
        inputs = MIXER_MAX_INPUTS;
    if (inputs == 0 || !readable(first, INPUT_SIZE * inputs))
        return -1;
    if (!readable(SOUND_GROUPS_OWNER, 4u))
        return -1;
    uint32_t owner = MEM32(SOUND_GROUPS_OWNER);
    if (!readable(owner, MUSIC_STREAM + 4u))
        return -1;
    uint32_t handle = MEM32(owner + MUSIC_STREAM);
    if (!readable(STREAM_HANDLES, 1u) || handle >= MEM8(STREAM_HANDLES))
        return -1;
    if (!readable(STREAM_TABLE + 4u * handle, 4u))
        return -1;
    uint32_t stream = MEM32(STREAM_TABLE + 4u * handle);
    if (!readable(stream, STREAM_VOICE + 4u))
        return -1;
    int32_t voice = (int32_t)MEM32(stream + STREAM_VOICE);
    if (voice < 0)
        return -1;
    if (!readable(VOICE_COUNT, 2u) || !readable(VOICE_TABLE, 4u))
        return -1;
    uint32_t voices = MEM16(VOICE_COUNT);
    uint32_t voiceIndex = (uint32_t)voice & 0xffu;
    if (voiceIndex >= voices)
        return -1;
    uint32_t table = MEM32(VOICE_TABLE);
    if (!table || !readable(table, VOICE_SIZE * voices))
        return -1;
    uint32_t entry = table + VOICE_SIZE * voiceIndex;
    if (!MEM8(entry + VOICE_ALIVE) || MEM32(entry) != (uint32_t)voice ||
        MEM8(entry + VOICE_CHANNEL_N) != MUSIC_INPUTS)
        return -1;
    uint32_t sides[MUSIC_INPUTS];
    uint32_t speed = 0;
    int found = -1;
    for (uint32_t k = 0; k < MUSIC_INPUTS; ++k) {
        uint32_t channel = MEM16(entry + VOICE_CHANNELS + 2u * k);
        if (channel >= inputs)
            return -1;
        uint32_t input = first + INPUT_SIZE * channel;
        if (MEM8(input + INPUT_KIND) != 2u || MEM32(input + INPUT_READER_TAIL) != 0u)
            return -1;
        uint32_t reader = MEM32(input + INPUT_READER);
        if (!reader || !readable(reader, READER_SPEED + 4u) || MEM32(reader) != READER_FN)
            return -1;
        float left = readFloat(input + INPUT_GAINS);
        float right = readFloat(input + INPUT_GAINS + 4u);
        uint32_t side;
        if (left > right)
            side = 0u;
        else if (right > left)
            side = 1u;
        else
            return -1;
        sides[k] = side;
        if (reader == wanted)
            found = (int)side;
        speed |= MEM32(reader + READER_SPEED);
    }
    if (sides[0] + sides[1] != 1u || found < 0)
        return -1;
    if (pausedOut)
        *pausedOut = speed == 0u;
    return found;
}

static float musicVolumeGain(void) {
    // ea_trax_music feeds int16 PCM converted to float in the game's 16-bit
    // units (e.g. sample 1000 -> 1000.0f, not 1000/32768): only the slider
    // gain belongs here. Multiplying by 32768 as for normalized floats
    // saturates every sample into noise.
    float gain = 1.0f;
    const uint32_t flow = readable(G_FLOW, 4u) ? MEM32(G_FLOW) : 0u;
    const uint32_t volumeAddress = flow == 6u ? GAME_MUSIC_VOLUME : MENU_MUSIC_VOLUME;
    if (readable(volumeAddress, 4u)) {
        const float slider = readFloat(volumeAddress);
        if (slider >= 0.0f && slider <= 1.0f)
            gain = slider;
    }
    return gain;
}

void __wrap_sub_004580E0(void) {
    if (readable(g_esp + TRAX_START_INDEX, 4u))
        nfs_ea_trax_on_song_start(MEM32(g_esp + TRAX_START_INDEX) & 0xffffu);
    __real_sub_004580E0();
}

void nfs_ea_trax_reader_override(void) {
    const uint32_t stack = g_esp;
    uint32_t reader = 0, frames = 0, output = 0;
    const int haveArgs = readable(stack, 20u);
    if (haveArgs) {
        reader = MEM32(stack + 4u);
        frames = MEM32(stack + 8u);
        output = MEM32(stack + 16u);
    }
    sub_0072D18D();
    if ((int32_t)g_eax < 0)
        return; /* end of stream: the mixer frees the input on its own */
    if (!haveArgs || frames == 0u || frames > MIXER_MAX_FRAMES || !output ||
        !readable(output, frames * 4u))
        return;
    int paused = 0;
    const int side = musicSideForReader(reader, &paused);
    if (side < 0)
        return;
    if (nfs_ea_trax_original_muted()) {
        memset((void*)ADDR(output), 0, (size_t)frames * 4u);
        return;
    }
    if (!nfs_ea_trax_active())
        return;
    uint32_t rate = readable(MIXER_RATE, 2u) ? MEM16(MIXER_RATE) : 44100u;
    if (rate < MIXER_RATE_MIN || rate > MIXER_RATE_MAX)
        rate = 44100u;
    (void)nfs_ea_trax_fill_side(side, frames, (float*)ADDR(output), rate, paused,
                                musicVolumeGain());
}
