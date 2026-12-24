// SPDX-License-Identifier: MIT
// Minimal Linux player host: SDL2 window/events + DXVK Native D3D9 + the
// portable guest runtime. This is the first playable path; it will grow into
// the haldx platform backend.
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <string>
#include <thread>

#include <SDL.h>
#include <SDL_vulkan.h>

#include <haldx/player/d3d9_bridge.h>
#include "guest_runtime.h"
#include <haldx/player/anative_window.h>

namespace {

int dik_from_scancode(SDL_Scancode scancode) {
    switch (scancode) {
    case SDL_SCANCODE_ESCAPE:
        return 0x01;
    case SDL_SCANCODE_1:
        return 0x02;
    case SDL_SCANCODE_2:
        return 0x03;
    case SDL_SCANCODE_3:
        return 0x04;
    case SDL_SCANCODE_4:
        return 0x05;
    case SDL_SCANCODE_5:
        return 0x06;
    case SDL_SCANCODE_TAB:
        return 0x0F;
    case SDL_SCANCODE_Q:
        return 0x10;
    case SDL_SCANCODE_W:
        return 0x11;
    case SDL_SCANCODE_E:
        return 0x12;
    case SDL_SCANCODE_R:
        return 0x13;
    case SDL_SCANCODE_T:
        return 0x14;
    case SDL_SCANCODE_Y:
        return 0x15;
    case SDL_SCANCODE_U:
        return 0x16;
    case SDL_SCANCODE_I:
        return 0x17;
    case SDL_SCANCODE_O:
        return 0x18;
    case SDL_SCANCODE_P:
        return 0x19;
    case SDL_SCANCODE_RETURN:
        return 0x1C;
    case SDL_SCANCODE_LCTRL:
        return 0x1D;
    case SDL_SCANCODE_A:
        return 0x1E;
    case SDL_SCANCODE_S:
        return 0x1F;
    case SDL_SCANCODE_D:
        return 0x20;
    case SDL_SCANCODE_F:
        return 0x21;
    case SDL_SCANCODE_G:
        return 0x22;
    case SDL_SCANCODE_H:
        return 0x23;
    case SDL_SCANCODE_J:
        return 0x24;
    case SDL_SCANCODE_K:
        return 0x25;
    case SDL_SCANCODE_L:
        return 0x26;
    case SDL_SCANCODE_LSHIFT:
        return 0x2A;
    case SDL_SCANCODE_Z:
        return 0x2C;
    case SDL_SCANCODE_X:
        return 0x2D;
    case SDL_SCANCODE_C:
        return 0x2E;
    case SDL_SCANCODE_V:
        return 0x2F;
    case SDL_SCANCODE_B:
        return 0x30;
    case SDL_SCANCODE_N:
        return 0x31;
    case SDL_SCANCODE_M:
        return 0x32;
    case SDL_SCANCODE_SPACE:
        return 0x39;
    case SDL_SCANCODE_F1:
        return 0x3B;
    case SDL_SCANCODE_F2:
        return 0x3C;
    case SDL_SCANCODE_F3:
        return 0x3D;
    case SDL_SCANCODE_F4:
        return 0x3E;
    case SDL_SCANCODE_F5:
        return 0x3F;
    case SDL_SCANCODE_F6:
        return 0x40;
    case SDL_SCANCODE_F7:
        return 0x41;
    case SDL_SCANCODE_F8:
        return 0x42;
    case SDL_SCANCODE_F9:
        return 0x43;
    case SDL_SCANCODE_F10:
        return 0x44;
    case SDL_SCANCODE_F11:
        return 0x57;
    case SDL_SCANCODE_F12:
        return 0x58;
    case SDL_SCANCODE_UP:
        return 0xC8;
    case SDL_SCANCODE_DOWN:
        return 0xD0;
    case SDL_SCANCODE_LEFT:
        return 0xCB;
    case SDL_SCANCODE_RIGHT:
        return 0xCD;
    case SDL_SCANCODE_INSERT:
        return 0xD2;
    case SDL_SCANCODE_DELETE:
        return 0xD3;
    case SDL_SCANCODE_HOME:
        return 0xC7;
    case SDL_SCANCODE_END:
        return 0xCF;
    case SDL_SCANCODE_PAGEUP:
        return 0xC9;
    case SDL_SCANCODE_PAGEDOWN:
        return 0xD1;
    default:
        return 0;
    }
}

} // namespace

int nfsu2_linux_run(const char* executable) {
    if (executable == nullptr || executable[0] == '\0') {
        std::fprintf(stderr, "nfsu2-player: no executable given\n");
        return 2;
    }

    if (SDL_Init(SDL_INIT_VIDEO | SDL_INIT_EVENTS | SDL_INIT_GAMECONTROLLER) != 0) {
        std::fprintf(stderr, "nfsu2-player: SDL_Init failed: %s\n", SDL_GetError());
        return 1;
    }

    if (SDL_Vulkan_LoadLibrary(nullptr) != 0) {
        std::fprintf(stderr, "nfsu2-player: SDL_Vulkan_LoadLibrary failed: %s\n", SDL_GetError());
        SDL_Quit();
        return 1;
    }

    SDL_Window* window = SDL_CreateWindow("Need for Speed: Underground 2 - haldx", 1280, 720,
                                          SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED,
                                          SDL_WINDOW_VULKAN | SDL_WINDOW_SHOWN | SDL_WINDOW_RESIZABLE);
    if (window == nullptr) {
        std::fprintf(stderr, "nfsu2-player: SDL_CreateWindow failed: %s\n", SDL_GetError());
        SDL_Quit();
        return 1;
    }

    ANativeWindow native_window{window};
    setD3D9HostWindow(&native_window);
    setD3D9RenderSize(1280, 720);
    setGuestDisplaySize(1280, 720);

    SDL_GameController* controller = nullptr;
    for (int index = 0; index < SDL_NumJoysticks(); ++index) {
        if (SDL_IsGameController(index)) {
            controller = SDL_GameControllerOpen(index);
            break;
        }
    }

    std::string status;
    std::atomic<bool> done{false};
    std::thread guest([&] {
        try {
            status = connectGuestRuntime(executable);
        } catch (const std::exception& error) {
            status = std::string("exception: ") + error.what();
        } catch (...) {
            status = "unknown exception";
        }
        done.store(true, std::memory_order_release);
    });

    bool running = true;
    bool surface_acknowledged = false;
    bool reported = false;
    float axes[6] = {0, 0, 0, 0, 0, 0};
    uint32_t pad_buttons = 0;
    int hat_x = 0;
    int hat_y = 0;

    while (running) {
        SDL_Event event;
        while (SDL_PollEvent(&event) != 0) {
            switch (event.type) {
            case SDL_QUIT:
                running = false;
                break;
            case SDL_KEYDOWN:
            case SDL_KEYUP: {
                const int dik = dik_from_scancode(event.key.keysym.scancode);
                if (dik != 0) {
                    setGuestKey(static_cast<unsigned>(dik), event.type == SDL_KEYDOWN);
                }
                break;
            }
            case SDL_MOUSEMOTION:
                setGuestPointer(static_cast<float>(event.motion.x) / 1280.0f,
                                static_cast<float>(event.motion.y) / 720.0f, 1);
                break;
            case SDL_MOUSEBUTTONDOWN:
            case SDL_MOUSEBUTTONUP: {
                const bool down = event.type == SDL_MOUSEBUTTONDOWN;
                if (event.button.button == SDL_BUTTON_LEFT) {
                    setGuestPointer(static_cast<float>(event.button.x) / 1280.0f,
                                    static_cast<float>(event.button.y) / 720.0f, down ? 0 : 2);
                } else if (event.button.button == SDL_BUTTON_MIDDLE) {
                    setGuestPointerMiddle(static_cast<float>(event.button.x) / 1280.0f,
                                          static_cast<float>(event.button.y) / 720.0f,
                                          down ? 0 : 2, 0, 0);
                }
                break;
            }
            case SDL_CONTROLLERAXISMOTION: {
                float value = static_cast<float>(event.caxis.value) / 32767.0f;
                switch (event.caxis.axis) {
                case SDL_CONTROLLER_AXIS_LEFTX:
                    axes[0] = value;
                    break;
                case SDL_CONTROLLER_AXIS_LEFTY:
                    axes[1] = value;
                    break;
                case SDL_CONTROLLER_AXIS_RIGHTX:
                    axes[3] = value;
                    break;
                case SDL_CONTROLLER_AXIS_RIGHTY:
                    axes[4] = value;
                    break;
                case SDL_CONTROLLER_AXIS_TRIGGERLEFT:
                    axes[2] = -value;
                    break;
                case SDL_CONTROLLER_AXIS_TRIGGERRIGHT:
                    axes[2] = value;
                    break;
                default:
                    break;
                }
                setGuestPad(axes, pad_buttons, hat_x, hat_y);
                break;
            }
            case SDL_CONTROLLERBUTTONDOWN:
            case SDL_CONTROLLERBUTTONUP: {
                const bool down = event.type == SDL_CONTROLLERBUTTONDOWN;
                const uint32_t bit = 1u << static_cast<uint32_t>(event.cbutton.button);
                if (down) {
                    pad_buttons |= bit;
                } else {
                    pad_buttons &= ~bit;
                }
                setGuestPad(axes, pad_buttons, hat_x, hat_y);
                break;
            }
            case SDL_CONTROLLERDEVICEADDED:
                if (controller == nullptr) {
                    controller = SDL_GameControllerOpen(event.cdevice.which);
                }
                break;
            case SDL_CONTROLLERDEVICEREMOVED:
                if (controller != nullptr) {
                    SDL_GameControllerClose(controller);
                    controller = nullptr;
                }
                break;
            case SDL_WINDOWEVENT:
                if (event.window.event == SDL_WINDOWEVENT_SIZE_CHANGED) {
                    setGuestDisplaySize(static_cast<unsigned>(event.window.data1),
                                        static_cast<unsigned>(event.window.data2));
                    setD3D9RenderSize(static_cast<unsigned>(event.window.data1),
                                      static_cast<unsigned>(event.window.data2));
                }
                break;
            default:
                break;
            }
        }

        if (!surface_acknowledged && d3d9RequestsSurface()) {
            acknowledgeD3D9Surface(true);
            surface_acknowledged = true;
        }

        if (done.load(std::memory_order_acquire) && !reported) {
            std::fprintf(stderr, "nfsu2-player: guest stopped: %s\n", status.c_str());
            reported = true;
        }

        SDL_Delay(1);
    }

    requestGuestRuntimeStop();
    if (guest.joinable()) {
        guest.join();
    }
    setD3D9HostWindow(nullptr);
    if (controller != nullptr) {
        SDL_GameControllerClose(controller);
    }
    SDL_DestroyWindow(window);
    SDL_Vulkan_UnloadLibrary();
    SDL_Quit();

    if (!reported) {
        std::fprintf(stderr, "nfsu2-player: guest stopped: %s\n", status.c_str());
    }
    return 0;
}
