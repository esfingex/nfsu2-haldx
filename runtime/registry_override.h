// SPDX-License-Identifier: MIT
// In-memory registry overrides for visual game settings (no file writes).
#pragma once

#include <cctype>
#include <cstddef>
#include <cstdint>
#include <string>

namespace nfsu2 {

struct RegistryOverride {
    const char* name;
    const char* env;
};

inline const RegistryOverride* registryOverrides(std::size_t& count) {
    static const RegistryOverride kOverrides[] = {
        {"g_lightstreaksenable", "NFSU2_LIGHT_STREAKS"},
        {"g_lightglowenable", "NFSU2_LIGHT_GLOW"},
        {"g_overbrightenable", "NFSU2_OVERBRIGHT"},
        {"g_motionblurenable", "NFSU2_MOTION_BLUR"},
        {"g_bleachbypassenable", "NFSU2_BLEACH_BYPASS"},
        {"g_fogenable", "NFSU2_FOG"},
        {"g_horizonfogenable", "NFSU2_HORIZON_FOG"},
        {"g_depthoffieldenable", "NFSU2_DEPTH_OF_FIELD"},
        {"g_carheadlightenable", "NFSU2_CAR_HEADLIGHTS"},
    };
    count = sizeof(kOverrides) / sizeof(kOverrides[0]);
    return kOverrides;
}

inline const char* registryOverrideEnv(const std::string& name) {
    std::size_t count = 0;
    const RegistryOverride* overrides = registryOverrides(count);
    for (std::size_t i = 0; i < count; ++i) {
        if (name == overrides[i].name)
            return overrides[i].env;
    }
    return nullptr;
}

inline bool parseRegistryBool(const char* text, uint32_t& value) {
    if (!text)
        return false;
    std::string lowered;
    for (const char* p = text; *p; ++p) {
        if (std::isspace(static_cast<unsigned char>(*p)))
            continue;
        lowered.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(*p))));
    }
    if (lowered == "1" || lowered == "true" || lowered == "on" || lowered == "yes") {
        value = 1;
        return true;
    }
    if (lowered == "0" || lowered == "false" || lowered == "off" || lowered == "no") {
        value = 0;
        return true;
    }
    return false;
}

} // namespace nfsu2
