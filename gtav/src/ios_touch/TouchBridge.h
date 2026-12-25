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
  // V Metal: the picture (as in PGPrompt) of the button that climbs to or from the vehicle's gun now;
  // 0 = there is no such seat to change to.
  int32_t seatIcon;
} PGControlHints;
PGControlHints PGReadControlHints(uint32_t touchContext);

// Whether a script asked for input `action` (the PC game's input id) in the last `ms` milliseconds:
// whether it is held or how far it is pushed (Polled), or in any way at all (Read).
int PGInputPolledWithin(int action, double ms);
int PGInputReadWithin(int action, double ms);

// What the game says its buttons do now: its number for the button's picture (two for a pair such
// as d-pad up/down, else -1) and its own words, in the game's language.
typedef struct {
  int32_t icon, icon2;
  char text[48];
} PGPrompt;
// As icon2: no button, but what the prompt is about, for a better picture than the button's own.
enum { PGPictureMask = 1000 };
// The button list along the bottom of the screen (lobbies, boards, results, pastimes); how many.
int PGReadPrompts(PGPrompt* out, int max);
// The buttons the help message or prompt on screen names; the words may be empty.
int PGReadHelpPrompts(PGPrompt* out, int max);

// Work done by hand that needs more than buttons: what it is, the step it is at and live values.
enum {
  PGWorkNone,
  PGWorkDrill,         // step 5 drilling, 99 jammed; push, power, depth, good push from, to, heat 0-1
  PGWorkCursor,        // a computer's desktop: the left stick moves the pointer
  PGWorkGrid,          // rows of numbers: one step per press
  PGWorkStop,          // press at the right moment; 1 = now
  PGWorkSteer,         // step 3 the light runs over the circuit board; 1 = it moves
  PGWorkDial,          // step = tumbler; angle, 1 = on the number: let go
  PGWorkTap,           // step 3 waits, 4 grabbing; speed
  PGWorkSwipe,         // a key card, together with a partner
  PGWorkCameras,       // security cameras: pan, zoom, next
  PGWorkGolf,          // step 3 aiming, 4 swinging, 5 the ball flies; wanted power, meter 0-100, meter stage
  PGWorkTennis,        // step 1 serving, 2 rally; serve meter 0-1
  PGWorkDarts,         // step = dart
  PGWorkArms,          // arm wrestling; the arms -1..1
  PGWorkRace,          // step 2 countdown, 3 racing; item (1 rocket, 2 spikes, 3 boost), 1 = rally
  PGWorkRespawn,       // down: tapping shortens the wait; step 1 ready
  PGWorkParachute,     // step 0 falling, 1 opening, 2 open
  PGWorkLobby,         // before a job: step = the screen (25 team, 26 crew board, 30 bets); on the team
                       // screen: row, 1 = left/right changes it, A (1 takes the team shown, 2 ready)
};
typedef struct {
  int32_t kind, step;
  float value[6];
  bool online;  // in a session: D-pad down lists the players
  bool crew;    // in a job with others on the player's side: held down it is the character wheel, with the crew on it
} PGWork;
PGWork PGReadWork(void);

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
