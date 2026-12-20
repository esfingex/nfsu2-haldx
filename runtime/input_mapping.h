// SPDX-License-Identifier: MIT
// Shared input-mapping model for the nfsu2 player tools.
//
// The model is platform independent: it maps each guest action to a physical
// key name (SDL scancode name on Linux; the platform UI decides how to present
// it) and persists the `keymap = name:DIK,...` line in nfsu2-player.conf.
// Linux and Android UI shells use the same model and serialization contract.
#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace nfsu2 {

struct InputTarget {
    const char* label;
    uint32_t dik;
    const char* defaultKey;
};

struct InputBinding {
    uint32_t dik = 0;
    std::string physicalKey;
};

// Canonical game actions exposed by the remapper.
const std::vector<InputTarget>& inputTargets();

// One binding per target, initialized with the target default keys.
std::vector<InputBinding> defaultInputBindings();

// Parses the `keymap = ...` line from path, updating matching bindings.
// Unknown keys/actions and unrelated config lines are ignored.
void loadInputBindings(const std::string& path, std::vector<InputBinding>& bindings);

// Rewrites only the `keymap` line in path, preserving every other line
// (including `padmap` and comments). Returns false on I/O failure.
bool saveInputBindings(const std::string& path, const std::vector<InputBinding>& bindings);

} // namespace nfsu2
