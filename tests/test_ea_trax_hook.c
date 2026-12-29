// SPDX-License-Identifier: MIT
// Standalone tests for the native EA Trax hook logic with a stubbed game
// memory/mixer and no game assets.
#include "ea_trax_music.h"
#include "recomp_types.h"

#include <math.h>
#include <stdint.h>
#include <string.h>

void nfs_ea_trax_reader_override(void);
void __wrap_sub_004580E0(void);
void sub_0072D18D(void);
void __real_sub_004580E0(void);

uint32_t g_eax, g_ecx, g_edx, g_esp, g_ebx, g_esi, g_edi, g_ebp;
ptrdiff_t g_mem_base;
static uint8_t g_mem[0x00900000];

#define INPUTS_BASE 0x00100000u
#define READER_L 0x00110000u
#define READER_R 0x00110100u
#define READER_OTHER 0x00110200u
#define OWNER 0x00120000u
#define STREAM 0x00121000u
#define VOICES 0x00122000u
#define OUTPUT 0x00123000u
#define STACK 0x00124000u
#define READER_FN 0x0072d18du

static int g_on_song_calls, g_last_index, g_real_calls;
static int g_reader_orig_calls;
static int g_fill_calls, g_fill_side, g_fill_paused, g_fill_return;
static uint32_t g_fill_frames, g_fill_rate;
static float g_fill_scale, g_fill_value;
static float g_orig_value;
static int g_active = 1, g_muted = 0;

int guest_is_readable(uint32_t va, uint32_t bytes) {
    return va <= sizeof(g_mem) && bytes <= sizeof(g_mem) - va;
}

void nfs_ea_trax_on_song_start(uint32_t index) {
    ++g_on_song_calls;
    g_last_index = (int)index;
}
void nfs_ea_trax_on_song_stop(void) {}
int nfs_ea_trax_active(void) {
    return g_active;
}
int nfs_ea_trax_original_muted(void) {
    return g_muted;
}
int nfs_ea_trax_fallback_original(void) {
    return 1;
}
void nfs_ea_trax_set_original_muted(int muted) {
    g_muted = muted != 0;
}
void nfs_ea_trax_shutdown(void) {}
int nfs_ea_trax_start(const char* directory, int fallback_original, const char* game_root) {
    (void)directory;
    (void)fallback_original;
    (void)game_root;
    return 0;
}
int nfs_ea_trax_fill_side(int side, uint32_t frames, float* out, uint32_t mixer_rate, int paused,
                          float scale) {
    ++g_fill_calls;
    g_fill_side = side;
    g_fill_frames = frames;
    g_fill_rate = mixer_rate;
    g_fill_paused = paused;
    g_fill_scale = scale;
    if (g_fill_return && out) {
        for (uint32_t i = 0; i < frames; ++i)
            out[i] = g_fill_value;
    }
    return g_fill_return;
}

void sub_0072D18D(void) {
    ++g_reader_orig_calls;
    const uint32_t stack = g_esp;
    const uint32_t frames = MEM32(stack + 8u);
    const uint32_t output = MEM32(stack + 16u);
    if (output && frames <= 4096u) {
        float* out = (float*)ADDR(output);
        for (uint32_t i = 0; i < frames; ++i)
            out[i] = g_orig_value;
    }
    g_eax = frames;
    g_esp = stack + 4u;
}

void __real_sub_004580E0(void) {
    ++g_real_calls;
}

static void writeFloat(uint32_t address, float value) {
    uint32_t bits;
    memcpy(&bits, &value, sizeof(bits));
    MEM32(address) = bits;
}

static float readOutput(uint32_t index) {
    float value;
    memcpy(&value, (const void*)ADDR(OUTPUT + index * 4u), sizeof(value));
    return value;
}

static void addInput(uint32_t channel, uint32_t reader, float left, float right) {
    const uint32_t input = INPUTS_BASE + 0x5cu * channel;
    MEM8(input) = 2u;
    MEM32(input + 0x40u) = reader;
    MEM32(input + 0x44u) = 0u;
    writeFloat(input + 0x1cu, left);
    writeFloat(input + 0x20u, right);
}

static void setup(void) {
    memset(g_mem, 0, sizeof(g_mem));
    g_eax = g_ecx = g_edx = g_ebx = g_esi = g_edi = g_ebp = 0;
    g_esp = STACK;
    g_mem_base = (ptrdiff_t)(uintptr_t)g_mem;
    g_on_song_calls = g_last_index = g_real_calls = 0;
    g_reader_orig_calls = 0;
    g_fill_calls = g_fill_side = g_fill_paused = g_fill_return = 0;
    g_fill_frames = g_fill_rate = 0;
    g_fill_scale = g_fill_value = 0.0f;
    g_orig_value = 1.0f;
    g_active = 1;
    g_muted = 0;

    MEM32(0x008b4a00u) = INPUTS_BASE;
    MEM8(0x008b47f8u) = 3u;
    addInput(0u, READER_L, 1.0f, 0.0f);
    addInput(1u, READER_R, 0.0f, 1.0f);
    addInput(2u, READER_OTHER, 1.0f, 0.0f);
    const uint32_t readers[3] = {READER_L, READER_R, READER_OTHER};
    for (int i = 0; i < 3; ++i) {
        MEM32(readers[i]) = READER_FN;
        MEM32(readers[i] + 0x1cu) = 0x10000u;
    }

    const uint32_t voice = 0x00000101u;
    MEM32(0x0082b974u) = OWNER;
    MEM32(OWNER + 0x18u) = 0u;
    MEM8(0x008b44deu) = 1u;
    MEM32(0x008b4068u) = STREAM;
    MEM32(STREAM + 4u) = voice;
    MEM16(0x008b460cu) = 4u;
    MEM32(0x008b466cu) = VOICES;
    const uint32_t entry = VOICES + 0x90u;
    MEM32(entry) = voice;
    MEM8(entry + 0x23u) = 2u;
    MEM8(entry + 0x6du) = 1u;
    MEM16(entry + 4u) = 0u;
    MEM16(entry + 6u) = 1u;

    MEM32(0x008654a4u) = 6u;
    writeFloat(0x0083aa34u, 0.5f);
    writeFloat(0x0083aa30u, 1.0f);
    MEM16(0x008b44c6u) = 44100u;
}

static void callReader(uint32_t reader, uint32_t frames) {
    g_esp = STACK;
    MEM32(STACK) = 0xDEAD0000u;
    MEM32(STACK + 4u) = reader;
    MEM32(STACK + 8u) = frames;
    MEM32(STACK + 12u) = 0u;
    MEM32(STACK + 16u) = OUTPUT;
    MEM32(STACK + 20u) = 0u;
    nfs_ea_trax_reader_override();
}

static int nearf(float a, float b) {
    return fabsf(a - b) < 0.01f;
}

#define CHECK(cond, code)                                                                          \
    do {                                                                                           \
        if (!(cond))                                                                               \
            return (code);                                                                         \
    } while (0)

int main(void) {
    setup();

    // Left reader: custom FLAC PCM replaces the original output and the
    // gameplay IG slider scales it.
    g_fill_return = 1;
    g_fill_value = 42.5f;
    g_orig_value = -3.0f;
    callReader(READER_L, 256u);
    CHECK(g_reader_orig_calls == 1, 1);
    CHECK(g_fill_calls == 1 && g_fill_side == 0 && g_fill_frames == 256u, 2);
    CHECK(g_fill_rate == 44100u && g_fill_paused == 0, 3);
    CHECK(nearf(g_fill_scale, 0.5f), 4);
    CHECK(nearf(readOutput(0u), 42.5f), 5);
    CHECK(g_eax == 256u, 6);

    // Right reader: same step, other side.
    setup();
    g_fill_return = 1;
    g_fill_value = 11.0f;
    callReader(READER_R, 128u);
    CHECK(g_fill_calls == 1 && g_fill_side == 1 && g_fill_frames == 128u, 7);
    CHECK(nearf(readOutput(0u), 11.0f), 8);

    // Missing track fallback: fill declines and the game's original reader
    // output is preserved.
    setup();
    g_fill_return = 0;
    g_orig_value = 7.25f;
    callReader(READER_L, 64u);
    CHECK(g_fill_calls == 1, 9);
    CHECK(nearf(readOutput(0u), 7.25f), 10);

    // Pause: both reader speeds are zero, so fill receives paused=1 and
    // original output is replaced while the FLAC position is retained by the
    // feed layer.
    setup();
    MEM32(READER_L + 0x1cu) = 0u;
    MEM32(READER_R + 0x1cu) = 0u;
    g_fill_return = 1;
    g_fill_value = 9.0f;
    callReader(READER_L, 32u);
    CHECK(g_fill_calls == 1 && g_fill_paused == 1, 11);

    // Non-music reader: never touched.
    setup();
    g_fill_return = 1;
    g_fill_value = 99.0f;
    g_orig_value = 3.5f;
    callReader(READER_OTHER, 64u);
    CHECK(g_fill_calls == 0, 12);
    CHECK(nearf(readOutput(0u), 3.5f), 13);

    // Inactive native mode: original audio untouched.
    setup();
    g_active = 0;
    g_fill_return = 1;
    g_fill_value = 99.0f;
    g_orig_value = 3.5f;
    callReader(READER_L, 64u);
    CHECK(g_fill_calls == 0, 14);
    CHECK(nearf(readOutput(0u), 3.5f), 15);

    // Independent-player mute: game music stream is silenced and fill is not
    // used.
    setup();
    g_active = 0;
    g_muted = 1;
    g_fill_return = 1;
    g_fill_value = 99.0f;
    g_orig_value = 3.5f;
    callReader(READER_L, 64u);
    CHECK(g_fill_calls == 0, 16);
    CHECK(nearf(readOutput(0u), 0.0f), 17);

    // Menus use the Menu Music Volume slider, not the IG slider.
    setup();
    MEM32(0x008654a4u) = 3u;
    writeFloat(0x0083aa34u, 0.1f);
    writeFloat(0x0083aa30u, 0.75f);
    g_fill_return = 1;
    callReader(READER_L, 16u);
    CHECK(nearf(g_fill_scale, 0.75f), 18);

    // Gameplay slider at 0 mutes injected audio; invalid mixer rate falls
    // back to 44100.
    setup();
    writeFloat(0x0083aa34u, 0.0f);
    MEM16(0x008b44c6u) = 1234u;
    g_fill_return = 1;
    callReader(READER_L, 16u);
    CHECK(nearf(g_fill_scale, 0.0f) && g_fill_rate == 44100u, 19);

    // Oversized frame request: original runs, custom fill is skipped.
    setup();
    g_orig_value = 2.5f;
    g_fill_return = 1;
    g_fill_value = 99.0f;
    callReader(READER_L, 4097u);
    CHECK(g_fill_calls == 0 && g_reader_orig_calls == 1, 20);

    // Ambiguous channel gains: reader is not treated as a music reader.
    setup();
    writeFloat(INPUTS_BASE + 0x1cu, 1.0f);
    writeFloat(INPUTS_BASE + 0x20u, 1.0f);
    g_fill_return = 1;
    g_orig_value = 5.5f;
    callReader(READER_L, 16u);
    CHECK(g_fill_calls == 0 && nearf(readOutput(0u), 5.5f), 21);

    // Song-start wrapper passes the low 16 bits of the second stack argument
    // and still calls the game's original start.
    setup();
    g_esp = STACK;
    MEM32(STACK + 8u) = 0x00010005u;
    __wrap_sub_004580E0();
    CHECK(g_on_song_calls == 1 && g_last_index == 5, 22);
    CHECK(g_real_calls == 1, 23);

    return 0;
}
