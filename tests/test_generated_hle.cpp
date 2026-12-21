// SPDX-License-Identifier: MIT
// Standalone self-test for the Forge-generated HLE include. It provides a tiny
// mock guest memory/heap/stack so the generated rules and their boot self-tests
// run in CTest without SPEED2.EXE, Wine, a window or the game player.
#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <initializer_list>
#include <map>
#include <stdexcept>
#include <string>
#include <vector>

using recomp_func_t = void (*)(void);

class GuestStop : public std::runtime_error {
public:
    explicit GuestStop(const char* message) : std::runtime_error(message) {}
    explicit GuestStop(const std::string& message) : std::runtime_error(message) {}
};

class MockMemory {
public:
    static constexpr uint32_t size = 4u << 20;

    MockMemory() : bytes_(size, 0) {}

    bool readable(uint32_t address, uint64_t bytes) const {
        return uint64_t(address) + bytes <= bytes_.size();
    }

    bool writable(uint32_t address, uint64_t bytes) const {
        return readable(address, bytes);
    }

    void* address(uint32_t address, uint64_t bytes) {
        if (!readable(address, bytes))
            throw GuestStop("mock guest memory out of bounds");
        return bytes_.data() + address;
    }

private:
    std::vector<unsigned char> bytes_;
};

static MockMemory mock_memory;
static MockMemory* memory = &mock_memory;

class GuestHeaps {
public:
    static constexpr uint32_t process = 0xf0000100u;

    uint32_t alloc(uint32_t heap, uint32_t flags, uint32_t bytes) {
        (void)heap;
        (void)flags;
        if (!bytes)
            bytes = 1;
        const uint32_t capacity = (bytes + 15u) & ~15u;
        if (uint64_t(next_) + capacity > MockMemory::size)
            return 0;
        const uint32_t address = next_;
        next_ += capacity;
        blocks_[address] = capacity;
        std::memset(memory->address(address, capacity), 0, capacity);
        return address;
    }

    bool free(uint32_t heap, uint32_t address) {
        (void)heap;
        auto block = blocks_.find(address);
        if (block == blocks_.end())
            return false;
        blocks_.erase(block);
        return true;
    }

    uint32_t size(uint32_t heap, uint32_t address) const {
        (void)heap;
        auto block = blocks_.find(address);
        return block == blocks_.end() ? UINT32_MAX : block->second;
    }

private:
    uint32_t next_ = 0x00010000u;
    std::map<uint32_t, uint32_t> blocks_;
};

static GuestHeaps mock_heaps;
static GuestHeaps* heaps = &mock_heaps;

struct Import {
    std::string name;
    recomp_func_t function;
};

static std::vector<Import> imports;
static constexpr uint32_t importBase = 0x7f000000u;
static constexpr uint32_t mockStackTop = 0x003f0000u;
static uint32_t g_eax = 0;
static uint32_t g_esp = mockStackTop;
[[maybe_unused]] static uint32_t lastError = 0;

static void* ptr(uint32_t address, uint64_t bytes) {
    return memory->address(address, bytes);
}

static uint32_t read32(uint32_t address) {
    uint32_t value = 0;
    std::memcpy(&value, ptr(address, 4), 4);
    return value;
}

static void write32(uint32_t address, uint32_t value) {
    std::memcpy(ptr(address, 4), &value, 4);
}

static uint32_t arg(uint32_t index) {
    return read32(g_esp + 4u + index * 4u);
}

static void ret(uint32_t value, uint32_t argc) {
    g_eax = value;
    g_esp += 4u + argc * 4u;
}

static uint32_t allocate(uint32_t bytes) {
    const uint32_t result = heaps->alloc(GuestHeaps::process, 8, bytes);
    if (!result)
        throw GuestStop("mock guest heap exhausted");
    return result;
}

static std::string guestString(uint32_t address) {
    if (!address)
        return {};
    std::string result;
    for (uint32_t i = 0; i < 32768u; ++i) {
        const char c = *static_cast<const char*>(ptr(address + i, 1));
        if (!c)
            return result;
        result.push_back(c);
    }
    throw GuestStop("unterminated mock guest string");
}

static std::vector<uint16_t> wideString(uint32_t address) {
    if (!address)
        return {};
    std::vector<uint16_t> result;
    for (uint32_t i = 0; i < 32768u; ++i) {
        uint16_t value = 0;
        std::memcpy(&value, ptr(address + i * 2u, 2), 2);
        if (!value)
            return result;
        result.push_back(value);
    }
    throw GuestStop("unterminated mock guest wide string");
}

static int encodeByte(uint32_t code_page, uint32_t code) {
    (void)code_page;
    return code <= 0xffu ? static_cast<int>(code) : -1;
}

static uint32_t ansiString(const std::string& value) {
    const uint32_t address = allocate(static_cast<uint32_t>(value.size() + 1u));
    std::memcpy(ptr(address, value.size() + 1u), value.c_str(), value.size() + 1u);
    return address;
}

static uint32_t locateResource(uint32_t module, uint32_t name, uint32_t type, uint32_t language) {
    if (module == 0 && name == 1 && type == 3 && language == 0x409u)
        return 0x004bc010u;
    return 0;
}

static uint32_t callGuest(uint32_t va, std::initializer_list<uint32_t> args) {
    if (va < importBase || (va - importBase) % 16u != 0)
        throw GuestStop("invalid mock import address");
    const uint32_t index = (va - importBase) / 16u;
    if (index >= imports.size() || !imports[index].function)
        throw GuestStop("unresolved mock import");
    const uint32_t saved_esp = g_esp;
    uint32_t esp = g_esp;
    for (size_t i = args.size(); i-- > 0;) {
        esp -= 4u;
        write32(esp, *(args.begin() + static_cast<std::ptrdiff_t>(i)));
    }
    esp -= 4u;
    write32(esp, 0xdead0000u);
    g_esp = esp;
    imports[index].function();
    if (g_esp != saved_esp)
        throw GuestStop("mock import stack imbalance");
    return g_eax;
}

#include "guest_hle_generated.inc"

static void register_rule(const char* full_name) {
    const std::string entry(full_name);
    const size_t bang = entry.find('!');
    if (bang == std::string::npos)
        throw GuestStop("invalid generated HLE rule name");
    const std::string dll = entry.substr(0, bang);
    const std::string name = entry.substr(bang + 1);
    const recomp_func_t function = resolveGeneratedHle(dll, name);
    if (!function)
        throw GuestStop("missing generated HLE rule for " + entry);
    imports.push_back({entry, function});
}

int main() {
    try {
        memory = &mock_memory;
        heaps = &mock_heaps;
        g_esp = mockStackTop;
        static const char* const rules[] = {
            "kernel32.dll!FindResourceW",       "kernel32.dll!GetDiskFreeSpaceA",
            "kernel32.dll!GetDiskFreeSpaceExA", "kernel32.dll!GlobalAlloc",
            "kernel32.dll!GlobalFree",          "kernel32.dll!lstrcmpiA",
        };
        for (const char* rule : rules)
            register_rule(rule);
        if (resolveGeneratedHle("kernel32.dll", "MissingExport") != nullptr ||
            resolveGeneratedHle("user32.dll", "lstrcmpiA") != nullptr)
            throw GuestStop("generated resolver accepted an unknown export");
        testGeneratedHle();
        std::printf("generated_hle: %zu rules passed standalone self-test\n", imports.size());
        return 0;
    } catch (const std::exception& error) {
        std::fprintf(stderr, "FAIL: %s\n", error.what());
        return 1;
    }
}
