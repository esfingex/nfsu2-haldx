// SPDX-License-Identifier: MIT
// DirectInput 8 ANSI ABI. Guest pointers and vtables remain 32-bit offsets.
// The game gates its buffered-event processing on the byte at 0x870768 (the
// input pump checks it after GetDeviceData and drops everything when it is 0).
// The screen system enables it via mode writes; when that init does not run,
// NFSU2_FORCE_INPUT=1 keeps the gate open so keyboard taps reach the game.
inline void forceInputGate() {
    static const bool enabled = std::getenv("NFSU2_FORCE_INPUT") != nullptr;
    if (enabled && memory && memory->readable(0x870768, 1) &&
        !*static_cast<uint8_t*>(ptr(0x870768, 1)))
        *static_cast<uint8_t*>(ptr(0x870768, 1)) = 1;
}
#include <algorithm>
#include <cstdarg>
#include <cstdio>
// Structured diagnostics live behind haldx/diag.h (process-wide event ring +
// append-only action.log + fatal-signal crash summary). The message text keeps
// the historical action.log substrings; initRuntimeDiagnostics() owns the path
// and installs the handlers before the guest thread starts.
inline void inputActionLog(const char* format, ...) {
    if (!runtimeTelemetryActive())
        return;
    char buffer[512];
    va_list args;
    va_start(args, format);
    std::vsnprintf(buffer, sizeof(buffer), format, args);
    va_end(args);
    haldx_diag_emit(HALDX_LOG_INFO, "guest", buffer);
}
inline bool loggedActionScan(unsigned scan) {
    return scan == 0x01 || scan == 0x0f || scan == 0x1c || scan == 0x32 || scan == 0x11 ||
           scan == 0x1e || scan == 0x1f || scan == 0x20 || scan == 0xc8 || scan == 0xd0 ||
           scan == 0xcb || scan == 0xcd || scan == 0x9c;
} // action/navigation keys + WASD
// Native FEng overlays reachable from the runtime without the dead
// listener chain: UI_Pause.fng (create + bind + flow-6 state), the in-game
// world map (UI_InGame_WorldMap.fng) and the SMS mailbox (UI_SMS_Mailbox.fng).
// Commands arrive from the host thread when a driving key is pressed or from
// the host key handler while frozen; they execute on the guest thread here.
std::mutex overlayCommandMutex;
std::deque<int> overlayCommands;
inline void queueOverlayCommand(int command) {
    std::lock_guard<std::mutex> lock(overlayCommandMutex);
    overlayCommands.push_back(command);
}
inline void setOverlayKind(int kind) {
    guestOverlayKind.store(kind, std::memory_order_release);
    if (kind != 0)
        guestOverlayFreezeRequest.store(true, std::memory_order_release);
    inputActionLog("overlay kind=%d", kind);
}
// Defined after the DirectInput device table: while the pause menu is live,
// the keyboard action map has to be the frontend/menu map (Up/Down/Enter ->
// UI actions 27..32), not the race map (arrows -> steering 1..4).
void switchKeyboardOverlayMap(bool menu);
inline void openManualPauseOverlay();
// Screen draw order: FEng keeps a linked list of draw nodes at
// [0x8384C4]+0x10 (next=+0, prev=+4, name=+8, index=+0xC). Index 0 (head)
// draws first/underneath and the tail draws last/on top. The race HUD is an
// older node in that same list, so screens shown through 0x555E80 (head
// insert) or the flow-6 pause swap end up below the HUD. Overlay helpers
// move their active nodes to the tail before the guest freezes.
inline uint32_t overlayRenderer() {
    if (!memory || !memory->readable(0x8384C4u, 4))
        return 0;
    const uint32_t renderer = read32(0x8384C4u);
    if (!renderer || !memory->readable(renderer + 0x10u, 8))
        return 0;
    return renderer;
}
inline bool overlayNameEquals(uint32_t a, uint32_t b) {
    if (!a || !b)
        return false;
    if (a == b)
        return true;
    for (unsigned i = 0; i < 96; ++i) {
        if (!memory->readable(a + i, 1) || !memory->readable(b + i, 1))
            return false;
        unsigned char ca = *static_cast<unsigned char*>(ptr(a + i, 1));
        unsigned char cb = *static_cast<unsigned char*>(ptr(b + i, 1));
        if (ca >= 0x61 && ca <= 0x7a)
            ca = static_cast<unsigned char>(ca & 0x5fu);
        if (cb >= 0x61 && cb <= 0x7a)
            cb = static_cast<unsigned char>(cb & 0x5fu);
        if (ca != cb)
            return false;
        if (ca == 0)
            return true;
    }
    return false;
}
inline int overlayCollectNodes(uint32_t name, uint32_t* out, int capacity) {
    const uint32_t renderer = overlayRenderer();
    if (!renderer)
        return 0;
    const uint32_t sentinel = renderer + 0x10u;
    uint32_t node = read32(sentinel);
    int count = 0;
    for (unsigned guard = 0; node && node != sentinel && guard < 512; ++guard) {
        if (!memory->readable(node, 0x1Cu))
            break;
        const uint32_t next = read32(node);
        if (overlayNameEquals(read32(node + 8u), name)) {
            if (count < capacity)
                out[count++] = node;
        }
        if (next == node)
            break;
        node = next;
    }
    return count;
}
inline bool overlayNodeExists(uint32_t name) {
    uint32_t node = 0;
    return overlayCollectNodes(name, &node, 1) > 0;
}
inline int orderOverlayScreenNodes(const std::vector<uint32_t>& targets) {
    const uint32_t renderer = overlayRenderer();
    if (!renderer)
        return 0;
    const uint32_t sentinel = renderer + 0x10u;
    const int count = std::min<int>(static_cast<int>(targets.size()), 32);
    if (count == 0)
        return 0;
    // No-op when the matching nodes are already exactly the last `count`
    // nodes in the requested order. Avoids re-running 0x5376B0 every tick.
    {
        uint32_t tailNodes[32]{};
        uint32_t n = read32(sentinel);
        for (unsigned guard = 0; n && n != sentinel && guard < 512; ++guard) {
            if (!memory->readable(n, 0x1Cu))
                break;
            for (int i = 0; i + 1 < count; ++i)
                tailNodes[i] = tailNodes[i + 1];
            tailNodes[count - 1] = n;
            uint32_t next = read32(n);
            if (next == n)
                break;
            n = next;
        }
        bool same = true;
        for (int i = 0; i < count; ++i)
            if (tailNodes[i] != targets[i]) {
                same = false;
                break;
            }
        if (same)
            return 0;
    }
    int moved = 0;
    for (int i = 0; i < count; ++i) {
        const uint32_t node = targets[i];
        if (!memory->readable(node, 0x1Cu))
            continue;
        uint32_t next = read32(node), prev = read32(node + 4u);
        if (!next || !prev)
            continue;
        write32(next + 4u, prev);
        write32(prev, next);
        const uint32_t tail = read32(sentinel + 4u);
        write32(node, sentinel);
        write32(node + 4u, tail);
        write32(tail, node);
        write32(sentinel + 4u, node);
        ++moved;
    }
    if (moved) {
        const unsigned saved = g_ecx;
        g_ecx = renderer;
        try {
            callGuest(0x5376B0u, {});
        } catch (...) {
            g_ecx = saved;
            throw;
        }
        g_ecx = saved;
        inputActionLog("overlay order nodes=%d moved=%d first=%08x", count, moved, targets[0]);
    }
    return moved;
}
inline int orderOverlayScreens(std::initializer_list<uint32_t> names) {
    std::vector<uint32_t> targets;
    for (uint32_t name : names) {
        uint32_t tmp[8]{};
        const int n = overlayCollectNodes(name, tmp, 8);
        for (int i = 0; i < n && targets.size() < 32; ++i)
            targets.push_back(tmp[i]);
    }
    return orderOverlayScreenNodes(targets);
}
inline int moveOverlayScreenToFront(uint32_t name) {
    return orderOverlayScreens({name});
}
// Native FEng close for our own overlay screens: 0x5379A0 -> 0x5376F0 tells
// the screen manager/controller to remove/deactivate the screen, unlinks and
// frees the draw node, then reindexes with 0x5376B0. Unlinking the node alone
// leaves the screen active in the FEng manager, so a pause submenu stays drawn
// and stuck after Escape. Never call it on shared screens
// such as UI_PC_Help_Bar.fng.
inline bool fengTraceEnabled() {
    const char* value = std::getenv("NFSU2_FENG_TRACE");
    return value && *value && std::strcmp(value, "0") != 0;
}
inline void hideOverlayScreen(uint32_t name) {
    if (fengTraceEnabled())
        inputActionLog("feng hide %08x", name);
    for (int i = 0; i < 8 && overlayNodeExists(name); ++i)
        callGuest(0x5379A0, {name}, 4);
    if (overlayNodeExists(name))
        inputActionLog("overlay hide %08x still present", name);
}
// Unlink all draw nodes for a screen name and reindex the renderer without
// deactivating/freeing the FEng screen resource. Only a last-resort fallback
// for a node whose resource is already gone; normal closes use `0x5379A0`.
inline int unlinkOverlayNodes(uint32_t name) {
    const uint32_t renderer = overlayRenderer();
    if (!renderer)
        return 0;
    const uint32_t sentinel = renderer + 0x10u;
    uint32_t nodes[16]{};
    int count = 0;
    uint32_t node = read32(sentinel);
    for (unsigned guard = 0; node && node != sentinel && guard < 512; ++guard) {
        if (!memory->readable(node, 0x1Cu))
            break;
        const uint32_t next = read32(node);
        if (overlayNameEquals(read32(node + 8u), name) && count < 16)
            nodes[count++] = node;
        if (next == node)
            break;
        node = next;
    }
    if (!count)
        return 0;
    int unlinked = 0;
    for (int i = 0; i < count; ++i) {
        const uint32_t n = nodes[i];
        if (!memory->readable(n, 0x1Cu))
            continue;
        const uint32_t next = read32(n), prev = read32(n + 4u);
        if (!next || !prev || next == n || prev == n)
            continue;
        if (!memory->readable(next + 4u, 4) || !memory->readable(prev, 4))
            continue;
        write32(next + 4u, prev);
        write32(prev, next);
        write32(n, n);
        write32(n + 4u, n);
        ++unlinked;
    }
    if (unlinked) {
        const unsigned saved = g_ecx;
        g_ecx = renderer;
        try {
            callGuest(0x5376B0u, {});
        } catch (...) {
            g_ecx = saved;
            throw;
        }
        g_ecx = saved;
        inputActionLog("overlay unlink %08x nodes=%d", name, unlinked);
    }
    return unlinked;
}
// Close a shared FEng screen the way the game's own controllers do:
// 0x52CF60(name) reports whether the screen resource exists, and only then
// 0x5379A0 hides/deactivates it (UI_PC_Help_Bar is closed exactly like this by
// the native pause controller 0x4A7D60). Calling 0x5379A0 repeatedly on an
// already-freed shared resource caused a FEng UAF;
// keep the resource guard and unlink any leftover node without freeing twice.
inline void hideSharedOverlayScreen(uint32_t name) {
    if (!overlayNodeExists(name))
        return;
    const uint32_t present = callGuest(0x52CF60u, {name}, 4);
    if (present) {
        callGuest(0x5379A0u, {name}, 4);
        inputActionLog("overlay hide shared %08x native present=1", name);
    } else {
        inputActionLog("overlay hide shared %08x native present=0", name);
    }
    if (overlayNodeExists(name))
        unlinkOverlayNodes(name);
}
inline bool overlayNodeNameStartsWith(uint32_t node, const char* prefix) {
    if (!memory || !memory->readable(node, 0x1Cu))
        return false;
    const uint32_t name = read32(node + 8u);
    if (!name || !memory->readable(name, 1))
        return false;
    for (unsigned i = 0;; ++i) {
        const unsigned char want = static_cast<unsigned char>(prefix[i]);
        if (!want)
            return true;
        if (!memory->readable(name + i, 1))
            return false;
        unsigned char got = *static_cast<unsigned char*>(ptr(name + i, 1));
        if (got >= 0x61 && got <= 0x7a)
            got = static_cast<unsigned char>(got & 0x5fu);
        unsigned char w = want;
        if (w >= 0x61 && w <= 0x7a)
            w = static_cast<unsigned char>(w & 0x5fu);
        if (got != w)
            return false;
    }
}
inline bool overlayNodeNameEqualsText(uint32_t node, const char* text) {
    if (!memory || !memory->readable(node, 0x1Cu))
        return false;
    const uint32_t name = read32(node + 8u);
    if (!name || !memory->readable(name, 1))
        return false;
    for (unsigned i = 0;; ++i) {
        const unsigned char want = static_cast<unsigned char>(text[i]);
        if (!memory->readable(name + i, 1))
            return false;
        const unsigned char got =
            static_cast<unsigned char>(*static_cast<uint8_t*>(ptr(name + i, 1)));
        if (got == 0 || want == 0)
            return got == want;
        const unsigned char g =
            (got >= 0x61 && got <= 0x7a) ? static_cast<unsigned char>(got & 0x5fu) : got;
        const unsigned char w =
            (want >= 0x61 && want <= 0x7a) ? static_cast<unsigned char>(want & 0x5fu) : want;
        if (g != w)
            return false;
    }
}
inline bool overlayScreenNamedExists(const char* name) {
    if (!memory)
        return false;
    const uint32_t renderer = overlayRenderer();
    if (!renderer)
        return false;
    const uint32_t sentinel = renderer + 0x10u;
    uint32_t node = read32(sentinel);
    for (unsigned guard = 0; node && node != sentinel && guard < 512; ++guard) {
        if (!memory->readable(node, 0x1Cu))
            break;
        if (overlayNodeNameEqualsText(node, name))
            return true;
        const uint32_t next = read32(node);
        if (next == node)
            break;
        node = next;
    }
    return false;
}
inline void overlayCollectAllNodes(std::vector<uint32_t>& out) {
    out.clear();
    const uint32_t renderer = overlayRenderer();
    if (!renderer)
        return;
    const uint32_t sentinel = renderer + 0x10u;
    uint32_t node = read32(sentinel);
    for (unsigned guard = 0; node && node != sentinel && guard < 512; ++guard) {
        if (!memory->readable(node, 0x1Cu))
            break;
        out.push_back(node);
        const uint32_t next = read32(node);
        if (next == node)
            break;
        node = next;
    }
}
inline void fengTraceScreens() {
    if (!fengTraceEnabled() || !memory)
        return;
    std::vector<uint32_t> nodes;
    overlayCollectAllNodes(nodes);
    std::string signature;
    for (uint32_t node : nodes) {
        if (!memory->readable(node + 8u, 4))
            continue;
        const uint32_t name = read32(node + 8u);
        char hex[24];
        std::snprintf(hex, sizeof(hex), "%08x:", name);
        signature += hex;
        if (name && memory->readable(name, 1)) {
            for (unsigned i = 0; i < 64 && memory->readable(name + i, 1); ++i) {
                const char c = static_cast<char>(*static_cast<uint8_t*>(ptr(name + i, 1)));
                if (!c)
                    break;
                signature += (c >= 32 && c < 127) ? c : '?';
            }
        }
        signature += '|';
    }
    static std::string last;
    static bool haveLast = false;
    if (haveLast && signature == last)
        return;
    haveLast = true;
    last = signature;
    inputActionLog("feng trace flow=%u gm=%u rt=%u overlay=%d nodes=%s",
                   memory->readable(0x8654A4u, 4) ? read32(0x8654A4u) : 0u,
                   memory->readable(0x850078u, 4) ? read32(0x850078u) : 0u,
                   memory->readable(0x89E7B0u, 4) ? read32(0x89E7B0u) : 0u,
                   guestOverlayKind.load(std::memory_order_acquire), signature.c_str());
}
// Snapshot of the renderer list before the pause overlay adds its screens.
// Screens added afterwards by the native pause script (submenus/options/
// dialogs) are removed on close even if their names are not in our table.
std::vector<uint32_t> s_pauseBaselineNodes;
// Native pause submenus/options/dialogs add FEng nodes on top of the main
// pause options screen. Keep host Escape forwarding to the native Menu Back
// action while one is visible instead of tearing down the whole pause.
inline bool overlayPauseHasSubmenu() {
    if (!memory)
        return false;
    std::vector<uint32_t> nodes;
    overlayCollectAllNodes(nodes);
    for (uint32_t node : nodes) {
        if (std::find(s_pauseBaselineNodes.begin(), s_pauseBaselineNodes.end(), node) !=
            s_pauseBaselineNodes.end())
            continue;
        if (!memory->readable(node, 0x1Cu))
            continue;
        const uint32_t name = read32(node + 8u);
        if (!name || !memory->readable(name, 1))
            continue;
        if (overlayNameEquals(name, 0x79070Cu) || overlayNameEquals(name, 0x790000u))
            continue;
        if (overlayNodeNameStartsWith(node, "UI_Options") ||
            overlayNodeNameStartsWith(node, "UI_PauseOptions") ||
            overlayNodeNameStartsWith(node, "GenericDialog") ||
            overlayNodeNameStartsWith(node, "GenericerDialog") ||
            overlayNodeNameStartsWith(node, "IG_GenericDialog") ||
            overlayNodeNameStartsWith(node, "HelpDialog") ||
            overlayNodeNameStartsWith(node, "UI_InGameDialog"))
            return true;
    }
    return false;
}
// After closing the pause, keep sweeping stray pause/options screens for a
// few frames in case the native screen controller re-adds the previous menu
// during its own transition.
int s_overlayCloseSweep = 0;
inline void overlayHideExtraPauseScreens(bool sweep) {
    if (!memory)
        return;
    const uint32_t flow = memory->readable(0x8654A4u, 4) ? read32(0x8654A4u) : 0;
    if (sweep && flow != 6)
        return;
    std::vector<uint32_t> nodes;
    overlayCollectAllNodes(nodes);
    std::vector<uint32_t> hideNames;
    auto sweepDialog = [](uint32_t node) {
        return overlayNodeNameStartsWith(node, "GenericDialog") ||
               overlayNodeNameStartsWith(node, "GenericerDialog") ||
               overlayNodeNameStartsWith(node, "IG_GenericDialog") ||
               overlayNodeNameStartsWith(node, "HelpDialog") ||
               overlayNodeNameStartsWith(node, "UI_InGameDialog");
    };
    for (uint32_t node : nodes) {
        if (!sweep && std::find(s_pauseBaselineNodes.begin(), s_pauseBaselineNodes.end(), node) !=
                          s_pauseBaselineNodes.end())
            continue;
        if (sweep && sweepDialog(node))
            continue;
        if (!overlayNodeNameStartsWith(node, "UI_Pause") &&
            !overlayNodeNameStartsWith(node, "UI_Options") && !sweepDialog(node))
            continue;
        const uint32_t name = memory->readable(node + 8u, 4) ? read32(node + 8u) : 0;
        if (!name || !memory->readable(name, 1))
            continue;
        if (std::find(hideNames.begin(), hideNames.end(), name) == hideNames.end())
            hideNames.push_back(name);
    }
    for (uint32_t name : hideNames) {
        if (!overlayNodeExists(name))
            continue;
        hideOverlayScreen(name);
        inputActionLog("overlay close extra screen=%08x sweep=%d", name, sweep ? 1 : 0);
    }
}
inline void overlayHidePauseKnownScreens() {
    for (uint32_t name :
         {0x79070Cu, 0x79071Cu, 0x78FA60u, 0x78FA3Cu, 0x78FA50u, 0x78FA74u, 0x78FA8Cu,
          0x793DCCu, 0x78F380u, 0x795000u, 0x78FD7Cu, 0x790038u, 0x78F2F8u, 0x78FA24u,
          0x799E74u, 0x799E54u, 0x799E34u, 0x799E14u, 0x799DF8u, 0x799DDCu, 0x795484u,
          0x799DC4u, 0x790444u, 0x790458u, 0x799DB0u})
        if (overlayNodeExists(name))
            hideOverlayScreen(name);
}
inline bool s_pauseHadPreRaceSlot = false;
inline uint32_t s_pauseListener = 0;
inline uint32_t s_pausePrevListenerScreen = 0;
inline uint32_t s_pauseScreen = 0;
inline uint32_t s_pauseObject = 0;
inline bool s_pauseNativeSeen = false;
inline int s_pauseNativeMissing = 0;
inline std::chrono::steady_clock::time_point s_pauseNativeAt{};
inline uint32_t attachOverlayListener(uint32_t screenName, const char* label) {
    uint32_t screen = 0;
    if (!memory->readable(0x8650B8u, 4))
        return 0;
    const uint32_t listener = read32(0x8650B8u);
    if (!listener || !memory->readable(listener + 0x8Cu, 4))
        return 0;
    try {
        screen = callGuest(0x52CEF0u, {screenName}, 4);
    } catch (...) {
        screen = 0;
    }
    if (!s_pauseListener || s_pauseListener != listener) {
        if (s_pauseListener && memory->readable(s_pauseListener + 0x8Cu, 4))
            write32(s_pauseListener + 0x8Cu, s_pausePrevListenerScreen);
        s_pauseListener = listener;
        s_pausePrevListenerScreen = read32(listener + 0x8Cu);
    }
    if (screen)
        write32(listener + 0x8Cu, screen);
    inputActionLog("overlay %s listener=%08x prev=%08x screen=%08x", label, listener,
                   s_pausePrevListenerScreen, screen);
    return screen;
}
inline void ensureOverlayScreenAtFront(uint32_t name) {
    if (!overlayNodeExists(name))
        callGuest(0x555E80, {name, 0u}, 8);
    orderOverlayScreens({name});
}
// Native SMS close (0x4977C0) hides both SMS screens, runs the renderer screen
// cleanup (0x558F00) and resets the SMS state. Mirror the screen part here so a
// later 0x555E80 reopen cannot use stale FEng manager entries.
inline void closeSmsOverlayScreens() {
    // The native SMS controller tracks its active screen/state in
    // 0x83632C/0x836330 and resets the message state plus coordinator event
    // in 0x4977C0. Mirroring only the screen hide left that stale state around
    // and a following native pause request crashed in guest memory; run the
    // real native close sequence, then sweep any leftover node.
    if (memory->writable(0x836330u, 4)) {
        const uint32_t configured = read32(0x836330u);
        if (configured != 0x78F7E4u && configured != 0x78F7C8u)
            write32(0x836330u, 0x78F7E4u);
    }
    bool nativeClosed = false;
    try {
        const unsigned saved = g_ecx;
        callGuest(0x4977C0u, {});
        g_ecx = saved;
        nativeClosed = true;
        inputActionLog("overlay sms native close");
    } catch (const std::exception& e) {
        inputActionLog("overlay sms native close failed: %s", e.what());
    } catch (...) {
        inputActionLog("overlay sms native close failed unknown");
    }
    hideOverlayScreen(0x78F7E4u);
    hideOverlayScreen(0x78F7C8u);
    if (!nativeClosed)
        callGuest(0x558F00u, {0x78F7E4u}, 4);
}
std::vector<uint32_t> s_mapBaselineNodes;
int s_mapNativeMissing = 0;
uint32_t s_mapExtraLogged = 0;
inline void showMapOverlay() {
    overlayCollectAllNodes(s_mapBaselineNodes);
    s_mapNativeMissing = 0;
    s_mapExtraLogged = 0;
    const bool existed = overlayNodeExists(0x799EA4u);
    if (!existed)
        callGuest(0x555E80, {0x799EA4u, 0u}, 8);
    const bool present = overlayNodeExists(0x799EA4u);
    const int moved = moveOverlayScreenToFront(0x799EA4u);
    ensureOverlayScreenAtFront(0x790000u);
    attachOverlayListener(0x799EA4u, "map");
    switchKeyboardOverlayMap(true);
    write32(0x89CF48u, 4);
    write8(0x89CF69u, 1);
    inputActionLog("overlay show map ptr=%08x existed=%d present=%d moved=%d", 0x799EA4u,
                   existed ? 1 : 0, present ? 1 : 0, moved);
    setOverlayKind(2);
}
inline void showSmsOverlay() {
    const bool existed = overlayNodeExists(0x78F7E4u);
    if (!existed) {
        // Same controller state the native SMS open (0x4976B0) sets for the
        // mailbox screen, so native close 0x4977C0 / coordinator stay in sync.
        if (memory->writable(0x83632Cu, 4))
            write32(0x83632Cu, 2);
        if (memory->writable(0x836330u, 4))
            write32(0x836330u, 0x78F7E4u);
        if (memory->writable(0x7F4434u, 4))
            write32(0x7F4434u, 1);
        if (memory->writable(0x836334u, 4))
            write32(0x836334u, 0);
        callGuest(0x555E80, {0x78F7E4u, 0u}, 8);
    }
    const bool present = overlayNodeExists(0x78F7E4u);
    const int moved = moveOverlayScreenToFront(0x78F7E4u);
    ensureOverlayScreenAtFront(0x790000u);
    attachOverlayListener(0x78F7E4u, "sms");
    switchKeyboardOverlayMap(true);
    inputActionLog("overlay show sms ptr=%08x existed=%d present=%d moved=%d", 0x78F7E4u,
                   existed ? 1 : 0, present ? 1 : 0, moved);
    setOverlayKind(3);
}
inline void closeOverlay();
inline void maintainOverlayLayer() {
    const int kind = guestOverlayKind.load(std::memory_order_acquire);
    if (kind == 1 && ::guestOverlayNativePause.load(std::memory_order_acquire)) {
        if (overlayNodeExists(0x79070Cu)) {
            if (!s_pauseNativeSeen)
                inputActionLog("overlay pause native active screen=%08x", read32(0x8650B8u));
            s_pauseNativeSeen = true;
            s_pauseNativeMissing = 0;
        } else if (s_pauseNativeSeen) {
            if (++s_pauseNativeMissing > 30) {
                ::guestOverlayNativePause.store(false, std::memory_order_release);
                guestOverlayKind.store(0, std::memory_order_release);
                guestOverlaySubmenu.store(false, std::memory_order_release);
                s_pauseNativeSeen = false;
                s_pauseNativeMissing = 0;
                switchKeyboardOverlayMap(false);
                inputActionLog("overlay close pause native screen gone");
            }
        } else if (s_pauseNativeAt.time_since_epoch().count() != 0 &&
                   std::chrono::duration_cast<std::chrono::milliseconds>(
                       std::chrono::steady_clock::now() - s_pauseNativeAt)
                           .count() > 900) {
            inputActionLog("overlay pause native timeout state=%08x flow=%u",
                           memory->readable(0x8900D8u, 4) ? read32(read32(0x8900D8u)) : 0u,
                           memory->readable(0x8654A4u, 4) ? read32(0x8654A4u) : 0u);
            ::guestOverlayNativePause.store(false, std::memory_order_release);
            s_pauseNativeAt = {};
            s_pauseNativeSeen = false;
            s_pauseNativeMissing = 0;
            openManualPauseOverlay();
            return;
        }
        const bool submenu = overlayPauseHasSubmenu();
        const bool previousSubmenu =
            guestOverlaySubmenu.exchange(submenu, std::memory_order_acq_rel);
        if (previousSubmenu != submenu)
            inputActionLog("overlay pause submenu=%d", submenu ? 1 : 0);
        return;
    }
    const bool smsDetail = kind == 3 && overlayNodeExists(0x78F7C8u);
    const bool submenu = kind == 1 ? overlayPauseHasSubmenu() : smsDetail;
    const bool previousSubmenu = guestOverlaySubmenu.exchange(submenu, std::memory_order_acq_rel);
    if (previousSubmenu != submenu) {
        if (kind == 3)
            inputActionLog("overlay sms detail=%d", submenu ? 1 : 0);
        else
            inputActionLog("overlay pause submenu=%d", submenu ? 1 : 0);
    }
    {
        const int mask = (overlayNodeExists(0x78F928u) ? 1 : 0) |
                         (overlayNodeExists(0x78F910u) ? 2 : 0) |
                         (overlayNodeExists(0x78F8F4u) ? 4 : 0);
        static int s_engageDialogMask = 0;
        if (mask != s_engageDialogMask) {
            s_engageDialogMask = mask;
            inputActionLog("engage dialog race=%d shop=%d event=%d", (mask & 1) ? 1 : 0,
                           (mask & 2) ? 1 : 0, (mask & 4) ? 1 : 0);
        }
    }
    if (kind == 0) {
        if (s_overlayCloseSweep > 0) {
            --s_overlayCloseSweep;
            overlayHideExtraPauseScreens(true);
        }
        return;
    }
    if (kind == 1) {
        // Keep the FEng input listener bound to the pause screen even if the
        // native menu script or a submenu transition rewrites the slot.
        if (s_pauseListener && s_pauseScreen && memory->readable(s_pauseListener + 0x8Cu, 4)) {
            const uint32_t current = read32(s_pauseListener + 0x8Cu);
            if (current != s_pauseScreen) {
                write32(s_pauseListener + 0x8Cu, s_pauseScreen);
                inputActionLog("overlay pause listener restore %08x -> %08x", current,
                               s_pauseScreen);
            }
        }
        // UI_Pause.fng (0x79070C) is the root pause menu. The options screens
        // (UI_PauseOptionsMain/UI_PauseOptions/UI_Options*) are native submenus
        // opened from it. Keep root -> submenus -> help bar above the HUD.
        // Do not re-create the help bar when a native submenu hides it:
        // that caused Atrás/Continuar to appear late or stay stuck during
        // screen transitions. Only keep existing pause screens above the HUD.
        orderOverlayScreens({0x79070Cu, 0x79071Cu, 0x78FA60u, 0x78FA3Cu, 0x78FA50u, 0x78FA74u,
                             0x78FA8Cu, 0x793DCCu, 0x78F380u, 0x795000u, 0x78FD7Cu, 0x790038u,
                             0x78F2F8u, 0x78FA24u, 0x799E74u, 0x799E54u, 0x799E34u, 0x799E14u,
                             0x799DF8u, 0x799DDCu, 0x795484u, 0x799DC4u, 0x790444u, 0x790458u,
                             0x799DB0u, 0x790000u});
    } else if (kind == 2) {
        // Native map interactions open extra layers (confirm/accept dialog,
        // GPS prompt) that must draw above the map. Do not re-push only the
        // map/help bar every tick: that covered the new layer under the map
        // while its mouse hit-test still worked. Keep map at the bottom of
        // the open-map stack, then every screen added after it opened, then
        // the shared help bar on top.
        std::vector<uint32_t> targets;
        uint32_t tmp[8]{};
        int n = overlayCollectNodes(0x799EA4u, tmp, 8);
        const bool mapPresent = n > 0;
        if (!mapPresent) {
            if (++s_mapNativeMissing == 1)
                inputActionLog("overlay map screen missing");
            if (s_mapNativeMissing > 6) {
                inputActionLog("overlay close map native screen gone");
                closeOverlay();
                return;
            }
        } else if (s_mapNativeMissing > 0) {
            s_mapNativeMissing = 0;
            inputActionLog("overlay map screen back");
        }
        for (int i = 0; i < n && targets.size() < 32; ++i)
            targets.push_back(tmp[i]);
        std::vector<uint32_t> nodes;
        overlayCollectAllNodes(nodes);
        std::vector<uint32_t> extras;
        for (uint32_t node : nodes) {
            if (!memory->readable(node, 0x1Cu))
                continue;
            const uint32_t name = read32(node + 8u);
            if (overlayNameEquals(name, 0x799EA4u) || overlayNameEquals(name, 0x790000u))
                continue;
            // A modal map dialog (GenericDialog_SMALL for the GPS prompt) must
            // stay above the map even if its node address was in the pre-map
            // baseline (FEng reuses draw nodes from its pool). Classify by
            // screen name as well as by the baseline snapshot.
            const bool dialogScreen = overlayNodeNameStartsWith(node, "GenericDialog") ||
                                      overlayNodeNameStartsWith(node, "GenericerDialog") ||
                                      overlayNodeNameStartsWith(node, "IG_GenericDialog") ||
                                      overlayNodeNameStartsWith(node, "HelpDialog") ||
                                      overlayNodeNameStartsWith(node, "UI_InGameDialog");
            if (!dialogScreen && std::find(s_mapBaselineNodes.begin(), s_mapBaselineNodes.end(),
                                           node) != s_mapBaselineNodes.end())
                continue;
            if (std::find(targets.begin(), targets.end(), node) == targets.end() &&
                targets.size() < 32) {
                targets.push_back(node);
                extras.push_back(node);
            }
        }
        n = overlayCollectNodes(0x790000u, tmp, 8);
        for (int i = 0; i < n && targets.size() < 32; ++i)
            targets.push_back(tmp[i]);
        orderOverlayScreenNodes(targets);
        if (!extras.empty()) {
            const uint32_t top = extras.back();
            if (top != s_mapExtraLogged) {
                s_mapExtraLogged = top;
                const uint32_t name = memory->readable(top + 8u, 4) ? read32(top + 8u) : 0;
                char text[48] = "?";
                size_t len = 0;
                if (name && memory->readable(name, 1)) {
                    for (; len + 1 < sizeof(text); ++len) {
                        if (!memory->readable(name + len, 1))
                            break;
                        const char c =
                            static_cast<char>(*static_cast<uint8_t*>(ptr(name + len, 1)));
                        if (!c)
                            break;
                        text[len] = (c >= 32 && c < 127) ? c : '?';
                    }
                }
                text[len] = 0;
                inputActionLog("overlay map extra node=%08x name=%s", top, text);
            }
        } else if (s_mapExtraLogged) {
            s_mapExtraLogged = 0;
            const unsigned gps =
                (memory->readable(0x8385B9u, 1)
                     ? static_cast<unsigned>(*static_cast<uint8_t*>(ptr(0x8385B9u, 1)))
                     : 0u);
            inputActionLog("overlay map extra gone gps=%u", gps);
        }
        // Keep the manual FEng listener slot on the map screen: the map screen
        // owns keyboard navigation even while GenericDialog_SMALL is shown.
        if (s_pauseScreen && s_pauseListener && memory->readable(s_pauseListener + 0x8Cu, 4)) {
            const uint32_t current = read32(s_pauseListener + 0x8Cu);
            if (current != s_pauseScreen) {
                write32(s_pauseListener + 0x8Cu, s_pauseScreen);
                inputActionLog("overlay map focus %08x -> %08x", current, s_pauseScreen);
            }
        }
    } else if (kind == 3) {
        orderOverlayScreens({0x78F7E4u, 0x78F7C8u, 0x790000u});
        uint32_t desired = s_pauseScreen;
        if (smsDetail) {
            static uint32_t s_smsDetailScreen = 0;
            if (!s_smsDetailScreen) {
                try {
                    s_smsDetailScreen = callGuest(0x52CEF0u, {0x78F7C8u}, 4);
                } catch (...) {
                    s_smsDetailScreen = 0;
                }
            }
            if (s_smsDetailScreen)
                desired = s_smsDetailScreen;
        }
        if (desired && s_pauseListener && memory->readable(s_pauseListener + 0x8Cu, 4)) {
            const uint32_t current = read32(s_pauseListener + 0x8Cu);
            if (current != desired) {
                write32(s_pauseListener + 0x8Cu, desired);
                inputActionLog("overlay sms focus %08x -> %08x", current, desired);
            }
        }
    }
}
inline void closeOverlay() {
    int kind = guestOverlayKind.load(std::memory_order_acquire);
    if (kind == 1 && ::guestOverlayNativePause.load(std::memory_order_acquire)) {
        // The game coordinator owns the pause screen, action map and FNG
        // objects. Its resume/back handler closed them natively (and the
        // driving action map was reinstalled); only release the host capture.
        ::guestOverlayNativePause.store(false, std::memory_order_release);
        guestOverlayKind.store(0, std::memory_order_release);
        guestOverlaySubmenu.store(false, std::memory_order_release);
        s_pauseNativeSeen = false;
        s_pauseNativeMissing = 0;
        switchKeyboardOverlayMap(false);
        inputActionLog("overlay close pause native");
        return;
    }
    if (kind == 1) {
        write32(0x89CF48u, 0);
        write8(0x89CF69u, 0);
        // Restore the node slot flow-6 swapped: UI_Pause.fng occupies
        // UI_OLPreRaceStart.fng's place while paused. Swap it back before
        // removing any leftovers instead of hiding UI_OLPreRaceStart.
        if (s_pauseHadPreRaceSlot && overlayNodeExists(0x79070Cu) && !overlayNodeExists(0x794DA4u))
            callGuest(0x537980, {0x79070Cu, 0x794DA4u, 0u}, 12);
        hideOverlayScreen(0x79070Cu);
        hideOverlayScreen(0x79071Cu);
        hideOverlayScreen(0x78FA60u); // UI_PauseOptions.fng
        // The pause screenset constructor adds UI_PC_Help_Bar.fng at
        // 0x790000; this is the Atrás/Continuar bar. Close it with the same
        // guarded native hide the game controllers use (0x52CF60 + 0x5379A0),
        // so the FEng manager stops drawing it instead of leaving it stuck.
        hideSharedOverlayScreen(0x790000u);
        // Native pause options can open in-game confirmation/help dialogs
        // ("¿Seguro que quieres volver al modo de exploración?"), options
        // submenus and other FEng screens not in the table. Remove every
        // pause/options/dialog screen that appeared while the overlay was
        // open so Escape always exits to gameplay, never to a parent menu.
        overlayHideExtraPauseScreens(false);
        overlayHidePauseKnownScreens();
        s_pauseBaselineNodes.clear();
        s_overlayCloseSweep = 240;
        if (s_pauseListener && memory->readable(s_pauseListener + 0x8C, 4))
            write32(s_pauseListener + 0x8Cu, s_pausePrevListenerScreen);
        s_pauseListener = 0;
        s_pausePrevListenerScreen = 0;
        s_pauseScreen = 0;
        switchKeyboardOverlayMap(false);
        inputActionLog("overlay close pause");
    } else if (kind == 2) {
        write32(0x89CF48u, 0);
        write8(0x89CF69u, 0);
        hideOverlayScreen(0x799EA4u);
        hideSharedOverlayScreen(0x790000u);
        if (s_pauseListener && memory->readable(s_pauseListener + 0x8Cu, 4))
            write32(s_pauseListener + 0x8Cu, s_pausePrevListenerScreen);
        s_pauseListener = 0;
        s_pausePrevListenerScreen = 0;
        switchKeyboardOverlayMap(false);
        s_overlayCloseSweep = 120;
        inputActionLog("overlay close map");
    } else if (kind == 3) {
        closeSmsOverlayScreens();
        hideSharedOverlayScreen(0x790000u);
        if (s_pauseListener && memory->readable(s_pauseListener + 0x8Cu, 4))
            write32(s_pauseListener + 0x8Cu, s_pausePrevListenerScreen);
        s_pauseListener = 0;
        s_pausePrevListenerScreen = 0;
        switchKeyboardOverlayMap(false);
        s_overlayCloseSweep = 120;
        inputActionLog("overlay close sms");
    }
    guestOverlayKind.store(0, std::memory_order_release);
    guestOverlaySubmenu.store(false, std::memory_order_release);
}
inline uint32_t pauseResourceNode() {
    if (!memory)
        return 0;
    const unsigned saved = g_ecx;
    g_ecx = 0x008637B0u;
    uint32_t resource = 0;
    try {
        resource = callGuest(0x51BB70u, {0x79070Cu}, 4);
    } catch (...) {
        resource = 0;
    }
    g_ecx = saved;
    return resource;
}
inline uint32_t preparePauseObject() {
    // The root pause FNG is a full menuset, not just a backdrop. Its
    // PauseFNGObject must be created through the native CreateFNGObject
    // helper (0x50B790) with a real FNGShowData: calling the creator
    // 0x4F4790 directly with the static FNGData entry left the object's
    // fngInfo slot pointing at the creator function instead of its FNGInfo,
    // and not binding it left arrows/Enter without a message handler.
    if (s_pauseObject && memory->readable(s_pauseObject, 0x40))
        return s_pauseObject;
    const uint32_t resource = pauseResourceNode();
    if (resource && memory->readable(resource + 0x14, 4)) {
        const uint32_t existing = read32(resource + 0x14);
        if (existing && memory->readable(existing, 0x40)) {
            s_pauseObject = existing;
            callGuest(0x50B8C0u, {0x79070Cu, s_pauseObject}, 8);
            inputActionLog("overlay pause object reuse=%08x resource=%08x", s_pauseObject,
                           resource);
            return s_pauseObject;
        }
    }
    const unsigned saved = g_ecx;
    g_ecx = 0;
    uint32_t object = 0;
    try {
        object = callGuest(0x50B790u, {0x32124083u, 0u, 0u}, 12);
    } catch (...) {
        object = 0;
    }
    g_ecx = saved;
    if (object && memory->readable(object, 0x40)) {
        s_pauseObject = object;
        if (resource && memory->readable(resource + 0x14, 4))
            write32(resource + 0x14, s_pauseObject);
        callGuest(0x50B8C0u, {0x79070Cu, s_pauseObject}, 8);
    }
    inputActionLog("overlay pause object=%08x resource=%08x", s_pauseObject, resource);
    return s_pauseObject;
}
inline void openManualPauseOverlay() {
    overlayCollectAllNodes(s_pauseBaselineNodes);
    // Flow-6 gates UI_Pause.fng on [0x89CF48+0x21] (0x89CF69) and the
    // mode dword 0x89CF48. UI_Pause.fng (0x79070C) is the root pause menu.
    // ShowFNG (0x555E80) adds the screen to the renderer, but the FNG
    // script/message handler needs the native PauseFNGObject created and
    // bound to the entry before the screen is shown.
    s_pauseHadPreRaceSlot = overlayNodeExists(0x794DA4u);
    inputActionLog("overlay pause prerece=%d", s_pauseHadPreRaceSlot ? 1 : 0);
    write32(0x89CF48u, 4);
    write8(0x89CF69u, 1);
    hideOverlayScreen(0x79070Cu);
    hideOverlayScreen(0x79071Cu);
    preparePauseObject();
    callGuest(0x555E80, {0x79070Cu, 0u}, 8);
    const bool pauseMenuPresent = overlayNodeExists(0x79070Cu);
    ensureOverlayScreenAtFront(0x790000u);
    // Attach the FEng listener's screen slot to the displayed pause screen
    // so action-map events reach its script. Restore the old slot on close.
    s_pauseScreen = attachOverlayListener(0x79070Cu, "pause");
    // Fill FNGShowData.fngInfo on the bound PauseFNGObject with the native
    // FNGInfo returned by the screen lookup (0x52CEF0).
    if (s_pauseObject && s_pauseScreen && memory->readable(s_pauseObject + 0x18, 4) &&
        !read32(s_pauseObject + 0x18))
        write32(s_pauseObject + 0x18, s_pauseScreen);
    setOverlayKind(1);
    switchKeyboardOverlayMap(true);
    maintainOverlayLayer();
    inputActionLog("overlay show pause menu=%08x present=%d screen=%08x object=%08x", 0x79070Cu,
                   pauseMenuPresent ? 1 : 0, s_pauseScreen, s_pauseObject);
}
inline bool requestNativePause() {
    if (!memory || !memory->readable(0x8900D8u, 4) || !memory->readable(0x8900ACu, 4)) {
        inputActionLog("overlay pause native fail reason=state-address");
        return false;
    }
    const uint32_t coordinator = read32(0x8900D8u);
    const uint32_t player = read32(0x8900ACu);
    if (!coordinator || !player || !memory->readable(coordinator, 4) ||
        !memory->readable(player + 8u, 4)) {
        inputActionLog("overlay pause native fail reason=null coordinator=%08x player=%08x",
                       coordinator, player);
        return false;
    }
    const uint32_t state = read32(coordinator);
    if (state != 4u) {
        inputActionLog("overlay pause native fail reason=state coordinator=%08x state=%u",
                       coordinator, state);
        return false;
    }
    // Player+8 is the player/port index (0 for player 1), not a pointer: 0 is valid.
    const uint32_t pauseArg = read32(player + 8u);
    const unsigned saved = g_ecx;
    g_ecx = coordinator;
    try {
        // 0x5F4230 is ret 4: the lifted callee already pops the argument,
        // so callGuest must not add cleanup bytes (it would trip the stack
        // balance check and silently fall back to the manual overlay).
        callGuest(0x5F4230u, {pauseArg}, 0);
    } catch (const std::exception& e) {
        g_ecx = saved;
        inputActionLog("overlay pause native fail reason=call %s", e.what());
        return false;
    } catch (...) {
        g_ecx = saved;
        inputActionLog("overlay pause native fail reason=call unknown");
        return false;
    }
    g_ecx = saved;
    inputActionLog("overlay pause native request coordinator=%08x state=%u arg=%u", coordinator,
                   read32(coordinator), pauseArg);
    return true;
}
inline void openPauseOverlay() {
    overlayCollectAllNodes(s_pauseBaselineNodes);
    s_pauseHadPreRaceSlot = overlayNodeExists(0x794DA4u);
    s_pauseNativeSeen = false;
    s_pauseNativeMissing = 0;
    s_pauseNativeAt = std::chrono::steady_clock::now();
    if (requestNativePause()) {
        ::guestOverlayNativePause.store(true, std::memory_order_release);
        setOverlayKind(1);
        inputActionLog("overlay pause native open prerece=%d", s_pauseHadPreRaceSlot ? 1 : 0);
        return;
    }
    inputActionLog("overlay pause native unavailable; manual fallback");
    s_pauseNativeAt = {};
    openManualPauseOverlay();
}

// Engage world interaction at the current marker (race start, shop, garage,
// cover shoot). The world update (Player::Update -> 0x5EB040/0x5EAFB0) fills
// the current trigger fields (Career+0x8700..0x8728) and Player+0x9AC with
// the marker the car is on. The native action listener that would call
// Player::HandleAction (0x602BD0) is not wired in this runtime, so when the
// host presses Enter in driving mode the guest thread runs the same native
// action 0xbf path (0x602D99): validate the marker (0x500B60/0x5278F0), mark
// Career+0x7138 engaging, snapshot the current fields into the active ones
// with 0x500B00 and queue coordinator event 0x11 (0x5F41E0). The coordinator
// then drives the flow-6 substate which shows UI_EngageRaceDialog /
// UI_EngageShopDialog / UI_EngageEventDialog from the active fields in
// 0x498D00. Legacy shop/garage activation remains as a fallback.
inline void engageWorldInteraction() {
    if (!memory)
        return;
    auto r32 = [&](uint32_t a) -> uint32_t { return memory->readable(a, 4) ? read32(a) : 0u; };
    auto r8 = [&](uint32_t a) -> unsigned {
        return memory->readable(a, 1) ? unsigned(*static_cast<uint8_t*>(ptr(a, 1))) : 0u;
    };
    auto w8 = [&](uint32_t a, unsigned v) {
        if (memory->writable(a, 1))
            *static_cast<uint8_t*>(ptr(a, 1)) = static_cast<uint8_t>(v);
    };
    auto callEcx = [&](uint32_t fn, uint32_t context,
                       std::initializer_list<uint32_t> args) -> uint32_t {
        const unsigned saved = g_ecx;
        g_ecx = context;
        uint32_t result = 0;
        try {
            result = callGuest(fn, args, 0);
        } catch (...) {
            g_ecx = saved;
            throw;
        }
        g_ecx = saved;
        return result;
    };
    constexpr uint32_t kCareer = 0x0085AD40u;
    uint32_t active = r32(0x863444u);
    uint32_t trigger = r32(0x86344Cu);
    uint32_t currentTrigger = r32(0x863464u);
    uint32_t player = r32(0x008900ACu);
    uint32_t marker = (player && memory->readable(player + 0x9ACu, 4)) ? r32(player + 0x9ACu) : 0u;
    uint32_t manager = r32(0x008900D8u);
    const bool dialog = overlayNodeExists(0x78F910u) || overlayNodeExists(0x78F928u) ||
                        overlayNodeExists(0x78F8F4u);
    inputActionLog("engage enter active=%08x trigger=%08x current=%08x marker=%08x pstate=%u "
                   "dialog=%d flow=%u gm=%u rt=%u manager=%u m138=%02x preview=%02x",
                   active, trigger, currentTrigger, marker, player ? r32(player + 0x22Cu) : 0u,
                   dialog ? 1 : 0, r32(0x8654A4u), r32(0x850078u), r32(0x89E7B0u),
                   manager ? r32(manager) : 0u, r8(kCareer + 0x7138u), r8(0x85EF6Cu));
    if (dialog) {
        inputActionLog("engage enter ignored: engage dialog already open");
        return;
    }
    {
        static auto lastNodeDump = std::chrono::steady_clock::time_point{};
        const auto now = std::chrono::steady_clock::now();
        if (lastNodeDump.time_since_epoch().count() == 0 ||
            std::chrono::duration_cast<std::chrono::milliseconds>(now - lastNodeDump).count() >=
                1000) {
            lastNodeDump = now;
            inputActionLog(
                "engage state t440=%08x t444=%08x t448=%08x t44c=%08x t450=%08x t454=%08x "
                "t45c=%08x t460=%08x t464=%08x t468=%08x t470=%08x b47c=%02x b47d=%02x b47e=%02x "
                "b940=%02x p948=%08x d350=%02x d351=%02x d34c=%08x flow=%u listener=%08x",
                r32(0x863440u), active, r32(0x863448u), trigger, r32(0x863450u), r32(0x863454u),
                r32(0x86345Cu), r32(0x863460u), r32(0x863464u), r32(0x863468u), r32(0x863470u),
                r8(0x86347Cu), r8(0x86347Du), r8(0x86347Eu), r8(0x85B940u), r32(0x85B948u),
                r8(0x836350u), r8(0x836351u), r32(0x83634Cu), r32(0x8654A4u), r32(0x8650B8u));
            if (const uint32_t trig = r32(0x863464u); trig && memory->readable(trig, 0xa4)) {
                inputActionLog("engage trigger=%08x b8=%08x b20=%08x b38=%08x b50=%02x b51=%02x "
                               "b74=%08x b7f=%02x b9c=%02x b9d=%02x",
                               trig, r32(trig + 0x8u), r32(trig + 0x20u), r32(trig + 0x38u),
                               r8(trig + 0x50u), r8(trig + 0x51u), r32(trig + 0x74u),
                               r8(trig + 0x7fu), r8(trig + 0x9cu), r8(trig + 0x9du));
            }
            inputActionLog("engage manager 862838=%u 86283c=%u 838441=%02x m138=%02x",
                           r32(0x862838u), r32(0x86283Cu), r8(0x838441u), r8(0x85AD40u + 0x7138u));
            const uint32_t gates = std::min<uint32_t>(r32(0x86283Cu), 12u);
            for (uint32_t i = 0; i < gates; ++i) {
                const uint32_t e = 0x862840u + i * 8u, h = r32(e), f = r32(e + 4u);
                inputActionLog("engage gate %u hash=%08x b4=%02x b5=%02x b6=%02x b7=%02x", i, h,
                               f & 0xffu, (f >> 8) & 0xffu, (f >> 16) & 0xffu, (f >> 24) & 0xffu);
            }
            std::vector<uint32_t> nodes;
            overlayCollectAllNodes(nodes);
            if (nodes.empty())
                inputActionLog("engage nodes none");
            for (size_t i = 0; i < nodes.size() && i < 24; ++i) {
                const uint32_t node = nodes[i];
                const uint32_t name =
                    (node && memory->readable(node + 8u, 4)) ? r32(node + 8u) : 0u;
                char text[48] = "?";
                size_t n = 0;
                if (name && memory->readable(name, 1)) {
                    for (; n + 1 < sizeof(text); ++n) {
                        if (!memory->readable(name + n, 1))
                            break;
                        const char c = static_cast<char>(*static_cast<uint8_t*>(ptr(name + n, 1)));
                        if (!c)
                            break;
                        text[n] = (c >= 32 && c < 127) ? c : '?';
                    }
                }
                text[n] = 0;
                inputActionLog("engage node=%08x name=%s", node, text);
            }
        }
    }
    // Native Player::HandleAction case 0xbf (0x602D99): race/event marker
    // path. Uses the marker at Player+0x9AC and the trigger fields populated
    // by the world update; queues coordinator event 0x11 so the native flow
    // opens UI_EngageRaceDialog (or the matching Engage dialog).
    if (marker && player) {
        unsigned freeRoam = 0, gate = 0;
        try {
            freeRoam = callEcx(0x500B60u, kCareer, {}) & 0xffu;
        } catch (const std::exception& e) {
            inputActionLog("engage race free check FAILED: %s", e.what());
        }
        try {
            gate = callEcx(0x5278F0u, kCareer, {}) & 0xffu;
        } catch (const std::exception& e) {
            inputActionLog("engage race gate check FAILED: %s", e.what());
        }
        const bool preview = r8(0x85EF6Cu) != 0;
        const bool engaging = r8(kCareer + 0x7138u) != 0;
        inputActionLog("engage race free=%u gate=%u preview=%u engaging=%u marker=%08x", freeRoam,
                       gate, preview ? 1 : 0, engaging ? 1 : 0, marker);
        if (freeRoam && gate && !preview && !engaging && manager) {
            w8(kCareer + 0x7138u, 1);
            try {
                callEcx(0x500B00u, kCareer, {});
                active = r32(0x863444u);
                trigger = r32(0x86344Cu);
                inputActionLog("engage race snapshot active=%08x trigger=%08x", active, trigger);
                callEcx(0x5F41E0u, manager, {0x11u, 0xbfu});
                inputActionLog("engage race queue event=11 marker=%08x manager=%u", marker,
                               r32(manager));
            } catch (const std::exception& e) {
                inputActionLog("engage race activate FAILED: %s", e.what());
            } catch (...) {
                inputActionLog("engage race activate FAILED unknown");
            }
            return;
        }
        // An Engage is already under way (dialog accepted / entry NIS or
        // loading playing). Never fall through to the legacy 0x499640 path:
        // that restarts the same marker entry/video. The host forwards Enter
        // during this state so the game's own skip/confirm handling runs.
        inputActionLog("engage race ignored free=%u gate=%u preview=%u engaging=%u manager=%u",
                       freeRoam, gate, preview ? 1 : 0, engaging ? 1 : 0,
                       manager ? r32(manager) : 0u);
        return;
    }
    // Legacy shop/garage fallback when no marker was captured but the shop
    // trigger at Career+0x8724 is active.
    if (!active && currentTrigger) {
        const unsigned savedEcx = g_ecx;
        g_ecx = kCareer;
        unsigned accepted = 0;
        try {
            accepted = callGuest(0x513110u, {currentTrigger});
        } catch (...) {
            g_ecx = savedEcx;
            throw;
        }
        g_ecx = savedEcx;
        accepted &= 0xffu;
        inputActionLog("engage activate gate=%u flag=%02x,current=%08x", accepted,
                       r8(kCareer + 0x7138u), currentTrigger);
        if (accepted) {
            w8(kCareer + 0x7138u, 1);
            try {
                callEcx(0x500B00u, kCareer, {});
            } catch (...) {
            }
            active = r32(0x863444u);
            trigger = r32(0x86344Cu);
            inputActionLog("engage activate active=%08x trigger=%08x", active, trigger);
        }
    }
    if (!active || !trigger)
        return;
    try {
        const unsigned result = callGuest(0x499640u, {});
        inputActionLog("engage enter result=%u", result);
    } catch (const std::exception& e) {
        inputActionLog("engage enter FAILED: %s", e.what());
    } catch (...) {
        inputActionLog("engage enter FAILED unknown");
    }
}
inline void maintainEngageState();
inline void updateGuestInputGates() {
    if (!memory)
        return;
    auto r8 = [&](uint32_t a) -> unsigned {
        return memory->readable(a, 1) ? static_cast<unsigned>(*static_cast<uint8_t*>(ptr(a, 1)))
                                      : 0u;
    };
    auto r32 = [&](uint32_t a) -> uint32_t { return memory->readable(a, 4) ? read32(a) : 0u; };
    const uint32_t flow = r32(0x8654A4u);
    const uint32_t gm = r32(0x850078u);
    const uint32_t rt = r32(0x89E7B0u);
    const uint32_t manager = r32(0x8900D8u);
    const uint32_t player = r32(0x8900ACu);
    const uint32_t marker =
        (player && memory->readable(player + 0x9ACu, 4)) ? r32(player + 0x9ACu) : 0u;
    const bool nis = (r32(0x827E98u) | r32(0x827EB0u) | r32(0x827EC8u)) != 0;
    const bool movie = overlayScreenNamedExists("IG_PlayMovie.fng");
    const bool dialog = overlayNodeExists(0x78F910u) || overlayNodeExists(0x78F928u) ||
                        overlayNodeExists(0x78F8F4u);
    const bool engaging = r8(0x85AD40u + 0x7138u) != 0;
    const bool preview = r8(0x85EF6Cu) != 0;
    const bool managerFree = manager && memory->readable(manager, 4) && r32(manager) == 4u;
    const bool freeRoam = flow == 6u && gm == 1u && rt == 0u;
    const bool overlayOpen = guestOverlayKind.load(std::memory_order_acquire) != 0;
    ::g_guestFreeRoamHotkeysAllowed.store(freeRoam && !nis && !movie && !overlayOpen,
                                          std::memory_order_release);
    ::g_guestEngageEnterReady.store(freeRoam && marker != 0 && !nis && !movie && !dialog &&
                                        !engaging && !preview && managerFree && !overlayOpen,
                                    std::memory_order_release);
}
inline void maintainDynoOverlay() {
    if (!memory)
        return;
    if (guestOverlayKind.load(std::memory_order_acquire) != 0)
        return;
    const uint32_t flow = memory->readable(0x8654A4u, 4) ? read32(0x8654A4u) : 0u;
    const uint32_t rt = memory->readable(0x89E7B0u, 4) ? read32(0x89E7B0u) : 0u;
    if (flow != 6u)
        return;
    const unsigned e7e6 = memory->readable(0x89E7E6u, 1)
                              ? static_cast<unsigned>(*static_cast<uint8_t*>(ptr(0x89E7E6u, 1)))
                              : 0u;
    const uint32_t dynoScreen = memory->readable(0x83A650u, 4) ? read32(0x83A650u) : 0u;
    if (rt != 8u && !e7e6 && !overlayNodeExists(0x7906F0u))
        return;
    static bool s_logged = false;
    if (!s_logged) {
        s_logged = true;
        inputActionLog("dyno state flow=%u rt=%u e7e6=%02x screen=%08x main=%d pause=%d", flow, rt,
                       e7e6, dynoScreen, overlayNodeExists(0x7906F0u) ? 1 : 0,
                       overlayNodeExists(0x79070Cu) ? 1 : 0);
    }
    const uint32_t pauseScreens[] = {0x79070Cu, 0x79071Cu, 0x78FA60u, 0x78FA3Cu,
                                     0x78FA50u, 0x78FA74u, 0x78FA8Cu};
    bool any = false;
    for (uint32_t name : pauseScreens)
        if (overlayNodeExists(name)) {
            any = true;
            break;
        }
    if (!any)
        return;
    for (uint32_t name : pauseScreens)
        if (overlayNodeExists(name))
            hideOverlayScreen(name);
    inputActionLog("overlay dyno suppress free-roam pause flow=%u rt=%u e7e6=%02x screen=%08x",
                   flow, rt, e7e6, dynoScreen);
}
inline void processOverlayCommands() {
    if (!memory)
        return;
    for (;;) {
        int command = 0;
        {
            std::lock_guard<std::mutex> lock(overlayCommandMutex);
            if (overlayCommands.empty())
                break;
            command = overlayCommands.front();
            overlayCommands.pop_front();
        }
        try {
            int kind = guestOverlayKind.load(std::memory_order_acquire);
            if (command == 1) { // close current overlay
                closeOverlay();
            } else if (command == 2) { // toggle map (or switch SMS -> map)
                if (kind == 2 || kind == 1) {
                    closeOverlay();
                } else {
                    if (kind == 3) {
                        closeSmsOverlayScreens();
                    }
                    showMapOverlay();
                }
            } else if (command == 3) { // toggle SMS (or switch map -> SMS)
                if (kind == 3 || kind == 1) {
                    closeOverlay();
                } else {
                    if (kind == 2) {
                        hideOverlayScreen(0x799EA4u);
                    }
                    showSmsOverlay();
                }
            } else if (command == 4) { // open pause menu
                if (kind == 0)
                    openPauseOverlay();
            } else if (command == 5) { // engage shop/garage prompt
                engageWorldInteraction();
            } else if (command == 6) { // diagnostic: Enter in free roam but gate not ready
                if (memory) {
                    auto r32 = [&](uint32_t a) -> uint32_t {
                        return memory->readable(a, 4) ? read32(a) : 0u;
                    };
                    auto r8 = [&](uint32_t a) -> unsigned {
                        return memory->readable(a, 1)
                                   ? static_cast<unsigned>(*static_cast<uint8_t*>(ptr(a, 1)))
                                   : 0u;
                    };
                    const uint32_t player = r32(0x008900ACu);
                    const uint32_t marker = (player && memory->readable(player + 0x9ACu, 4))
                                                ? r32(player + 0x9ACu)
                                                : 0u;
                    const uint32_t manager = r32(0x008900D8u);
                    const bool dialog = overlayNodeExists(0x78F910u) ||
                                        overlayNodeExists(0x78F928u) ||
                                        overlayNodeExists(0x78F8F4u);
                    inputActionLog("engage enter not-ready marker=%08x flow=%u gm=%u rt=%u "
                                   "overlay=%d manager=%u m138=%02x preview=%02x dialog=%d",
                                   marker, r32(0x8654A4u), r32(0x850078u), r32(0x89E7B0u),
                                   guestOverlayKind.load(std::memory_order_acquire),
                                   manager ? r32(manager) : 0u, r8(0x85AD40u + 0x7138u),
                                   r8(0x85EF6Cu), dialog ? 1 : 0);
                }
            }
        } catch (const std::exception& e) {
            inputActionLog("overlay command %d FAILED: %s", command, e.what());
            ::guestOverlayNativePause.store(false, std::memory_order_release);
            guestOverlayKind.store(0, std::memory_order_release);
            guestOverlaySubmenu.store(false, std::memory_order_release);
        } catch (...) {
            inputActionLog("overlay command %d FAILED unknown", command);
            ::guestOverlayNativePause.store(false, std::memory_order_release);
            guestOverlayKind.store(0, std::memory_order_release);
            guestOverlaySubmenu.store(false, std::memory_order_release);
        }
    }
    try {
        updateGuestInputGates();
        maintainOverlayLayer();
        maintainDynoOverlay();
    } catch (const std::exception& e) {
        inputActionLog("overlay layer maintenance FAILED: %s", e.what());
    } catch (...) {
        inputActionLog("overlay layer maintenance FAILED unknown");
    }
    try {
        maintainEngageState();
    } catch (...) {
    }
    try {
        fengTraceScreens();
    } catch (...) {
    }
}
constexpr uint32_t inputMethodBase = 0x7d000000;
constexpr uint32_t diInvalid = 0x80070057, diNotAcquired = 0x8007000c;
std::mutex inputMutex;
std::array<uint8_t, 256> inputKeys{};
std::atomic<bool> inputDrivingMode{false};
// Reference engage.c safeguard: Career+0x7138 (engaging) and 0x85EF6C
// (showcase preview) can stay set with the engage manager free, after which
// every marker accepts the prompt but Engage does nothing. Clear them only in
// free roam with the manager idle and the flags stuck for >1.2 s.
inline void maintainEngageState() {
    if (!memory)
        return;
    auto r8 = [&](uint32_t a) -> unsigned {
        return memory->readable(a, 1) ? static_cast<unsigned>(*static_cast<uint8_t*>(ptr(a, 1)))
                                      : 0u;
    };
    auto r32 = [&](uint32_t a) -> uint32_t { return memory->readable(a, 4) ? read32(a) : 0u; };
    const bool freeRoam = r32(0x8654A4u) == 6u && r32(0x850078u) == 1u && r32(0x89E7B0u) == 0u &&
                          guestOverlayKind.load(std::memory_order_acquire) == 0;
    const uint32_t manager = r32(0x8900D8u);
    const bool engageDialog = overlayNodeExists(0x78F910u) || overlayNodeExists(0x78F928u) ||
                              overlayNodeExists(0x78F8F4u);
    const bool idle =
        freeRoam && !engageDialog && manager && memory->readable(manager, 4) && r32(manager) == 4u;
    static auto engagingSince = std::chrono::steady_clock::time_point{};
    static auto previewSince = std::chrono::steady_clock::time_point{};
    const auto now = std::chrono::steady_clock::now();
    if (idle && r8(0x85AD40u + 0x7138u)) {
        if (engagingSince.time_since_epoch().count() == 0)
            engagingSince = now;
        else if (now - engagingSince > std::chrono::milliseconds(1200)) {
            if (memory->writable(0x85AD40u + 0x7138u, 1))
                *static_cast<uint8_t*>(ptr(0x85AD40u + 0x7138u, 1)) = 0;
            engagingSince = {};
            inputActionLog("engage guard clear career engaging");
        }
    } else
        engagingSince = {};
    if (idle && r8(0x85EF6Cu)) {
        if (previewSince.time_since_epoch().count() == 0)
            previewSince = now;
        else if (now - previewSince > std::chrono::milliseconds(1200)) {
            if (memory->writable(0x85EF6Cu, 1))
                *static_cast<uint8_t*>(ptr(0x85EF6Cu, 1)) = 0;
            previewSince = {};
            inputActionLog("engage guard clear showcase preview");
        }
    } else
        previewSince = {};
}
// Published phase for the host fast-start. The definitions
// (external linkage) live in guest_runtime.cpp at global scope — inside this
// anonymous namespace the names must be referenced as ::inputMapPhase /
// ::inputMapEpoch, an unqualified or extern declaration here would create an
// internal homonym. Phases: 2 = frontend menu map (32 actions), 3 = driving;
// ::inputMapEpoch counts every real install (each frontend-map install is one
// menu screen — the host fires one recipe key per install). testGuestInput's
// installs are inert (inputUnitTestActive).
bool inputUnitTestActive = false;
std::array<uint8_t, 8> inputMouseButtons{};
int32_t inputMouseX{}, inputMouseY{}, inputMouseZ{};
struct InputFormatObject {
    uint32_t offset, type, bytes = 1, user = UINT32_MAX;
};
struct InputKeyEvent {
    uint64_t sequence;
    uint32_t scan, data, time;
};
struct InputBufferedEvent {
    uint32_t offset, data, time, sequence, user;
};
std::deque<InputKeyEvent> inputKeyEvents;
uint64_t inputSequence = 0;
void recordInputKey(unsigned scan, bool down) {
    uint32_t time = uint32_t(std::chrono::duration_cast<std::chrono::milliseconds>(
                                 std::chrono::steady_clock::now().time_since_epoch())
                                 .count());
    inputKeyEvents.push_back({++inputSequence, scan, down ? 0x80u : 0u, time});
    if (inputKeyEvents.size() > 4096)
        inputKeyEvents.pop_front();
}
struct InputObject {
    uint32_t kind, table, references = 1, size = 0, cooperative = 0, bufferSize = 0;
    bool acquired = false;
    std::vector<InputFormatObject> format;
    uint64_t sequence = 0;
    bool overflow = false;
    std::deque<InputBufferedEvent> pending;
    // Last frontend/menu action map installed by the game (32 actions, 128
    // bytes). Live overlays temporarily swap the keyboard device to it so
    // arrows/Enter produce UI actions instead of driving actions.
    std::vector<InputFormatObject> menuFormat;
    uint32_t menuSize = 0, menuBufferSize = 0;
    bool menuFormatValid = false;
    std::vector<InputFormatObject> overlaySavedFormat;
    uint32_t overlaySavedSize = 0, overlaySavedBufferSize = 0;
    bool overlayMapActive = false;
    // Joystick (kind 4): per-axis range/dead zone/saturation and the values last
    // reported per format item, for buffered data.
    std::array<int32_t, 6> rangeMin{{0, 0, 0, 0, 0, 0}},
        rangeMax{{65535, 65535, 65535, 65535, 65535, 65535}};
    std::array<uint32_t, 6> deadZone{}, saturation{{10000, 10000, 10000, 10000, 10000, 10000}};
    std::vector<uint32_t> lastValues;
};
// The Android gamepad as a DirectInput joystick (kind 4), laid out like an Xbox
// pad under DirectInput: X/Y left stick, Z triggers (LT up, RT down), Rx/Ry right
// stick, Rz centred; buttons A B X Y LB RB Back Start LS RS; one POV hat.
struct InputPad {
    float axis[6]{};
    uint32_t buttons = 0;
    int hatX = 0, hatY = 0;
};
InputPad inputPad;
bool inputPadConnected = false;
// A virtual pad is only advertised when the host actually has one (or the
// Android touch overlay asks for it). NFSU2 switches prompts/actions to the
// pad when it sees one, so a permanently-neutral phantom pad makes in-world
// actions such as "enter shop" wait for a button that never comes.
#include "guest_input_platform.inc"
std::atomic<bool> padPlayStationNames{false};
std::atomic<int> inputPadAcquired{0};
std::array<uint8_t, 16> directInputGuid(uint32_t data1) {
    std::array<uint8_t, 16> guid = {0,    0,    0,    0,    0xf3, 0xc9, 0xcf, 0x11,
                                    0xbf, 0xc7, 0x44, 0x45, 0x53, 0x54, 0,    0};
    std::memcpy(guid.data(), &data1, 4);
    return guid;
}
const std::array<uint8_t, 16> padGuid = {0x20, 0x50, 0x41, 0x44, 0x00, 0x00, 0x00, 0x00,
                                         0x00, 0x00, 0x41, 0x4e, 0x44, 0x52, 0x4f, 0x49};
// guidProduct of a HID device: PID<<16|VID, then "PIDVID".
const std::array<uint8_t, 16> padProductGuid = {0x5e, 0x04, 0x8e, 0x02, 0,    0,    0,    0,
                                                0,    0,    0x50, 0x49, 0x44, 0x56, 0x49, 0x44};
struct PadObject {
    uint32_t guidData1, offset, type, flags;
    const char* name;
};
// Offsets are those of c_dfDIJoystick / DIJOYSTATE. Default Xbox layout names.
const PadObject padObjectsXbox[] = {
    {0xa36d02e0u, 0, 0x0002u | (0u << 8), 0x100u, "X Axis"},
    {0xa36d02e1u, 4, 0x0002u | (1u << 8), 0x100u, "Y Axis"},
    {0xa36d02e2u, 8, 0x0002u | (2u << 8), 0x100u, "Z-Axis"},
    {0xa36d02f4u, 12, 0x0002u | (3u << 8), 0x100u, "X Rotation"},
    {0xa36d02f5u, 16, 0x0002u | (4u << 8), 0x100u, "Y Rotation"},
    {0xa36d02e3u, 20, 0x0002u | (5u << 8), 0x100u, "Z Rotation"},
    {0xa36d02f2u, 32, 0x0010u | (0u << 8), 0, "D-pad"},
    {0xa36d02f0u, 48, 0x0004u | (0u << 8), 0, "A"},
    {0xa36d02f0u, 49, 0x0004u | (1u << 8), 0, "B"},
    {0xa36d02f0u, 50, 0x0004u | (2u << 8), 0, "X"},
    {0xa36d02f0u, 51, 0x0004u | (3u << 8), 0, "Y"},
    {0xa36d02f0u, 52, 0x0004u | (4u << 8), 0, "LB"},
    {0xa36d02f0u, 53, 0x0004u | (5u << 8), 0, "RB"},
    {0xa36d02f0u, 54, 0x0004u | (6u << 8), 0, "Back"},
    {0xa36d02f0u, 55, 0x0004u | (7u << 8), 0, "Start"},
    {0xa36d02f0u, 56, 0x0004u | (8u << 8), 0, "LS"},
    {0xa36d02f0u, 57, 0x0004u | (9u << 8), 0, "RS"},
    {0xa36d02f0u, 58, 0x0004u | (10u << 8), 0, "LT"},
    {0xa36d02f0u, 59, 0x0004u | (11u << 8), 0, "RT"},
    {0xa36d02f0u, 60, 0x0004u | (12u << 8), 0, "Button 12"},
    {0xa36d02f0u, 61, 0x0004u | (13u << 8), 0, "Button 13"},
    {0xa36d02f0u, 62, 0x0004u | (14u << 8), 0, "Button 14"},
    {0xa36d02f0u, 63, 0x0004u | (15u << 8), 0, "Button 15"},
};
const char* padDeviceNameXbox = "Xbox Controller";

const PadObject padObjectsPs2[] = {
    {0xa36d02e0u, 0, 0x0002u | (0u << 8), 0x100u, "Left Stick X"},
    {0xa36d02e1u, 4, 0x0002u | (1u << 8), 0x100u, "Left Stick Y"},
    {0xa36d02e2u, 8, 0x0002u | (2u << 8), 0x100u, "Trigger/Gas"},
    {0xa36d02f4u, 12, 0x0002u | (3u << 8), 0x100u, "Right Stick X"},
    {0xa36d02f5u, 16, 0x0002u | (4u << 8), 0x100u, "Right Stick Y"},
    {0xa36d02e3u, 20, 0x0002u | (5u << 8), 0x100u, "Right Stick Z"},
    {0xa36d02f2u, 32, 0x0010u | (0u << 8), 0, "D-Pad"},
    {0xa36d02f0u, 48, 0x0004u | (0u << 8), 0, "Cross"},
    {0xa36d02f0u, 49, 0x0004u | (1u << 8), 0, "Circle"},
    {0xa36d02f0u, 50, 0x0004u | (2u << 8), 0, "Square"},
    {0xa36d02f0u, 51, 0x0004u | (3u << 8), 0, "Triangle"},
    {0xa36d02f0u, 52, 0x0004u | (4u << 8), 0, "L1"},
    {0xa36d02f0u, 53, 0x0004u | (5u << 8), 0, "R1"},
    {0xa36d02f0u, 54, 0x0004u | (6u << 8), 0, "Select"},
    {0xa36d02f0u, 55, 0x0004u | (7u << 8), 0, "Start"},
    {0xa36d02f0u, 56, 0x0004u | (8u << 8), 0, "L3"},
    {0xa36d02f0u, 57, 0x0004u | (9u << 8), 0, "R3"},
    {0xa36d02f0u, 58, 0x0004u | (10u << 8), 0, "L2"},
    {0xa36d02f0u, 59, 0x0004u | (11u << 8), 0, "R2"},
    {0xa36d02f0u, 60, 0x0004u | (12u << 8), 0, "Button 12"},
    {0xa36d02f0u, 61, 0x0004u | (13u << 8), 0, "Button 13"},
    {0xa36d02f0u, 62, 0x0004u | (14u << 8), 0, "Button 14"},
    {0xa36d02f0u, 63, 0x0004u | (15u << 8), 0, "Button 15"},
};
const char* padDeviceNamePs2 = "PlayStation 2 Controller";
constexpr unsigned padObjectCount = unsigned(std::size(padObjectsXbox));
inline const PadObject* activePadObjects() {
    return padPlayStationNames.load() ? padObjectsPs2 : padObjectsXbox;
}
inline const char* activePadDeviceName() {
    return padPlayStationNames.load() ? padDeviceNamePs2 : padDeviceNameXbox;
}
// The value DirectInput would report for a resolved format item (type: class
// in the low byte, our object index in bits 8..23, 0xffff = not on this pad).
uint32_t padItemValue(const InputObject& object, const InputFormatObject& item) {
    uint32_t index = (item.type >> 8) & 0xffff, category = item.type & 0xff;
    if (category & 3) {
        if (index > 5)
            return 0;
        float v = inputPad.axis[index];
        float dz = object.deadZone[index] / 10000.f,
              sat = std::max(object.saturation[index] / 10000.f, dz + 0.01f);
        float magnitude = std::fabs(v);
        magnitude = magnitude <= dz ? 0.f : std::min(1.f, (magnitude - dz) / (sat - dz));
        v = v < 0 ? -magnitude : magnitude;
        double lo = object.rangeMin[index], hi = object.rangeMax[index];
        return static_cast<uint32_t>(
            static_cast<int32_t>(std::lround(lo + (v + 1.0) * 0.5 * (hi - lo))));
    }
    if (category & 0x10) {
        if (index || (!inputPad.hatX && !inputPad.hatY))
            return 0xffffffffu;
        static const uint32_t angles[3][3] = {
            {31500, 0, 4500}, {27000, 0xffffffffu, 9000}, {22500, 18000, 13500}};
        return angles[inputPad.hatY + 1][inputPad.hatX + 1];
    }
    return index < 16 && (inputPad.buttons >> index & 1) ? 0x80u : 0u;
}
std::map<uint32_t, InputObject> inputObjects;
void switchKeyboardOverlayMap(bool menu) {
    std::lock_guard<std::mutex> lock(inputMutex);
    for (auto& entry : inputObjects) {
        auto& object = entry.second;
        if (object.kind != 2)
            continue;
        if (menu) {
            if (object.overlayMapActive)
                continue;
            if (!object.menuFormatValid || object.menuFormat.empty()) {
                inputActionLog("overlay actionmap menu UNAVAILABLE current=%zu/%u",
                               object.format.size(), object.size);
                continue;
            }
            object.overlaySavedFormat = object.format;
            object.overlaySavedSize = object.size;
            object.overlaySavedBufferSize = object.bufferSize;
            object.overlayMapActive = true;
            object.format = object.menuFormat;
            object.size = object.menuSize;
            object.bufferSize = object.menuBufferSize;
            object.pending.clear();
            object.overflow = false;
            object.sequence = inputSequence;
            inputDrivingMode = false;
            inputActionLog("overlay actionmap menu actions=%zu size=%u saved=%zu/%u",
                           object.format.size(), object.size, object.overlaySavedFormat.size(),
                           object.overlaySavedSize);
        } else {
            if (!object.overlayMapActive)
                continue;
            object.format = std::move(object.overlaySavedFormat);
            object.size = object.overlaySavedSize;
            object.bufferSize = object.overlaySavedBufferSize;
            object.overlaySavedFormat.clear();
            object.overlayMapActive = false;
            object.pending.clear();
            object.overflow = false;
            object.sequence = inputSequence;
            inputDrivingMode = std::any_of(
                object.format.begin(), object.format.end(), [](const InputFormatObject& item) {
                    return item.user == 1 && ((item.type >> 8) & 0xffff) == 0xc8;
                });
            inputActionLog("overlay actionmap restore actions=%zu size=%u driving=%d",
                           object.format.size(), object.size, inputDrivingMode.load() ? 1 : 0);
        }
    }
}
std::map<uint32_t, uint32_t> inputMethodCalls;
uint32_t inputToken{};
const std::array<uint8_t, 16> keyboardGuid = {0x61, 0x2b, 0x1d, 0x6f, 0xa0, 0xd5, 0xcf, 0x11,
                                              0xbf, 0xc7, 0x44, 0x45, 0x53, 0x54, 0,    0};
const std::array<uint8_t, 16> mouseGuid = {0x60, 0x2b, 0x1d, 0x6f, 0xa0, 0xd5, 0xcf, 0x11,
                                           0xbf, 0xc7, 0x44, 0x45, 0x53, 0x54, 0,    0};
const std::array<uint8_t, 16> input8Guid = {0x30, 0x80, 0x79, 0xbf, 0x3a, 0x48, 0xa2, 0x4d,
                                            0xaa, 0x99, 0x5d, 0x64, 0xed, 0x36, 0x97, 0};
const std::array<uint8_t, 16> device8Guid = {0x80, 0x10, 0xd4, 0x54, 0x15, 0xdc, 0x33, 0x48,
                                             0xa4, 0x1b, 0x74, 0x8f, 0x73, 0xa3, 0x81, 0x79};
bool inputGuidEquals(uint32_t address, const std::array<uint8_t, 16>& guid) {
    return address && !std::memcmp(ptr(address, 16), guid.data(), 16);
}
uint32_t createInputObject(uint32_t kind) {
    uint32_t object = allocate(4), table = allocate(32 * 4);
    for (uint32_t slot = 0; slot < 32; ++slot)
        write32(table + slot * 4, inputMethodBase + kind * 0x1000 + slot * 16);
    write32(object, table);
    inputObjects.emplace(object, InputObject{kind, table});
    return object;
}
void inputDeviceInstance(uint32_t address, uint32_t kind, uint32_t bytes) {
    std::memset(ptr(address, bytes), 0, bytes);
    write32(address, bytes);
    if (kind == 4) {
        std::memcpy(ptr(address + 4, 16), padGuid.data(), 16);
        std::memcpy(ptr(address + 20, 16), padProductGuid.data(), 16);
        write32(address + 36, 0x10215); // DI8DEVTYPE_GAMEPAD, standard subtype, HID
        const char* name = activePadDeviceName();
        std::memcpy(ptr(address + 40, std::strlen(name) + 1), name, std::strlen(name) + 1);
        std::memcpy(ptr(address + 300, std::strlen(name) + 1), name, std::strlen(name) + 1);
        if (bytes >= 580) {
            *static_cast<uint16_t*>(ptr(address + 576, 2)) = 1;
            *static_cast<uint16_t*>(ptr(address + 578, 2)) = 5;
        }
        return;
    }
    auto& guid = kind == 2 ? keyboardGuid : mouseGuid;
    std::memcpy(ptr(address + 4, 16), guid.data(), 16);
    std::memcpy(ptr(address + 20, 16), guid.data(), 16);
    write32(address + 36, kind == 2 ? 0x413 : 0x212);
    // Short Windows-real device names: the game's GetDeviceInfo buffer can
    // sit INSIDE its own screen table (measured live 2026-12-09: the
    // instance at 0x874E50 clobbered the overlay screens with our longer
    // "Android ..." names — the root cause of the dead pause overlay).
    const char* name = kind == 2 ? "Keyboard" : "Mouse";
    std::memcpy(ptr(address + 40, std::strlen(name) + 1), name, std::strlen(name) + 1);
    std::memcpy(ptr(address + 300, std::strlen(name) + 1), name, std::strlen(name) + 1);
}
void directInputCreate() {
    uint32_t output = arg(3);
    if (!output) {
        ret(0x80004003, 5);
        return;
    }
    write32(output, 0);
    if (arg(4)) {
        ret(0x80040110, 5);
        return;
    }
    if (arg(1) != 0x800) {
        ret(diInvalid, 5);
        return;
    }
    if (!inputGuidEquals(arg(2), input8Guid)) {
        ret(0x80004002, 5);
        return;
    }
    write32(output, createInputObject(1));
    ret(0, 5);
}
bool validActionFormat(uint32_t format) {
    if (!format || !memory->readable(format, 328) || read32(format) != 328 ||
        read32(format + 4) != 40)
        return false;
    uint32_t count = read32(format + 12), actions = read32(format + 16);
    return count && count <= 1024 && read32(format + 8) == count * 4 && actions &&
           memory->writable(actions, count * 40ull);
}
unsigned buildKeyboardActions(uint32_t format) {
    uint32_t count = read32(format + 12), actions = read32(format + 16);
    unsigned mapped = 0;
    for (uint32_t i = 0; i < count; ++i) {
        uint32_t action = actions + i * 40, semantic = read32(action + 4),
                 flags = read32(action + 8);
        if (flags & 4)
            continue;
        if ((flags & 2) && read32(action + 36)) {
            if (inputGuidEquals(action + 16, keyboardGuid))
                ++mapped;
            continue;
        }
        if ((semantic & 0xffffff00u) == 0x81000400u) {
            std::memcpy(ptr(action + 16, 16), keyboardGuid.data(), 16);
            write32(action + 32, ((semantic & 255) << 8) | 4);
            write32(action + 36, 0x20);
            ++mapped;
        } else if (inputGuidEquals(action + 16, keyboardGuid))
            ++mapped;
    }
    return mapped;
}
void releaseInputObject(uint32_t address) {
    auto found = inputObjects.find(address);
    if (found == inputObjects.end())
        return;
    if (--found->second.references)
        return;
    heaps->free(GuestHeaps::process, found->second.table);
    heaps->free(GuestHeaps::process, address);
    inputObjects.erase(found);
}
// IDirectInputDevice8 methods whose joystick behaviour differs from the
// keyboard/mouse path. Returns false for the shared ones (Acquire, cooperative
// level, device info, ...).
bool joystickMethod(InputObject& object, uint32_t self, uint32_t method) {
    (void)self;
    auto objectFor = [&](uint32_t how, uint32_t id) -> int {
        const PadObject* objects = activePadObjects();
        for (unsigned i = 0; i < padObjectCount; ++i) {
            if (how == 1) { // DIPH_BYOFFSET: offset in the installed data format
                for (auto& item : object.format)
                    if (item.offset == id &&
                        ((item.type >> 8) & 0xffff) == ((objects[i].type >> 8) & 0xffff) &&
                        ((item.type & objects[i].type & 0x1f)))
                        return int(i);
            } else if (how == 2 && (((objects[i].type >> 8) & 0xffff) == ((id >> 8) & 0xffff)) &&
                       (objects[i].type & id & 0x1f))
                return int(i);
        }
        return -1;
    };
    auto fillObject = [&](uint32_t output, const PadObject& entry) {
        uint32_t bytes = read32(output);
        std::memset(ptr(output + 4, bytes - 4), 0, bytes - 4);
        auto guid = directInputGuid(entry.guidData1);
        std::memcpy(ptr(output + 4, 16), guid.data(), 16);
        write32(output + 20, entry.offset);
        write32(output + 24, entry.type);
        write32(output + 28, entry.flags);
        std::memcpy(ptr(output + 32, std::strlen(entry.name) + 1), entry.name,
                    std::strlen(entry.name) + 1);
    };
    switch (method) {
    case 3: {
        uint32_t output = arg(1);
        if (!output || read32(output) != 44) {
            ret(diInvalid, 2);
            return true;
        }
        std::memset(ptr(output + 4, 40), 0, 40);
        write32(output + 4, 1);
        write32(output + 8, 0x10215);
        write32(output + 12, 6);
        write32(output + 16, 16);
        write32(output + 20, 1);
        ret(0, 2);
        return true;
    }
    case 4: {
        uint32_t callback = arg(1), context = arg(2), flags = arg(3);
        if (!callback) {
            ret(diInvalid, 4);
            return true;
        }
        uint32_t instance = allocate(316);
        try {
            const PadObject* objects = activePadObjects();
            for (unsigned i = 0; i < padObjectCount; ++i) {
                const PadObject& entry = objects[i];
                uint32_t category = flags & 0x1f;
                if (category && !(entry.type & category))
                    continue;
                write32(instance, 316);
                fillObject(instance, entry);
                if (!callGuest(callback, {instance, context}))
                    break;
            }
        } catch (...) {
            heaps->free(GuestHeaps::process, instance);
            throw;
        }
        heaps->free(GuestHeaps::process, instance);
        ret(0, 4);
        return true;
    }
    case 5:
    case 6: {
        uint32_t property = arg(1), header = arg(2);
        if (!header || read32(header + 4) != 16) {
            ret(diInvalid, 3);
            return true;
        }
        uint32_t size = read32(header), objectId = read32(header + 8), how = read32(header + 12);
        if (property == 1) { // DIPROP_BUFFERSIZE
            if (size != 20 || how) {
                ret(diInvalid, 3);
                return true;
            }
            if (method == 6) {
                if (object.acquired) {
                    ret(0x800700aa, 3);
                    return true;
                }
                if (read32(header + 16) > 4096) {
                    ret(diInvalid, 3);
                    return true;
                }
                object.bufferSize = read32(header + 16);
            } else
                write32(header + 16, object.bufferSize);
            ret(0, 3);
            return true;
        }
        if (property == 2) {
            if (size != 20) {
                ret(diInvalid, 3);
                return true;
            }
            if (method == 5)
                write32(header + 16, 0);
            ret(method == 6 && read32(header + 16) ? 0x80004001 : 0, 3);
            return true;
        }
        if (property == 9) {
            if (size != 20) {
                ret(diInvalid, 3);
                return true;
            }
            if (method == 5)
                write32(header + 16, 0);
            ret(0, 3);
            return true;
        }
        if (property != 4 && property != 5 && property != 6) {
            ret(0x80004001, 3);
            return true;
        }
        if (size != (property == 4 ? 24u : 20u)) {
            ret(diInvalid, 3);
            return true;
        }
        std::vector<unsigned> axes;
        if (how == 0)
            axes = {0, 1, 2, 3, 4, 5};
        else {
            int found = objectFor(how, objectId);
            if (found < 0 || found > 5) {
                ret(0x80070002, 3);
                return true;
            }
            axes = {unsigned(found)};
        }
        std::lock_guard<std::mutex> lock(inputMutex);
        if (method == 6) {
            if (property == 4) {
                int32_t lo = static_cast<int32_t>(read32(header + 16)),
                        hi = static_cast<int32_t>(read32(header + 20));
                if (lo >= hi) {
                    ret(diInvalid, 3);
                    return true;
                }
                for (auto a : axes) {
                    object.rangeMin[a] = lo;
                    object.rangeMax[a] = hi;
                }
            } else {
                uint32_t value = read32(header + 16);
                if (value > 10000) {
                    ret(diInvalid, 3);
                    return true;
                }
                for (auto a : axes)
                    (property == 5 ? object.deadZone : object.saturation)[a] = value;
            }
            if (object.acquired) {
                object.lastValues.clear();
                for (auto& item : object.format)
                    object.lastValues.push_back(padItemValue(object, item));
            }
        } else {
            if (how == 0 && property == 4) {
                ret(diInvalid, 3);
                return true;
            }
            unsigned a = axes.front();
            if (property == 4) {
                write32(header + 16, static_cast<uint32_t>(object.rangeMin[a]));
                write32(header + 20, static_cast<uint32_t>(object.rangeMax[a]));
            } else
                write32(header + 16, (property == 5 ? object.deadZone : object.saturation)[a]);
        }
        ret(0, 3);
        return true;
    }
    case 9: {
        syncPreTimestepPacing();
        if (!object.acquired) {
            ret(diNotAcquired, 3);
            return true;
        }
        const uint32_t requested = arg(1);
        if (!arg(2) || !requested || requested > 4096 || !memory->writable(arg(2), requested)) {
            ret(diInvalid, 3);
            return true;
        }
        std::lock_guard<std::mutex> lock(inputMutex);
        std::memset(ptr(arg(2), requested), 0, requested);
        for (auto& item : object.format) {
            if (uint64_t(item.offset) + item.bytes > requested)
                continue;
            uint32_t value = padItemValue(object, item);
            if (item.bytes == 4)
                write32(arg(2) + item.offset, value);
            else
                *static_cast<uint8_t*>(ptr(arg(2) + item.offset, 1)) = uint8_t(value);
        }
        ret(0, 3);
        return true;
    }
    case 10: {
        uint32_t bytes = arg(1), out = arg(2), count = arg(3), flags = arg(4);
        if (!object.bufferSize) {
            ret(0x80040207, 5);
            return true;
        }
        if (!object.acquired) {
            ret(diNotAcquired, 5);
            return true;
        }
        if ((bytes != 16 && bytes != 20) || !count || !memory->writable(count, 4) ||
            (flags & ~1u)) {
            ret(diInvalid, 5);
            return true;
        }
        std::lock_guard<std::mutex> lock(inputMutex);
        uint32_t time = uint32_t(std::chrono::duration_cast<std::chrono::milliseconds>(
                                     std::chrono::steady_clock::now().time_since_epoch())
                                     .count());
        if (object.lastValues.size() != object.format.size())
            object.lastValues.assign(object.format.size(), 0);
        for (size_t i = 0; i < object.format.size(); ++i) {
            uint32_t value = padItemValue(object, object.format[i]);
            if (value == object.lastValues[i])
                continue;
            object.lastValues[i] = value;
            if (object.pending.size() >= object.bufferSize) {
                object.pending.pop_front();
                object.overflow = true;
            }
            object.pending.push_back({object.format[i].offset, value, time,
                                      uint32_t(++inputSequence), object.format[i].user});
        }
        uint32_t amount = uint32_t(std::min<uint64_t>(read32(count), object.pending.size()));
        if (out && !memory->writable(out, uint64_t(amount) * bytes)) {
            ret(diInvalid, 5);
            return true;
        }
        if (out)
            for (uint32_t i = 0; i < amount; ++i)
                std::memcpy(ptr(out + i * bytes, bytes), &object.pending[i], bytes);
        uint32_t status = object.overflow ? 1 : 0;
        write32(count, amount);
        if (!(flags & 1)) {
            for (uint32_t i = 0; i < amount; ++i)
                object.pending.pop_front();
            object.overflow = false;
        }
        ret(status, 5);
        return true;
    }
    case 11: {
        uint32_t format = arg(1);
        if (object.acquired) {
            ret(0x800700aa, 2);
            return true;
        }
        if (!format || read32(format) != 24 || read32(format + 4) != 16) {
            ret(diInvalid, 2);
            return true;
        }
        uint32_t size = read32(format + 12), count = read32(format + 16),
                 array = read32(format + 20);
        if (!size || size > 4096 || count > 256 || (count && !array)) {
            ret(diInvalid, 2);
            return true;
        }
        std::vector<InputFormatObject> items;
        std::array<bool, 6> axisUsed{};
        std::array<bool, 16> buttonUsed{};
        bool povUsed = false;
        for (uint32_t i = 0; i < count; ++i) {
            uint32_t guidAddress = read32(array + i * 16), offset = read32(array + i * 16 + 4),
                     type = read32(array + i * 16 + 8);
            uint32_t category = type & 0x1f, instance = (type >> 8) & 0xffff, index = 0xffff;
            uint32_t data1 =
                guidAddress && memory->readable(guidAddress, 16) ? read32(guidAddress) : 0;
            uint32_t bytes = (category & 3) || (category & 0x10) ? 4 : 1;
            if (category & 3) {
                static const uint32_t axisGuids[6] = {0xa36d02e0u, 0xa36d02e1u, 0xa36d02e2u,
                                                      0xa36d02f4u, 0xa36d02f5u, 0xa36d02e3u};
                if (instance != 0xffff) {
                    if (instance < 6)
                        index = instance;
                } else if (data1) {
                    for (uint32_t a = 0; a < 6; ++a)
                        if (axisGuids[a] == data1 && !axisUsed[a]) {
                            index = a;
                            break;
                        }
                } else
                    for (uint32_t a = 0; a < 6; ++a)
                        if (!axisUsed[a]) {
                            index = a;
                            break;
                        }
                if (index < 6)
                    axisUsed[index] = true;
            } else if (category & 0x10) {
                if ((instance == 0xffff || instance == 0) && !povUsed) {
                    index = 0;
                    povUsed = true;
                }
            } else if (category & 12) {
                if (instance != 0xffff) {
                    if (instance < 16)
                        index = instance;
                } else
                    for (uint32_t b = 0; b < 16; ++b)
                        if (!buttonUsed[b]) {
                            index = b;
                            break;
                        }
                if (index < 16)
                    buttonUsed[index] = true;
            } else {
                ret(diInvalid, 2);
                return true;
            }
            if (offset > size || bytes > size - offset) {
                ret(diInvalid, 2);
                return true;
            }
            // A required object this pad lacks fails like DirectInput does.
            if (index == 0xffff && !(type & 0x80000000u)) {
                ret(diInvalid, 2);
                return true;
            }
            items.push_back({offset,
                             (category & 3      ? 2u
                              : category & 0x10 ? 0x10u
                                                : 4u) |
                                 (index << 8),
                             bytes});
        }
        object.size = size;
        object.format = std::move(items);
        NFS_RUNTIME_LOG(ANDROID_LOG_INFO, "NFSU2", "Gamepad data format: %u bytes, %zu objects",
                        size, object.format.size());
        ret(0, 2);
        return true;
    }
    case 14: {
        uint32_t output = arg(1), objectId = arg(2), how = arg(3);
        if (!output || (read32(output) != 316 && read32(output) != 280)) {
            ret(diInvalid, 4);
            return true;
        }
        int found = objectFor(how, objectId);
        if (found < 0) {
            ret(0x80070002, 4);
            return true;
        }
        fillObject(output, activePadObjects()[found]);
        ret(0, 4);
        return true;
    }
    case 19:
        ret(0, 4);
        return true; // EnumEffects: no force feedback
    case 25:
        ret(object.acquired ? 0 : diNotAcquired, 1);
        return true;
    case 29:
        ret(0x80004001, 4);
        return true;
    case 30:
        ret(0x80004001, 4);
        return true;
    case 16:
    case 17:
    case 18:
    case 20:
    case 21:
    case 22:
    case 23:
    case 24:
    case 26:
    case 27:
    case 28:
    case 31: {
        // Argument counts including `this`, for the stdcall cleanup.
        static constexpr uint32_t args[32] = {0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
                                              3, 4, 5, 0, 3, 2, 2, 4, 2, 0, 5, 5, 5, 0, 0, 2};
        ret(0x80004001, args[method]);
        return true;
    }
    default:
        return false;
    }
}
// Key names for GetObjectInfo (the controls screen shows them next to each action).
std::string keyboardKeyName(uint32_t dik) {
    static const char* const row[] = {
        nullptr,       "Esc",       "1",         "2",       "3",       "4",           "5",
        "6",           "7",         "8",         "9",       "0",       "-",           "=",
        "Backspace",   "Tab",       "Q",         "W",       "E",       "R",           "T",
        "Y",           "U",         "I",         "O",       "P",       "[",           "]",
        "Enter",       "Left Ctrl", "A",         "S",       "D",       "F",           "G",
        "H",           "J",         "K",         "L",       ";",       "'",           "`",
        "Left Shift",  "\\",        "Z",         "X",       "C",       "V",           "B",
        "N",           "M",         ",",         ".",       "/",       "Right Shift", "* (num)",
        "Left Alt",    "Space",     "Caps Lock", "F1",      "F2",      "F3",          "F4",
        "F5",          "F6",        "F7",        "F8",      "F9",      "F10",         "Num Lock",
        "Scroll Lock", "7 (num)",   "8 (num)",   "9 (num)", "- (num)", "4 (num)",     "5 (num)",
        "6 (num)",     "+ (num)",   "1 (num)",   "2 (num)", "3 (num)", "0 (num)",     ". (num)"};
    if (dik < sizeof row / sizeof row[0] && row[dik])
        return row[dik];
    switch (dik) {
    case 0x57:
        return "F11";
    case 0x58:
        return "F12";
    case 0x9c:
        return "Numpad Enter";
    case 0x9d:
        return "Right Ctrl";
    case 0xb5:
        return "/ (num)";
    case 0xb8:
        return "Right Alt";
    case 0xc5:
        return "Pause";
    case 0xc7:
        return "Home";
    case 0xc8:
        return "Up";
    case 0xc9:
        return "Page Up";
    case 0xcb:
        return "Left";
    case 0xcd:
        return "Right";
    case 0xcf:
        return "End";
    case 0xd0:
        return "Down";
    case 0xd1:
        return "Page Down";
    case 0xd2:
        return "Insert";
    case 0xd3:
        return "Delete";
    }
    return "";
}
// IDirectInputDevice8::GetObjectInfo(DIDEVICEOBJECTINSTANCEA*, dwObj, dwHow) for the
// keyboard (objects are DIK codes, c_dfDIKeyboard offsets) and the mouse (DIMOUSESTATE2).
void keyboardMouseObjectInfo(uint32_t kind) {
    uint32_t output = arg(1), objectId = arg(2), how = arg(3);
    if (!output || (read32(output) != 316 && read32(output) != 280)) {
        ret(diInvalid, 4);
        return;
    }
    if (how != 1 && how != 2) {
        ret(diInvalid, 4);
        return;
    } // DIPH_BYOFFSET / DIPH_BYID
    uint32_t self = arg(0);
    auto foundObj = inputObjects.find(self);
    uint32_t offset = how == 1 ? objectId : (objectId >> 8) & 0xffff;
    if (kind == 2 && how == 1 && foundObj != inputObjects.end() &&
        !foundObj->second.format.empty()) {
        for (const auto& item : foundObj->second.format) {
            if (item.offset == objectId) {
                offset = (item.type >> 8) & 0xffff;
                break;
            }
        }
    }
    std::string name;
    uint32_t type, guidData1;
    uint16_t guidData2 = 0xc9f3;
    if (kind == 2) {
        if (offset > 255) {
            ret(0x80070002, 4);
            return;
        } // DIERR_NOTFOUND
        if (how == 2 && !(objectId & 0x0c)) {
            ret(0x80070002, 4);
            return;
        }
        name = keyboardKeyName(offset);
        if (name.empty()) {
            ret(0x80070002, 4);
            return;
        }
        type = 0x04u | (offset << 8);
        guidData1 = 0x55728220u;
        guidData2 = 0xd33c; // GUID_Key
    } else {
        static const char* const axes[] = {"X Axis", "Y Axis", "Wheel"};
        if (how == 1 && offset < 12 && offset % 4 == 0) {
            name = axes[offset / 4];
            type = (offset == 8 ? 0x02u : 0x01u) | ((offset / 4) << 8);
            guidData1 = 0xa36d02e0u + offset / 4;
        } else if (how == 1 && offset >= 12 && offset < 20) {
            name = "Button " + std::to_string(offset - 12);
            type = 0x04u | ((offset - 12) << 8);
            guidData1 = 0xa36d02f0u;
        } else if (how == 2 && (objectId & 3) && offset < 3) {
            name = axes[offset];
            type = objectId & 0xffff03u;
            guidData1 = 0xa36d02e0u + offset;
            offset *= 4;
        } else if (how == 2 && (objectId & 0x0c) && offset < 8) {
            name = "Button " + std::to_string(offset);
            type = objectId & 0xffff0cu;
            guidData1 = 0xa36d02f0u;
            offset += 12;
        } else {
            ret(0x80070002, 4);
            return;
        }
    }
    uint32_t bytes = read32(output);
    std::memset(ptr(output + 4, bytes - 4), 0, bytes - 4);
    const uint8_t tail[8] = {0xbf, 0xc7, 0x44, 0x45, 0x53, 0x54, 0, 0};
    uint16_t guidData3 = 0x11cf;
    std::memcpy(ptr(output + 4, 4), &guidData1, 4);
    std::memcpy(ptr(output + 8, 2), &guidData2, 2);
    std::memcpy(ptr(output + 10, 2), &guidData3, 2);
    std::memcpy(ptr(output + 12, 8), tail, 8);
    write32(output + 20, offset);
    write32(output + 24, type);
    write32(output + 28, 0);
    std::memcpy(ptr(output + 32, name.size() + 1), name.c_str(), name.size() + 1);
    if (bytes >= 312 && kind == 2) {
        uint16_t usagePage = 7, usage = 0;
        std::memcpy(ptr(output + 304, 2), &usagePage, 2);
        std::memcpy(ptr(output + 306, 2), &usage, 2);
    }
    ret(0, 4);
}
#include <haldx/runtime/hle/guest_dinput_feedback.inc>

void inputDispatch() {
    uint32_t kind = (inputToken - inputMethodBase) / 0x1000,
             method = ((inputToken - inputMethodBase) % 0x1000) / 16;
    uint32_t self = arg(0);
    if (kind == 5) {
        dinputEffectDispatch(self, method);
        return;
    }
    auto found = inputObjects.find(self);
    if (found == inputObjects.end() || found->second.kind != kind)
        throw GuestStop("Invalid DirectInput object");
    auto& object = found->second;
    if (++inputMethodCalls[inputToken] <= 3)
        NFS_RUNTIME_LOG(ANDROID_LOG_INFO, "NFSU2", "DirectInput kind=%u method=%u", kind, method);
    if (method == 0) {
        if (!arg(2)) {
            ret(0x80004003, 3);
            return;
        }
        write32(arg(2), 0);
        std::array<uint8_t, 16> unknown = {0, 0, 0, 0, 0, 0, 0, 0, 0xc0, 0, 0, 0, 0, 0, 0, 0x46};
        if (!inputGuidEquals(arg(1), kind == 1 ? input8Guid : device8Guid) &&
            !inputGuidEquals(arg(1), unknown)) {
            ret(0x80004002, 3);
            return;
        }
        ++object.references;
        write32(arg(2), self);
        ret(0, 3);
        return;
    }
    if (method == 1) {
        ret(++object.references, 1);
        return;
    }
    if (method == 2) {
        uint32_t refs = --object.references;
        if (!refs) {
            if (kind == 4 && object.acquired)
                --inputPadAcquired;
            heaps->free(GuestHeaps::process, object.table);
            heaps->free(GuestHeaps::process, self);
            inputObjects.erase(found);
        }
        ret(refs, 1);
        return;
    }
    if (kind == 1) {
        switch (method) {
        case 3: {
            uint32_t output = arg(2);
            if (!output) {
                ret(0x80004003, 4);
                return;
            }
            write32(output, 0);
            uint32_t device = inputGuidEquals(arg(1), keyboardGuid)                       ? 2
                              : inputGuidEquals(arg(1), mouseGuid)                        ? 3
                              : inputGuidEquals(arg(1), padGuid) && virtualPadAvailable() ? 4
                                                                                          : 0;
            if (inputGuidEquals(arg(1), padGuid))
                NFS_RUNTIME_LOG(ANDROID_LOG_INFO, "NFSU2", "DirectInput CreateDevice gamepad: %s",
                                device ? "created" : "not connected");
            if (arg(3)) {
                ret(0x80040110, 4);
                return;
            }
            if (!device) {
                ret(0x80070002, 4);
                return;
            }
            write32(output, createInputObject(device));
            ret(0, 4);
            return;
        }
        case 4: {
            uint32_t type = arg(1), callback = arg(2), context = arg(3), flags = arg(4);
            if (!callback || flags & ~0x70111u) {
                ret(diInvalid, 5);
                return;
            }
            NFS_RUNTIME_LOG(ANDROID_LOG_INFO, "NFSU2",
                            "DirectInput EnumDevices type=%u flags=%x gamepad=1", type, flags);
            uint32_t instance = allocate(580);
            try {
                for (uint32_t device : {2u, 3u, 4u}) {
                    if (device == 4 && (!virtualPadAvailable() || (flags & 0x100u)))
                        continue; // no phantom pad / force feedback
                    uint32_t deviceType = device == 2 ? 0x13 : device == 3 ? 0x12 : 0x15;
                    uint32_t deviceClass = device == 2 ? 3 : device == 3 ? 2 : 4;
                    if (type != 0 && (type != 1 || device == 4) && type != deviceClass &&
                        (type & 0xff) != deviceType)
                        continue;
                    inputDeviceInstance(instance, device, 580);
                    uint32_t proceed = callGuest(callback, {instance, context});
                    if (device == 4)
                        NFS_RUNTIME_LOG(
                            ANDROID_LOG_INFO, "NFSU2",
                            "DirectInput EnumDevices offered the gamepad; callback returned %u",
                            proceed);
                    if (!proceed)
                        break;
                }
            } catch (...) {
                heaps->free(GuestHeaps::process, instance);
                throw;
            }
            heaps->free(GuestHeaps::process, instance);
            ret(0, 5);
            return;
        }
        case 5: {
            if (inputGuidEquals(arg(1), padGuid)) {
                ret(0, 2);
                return;
            }
            ret(inputGuidEquals(arg(1), keyboardGuid) || inputGuidEquals(arg(1), mouseGuid)
                    ? 0
                    : 0x80070002,
                2);
            return;
        }
        case 7:
            ret(arg(2) == 0x800 ? 0 : diInvalid, 3);
            return;
        case 9: {
            uint32_t format = arg(2), callback = arg(3), context = arg(4), flags = arg(5);
            if (!validActionFormat(format) || !callback || (flags & ~0x7110u)) {
                ret(diInvalid, 6);
                return;
            }
            if (flags & (0x100u | 0x2000u | 0x4000u)) {
                ret(0, 6);
                return;
            } // No force-feedback, secondary or non-gaming HID devices.
            NFS_RUNTIME_LOG(ANDROID_LOG_INFO, "NFSU2",
                            "Enumerate action devices: %u actions callback=%08x",
                            read32(format + 12), callback);
            uint32_t instance = allocate(580);
            try {
                for (uint32_t kind : {2u, 3u}) {
                    auto mapped = kind == 2 ? buildKeyboardActions(format) : 0;
                    uint32_t device = createInputObject(kind);
                    // The semantic enumerator hands over a usable system device;
                    // this guest does not call SetCooperativeLevel on that keyboard.
                    inputObjects.at(device).cooperative = 10;
                    inputDeviceInstance(instance, kind, 580);
                    uint32_t proceed;
                    try {
                        proceed = callGuest(callback, {instance, device, 0x20u | (mapped ? 1u : 0u),
                                                       kind == 2 ? 1u : 0u, context});
                    } catch (...) {
                        releaseInputObject(device);
                        throw;
                    }
                    releaseInputObject(device);
                    if (!proceed)
                        break;
                }
            } catch (...) {
                heaps->free(GuestHeaps::process, instance);
                throw;
            }
            heaps->free(GuestHeaps::process, instance);
            ret(0, 6);
            return;
        }
        default:
            throw GuestStop("DirectInput interface method pending: " + std::to_string(method));
        }
    }
    if (kind == 4 && joystickMethod(object, self, method))
        return;
    if (method == 14) {
        keyboardMouseObjectInfo(kind);
        return;
    }
    switch (method) {
    case 3: {
        uint32_t output = arg(1);
        if (!output || read32(output) != 44) {
            ret(diInvalid, 2);
            return;
        }
        std::memset(ptr(output + 4, 40), 0, 40);
        write32(output + 4, 1);
        write32(output + 8, kind == 2 ? 0x413 : 0x212);
        write32(output + 12, kind == 2 ? 0 : 3);
        write32(output + 16, kind == 2 ? 256 : 8);
        ret(0, 2);
        return;
    }
    case 4:
        ret(0, 4);
        return; // DirectInput EnumObjects: safely return DI_OK without guest callback execution
                // (matches web runtime)
    case 5:
    case 6: {
        uint32_t property = arg(1), header = arg(2);
        if (!header || read32(header) != 20 || read32(header + 4) != 16 ||
            read32(header + 12) != 0) {
            ret(diInvalid, 3);
            return;
        }
        if (property == 3) {
            if (method == 6) {
                ret(0x80004001, 3);
                return;
            }
            write32(header + 16, 1);
            ret(0, 3);
            return;
        }
        if (property == 2) {
            if (method == 5)
                write32(header + 16, 0);
            ret(method == 6 && read32(header + 16) ? 0x80004001 : 0, 3);
            return;
        }
        if (property == 9) {
            if (method == 5)
                write32(header + 16, 0);
            ret(0, 3);
            return;
        }
        if (property != 1) {
            ret(0x80004001, 3);
            return;
        }
        if (method == 6) {
            if (object.acquired) {
                ret(0x800700aa, 3);
                return;
            }
            if (read32(header + 16) > 4096) {
                ret(diInvalid, 3);
                return;
            }
            object.bufferSize = read32(header + 16);
        } else
            write32(header + 16, object.bufferSize);
        ret(0, 3);
        return;
    }
    case 7:
        if (!object.size || !object.cooperative) {
            ret(diInvalid, 1);
            return;
        }
        if (object.acquired) {
            ret(1, 1);
            return;
        }
        {
            std::lock_guard<std::mutex> lock(inputMutex);
            object.sequence = inputSequence;
            object.pending.clear();
            object.overflow = false;
            if (kind == 4) {
                object.lastValues.clear();
                for (auto& item : object.format)
                    object.lastValues.push_back(padItemValue(object, item));
                ++inputPadAcquired;
                NFS_RUNTIME_LOG(ANDROID_LOG_INFO, "NFSU2",
                                "Gamepad acquired by the game: %zu objects", object.format.size());
            }
        }
        object.acquired = true;
        ret(0, 1);
        return;
    case 8: {
        bool previous = object.acquired;
        object.acquired = false;
        if (previous && kind == 4)
            --inputPadAcquired;
        ret(previous ? 0 : 1, 1);
        return;
    }
    case 9: {
        syncPreTimestepPacing();
        if (!object.acquired) {
            ret(diNotAcquired, 3);
            return;
        }
        if (arg(1) != object.size || !arg(2)) {
            ret(diInvalid, 3);
            return;
        }
        std::lock_guard<std::mutex> lock(inputMutex);
        std::memset(ptr(arg(2), object.size), 0, object.size);
        for (auto item : object.format) {
            uint32_t index = (item.type >> 8) & 0xffff, category = item.type & 0xff;
            if (kind == 2) {
                if (item.bytes == 4)
                    write32(arg(2) + item.offset, inputKeys[index]);
                else
                    *static_cast<uint8_t*>(ptr(arg(2) + item.offset, 1)) = inputKeys[index];
            } else if (category & 3) {
                int32_t value = index == 0 ? inputMouseX : index == 1 ? inputMouseY : inputMouseZ;
                write32(arg(2) + item.offset, static_cast<uint32_t>(value));
            } else
                *static_cast<uint8_t*>(ptr(arg(2) + item.offset, 1)) = inputMouseButtons[index];
        }
        if (kind == 3)
            inputMouseX = inputMouseY = inputMouseZ = 0;
        if (kind == 2) {
            updateGuestInputGates();
            static auto lastLog = std::chrono::steady_clock::now();
            auto now = std::chrono::steady_clock::now();
            if (std::chrono::duration_cast<std::chrono::milliseconds>(now - lastLog).count() >=
                500) {
                bool any = false;
                for (unsigned scan : {1u, 0x0fu, 0x1cu, 0x32u, 0x11u, 0x1eu, 0x1fu, 0x20u})
                    if (inputKeys[scan])
                        any = true;
                if (any) {
                    lastLog = now;
                    inputActionLog("state size=%u M=%02x Enter=%02x Esc=%02x Tab=%02x W=%02x "
                                   "A=%02x S=%02x D=%02x",
                                   object.size, inputKeys[0x32], inputKeys[0x1c], inputKeys[0x01],
                                   inputKeys[0x0f], inputKeys[0x11], inputKeys[0x1e],
                                   inputKeys[0x1f], inputKeys[0x20]);
                }
            }
        }
        ret(0, 3);
        return;
    }
    case 10: {
        forceInputGate();
        processOverlayCommands();
        {
            int screenReq = screenActivateRequest.exchange(-1);
            if (screenReq >= 0) {
                const unsigned si = static_cast<unsigned>(screenReq);
                if (memory->readable(0x874F7C + si * 0x370, 4) &&
                    memory->readable(0x874C40 + si * 0x370, 4)) {
                    const unsigned before = read32(0x874F7C + si * 0x370);
                    write32(0x874F7C + si * 0x370, 1);
                    inputActionLog("screens activate i=%u before=%u -> 1 (vt=%08x)", si, before,
                                   read32(0x874C40 + si * 0x370));
                } else
                    inputActionLog("screens activate i=%u UNMAPPED", si);
            }
        }
        for (;;) {
            std::string line;
            {
                std::lock_guard<std::mutex> lock(hotCmdMutex);
                // drain only once the game's own maps are installed (past
                // testGuestInput): commands executed mid-test corrupt the run
                if (inputMapPhase.load(std::memory_order_relaxed) == 0)
                    break;
                if (hotCmdQueue.empty())
                    break;
                line = hotCmdQueue.front();
                hotCmdQueue.pop_front();
            }
            try {
                if (line.rfind("call", 0) == 0 || line.rfind("w ", 0) == 0 ||
                    line.rfind("r ", 0) == 0) {
                    try {
                        if (line.rfind("callc ", 0) == 0) {
                            unsigned fn = 0, ecxv = 0, nargs = 1, a1 = 0, a2 = 0, cl = 0;
                            std::sscanf(line.c_str() + 6, "%x %x %u %x %x %u", &fn, &ecxv, &nargs,
                                        &a1, &a2, &cl);
                            unsigned saved = g_ecx;
                            g_ecx = ecxv;
                            unsigned r =
                                nargs == 1 ? callGuest(fn, {a1}, cl) : callGuest(fn, {a1, a2}, cl);
                            g_ecx = saved;
                            inputActionLog(
                                "hotcallc %08x ecx=%08x(%08x,%08x) nargs=%u cl=%u -> %08x", fn,
                                ecxv, a1, a2, nargs, cl, r);
                        } else if (line.rfind("r ", 0) == 0) {
                            unsigned addr = 0;
                            std::sscanf(line.c_str() + 2, "%x", &addr);
                            if (memory->readable(addr, 16))
                                inputActionLog("hotread %08x: %08x %08x %08x %08x", addr,
                                               read32(addr), read32(addr + 4), read32(addr + 8),
                                               read32(addr + 12));
                            else
                                inputActionLog("hotread %08x UNMAPPED", addr);
                        } else if (line.rfind("call ", 0) == 0) {
                            unsigned fn = 0, nargs = 1, a1 = 0, a2 = 0, cl = 0;
                            std::sscanf(line.c_str() + 5, "%x %u %x %x %u", &fn, &nargs, &a1, &a2,
                                        &cl);
                            if (nargs == 1) {
                                cl = a2;
                                a2 = 0;
                            } // "call <fn> 1 <a1> <cleanup>"
                            unsigned r =
                                nargs == 1 ? callGuest(fn, {a1}, cl) : callGuest(fn, {a1, a2}, cl);
                            inputActionLog("hotcall %08x(%08x) nargs=%u cl=%u -> %08x", fn,
                                           nargs == 1 ? a1 : a2, nargs, cl, r);
                        } else {
                            unsigned addr = 0, val = 0;
                            std::sscanf(line.c_str() + 2, "%x %x", &addr, &val);
                            if (memory->readable(addr, 4)) {
                                write32(addr, val);
                                inputActionLog("hotwrite %08x <- %08x", addr, val);
                            } else
                                inputActionLog("hotwrite %08x UNMAPPED", addr);
                        }
                    } catch (const std::exception& e) {
                        inputActionLog("hotcmd FAILED: %s (%s)", line.c_str(), e.what());
                    } catch (...) {
                        inputActionLog("hotcmd FAILED: %s (unknown)", line.c_str());
                    }
                }
            } catch (...) {
                inputActionLog("hotcmd FAILED: %s", line.c_str());
            }
        }
        uint32_t bytes = arg(1), out = arg(2), count = arg(3), flags = arg(4);
        if (!object.bufferSize) {
            ret(0x80040207, 5);
            return;
        }
        if (!object.acquired) {
            ret(diNotAcquired, 5);
            return;
        }
        if ((bytes != 16 && bytes != 20) || !count || !memory->writable(count, 4) ||
            (flags & ~1u)) {
            ret(diInvalid, 5);
            return;
        }
        if (kind != 2)
            throw GuestStop("Buffered mouse data pending");
        std::lock_guard<std::mutex> lock(inputMutex);
        if (!inputKeyEvents.empty() && inputKeyEvents.front().sequence > object.sequence + 1)
            object.overflow = true;
        for (auto event : inputKeyEvents) {
            if (event.sequence <= object.sequence)
                continue;
            for (auto item : object.format) {
                if (((item.type >> 8) & 0xffff) != event.scan)
                    continue;
                if (object.pending.size() >= object.bufferSize) {
                    object.pending.pop_front();
                    object.overflow = true;
                }
                if (loggedActionScan(event.scan)) {
                    inputActionLog("data scan=%02x offset=%u data=%02x user=%u size=%u buffer=%u "
                                   "gate=%02x mode=%u flow=%u pumpstate=%02x escst=%08x",
                                   event.scan, item.offset, event.data, item.user, object.size,
                                   object.bufferSize, *static_cast<uint8_t*>(ptr(0x870768, 1)),
                                   read32(0x874f7c), read32(0x8654a4),
                                   *static_cast<uint8_t*>(ptr(0x870785, 1)), read32(0x864788));
                    if (event.scan == 0x01) { // Overlay diagnostics: dump the screen table,
                                              // handler-list pointers and resource registry
                        std::string vts, mds;
                        for (unsigned i = 0; i < 8; ++i) {
                            char b[16];
                            std::snprintf(b, sizeof b, "%s%08x", i ? "," : "",
                                          read32(0x874C40 + i * 0x370));
                            vts += b;
                            std::snprintf(b, sizeof b, "%s%u", i ? "," : "",
                                          read32(0x874F7C + i * 0x370));
                            mds += b;
                        }
                        inputActionLog("screens vt=%s mode=%s", vts.c_str(), mds.c_str());
                        inputActionLog("overlay hdl=%08x,%08x,%08x registry=%08x,%08x,%08x "
                                       "state=%08x inst=%08x",
                                       read32(0x7F68B8), read32(0x7F68BC), read32(0x7F68C0),
                                       read32(0x8637B0), read32(0x8637B4), read32(0x8637B8),
                                       read32(0x7F91D8), read32(0x8364EC));
                    }
                }
                object.pending.push_back(
                    {item.offset, event.data, event.time, uint32_t(event.sequence), item.user});
            }
        }
        object.sequence = inputSequence;
        uint32_t amount = uint32_t(std::min<uint64_t>(read32(count), object.pending.size()));
        if (out && !memory->writable(out, uint64_t(amount) * bytes)) {
            ret(diInvalid, 5);
            return;
        }
        if (out)
            for (uint32_t i = 0; i < amount; ++i)
                std::memcpy(ptr(out + i * bytes, bytes), &object.pending[i], bytes);
        uint32_t status = object.overflow ? 1 : 0;
        write32(count, amount);
        if (!(flags & 1)) {
            for (uint32_t i = 0; i < amount; ++i)
                object.pending.pop_front();
            object.overflow = false;
        }
        if (amount)
            NFS_RUNTIME_LOG(ANDROID_LOG_INFO, "NFSU2",
                            "Keyboard buffered input delivered %u events peek=%u from=%08x", amount,
                            flags & 1, g_cur_func);
        ret(status, 5);
        return;
    }
    case 11: {
        uint32_t format = arg(1);
        if (object.acquired) {
            ret(0x800700aa, 2);
            return;
        }
        if (!format || read32(format) != 24 || read32(format + 4) != 16) {
            ret(diInvalid, 2);
            return;
        }
        uint32_t size = read32(format + 12), count = read32(format + 16),
                 array = read32(format + 20);
        if (!size || size > 4096 || count > 256 || (count && !array)) {
            ret(diInvalid, 2);
            return;
        }
        std::vector<InputFormatObject> items;
        uint32_t nextAxis = 0, nextButton = 0;
        for (uint32_t i = 0; i < count; ++i) {
            uint32_t offset = read32(array + i * 16 + 4), type = read32(array + i * 16 + 8),
                     index = (type >> 8) & 0xffff, category = type & 0xff;
            if (index == 0xffff) {
                index = (category & 3) ? nextAxis++ : nextButton++;
                type = (type & ~0xffff00u) | (index << 8);
            }
            uint32_t bytes = (category & 3) ? 4 : 1;
            if (offset > size || bytes > size - offset ||
                (kind == 2 && (index > 255 || !(category & 12))) ||
                (kind == 3 && ((category & 3) ? index > 2 : index > 7))) {
                ret(diInvalid, 2);
                return;
            }
            items.push_back({offset, type, bytes});
        }
        object.size = size;
        object.format = std::move(items);
        ret(0, 2);
        return;
    }
    case 12:
        if (arg(1))
            throw GuestStop("DirectInput event notification pending");
        ret(0, 2);
        return;
    case 13: {
        uint32_t flags = arg(2);
        if (!windows.count(arg(1)) || flags & ~31u || (!(flags & 3)) || ((flags & 3) == 3) ||
            (!(flags & 12)) || ((flags & 12) == 12)) {
            ret(diInvalid, 3);
            return;
        }
        if ((flags & 9) == 9) {
            ret(0x80004001, 3);
            return;
        }
        object.cooperative = flags;
        ret(0, 3);
        return;
    }
    case 15: {
        uint32_t output = arg(1);
        if (!output || (read32(output) != 580 && read32(output) != 560)) {
            ret(diInvalid, 2);
            return;
        }
        inputDeviceInstance(output, kind, read32(output));
        ret(0, 2);
        return;
    }
    case 16:
        ret(0x80004001, 3);
        return; // RunControlPanel
    case 17:
        ret(0, 4);
        return; // Initialize
    case 18:
        dinputDeviceCreateEffect();
        return; // CreateEffect
    case 19:
        ret(0, 4);
        return; // EnumEffects
    case 20:
        ret(0x80004001, 3);
        return; // GetEffectInfo
    case 21:
        dinputDeviceGetForceFeedbackState();
        return; // GetForceFeedbackState
    case 22:
        dinputDeviceSendForceFeedbackCommand();
        return; // SendForceFeedbackCommand
    case 23:
        ret(0, 3);
        return; // EnumCreatedEffectObjects
    case 24:
        ret(0x80004001, 2);
        return; // Escape
    case 25:
        ret(object.acquired ? 0 : diNotAcquired, 1);
        return;
    case 26:
        ret(0x80004001, 5);
        return; // SendDeviceData
    case 27:
        ret(0x80004001, 5);
        return; // EnumEffectsInFile
    case 28:
        ret(0x80004001, 5);
        return; // WriteEffectToFile
    case 29: {
        if (!validActionFormat(arg(1)) ||
            (arg(3) != 0 && arg(3) != 1 && arg(3) != 2 && arg(3) != 4)) {
            ret(diInvalid, 4);
            return;
        }
        if (kind != 2) {
            ret(0x80004001, 4);
            return;
        }
        auto mapped = buildKeyboardActions(arg(1));
        NFS_RUNTIME_LOG(ANDROID_LOG_INFO, "NFSU2", "Keyboard BuildActionMap mapped %u actions",
                        mapped);
        ret(0, 4);
        return;
    }
    case 30: {
        uint32_t format = arg(1);
        if (object.acquired) {
            ret(0x800700aa, 4);
            return;
        }
        if (!validActionFormat(format) || (arg(3) & ~3u)) {
            ret(diInvalid, 4);
            return;
        }
        if (kind != 2) {
            ret(0x80004001, 4);
            return;
        }
        // BISECTION 2026-12-06: the live-remap version (in-place map switch
        // on acquired devices) correlates with the intro-movie freeze. The
        // game recovers from the rejection with its own
        // Unacquire/Build/Set/Acquire dance, so the guard is restored while
        // the freeze is investigated.
        // DIDSAM_FORCESAVE (2) still installs the mapping. The game uses it
        // when switching from frontend keys to the driving action format.
        // Persistence stays in the guest profile; no host user database exists.
        std::vector<InputFormatObject> items;
        uint32_t actions = read32(format + 16), count = read32(format + 12);
        for (uint32_t i = 0; i < count; ++i) {
            auto action = actions + i * 40;
            if (!inputGuidEquals(action + 16, keyboardGuid) || !read32(action + 36))
                continue;
            auto type = read32(action + 32);
            if (((type >> 8) & 0xffff) > 255 || !(type & 4)) {
                ret(diInvalid, 4);
                return;
            }
            items.push_back({i * 4, type, 4, read32(action)});
            if (count > 3)
                NFS_RUNTIME_LOG(ANDROID_LOG_INFO, "NFSU2",
                                "Keyboard action user=%u scan=%02x semantic=%08x", read32(action),
                                (type >> 8) & 0xffff, read32(action + 4));
        }
        const uint32_t formatSize = read32(format + 8), formatBuffer = read32(format + 40);
        if (formatBuffer > 4096) {
            ret(diInvalid, 4);
            return;
        }
        const bool driving =
            std::any_of(items.begin(), items.end(), [](const InputFormatObject& item) {
                return item.user == 1 && ((item.type >> 8) & 0xffff) == 0xc8;
            });
        if (!inputUnitTestActive && !driving && items.size() >= 16 && formatSize >= 64) {
            object.menuFormat = items;
            object.menuSize = formatSize;
            object.menuBufferSize = formatBuffer;
            object.menuFormatValid = true;
            NFS_RUNTIME_LOG(ANDROID_LOG_INFO, "NFSU2",
                            "Keyboard menu action map captured: %zu actions, %u bytes",
                            items.size(), formatSize);
        }
        // If the native pause flow resumed gameplay it installs the driving
        // action map itself while our host-side overlay is still marked open.
        // Adopt that map and queue a clean overlay close on the next poll.
        if (!inputUnitTestActive && driving &&
            guestOverlayKind.load(std::memory_order_acquire) != 0) {
            object.overlayMapActive = false;
            object.overlaySavedFormat.clear();
            object.format = std::move(items);
            object.size = formatSize;
            object.bufferSize = formatBuffer;
            object.pending.clear();
            object.overflow = false;
            object.sequence = inputSequence;
            inputDrivingMode = true;
            ::inputMapPhase.store(3u);
            ::inputMapEpoch.fetch_add(1u, std::memory_order_relaxed);
            inputActionLog("overlay native resume actionmap actions=%zu size=%u",
                           object.format.size(), object.size);
            queueOverlayCommand(1);
            NFS_RUNTIME_LOG(
                ANDROID_LOG_INFO, "NFSU2",
                "Keyboard SetActionMap installed %zu actions, %u bytes, buffer=%u driving=1 test=0",
                object.format.size(), object.size, object.bufferSize);
            ret(0, 4);
            return;
        }
        object.format = std::move(items);
        object.size = formatSize;
        object.bufferSize = formatBuffer;
        object.pending.clear();
        object.overflow = false;
        inputDrivingMode = driving;
        if (!inputUnitTestActive) {
            ::inputMapPhase.store(inputDrivingMode.load() ? 3u
                                                          : (object.format.size() >= 8 ? 2u : 1u));
            ::inputMapEpoch.fetch_add(1u, std::memory_order_relaxed);
        }
        NFS_RUNTIME_LOG(
            ANDROID_LOG_INFO, "NFSU2",
            "Keyboard SetActionMap installed %zu actions, %u bytes, buffer=%u driving=%u test=%u",
            object.format.size(), object.size, object.bufferSize, inputDrivingMode.load() ? 1u : 0u,
            inputUnitTestActive ? 1u : 0u);
        ret(0, 4);
        return;
    }
    case 31:
        ret(0x80004001, 2);
        return; // GetImageInfo
    default:
        throw GuestStop("DirectInput device method pending: " + std::to_string(method));
    }
}
void testGuestInput() {
    inputUnitTestActive = true;
    uint32_t keyboard = createInputObject(2), format = allocate(24), items = allocate(32),
             output = allocate(9);
    write32(format, 24);
    write32(format + 4, 16);
    write32(format + 8, 2);
    write32(format + 12, 8);
    write32(format + 16, 2);
    write32(format + 20, items);
    write32(items + 4, 1);
    write32(items + 8, (0xc8 << 8) | 4);
    write32(items + 20, 7);
    write32(items + 24, (0x1c << 8) | 4);
    auto invoke = [&](uint32_t slot, std::vector<uint32_t> args) {
        args.insert(args.begin(), keyboard);
        return callGuest(inputMethodBase + 0x2000 + slot * 16, args);
    };
    if (invoke(11, {format}) || invoke(9, {8, output}) != diNotAcquired)
        throw GuestStop("DirectInput format/acquisition check failed");
    inputObjects.at(keyboard).cooperative = 6;
    if (invoke(7, {}))
        throw GuestStop("DirectInput acquisition failed");
    setGuestKey(0xc8, true);
    setGuestKey(0x1c, true);
    std::memset(ptr(output, 9), 0xcc, 9);
    if (invoke(9, {8, output}) || *static_cast<uint8_t*>(ptr(output + 1, 1)) != 0x80 ||
        *static_cast<uint8_t*>(ptr(output + 7, 1)) != 0x80 ||
        *static_cast<uint8_t*>(ptr(output + 8, 1)) != 0xcc)
        throw GuestStop("DirectInput guest offset/guard check failed");
    setGuestKey(0xc8, false);
    if (invoke(9, {8, output}) || *static_cast<uint8_t*>(ptr(output + 1, 1)) != 0)
        throw GuestStop("DirectInput key release failed");
    clearGuestInput();
    invoke(8, {});
    if (invoke(9, {8, output}) != diNotAcquired)
        throw GuestStop("DirectInput unacquisition check failed");
    invoke(2, {});
    for (uint32_t address : {format, items, output})
        heaps->free(GuestHeaps::process, address);
    keyboard = createInputObject(2);
    format = allocate(328);
    items = allocate(120);
    output = allocate(80);
    uint32_t eventCount = allocate(4);
    write32(format, 328);
    write32(format + 4, 40);
    write32(format + 8, 12);
    write32(format + 12, 3);
    write32(format + 16, items);
    write32(items + 4, 0x81000401);
    write32(items + 44, 0x8100041c);
    write32(items + 84, 0x01000402);
    write32(format + 40, 2);
    write32(items, 11);
    write32(items + 40, 22);
    if (invoke(29, {format, 0, 0}) || !inputGuidEquals(items + 16, keyboardGuid) ||
        read32(items + 32) != 0x104 || read32(items + 116))
        throw GuestStop("Keyboard semantic mapping failed");
    if (invoke(30, {format, 0, 0}))
        throw GuestStop("Keyboard action format failed");
    inputObjects.at(keyboard).cooperative = 6;
    if (invoke(7, {}))
        throw GuestStop("Keyboard action acquisition failed");
    setGuestKey(1, true);
    setGuestKey(0x1c, true);
    write32(output + 12, 0xdeadbeef);
    if (invoke(9, {12, output}) || read32(output) != 0x80 || read32(output + 4) != 0x80 ||
        read32(output + 8) || read32(output + 12) != 0xdeadbeef)
        throw GuestStop("Keyboard action state/guard failed");
    write32(eventCount, 4);
    write32(output + 40, 0xdeadbeef);
    if (invoke(10, {20, output, eventCount, 1}) || read32(eventCount) != 2 || read32(output) != 0 ||
        read32(output + 4) != 0x80 || read32(output + 16) != 11 || read32(output + 20) != 4 ||
        read32(output + 36) != 22 || read32(output + 40) != 0xdeadbeef)
        throw GuestStop("Keyboard buffered peek/data/guard failed");
    write32(eventCount, UINT32_MAX);
    if (invoke(10, {20, 0, eventCount, 0}) || read32(eventCount) != 2)
        throw GuestStop("Keyboard buffered consumption failed");
    setGuestKey(1, false);
    if (invoke(9, {12, output}) || read32(output))
        throw GuestStop("Keyboard action release failed");
    write32(eventCount, 4);
    if (invoke(10, {20, output, eventCount, 0}) || read32(eventCount) != 1 || read32(output + 4))
        throw GuestStop("Keyboard buffered release failed");
    for (unsigned i = 0; i < 2; ++i) {
        setGuestKey(1, true);
        setGuestKey(1, false);
    }
    write32(eventCount, 4);
    if (invoke(10, {20, output, eventCount, 0}) != 1 || read32(eventCount) != 2 ||
        read32(output + 4) != 0x80 || read32(output + 24))
        throw GuestStop("Keyboard buffered overflow/order failed");
    write32(eventCount, 4);
    if (invoke(10, {20, output, eventCount, 0}) || read32(eventCount))
        throw GuestStop("Keyboard buffered drain failed");
    if (invoke(30, {format, 0, 2}) != 0x800700aa)
        throw GuestStop("Keyboard acquired remapping guard failed");
    invoke(8, {});
    write32(items, 3);
    write32(items + 4, 0x810004c8);
    std::memset(ptr(items + 16, 24), 0, 24);
    if (invoke(29, {format, 0, 2}) || invoke(30, {format, 0, 2}) || invoke(7, {}))
        throw GuestStop("Keyboard FORCESAVE action switch failed");
    setGuestKey(0xc8, true);
    write32(eventCount, 4);
    if (invoke(10, {20, output, eventCount, 0}) || read32(eventCount) != 1 ||
        read32(output + 4) != 0x80 || read32(output + 16) != 3)
        throw GuestStop("Keyboard driving remap press failed");
    setGuestKey(0xc8, false);
    write32(eventCount, 4);
    if (invoke(10, {20, output, eventCount, 0}) || read32(eventCount) != 1 || read32(output + 4))
        throw GuestStop("Keyboard driving remap release failed");
    clearGuestInput();
    invoke(8, {});
    invoke(2, {});
    for (uint32_t address : {format, items, output, eventCount})
        heaps->free(GuestHeaps::process, address);
    inputUnitTestActive = false;
    {
        std::lock_guard<std::mutex> lock(messageMutex);
        windowMessages.clear();
    }
    NFS_RUNTIME_LOG(ANDROID_LOG_INFO, "NFSU2",
                    "DirectInput ABI check passed: offsets, guard, press/release, acquisition and "
                    "stack cleanup");
    NFS_RUNTIME_LOG(ANDROID_LOG_INFO, "NFSU2",
                    "Keyboard action mapping passed: Escape/Enter DWORD state, unmapped action, "
                    "guard and release");
    NFS_RUNTIME_LOG(ANDROID_LOG_INFO, "NFSU2",
                    "Keyboard buffered input passed: press/release, offsets, user data, peek, "
                    "consume, overflow and guard");
    NFS_RUNTIME_LOG(
        ANDROID_LOG_INFO, "NFSU2",
        "Keyboard action switch passed: acquired guard, FORCESAVE remap, driving press/release");
}
