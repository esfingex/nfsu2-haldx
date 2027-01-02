// SPDX-License-Identifier: MIT
// Standalone tests for the NFSU2 GameProfile facts and policy callbacks.
#include "guest_profile.h"
#include "mods.h"
#include "registry_override.h"

#include <chrono>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <haldx/runtime/game_profile.h>
#include <string>
#include <system_error>
#include <vector>

namespace nfsu2 {
bool modsResolveFile(const std::string& relative_lower, std::string& host_path) {
    if (relative_lower == "overlay/probe.bin") {
        host_path = "stub-overlay/probe.bin";
        return true;
    }
    return false;
}
} // namespace nfsu2

namespace {

void setEnv(const char* name, const char* value) {
#ifdef _WIN32
    _putenv_s(name, value ? value : "");
#else
    if (value)
        setenv(name, value, 1);
    else
        unsetenv(name);
#endif
}

bool writeFile(const std::filesystem::path& path, const char* contents = "x") {
    std::error_code error;
    std::filesystem::create_directories(path.parent_path(), error);
    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    out << contents;
    return static_cast<bool>(out);
}

uint32_t readU32(const std::vector<uint8_t>& bytes) {
    uint32_t value = 0;
    std::memcpy(&value, bytes.data(), sizeof(value));
    return value;
}

void writeU32(std::vector<uint8_t>& bytes, uint32_t value) {
    bytes.assign(4, 0);
    std::memcpy(bytes.data(), &value, sizeof(value));
}

} // namespace

int main() {
    const auto unique = std::chrono::steady_clock::now().time_since_epoch().count();
    const std::filesystem::path root =
        std::filesystem::temp_directory_path() / ("nfsu2_profile_test_" + std::to_string(unique));
    std::error_code error;
    std::filesystem::create_directories(root / "LANGUAGES", error);
    std::filesystem::create_directories(root / "memcard", error);
    if (error)
        return 1;

    configureNfsu2GameProfile(root.string());
    const auto& profile = haldx::runtime::gameProfile();
    if (profile.guest_root != "C:\\nfsu2" || profile.guest_executable != "C:\\nfsu2\\SPEED2.EXE" ||
        profile.executable_name != "SPEED2.EXE" || profile.host_game_root != root.string() ||
        profile.image_base != 0x00400000u ||
        profile.persisted_registry_file != "nfsu2_registry.dat" || profile.modules.size() != 1 ||
        profile.modules[0].name != "server.dll" || !profile.map_guest_path ||
        !profile.resolve_host_path || !profile.is_disc_check_switch ||
        !profile.is_expected_missing_path || !profile.skip_file || !profile.observe_file_read ||
        !profile.observe_file_io || !profile.clamp_registry_write || !profile.persist_registry ||
        !profile.tune_worker_thread) {
        std::filesystem::remove_all(root, error);
        return 2;
    }

    std::string mapped;
    if (!writeFile(root / "LANGUAGES" / "Espanol.bin") ||
        !profile.map_guest_path(nullptr, "c:/nfsu2/languages/spanish.bin", mapped) ||
        mapped != "LANGUAGES/Espanol.bin" ||
        !profile.map_guest_path(nullptr, "c:/nfsu2/languages/espanol.bin", mapped) ||
        mapped != "LANGUAGES/Espanol.bin") {
        std::filesystem::remove_all(root, error);
        return 3;
    }
    if (!writeFile(root / "LANGUAGES" / "Spanish.bin") ||
        profile.map_guest_path(nullptr, "c:/nfsu2/languages/spanish.bin", mapped)) {
        std::filesystem::remove_all(root, error);
        return 4;
    }
    if (!writeFile(root / "LANGUAGES" / "agree.esp") ||
        !profile.map_guest_path(nullptr, "c:/nfsu2/languages/agree.spa", mapped) ||
        mapped != "LANGUAGES/agree.esp") {
        std::filesystem::remove_all(root, error);
        return 5;
    }
    if (!writeFile(root / "memcard" / "LOCALE_ESPANOL.loc") ||
        !profile.map_guest_path(nullptr, "c:/nfsu2/memcard/locale_spanish.loc", mapped) ||
        mapped != "memcard/LOCALE_ESPANOL.loc") {
        std::filesystem::remove_all(root, error);
        return 6;
    }
    if (profile.map_guest_path(nullptr, "c:/nfsu2/languages/french.bin", mapped)) {
        std::filesystem::remove_all(root, error);
        return 7;
    }

    if (!profile.is_disc_check_switch(nullptr, (root / "foobar").string()) ||
        profile.is_disc_check_switch(nullptr, (root / "other").string()) ||
        !writeFile(root / "foobar") ||
        profile.is_disc_check_switch(nullptr, (root / "foobar").string())) {
        std::filesystem::remove_all(root, error);
        return 8;
    }

    if (profile.is_expected_missing_path(nullptr, "cars/civic/geometry.bin")) {
        std::filesystem::remove_all(root, error);
        return 9;
    }
    if (!writeFile(root / "CARS" / "CORSA" / "GEOMETRY.BIN") ||
        !writeFile(root / "CARS" / "PEUGOT106" / "GEOMETRY.BIN") ||
        !profile.is_expected_missing_path(nullptr, "cars/civic/geometry.bin") ||
        profile.is_expected_missing_path(nullptr, "cars/corsa/geometry.bin")) {
        std::filesystem::remove_all(root, error);
        return 10;
    }
    if (!writeFile(root / "CARS" / "CIVIC" / "GEOMETRY.BIN") ||
        !writeFile(root / "CARS" / "RSX" / "GEOMETRY.BIN") ||
        profile.is_expected_missing_path(nullptr, "cars/civic/geometry.bin")) {
        std::filesystem::remove_all(root, error);
        return 11;
    }
    std::filesystem::remove(root / "CARS" / "CORSA" / "GEOMETRY.BIN", error);
    if (!profile.is_expected_missing_path(nullptr, "cars/corsa/geometry.bin") ||
        !profile.is_expected_missing_path(nullptr, "cars/peugot106/geometry.bin") ||
        profile.is_expected_missing_path(nullptr, "cars/civic/geometry.bin")) {
        std::filesystem::remove_all(root, error);
        return 12;
    }

    setEnv("NFSU2_SKIP_MOVIES", nullptr);
    if (profile.skip_file(nullptr, "movies/intro.vp6")) {
        std::filesystem::remove_all(root, error);
        return 13;
    }
    setEnv("NFSU2_SKIP_MOVIES", "1");
    if (!profile.skip_file(nullptr, "movies/intro.vp6") ||
        profile.skip_file(nullptr, "movies/intro.bin")) {
        setEnv("NFSU2_SKIP_MOVIES", nullptr);
        std::filesystem::remove_all(root, error);
        return 14;
    }
    setEnv("NFSU2_SKIP_MOVIES", nullptr);

    std::vector<uint8_t> bytes;
    writeU32(bytes, 7);
    profile.clamp_registry_write(nullptr, "g_carheadlightenable", bytes);
    if (readU32(bytes) != 1) {
        std::filesystem::remove_all(root, error);
        return 15;
    }
    writeU32(bytes, 1);
    profile.clamp_registry_write(nullptr, "g_carheadlightenable", bytes);
    if (readU32(bytes) != 1) {
        std::filesystem::remove_all(root, error);
        return 16;
    }
    writeU32(bytes, 9);
    profile.clamp_registry_write(nullptr, "g_racingresolution", bytes);
    if (readU32(bytes) != 5) {
        std::filesystem::remove_all(root, error);
        return 17;
    }
    writeU32(bytes, 4);
    profile.clamp_registry_write(nullptr, "g_racingresolution", bytes);
    if (readU32(bytes) != 4) {
        std::filesystem::remove_all(root, error);
        return 18;
    }
    writeU32(bytes, 123);
    profile.clamp_registry_write(nullptr, "something_else", bytes);
    if (readU32(bytes) != 123) {
        std::filesystem::remove_all(root, error);
        return 19;
    }
    bytes.assign(2, 0xFF);
    profile.clamp_registry_write(nullptr, "g_racingresolution", bytes);
    if (bytes.size() != 2 || bytes[0] != 0xFF || bytes[1] != 0xFF) {
        std::filesystem::remove_all(root, error);
        return 20;
    }

    if (profile.persist_registry(nullptr, "install dir") ||
        profile.persist_registry(nullptr, "language") ||
        profile.persist_registry(nullptr, "g_fsaalevel") ||
        !profile.persist_registry(nullptr, "g_racingresolution") ||
        !profile.persist_registry(nullptr, "g_carheadlightenable")) {
        std::filesystem::remove_all(root, error);
        return 21;
    }

    std::string host;
    if (!profile.resolve_host_path(nullptr, "overlay/probe.bin", host) ||
        host != "stub-overlay/probe.bin" ||
        profile.resolve_host_path(nullptr, "overlay/missing.bin", host)) {
        std::filesystem::remove_all(root, error);
        return 22;
    }

    const NfsFileReadStats before = nfsFileReadStats();
    profile.observe_file_io(nullptr, 0, "game.bin", 0, 120);
    profile.observe_file_io(nullptr, 1, "game.bin", 64, 80);
    profile.observe_file_io(nullptr, 2, "game.bin", 16, 40);
    profile.observe_file_read(nullptr, 0x1234u, "movies/intro.vp6", 5, 64);
    const NfsFileReadStats after = nfsFileReadStats();
    if (after.opens != before.opens + 1 || after.open_ns != before.open_ns + 120 ||
        after.read_ns != before.read_ns + 80 || after.reads != before.reads + 1 ||
        after.bytes != before.bytes + 64) {
        std::filesystem::remove_all(root, error);
        return 23;
    }

    std::size_t overrideCount = 0;
    const nfsu2::RegistryOverride* overrides = nfsu2::registryOverrides(overrideCount);
    if (!overrides || overrideCount < 9 ||
        std::strcmp(nfsu2::registryOverrideEnv("g_lightstreaksenable"), "NFSU2_LIGHT_STREAKS") !=
            0 ||
        std::strcmp(nfsu2::registryOverrideEnv("g_overbrightenable"), "NFSU2_OVERBRIGHT") != 0 ||
        nfsu2::registryOverrideEnv("unknown_key") != nullptr) {
        std::filesystem::remove_all(root, error);
        return 24;
    }
    uint32_t parsed = 2;
    if (!nfsu2::parseRegistryBool("on", parsed) || parsed != 1 ||
        !nfsu2::parseRegistryBool(" 0 ", parsed) || parsed != 0 ||
        !nfsu2::parseRegistryBool("false", parsed) || parsed != 0) {
        std::filesystem::remove_all(root, error);
        return 25;
    }
    if (nfsu2::parseRegistryBool("2", parsed) || nfsu2::parseRegistryBool("", parsed)) {
        std::filesystem::remove_all(root, error);
        return 26;
    }

    std::filesystem::remove_all(root, error);
    return 0;
}
