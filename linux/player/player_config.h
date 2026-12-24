// SPDX-License-Identifier: MIT
// Player configuration loader.
//
// The player reads a small key=value file before initializing SDL and the
// guest runtime, and maps each key onto the environment variable the runtime
// already understands. Real environment variables keep precedence, so a one-off
// shell override still works.
#pragma once

#include <string>

// Applies the first configuration file found to the process environment.
// Returns the path that was read, or an empty string when no file exists.
std::string nfsu2_apply_player_config(const char* argv0);

// Applies the config and then the language env override. Safe to call from
// both nfsu2-player and the haldx interactive cartridge entry point.
std::string nfsu2_prepare_player_environment(const char* argv0);
