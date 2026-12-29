// SPDX-License-Identifier: MIT
#include "guest_profile.h"

#include "mods.h"
#include "performance_tuner.h"
#include "runtime_log.h"

#include <atomic>
#include <cctype>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <haldx/runtime/game_profile.h>
#include <string>
#include <system_error>
#include <vector>

namespace {

std::string lowerCopy(std::string value) {
    for (char& c : value) {
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    }
    return value;
}

std::filesystem::path safeCanonical(const std::filesystem::path& path) {
    std::error_code error;
    auto resolved = std::filesystem::weakly_canonical(path, error);
    return (!error && !resolved.empty()) ? resolved : path.lexically_normal();
}

bool mapGuestPath(void*, const std::string& normalized_guest, std::string& mapped) {
    const auto& profile = haldx::runtime::gameProfile();
    const std::filesystem::path root(profile.host_game_root);
    std::error_code error;
    // Spanish / Español aliases (languages/spanish.bin <-> espanol.bin, etc).
    if (normalized_guest.find("languages/spanish.bin") != std::string::npos ||
        normalized_guest.find("languages/espanol.bin") != std::string::npos) {
        if (!std::filesystem::exists(root / "LANGUAGES" / "Spanish.bin", error) &&
            !std::filesystem::exists(root / "LANGUAGES" / "spanish.bin", error)) {
            if (std::filesystem::exists(root / "LANGUAGES" / "Espanol.bin", error)) {
                mapped = "LANGUAGES/Espanol.bin";
                return true;
            }
            if (std::filesystem::exists(root / "LANGUAGES" / "espanol.bin", error)) {
                mapped = "LANGUAGES/espanol.bin";
                return true;
            }
        }
    } else if (normalized_guest.find("agree.spa") != std::string::npos ||
               normalized_guest.find("agree.esp") != std::string::npos) {
        if (!std::filesystem::exists(root / "LANGUAGES" / "agree.spa", error) &&
            std::filesystem::exists(root / "LANGUAGES" / "agree.esp", error)) {
            mapped = "LANGUAGES/agree.esp";
            return true;
        }
    } else if (normalized_guest.find("memcard/locale_spanish.loc") != std::string::npos ||
               normalized_guest.find("memcard/locale_espanol.loc") != std::string::npos) {
        if (!std::filesystem::exists(root / "memcard" / "LOCALE_SPANISH.loc", error) &&
            !std::filesystem::exists(root / "memcard" / "locale_spanish.loc", error)) {
            if (std::filesystem::exists(root / "memcard" / "LOCALE_ESPANOL.loc", error)) {
                mapped = "memcard/LOCALE_ESPANOL.loc";
                return true;
            }
            if (std::filesystem::exists(root / "memcard" / "locale_espanol.loc", error)) {
                mapped = "memcard/locale_espanol.loc";
                return true;
            }
        }
    }
    return false;
}

bool resolveModHostPath(void*, const std::string& relative_lower, std::string& host_path) {
    return nfsu2::modsResolveFile(relative_lower, host_path);
}

bool isDiscCheckSwitch(void*, const std::string& host_path) {
    const auto& profile = haldx::runtime::gameProfile();
    const std::filesystem::path path(host_path);
    std::error_code error;
    return lowerCopy(path.filename().string()) == "foobar" &&
           !std::filesystem::exists(path, error) &&
           safeCanonical(path.parent_path()) == safeCanonical(profile.host_game_root);
}

bool isExpectedMissingPath(void*, const std::string& relative_lower) {
    const auto& profile = haldx::runtime::gameProfile();
    if (relative_lower.rfind("cars/", 0) != 0) {
        return false;
    }
    const std::filesystem::path root(profile.host_game_root);
    auto has = [&](const char* file) {
        std::error_code error;
        return std::filesystem::is_regular_file(root / file, error);
    };
    const bool european = has("CARS/CORSA/GEOMETRY.BIN") && has("CARS/PEUGOT106/GEOMETRY.BIN");
    const bool north_american = has("CARS/CIVIC/GEOMETRY.BIN") && has("CARS/RSX/GEOMETRY.BIN");
    if (european && !north_american) {
        return relative_lower.rfind("cars/civic/", 0) == 0 ||
               relative_lower.rfind("cars/rsx/", 0) == 0;
    }
    if (north_american && !european) {
        return relative_lower.rfind("cars/corsa/", 0) == 0 ||
               relative_lower.rfind("cars/peugot106/", 0) == 0;
    }
    return false;
}

bool skipFile(void*, const std::string& requested_lower) {
    if (std::getenv("NFSU2_SKIP_MOVIES") == nullptr) {
        return false;
    }
    return requested_lower.size() >= 4 &&
           requested_lower.compare(requested_lower.size() - 4, 4, ".vp6") == 0;
}

std::atomic<uint64_t> g_file_read_bytes{0};
std::atomic<uint64_t> g_file_read_count{0};
std::atomic<uint64_t> g_file_opens{0};
std::atomic<uint64_t> g_file_read_ns{0};
std::atomic<uint64_t> g_file_open_ns{0};

void observeFileIo(void*, int op, const std::string&, uint64_t, uint64_t ns) {
    if (op == 0) {
        g_file_opens.fetch_add(1, std::memory_order_relaxed);
        g_file_open_ns.fetch_add(ns, std::memory_order_relaxed);
    } else if (op == 1) {
        g_file_read_ns.fetch_add(ns, std::memory_order_relaxed);
    }
}

void observeFileRead(void*, uint32_t handle, const std::string& probe_path, uint64_t offset,
                     size_t count) {
    g_file_read_bytes.fetch_add(count, std::memory_order_relaxed);
    g_file_read_count.fetch_add(1, std::memory_order_relaxed);
    static const bool enabled = std::getenv("NFSU2_MOVIE_TRACE") != nullptr;
    if (!enabled || lowerCopy(probe_path).find(".vp6") == std::string::npos) {
        return;
    }
    NFS_RUNTIME_LOG(ANDROID_LOG_INFO, "NFSU2", "Movie read %s handle=%08x off=%llu count=%zd",
                    probe_path.c_str(), handle, static_cast<unsigned long long>(offset), count);
}

void clampRegistryWrite(void*, const std::string& lower_name, std::vector<uint8_t>& bytes) {
    if (bytes.size() < 4) {
        return;
    }
    if (lower_name == "g_carheadlightenable") {
        uint32_t value = 0;
        std::memcpy(&value, bytes.data(), 4);
        if (value > 1) {
            value = 1;
            std::memcpy(bytes.data(), &value, 4);
        }
    } else if (lower_name == "g_racingresolution") {
        uint32_t value = 0;
        std::memcpy(&value, bytes.data(), 4);
        if (value > 5) {
            value = 5;
            std::memcpy(bytes.data(), &value, 4);
        }
    }
}

bool persistRegistry(void*, const std::string& lower_name) {
    return lower_name != "install dir" && lower_name != "language" &&
           lower_name != "g_fsaalevel";
}

void tuneWorkerThread(void*, bool timer) {
    nfs_perf::tuneThread(timer ? nfs_perf::ThreadRole::BACKGROUND_WORKER
                               : nfs_perf::ThreadRole::GUEST_AUDIO,
                         "NFSU2-Worker");
}

} // namespace

NfsFileReadStats nfsFileReadStats() {
    return {g_file_read_bytes.load(std::memory_order_relaxed),
            g_file_read_count.load(std::memory_order_relaxed),
            g_file_opens.load(std::memory_order_relaxed),
            g_file_read_ns.load(std::memory_order_relaxed),
            g_file_open_ns.load(std::memory_order_relaxed)};
}

void configureNfsu2GameProfile(const std::string& host_game_root) {
    haldx::runtime::resetGameProfile();
    auto& profile = haldx::runtime::gameProfile();
    profile.guest_root = "C:\\nfsu2";
    profile.guest_root_lower = "c:/nfsu2";
    profile.guest_executable = "C:\\nfsu2\\SPEED2.EXE";
    profile.executable_name = "SPEED2.EXE";
    profile.executable_name_lower = "speed2.exe";
    profile.command_line = "\"C:\\nfsu2\\SPEED2.EXE\"";
    profile.guest_environment_path = "C:\\nfsu2";
    profile.persisted_registry_file = "android_registry.dat";
    profile.host_game_root = host_game_root;
    profile.image_base = 0x00400000u;
    profile.image_size = 0x00532000u;
    profile.entry_rva = 0x0035bcc7u;
    profile.pointer_xor = 0x51c39a71u;
    profile.modules = {{"server.dll", 0x00a00000u, 0x10000000u, 0x00058000u}};
    profile.map_guest_path = mapGuestPath;
    profile.resolve_host_path = resolveModHostPath;
    profile.is_disc_check_switch = isDiscCheckSwitch;
    profile.is_expected_missing_path = isExpectedMissingPath;
    profile.skip_file = skipFile;
    profile.observe_file_read = observeFileRead;
    profile.observe_file_io = observeFileIo;
    profile.clamp_registry_write = clampRegistryWrite;
    profile.persist_registry = persistRegistry;
    profile.tune_worker_thread = tuneWorkerThread;
}
