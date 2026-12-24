// SPDX-License-Identifier: MIT
// GLFW host for the Linux player: window, keyboard/mouse, DXVK Native surface.
// GLFW is used instead of SDL because SDL's Wayland/libdecor path crashes on
// this host and its X11 Vulkan window selection fails with a BadValue error.
#include <atomic>
#include <chrono>
#include <cstdio>
#include <string>
#include <thread>

#include <GLFW/glfw3.h>

#include <haldx/player/d3d9_bridge.h>
#include "guest_runtime.h"
#include <haldx/player/anative_window.h>

namespace {

int dik_from_key(int key) {
    switch (key) {
    case GLFW_KEY_ESCAPE:
        return 0x01;
    case GLFW_KEY_1:
        return 0x02;
    case GLFW_KEY_2:
        return 0x03;
    case GLFW_KEY_3:
        return 0x04;
    case GLFW_KEY_4:
        return 0x05;
    case GLFW_KEY_5:
        return 0x06;
    case GLFW_KEY_TAB:
        return 0x0F;
    case GLFW_KEY_Q:
        return 0x10;
    case GLFW_KEY_W:
        return 0x11;
    case GLFW_KEY_E:
        return 0x12;
    case GLFW_KEY_R:
        return 0x13;
    case GLFW_KEY_T:
        return 0x14;
    case GLFW_KEY_Y:
        return 0x15;
    case GLFW_KEY_U:
        return 0x16;
    case GLFW_KEY_I:
        return 0x17;
    case GLFW_KEY_O:
        return 0x18;
    case GLFW_KEY_P:
        return 0x19;
    case GLFW_KEY_ENTER:
    case GLFW_KEY_KP_ENTER:
        return 0x1C;
    case GLFW_KEY_LEFT_CONTROL:
        return 0x1D;
    case GLFW_KEY_A:
        return 0x1E;
    case GLFW_KEY_S:
        return 0x1F;
    case GLFW_KEY_D:
        return 0x20;
    case GLFW_KEY_F:
        return 0x21;
    case GLFW_KEY_G:
        return 0x22;
    case GLFW_KEY_H:
        return 0x23;
    case GLFW_KEY_J:
        return 0x24;
    case GLFW_KEY_K:
        return 0x25;
    case GLFW_KEY_L:
        return 0x26;
    case GLFW_KEY_LEFT_SHIFT:
        return 0x2A;
    case GLFW_KEY_Z:
        return 0x2C;
    case GLFW_KEY_X:
        return 0x2D;
    case GLFW_KEY_C:
        return 0x2E;
    case GLFW_KEY_V:
        return 0x2F;
    case GLFW_KEY_B:
        return 0x30;
    case GLFW_KEY_N:
        return 0x31;
    case GLFW_KEY_M:
        return 0x32;
    case GLFW_KEY_SPACE:
        return 0x39;
    case GLFW_KEY_F1:
        return 0x3B;
    case GLFW_KEY_F2:
        return 0x3C;
    case GLFW_KEY_F3:
        return 0x3D;
    case GLFW_KEY_F4:
        return 0x3E;
    case GLFW_KEY_F5:
        return 0x3F;
    case GLFW_KEY_F6:
        return 0x40;
    case GLFW_KEY_F7:
        return 0x41;
    case GLFW_KEY_F8:
        return 0x42;
    case GLFW_KEY_F9:
        return 0x43;
    case GLFW_KEY_F10:
        return 0x44;
    case GLFW_KEY_F11:
        return 0x57;
    case GLFW_KEY_F12:
        return 0x58;
    case GLFW_KEY_UP:
        return 0xC8;
    case GLFW_KEY_DOWN:
        return 0xD0;
    case GLFW_KEY_LEFT:
        return 0xCB;
    case GLFW_KEY_RIGHT:
        return 0xCD;
    case GLFW_KEY_INSERT:
        return 0xD2;
    case GLFW_KEY_DELETE:
        return 0xD3;
    case GLFW_KEY_HOME:
        return 0xC7;
    case GLFW_KEY_END:
        return 0xCF;
    case GLFW_KEY_PAGE_UP:
        return 0xC9;
    case GLFW_KEY_PAGE_DOWN:
        return 0xD1;
    default:
        return 0;
    }
}

void key_callback(GLFWwindow* /*window*/, int key, int /*scancode*/, int action, int /*mods*/) {
    const int dik = dik_from_key(key);
    if (dik != 0 && action != GLFW_REPEAT) {
        setGuestKey(static_cast<unsigned>(dik), action == GLFW_PRESS);
    }
}

void cursor_callback(GLFWwindow* window, double x, double y) {
    int width = 0;
    int height = 0;
    glfwGetWindowSize(window, &width, &height);
    if (width > 0 && height > 0) {
        setGuestPointer(static_cast<float>(x / width), static_cast<float>(y / height), 1);
    }
}

void mouse_callback(GLFWwindow* window, int button, int action, int /*mods*/) {
    int width = 0;
    int height = 0;
    double x = 0;
    double y = 0;
    glfwGetWindowSize(window, &width, &height);
    glfwGetCursorPos(window, &x, &y);
    if (width <= 0 || height <= 0) {
        return;
    }
    const float nx = static_cast<float>(x / width);
    const float ny = static_cast<float>(y / height);
    if (button == GLFW_MOUSE_BUTTON_LEFT) {
        setGuestPointer(nx, ny, action == GLFW_PRESS ? 0 : 2);
    } else if (button == GLFW_MOUSE_BUTTON_MIDDLE) {
        setGuestPointerMiddle(nx, ny, action == GLFW_PRESS ? 0 : 2, 0, 0);
    }
}

void size_callback(GLFWwindow* /*window*/, int width, int height) {
    setGuestDisplaySize(static_cast<unsigned>(width), static_cast<unsigned>(height));
    setD3D9RenderSize(static_cast<unsigned>(width), static_cast<unsigned>(height));
}

} // namespace

int nfsu2_linux_run(const char* executable) {
    if (executable == nullptr || executable[0] == '\0') {
        std::fprintf(stderr, "nfsu2-player: no executable given\n");
        return 2;
    }

    glfwInitHint(GLFW_PLATFORM, GLFW_PLATFORM_X11);
    if (glfwInit() == GLFW_FALSE) {
        glfwInitHint(GLFW_PLATFORM, GLFW_PLATFORM_WAYLAND);
        if (glfwInit() == GLFW_FALSE) {
            std::fprintf(stderr, "nfsu2-player: glfwInit failed\n");
            return 1;
        }
    }

    glfwWindowHint(GLFW_CLIENT_API, GLFW_NO_API);
    glfwWindowHint(GLFW_RESIZABLE, GLFW_TRUE);
    GLFWwindow* window =
        glfwCreateWindow(1280, 720, "Need for Speed: Underground 2 - haldx", nullptr, nullptr);
    if (window == nullptr) {
        std::fprintf(stderr, "nfsu2-player: glfwCreateWindow failed\n");
        glfwTerminate();
        return 1;
    }

    ANativeWindow native_window{window};
    setD3D9HostWindow(&native_window);
    setD3D9RenderSize(1280, 720);
    setGuestDisplaySize(1280, 720);

    glfwSetKeyCallback(window, key_callback);
    glfwSetCursorPosCallback(window, cursor_callback);
    glfwSetMouseButtonCallback(window, mouse_callback);
    glfwSetFramebufferSizeCallback(window, size_callback);
    glfwFocusWindow(window);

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

    bool surface_acknowledged = false;
    bool reported = false;

    while (glfwWindowShouldClose(window) == GLFW_FALSE) {
        glfwPollEvents();

        if (!surface_acknowledged && d3d9RequestsSurface()) {
            acknowledgeD3D9Surface(true);
            surface_acknowledged = true;
        }

        if (done.load(std::memory_order_acquire) && !reported) {
            std::fprintf(stderr, "nfsu2-player: guest stopped: %s\n", status.c_str());
            reported = true;
        }

        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }

    requestGuestRuntimeStop();
    if (guest.joinable()) {
        guest.join();
    }
    setD3D9HostWindow(nullptr);
    glfwDestroyWindow(window);
    glfwTerminate();

    if (!reported) {
        std::fprintf(stderr, "nfsu2-player: guest stopped: %s\n", status.c_str());
    }
    return 0;
}
