// SPDX-License-Identifier: MIT
// Graphical input remapper for the Linux player (PC).
//
// The mapping data, parsing and config serialization live in the shared
// runtime/input_mapping module so the Linux SDL3 shell and the future Android
// settings shell exercise the same tested contract.
#include <SDL3/SDL.h>

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <string>
#include <vector>

#include "input_mapping.h"

namespace {

std::string keyName(const std::string& name) {
    const SDL_Scancode scancode = SDL_GetScancodeFromName(name.c_str());
    if (scancode == SDL_SCANCODE_UNKNOWN) return "?";
    const char* resolved = SDL_GetScancodeName(scancode);
    return resolved && *resolved ? resolved : "?";
}

std::string configPath(const char* argv0) {
    if (const char* explicitPath = std::getenv("NFSU2_CONFIG")) {
        if (explicitPath[0] != '\0') return explicitPath;
    }
    if (std::ifstream("nfsu2-player.conf").good()) return "nfsu2-player.conf";
    std::string path = argv0 ? argv0 : "";
    const size_t slash = path.find_last_of('/');
    if (slash != std::string::npos) {
        path = path.substr(0, slash) + "/nfsu2-player.conf";
        if (std::ifstream(path).good()) return path;
    }
    return "nfsu2-player.conf";
}

void drawText(SDL_Renderer* renderer, float x, float y, const char* text, SDL_Color color) {
    SDL_SetRenderDrawColor(renderer, color.r, color.g, color.b, color.a);
    SDL_RenderDebugText(renderer, x, y, text);
}

} // namespace

int main(int argc, char** argv) {
    const auto& targets = nfsu2::inputTargets();
    auto bindings = nfsu2::defaultInputBindings();

    if (!SDL_Init(SDL_INIT_VIDEO)) {
        std::fprintf(stderr, "nfsu2-input: SDL_Init failed: %s\n", SDL_GetError());
        return 1;
    }
    SDL_Window* window = SDL_CreateWindow("NFSU2 Input Mapper", 960, 600, SDL_WINDOW_RESIZABLE);
    if (window == nullptr) {
        std::fprintf(stderr, "nfsu2-input: window failed: %s\n", SDL_GetError());
        return 1;
    }
    SDL_Renderer* renderer = SDL_CreateRenderer(window, nullptr);
    if (renderer == nullptr) {
        std::fprintf(stderr, "nfsu2-input: renderer failed: %s\n", SDL_GetError());
        return 1;
    }
    SDL_SetRenderScale(renderer, 2.0f, 2.0f);

    const std::string path = configPath(argc > 0 ? argv[0] : nullptr);
    nfsu2::loadInputBindings(path, bindings);
    int selected = 0;
    bool binding = false;
    std::string status = "Enter: asignar   S: guardar   R: reset   Q: salir";
    bool running = true;

    while (running) {
        SDL_Event event;
        while (SDL_PollEvent(&event)) {
            if (event.type == SDL_EVENT_QUIT) {
                running = false;
            } else if (event.type == SDL_EVENT_KEY_DOWN) {
                const SDL_Scancode scancode = event.key.scancode;
                if (binding) {
                    if (scancode == SDL_SCANCODE_ESCAPE) {
                        binding = false;
                        status = "Asignacion cancelada";
                    } else {
                        const char* name = SDL_GetScancodeName(scancode);
                        bindings[selected].physicalKey = name && *name ? name : "";
                        binding = false;
                        status = std::string("Asignado: ") + targets[selected].label + " = " +
                                 keyName(bindings[selected].physicalKey);
                    }
                    continue;
                }
                if (scancode == SDL_SCANCODE_UP) selected = (selected + int(targets.size()) - 1) % int(targets.size());
                else if (scancode == SDL_SCANCODE_DOWN) selected = (selected + 1) % int(targets.size());
                else if (scancode == SDL_SCANCODE_RETURN) {
                    binding = true;
                    status = std::string("Pulsa una tecla para '") + targets[selected].label + "' (Esc cancela)";
                } else if (scancode == SDL_SCANCODE_S) {
                    status = nfsu2::saveInputBindings(path, bindings) ? ("Guardado en " + path) : "ERROR al guardar";
                } else if (scancode == SDL_SCANCODE_R) {
                    bindings = nfsu2::defaultInputBindings();
                    status = "Valores por defecto";
                } else if (scancode == SDL_SCANCODE_Q || scancode == SDL_SCANCODE_ESCAPE) {
                    running = false;
                }
            } else if (event.type == SDL_EVENT_MOUSE_BUTTON_DOWN) {
                if (event.button.button == SDL_BUTTON_LEFT) {
                    const float y = event.button.y / 2.0f;
                    const int row = int((y - 44.0f) / 18.0f);
                    if (row >= 0 && row < int(targets.size())) selected = row;
                }
            }
        }

        SDL_SetRenderDrawColor(renderer, 18, 20, 24, 255);
        SDL_RenderClear(renderer);
        drawText(renderer, 16, 14, "NFSU2 - Remapeo de teclas", {235, 240, 245, 255});
        drawText(renderer, 16, 28, "Tecla fisica -> tecla que espera el juego (DIK)", {150, 160, 170, 255});
        for (int i = 0; i < int(targets.size()); ++i) {
            const float y = 44.0f + 18.0f * float(i);
            const bool isSelected = i == selected;
            if (isSelected) {
                SDL_SetRenderDrawColor(renderer, 40, 90, 60, 255);
                SDL_FRect bar{12.0f, y - 3.0f, 456.0f, 16.0f};
                SDL_RenderFillRect(renderer, &bar);
            }
            char line[160];
            const std::string shownKey = keyName(bindings[i].physicalKey);
            std::snprintf(line, sizeof(line), "%-18s  %-10s  DIK %02x",
                          targets[i].label, shownKey.c_str(), bindings[i].dik);
            drawText(renderer, 18, y, line, isSelected ? SDL_Color{255, 255, 255, 255}
                                                       : SDL_Color{200, 205, 210, 255});
        }
        drawText(renderer, 16, 288, status.c_str(), {180, 220, 180, 255});
        SDL_RenderPresent(renderer);
        SDL_Delay(8);
    }

    SDL_DestroyRenderer(renderer);
    SDL_DestroyWindow(window);
    SDL_Quit();
    return 0;
}
