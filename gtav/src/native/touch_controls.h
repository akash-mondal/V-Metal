// On-screen gamepad for touch screens (Android): a synthetic input device the SDK merges into
// guest user 0, and its overlay, drawn with the native renderer's ImGui pass.
#pragma once

#include <cstdint>
#include <memory>

#include "../ios_touch/TouchBridge.h"

struct ImDrawList;

namespace rex::input {
class InputDriver;
}

namespace gtav::native::touch {

// The touch device; added to the SDK's input system in GtavApp::OnPreSetup.
std::unique_ptr<rex::input::InputDriver> CreateDriver();

// Whether the overlay is shown (cvar gtav_touch_controls, hidden while a real pad is connected).
bool Visible();

// The lower edge, in pixels of a screen h high, of the overlay's Menu button (it stays on screen
// while the settings menu is open); 0 while the overlay is hidden.
float MenuButtonBottom(float h);

// Debug command "pad <hex buttons> <ms>": hold these XInput buttons for ms (needs the overlay on).
void DebugPress(uint32_t buttons, int ms);  // bit 16: left trigger (aim)

// iOS: the situational UIKit touch controls (ios_touch/, from the GTA V iOS port) drive the touch
// device instead of the ImGui pad once they have sent their first pad state.
bool NativeControlsActive();

// Game state for those controls, published by the script-thread hook (pc_controls.cpp).
struct GameState {
  uint32_t context = 0;  // PGCurrentTouchContext
  uint32_t status = 16;  // PGGameStatus bits
  bool pause_menu = false;
  PGControlHints hints{};
};
// Whether anyone reads the game state (the UIKit controls, or GTAV_TOUCH_STATE_LOG for tests).
bool GameStateWanted();
void PublishGameState(const GameState& state);
// Swipe camera: the script hook turns the camera itself once the camera commands are found
// (otherwise the swipe becomes right-stick pushes). TakeCameraSwipe: the travel queued since.
void SetNativeCamera(bool on);
bool TakeCameraSwipe(float* dx, float* dy);

// Debug command "vpad <hex pad bits> <lx> <ly> <rx> <ry> <lt> <rt> <ms>": a pad state as the UIKit
// controls send it (PGPadState), for ms.
void DebugPad(const PGPadState& state, int ms);

// Draws the controls into the overlay (swap chain size w x h pixels).
void Draw(ImDrawList* list, float w, float h);

}  // namespace gtav::native::touch
