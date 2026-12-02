// SPDX-License-Identifier: MIT
#include "player_config.h"

#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <string>
#include <vector>

#ifdef __linux__
#include <unistd.h>
#endif

namespace {

struct ConfigKey {
    const char* name;
    const char* environment;
};

// Every runtime knob is already consumed through getenv() by the player and
// the guest runtime; the config file just gives them a stable home.
constexpr ConfigKey configKeys[] = {
    {"game_root", "NFSU2_GAME_ROOT"},
    {"language", "NFSU2_LANGUAGE"},
    {"skip_movies", "NFSU2_SKIP_MOVIES"},
    {"no_audio", "NFSU2_NO_AUDIO"},
    {"no_cull", "NFSU2_NO_CULL"},
    {"guest_backbuffer", "NFSU2_GUEST_BACKBUFFER"},
    {"cpu_textures", "NFSU2_CPU_TEXTURES"},
    {"backbuffers", "NFSU2_BACKBUFFERS"},
    {"renderer", "NFSU2_RENDERER"},
    {"stall_ms", "NFSU2_STALL_MS"},
    {"type_name", "NFSU2_TYPE_NAME"},
    {"synthetic_keys", "NFSU2_SYNTHETIC_KEYS"},
    {"type_name_at", "NFSU2_TYPE_NAME_AT"},
    {"key_script", "NFSU2_KEY_SCRIPT"},
    {"use_rust_resources", "NFSU2_USE_RUST_RESOURCES"},
};

std::string trim(std::string value) {
    size_t first = 0;
    while (first < value.size() && std::isspace(static_cast<unsigned char>(value[first]))) {
        ++first;
    }
    size_t last = value.size();
    while (last > first && std::isspace(static_cast<unsigned char>(value[last - 1]))) {
        --last;
    }
    value = value.substr(first, last - first);
    if (value.size() >= 2 &&
        ((value.front() == '"' && value.back() == '"') ||
         (value.front() == '\'' && value.back() == '\''))) {
        value = value.substr(1, value.size() - 2);
    }
    return value;
}

std::string lowercase(std::string value) {
    for (char& character : value) {
        character = static_cast<char>(std::tolower(static_cast<unsigned char>(character)));
    }
    return value;
}

const ConfigKey* lookup(const std::string& name) {
    for (const auto& key : configKeys) {
        if (name == key.name) {
            return &key;
        }
    }
    return nullptr;
}

std::string executableDirectory(const char* argv0) {
    std::string path;
#ifdef __linux__
    char buffer[4096];
    const ssize_t length = ::readlink("/proc/self/exe", buffer, sizeof(buffer) - 1);
    if (length > 0) {
        path.assign(buffer, static_cast<size_t>(length));
    }
#endif
    if (path.empty() && argv0 != nullptr) {
        path = argv0;
    }
    const size_t slash = path.find_last_of('/');
    if (slash == std::string::npos) {
        return ".";
    }
    return path.substr(0, slash);
}

bool readable(const std::string& path) {
    std::ifstream file(path);
    return file.good();
}

std::string findConfig(const char* argv0) {
    if (const char* explicitPath = std::getenv("NFSU2_CONFIG")) {
        if (explicitPath[0] != '\0') {
            return explicitPath;
        }
    }
    const std::vector<std::string> candidates = {
        "nfsu2-player.conf",
        executableDirectory(argv0) + "/nfsu2-player.conf",
    };
    for (const auto& candidate : candidates) {
        if (readable(candidate)) {
            return candidate;
        }
    }
    if (const char* home = std::getenv("HOME")) {
        const char* xdg = std::getenv("XDG_CONFIG_HOME");
        const std::string base = (xdg && xdg[0] != '\0') ? std::string(xdg)
                                                          : std::string(home) + "/.config";
        const std::string userConfig = base + "/nfsu2-haldx/player.conf";
        if (readable(userConfig)) {
            return userConfig;
        }
    }
    return {};
}

} // namespace

std::string nfsu2_apply_player_config(const char* argv0) {
    const std::string path = findConfig(argv0);
    if (path.empty()) {
        return {};
    }
    std::ifstream file(path);
    if (!file) {
        std::fprintf(stderr, "nfsu2-player: cannot read config %s\n", path.c_str());
        return {};
    }

    unsigned applied = 0;
    std::string line;
    unsigned lineNumber = 0;
    while (std::getline(file, line)) {
        ++lineNumber;
        if (!line.empty() && line.back() == '\r') {
            line.pop_back();
        }
        const size_t comment = line.find_first_of("#;");
        if (comment != std::string::npos) {
            line.erase(comment);
        }
        line = trim(line);
        if (line.empty()) {
            continue;
        }
        const size_t equals = line.find('=');
        if (equals == std::string::npos) {
            std::fprintf(stderr, "nfsu2-player: %s:%u: expected key=value\n",
                         path.c_str(), lineNumber);
            continue;
        }
        const std::string name = lowercase(trim(line.substr(0, equals)));
        const std::string value = trim(line.substr(equals + 1));
        const ConfigKey* key = lookup(name);
        if (key == nullptr) {
            std::fprintf(stderr, "nfsu2-player: %s:%u: unknown key '%s'\n",
                         path.c_str(), lineNumber, name.c_str());
            continue;
        }
        // Environment variables win over the file: they are the explicit,
        // one-off override.
        if (std::getenv(key->environment) == nullptr) {
            ::setenv(key->environment, value.c_str(), 1);
            ++applied;
        }
    }
    std::fprintf(stderr, "nfsu2-player: config %s (%u keys)\n", path.c_str(), applied);
    return path;
}
