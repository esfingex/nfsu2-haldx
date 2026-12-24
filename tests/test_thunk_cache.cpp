// SPDX-License-Identifier: MIT
// Regression test for libgraphics_cache.so dynamic-thunk cache invalidation:
// the same callback start VA reused with different machine code must execute
// the new program, not stale decoded operations.
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <dlfcn.h>
#include <string>
#include <vector>

namespace {
using RecompLookupFn = size_t (*)(uint32_t);
using CallLiftedFn = uint32_t (*)(size_t, uint32_t);

struct ThunkContext {
    uint32_t start_addr;
    uint32_t eax;
    uint32_t ecx;
    uint32_t esi;
    uint32_t esp;
    uint32_t cur_func;
    uint8_t* mem_ptr;
    size_t mem_size;
    RecompLookupFn lookup_fn;
    CallLiftedFn call_fn;
};

using RunFn = int (*)(ThunkContext*);
using ProbeFn = int (*)();

constexpr uint32_t start = 0x1000u;
constexpr uint32_t stack = 0x100u;
constexpr uint32_t arg = 0x200u;

void append(std::vector<uint8_t>& code, std::initializer_list<uint8_t> bytes) {
    code.insert(code.end(), bytes.begin(), bytes.end());
}

void append32(std::vector<uint8_t>& code, uint32_t value) {
    for (unsigned i = 0; i < 4; ++i)
        code.push_back(static_cast<uint8_t>(value >> (i * 8)));
}

std::vector<uint8_t> makeCallback(uint32_t target, uint32_t storeOffset) {
    std::vector<uint8_t> code;
    append(code, {0x56, 0x8b, 0x74, 0x24, 0x08});
    append(code, {0x56, 0xe8});
    append32(code, target - (start + static_cast<uint32_t>(code.size()) + 4));
    append(code, {0x89, 0x86});
    append32(code, storeOffset);
    append(code, {0x81, 0xc4});
    append32(code, 4);
    append(code, {0x5e, 0xc3});
    return code;
}

uint32_t read32(const std::vector<uint8_t>& memory, uint32_t address) {
    uint32_t value = 0;
    std::memcpy(&value, memory.data() + address, 4);
    return value;
}

void write32(std::vector<uint8_t>& memory, uint32_t address, uint32_t value) {
    std::memcpy(memory.data() + address, &value, 4);
}

uint32_t g_targetA = 0x1800;
uint32_t g_targetB = 0x1900;

size_t lookupTarget(uint32_t target) {
    return static_cast<size_t>(target);
}

uint32_t callTarget(size_t fn, uint32_t esi) {
    (void)esi;
    if (fn == g_targetA)
        return 0xa1a1a1a1u;
    if (fn == g_targetB)
        return 0xb2b2b2b2u;
    return 0xccccccccu;
}

int failures = 0;
void check(bool condition, const char* message) {
    if (!condition) {
        std::fprintf(stderr, "FAIL: %s\n", message);
        ++failures;
    }
}
} // namespace

int main() {
    const char* library = NFSU2_GRAPHICS_CACHE_SO;
    if (!library || !*library) {
        std::printf("skip: libgraphics_cache.so path not configured\n");
        return 0;
    }
    FILE* probeFile = std::fopen(library, "rb");
    if (!probeFile) {
        std::printf("skip: %s not built (C++ fallback covers this checkout)\n", library);
        return 0;
    }
    std::fclose(probeFile);

    void* handle = dlopen(library, RTLD_NOW | RTLD_LOCAL);
    if (!handle) {
        std::fprintf(stderr, "FAIL: dlopen(%s): %s\n", library, dlerror());
        return 1;
    }
    auto run = reinterpret_cast<RunFn>(dlsym(handle, "nfs_dynamic_thunk_run"));
    auto validates =
        reinterpret_cast<ProbeFn>(dlsym(handle, "nfs_dynamic_thunk_cache_checks_code"));
    if (!run) {
        std::fprintf(stderr, "FAIL: nfs_dynamic_thunk_run missing\n");
        return 1;
    }
    if (!validates || validates() != 1) {
        std::fprintf(stderr, "FAIL: libgraphics_cache.so lacks validated thunk-cache fix\n");
        return 1;
    }

    std::vector<uint8_t> memory(0x2000, 0);
    write32(memory, stack + 4, arg);
    auto invoke = [&](const std::vector<uint8_t>& code, uint32_t& result) -> bool {
        std::memcpy(memory.data() + start, code.data(), code.size());
        ThunkContext ctx{};
        ctx.start_addr = start;
        ctx.esp = stack;
        ctx.mem_ptr = memory.data();
        ctx.mem_size = memory.size();
        ctx.lookup_fn = lookupTarget;
        ctx.call_fn = callTarget;
        int rc = run(&ctx);
        result = read32(memory, arg + 4);
        return rc == 0 && ctx.eax == result;
    };

    uint32_t result = 0;
    auto codeA = makeCallback(g_targetA, 4);
    check(invoke(codeA, result) && result == 0xa1a1a1a1u, "first callback should execute target A");

    auto codeB = makeCallback(g_targetB, 4);
    check(invoke(codeB, result) && result == 0xb2b2b2b2u,
          "reused VA with new call target must re-decode, not replay A");

    auto codeB2 = makeCallback(g_targetB, 8);
    check(invoke(codeB2, result) && result == 0xb2b2b2b2u &&
              read32(memory, arg + 8) == 0xb2b2b2b2u && read32(memory, arg + 4) == 0xb2b2b2b2u,
          "reused VA with new store offset must re-decode operations");

    dlclose(handle);
    if (failures) {
        std::fprintf(stderr, "thunk cache: %d failure(s)\n", failures);
        return 1;
    }
    std::printf("ok: dynamic thunk cache invalidates when generated code changes\n");
    return 0;
}
