// gtav - what the game is asking the player to press, for the touch controls (touch_prompts.cpp),
// and the work they are doing by hand (touch_work.cpp).
#pragma once

#include <rex/hook.h>

#include <cstdint>
#include <string>
#include <vector>

#include "ios_touch/TouchBridge.h"

namespace gtav::touch_prompts {

// Puts the listeners on the script commands that show button hints and read the pad. Once, at the
// start; nothing is listened to when no touch controls can appear.
void Install();

// Brings the hints up to date. On the script thread, every few frames. `help`: a help message is on
// screen. `parachute`: the game's state of the player's parachute, -1 for none. `ped`: the player's
// body, to ask about changing seats; 0 = never offered.
void Update(PPCContext& ctx, uint8_t* base, bool help, int parachute, PGControlHints* hints, uint32_t ped = 0);

// The button list on screen; its own menus' one while the pause menu (also: a job's lobby) is up.
std::vector<PGPrompt> Buttons(bool pause_menu);
// The buttons the help message or prompt on screen names.
std::vector<PGPrompt> HelpButtons();
std::string Lists();
PGWork Work();

// Milliseconds since a script asked whether input `id` (this game's number) is held or how far it
// is pushed (`any` = false), or read it in any way at all; a big number for never.
uint32_t SinceRead(int id, bool any);

// The work going on, read from the scripts' words.
PGWork ReadWork(const uint8_t* base, int parachute);

}  // namespace gtav::touch_prompts
