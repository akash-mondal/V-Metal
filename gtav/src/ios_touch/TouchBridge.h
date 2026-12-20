// V Metal: the engine calls the GTA V iOS port's touch controls make (MIT, see
// LICENSE.gta5-ios-port), implemented by gtav/src/native/touch_bridge.cpp over the Xbox 360
// game: same names and meanings as the port's EngineHost.h, so its Swift code stays as it was.
#pragma once
#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

// Pad bits: L2 1, R2 2, L1 4, R1 8, Y 16, B 32, A 64, X 128, Select 256, L3 512, R3 1024,
// Start 2048, D-pad up/right/down/left 4096/8192/16384/32768. Sticks -1...1, up positive.
typedef struct {
  uint32_t buttons;
  float leftX, leftY, rightX, rightY, leftTrigger, rightTrigger;
} PGPadState;
void PGUpdateVirtualPad(PGPadState state);

// Player context: 0 on foot, otherwise the vehicle type + 1 (2 plane, 9-11 heli, 12 bike,
// 13 bicycle, 14 boat, 16 sub, others cars).
uint32_t PGCurrentTouchContext(void);
// 1 control off, 2 phone out, 4 cutscene or faded screen, 8 warning screen, 16 no player,
// 32 game paused, 64 cutscene (V Metal: skippable scene playing).
uint32_t PGGameStatus(void);

typedef struct {
  bool specialShown, specialReady, specialActive;
  float specialFill;
  bool canDetonate, helpDetonate, helpShown, helpContext, contextPrompt;
  uint32_t helpInputs;  // bit n: input 218 + n
  bool radioWheelOpen, helpExit;
  uint32_t vehicleModel, pedModel;
  bool trailerAttached, selfRadioPlaying, passenger, taxiMenu, phoneBrowser;
} PGControlHints;
PGControlHints PGReadControlHints(uint32_t touchContext);

// Whether a script asked for input `action` (the game's input id) in the last `ms` milliseconds.
int PGInputPolledWithin(int action, double ms);
int PGInputReadWithin(int action, double ms);

// Swipe camera: stick-style travel (up positive), added to the right stick by the engine side.
void PGQueueCameraSwipe(float x, float y);
void PGClearCameraSwipe(void);

// Keyboard and mouse equivalents of the PC build: no keyboard on the Xbox 360 game (no-ops).
void PGSetKey(uint8_t virtualKey, bool down);
void PGMouseInput(int32_t dx, int32_t dy, int32_t buttons);
void PGMouseWheel(int32_t notches);
void PGAsiSetKey(int virtualKey, bool down);
// The radio wheel's direction while it is held (sent as the right stick).
void PGSetRadioWheelDirection(float x, float y, bool active);
void PGNextAircraftWeapon(void);
void PGSelfRadioNext(void);
// A line for the log.
void VMLog(const char* line);
// Opens V Metal's settings menu; whether it is open (the touch controls step aside meanwhile).
void VMOpenSettings(void);
bool VMSettingsOpen(void);
// A gtav_touch_* setting of the settings menu (booleans 0/1); fallback when unknown.
double VMTouchSetting(const char* name, double fallback);
// The game's pause menu is open.
bool VMPauseMenuActive(void);

#ifdef __cplusplus
}
#endif
