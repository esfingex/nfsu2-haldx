// SPDX-License-Identifier: MIT
#pragma once
#include <cstdint>
#include <string>
#include <vector>
// Maps the owner's PE data, binds imports, tests lifted code and attempts CRT
// entry until the first unsupported host service. Returns an honest status.
std::string connectGuestRuntime(const char* executable);
void requestGuestRuntimeStop();
void setGuestPaused(bool paused);
void setGuestDisplaySize(unsigned width,unsigned height);
void setGuestKey(unsigned scan,bool down);
void clearGuestInput();
bool guestDrivingControls();
// Physical gamepad seen by the game as a DirectInput joystick: axes X, Y, Z
// (triggers), Rx, Ry, Rz in -1..1; buttons A B X Y LB RB Back Start LS RS as bits.
void setGuestPad(const float axes[6],uint32_t buttons,int hatX,int hatY);
// Press/release one virtual-pad button (bit 0=A, 1=B, 2=X, 3=Y, 4=LB, 5=RB,
// 6=Back, 7=Start, 8=LS, 9=RS) without disturbing axes/hat.
void setGuestPadButton(unsigned bit,bool down);
void setGuestPadConnected(bool connected);
// True while the game has the joystick acquired (then the pad stops emulating keys).
bool guestGamepadInUse();
// PAD_LAYOUT display names only: Xbox A/B/X/Y or PS2 Cross/Circle/Square/Triangle.
void setGuestPadButtonNames(bool playStation);
// Launcher option; only before the guest boots.
void setGuestWidescreen(bool enabled);
void setGuestHudSafeArea(bool enabled);
void setGuestOnlineServer(const std::string& host);
/** Touch as mouse: x/y as a fraction of the game view; phase 0 down, 1 move, 2 up (left button). */
void setGuestPointer(float x,float y,int phase);
/** Middle button mouse drag for garage/showroom car rotation: phase 0 down, 1 move, 2 up. */
void setGuestPointerMiddle(float x,float y,int phase,float dx,float dy);
/** Posts WM_CHAR messages (the game's text fields read those); 8 is backspace. */
void typeGuestText(const std::vector<uint32_t>& characters);
void setGuestLanguage(const char* language);
void setGuestResolution(unsigned width,unsigned height);
void setGuestFrameLimit(unsigned framesPerSecond);
void setGuestAudioMuted(bool muted);
void requestGuestAudioRestart();
void checkGuestProgress();
// Native FEng overlay bridge (pause/map/messages) driven by the guest thread.
// The host freezes the guest while the overlay is open and sends key commands
// back to the guest thread.
int guestOverlayActiveKind();
bool guestOverlayHasSubmenu();
bool guestOverlayPauseNative();
bool guestEngageEnterReady();
bool guestFreeRoamHotkeysAllowed();
uint32_t guestCurrentFunction();
bool takeGuestOverlayFreezeRequest();
void guestOverlaySendCommand(int command);
/** Input-gate diagnostics live in the buffered-delivery log (guest thread):
 *  host-thread guest probes are unsafe (no machine lease) and were removed. */
extern "C" void guest_post_window_activation();

