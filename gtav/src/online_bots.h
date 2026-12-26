// gtav - computer players for the online modes (--xlive_local); see online_bots.cpp.
#pragma once

#include <rex/hook.h>

#include <cstdint>
#include <array>
#include <atomic>
#include <mutex>
#include <string>

namespace gtav::online::bots {

// After the image is loaded: replaces the script commands that say who is in a match.
void Install();
std::string Describe(PPCContext& ctx, uint8_t* base);  // everyone in the match, for tests
extern std::string g_entities_text;   // everything of the job that is there
extern std::atomic<int> g_swap_asked, g_wheel_shown;  // change places with the crew, for tests (online_bots_swap.cpp)
extern std::atomic<int> g_life_wish;  // a line of the table of free roam, for tests (online_bots_life.cpp)
extern std::string g_things_text;     // what every team has to do just now, for tests

// The player can change places with the crew now (the touch controls show the wheel's button).
bool CrewWheel();

// A script is about to end itself: the player leaves whatever body of the job they are in.
void ScriptEnds(PPCContext& ctx, uint8_t* base, uint32_t thread);

}  // namespace gtav::online::bots
