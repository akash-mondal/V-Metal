// gtav - online jobs without the add-on packs they were made for (--xlive_local); see online_missing.cpp.
#pragma once

#include <cstdint>

namespace gtav::online::bots {
struct Game;
}

namespace gtav::online::missing {

// After the image is loaded: the script commands that load things, for things that are not there.
void Install();

void EveryFrame(const bots::Game& g);

// A cutscene that is not in the game's files was asked for and not put away since.
bool CutsceneAskedFor();
// The animations of a job's hands-on work (drilling, hacking, taking money ..) that are not in the
// game's files, when a script has been waiting for them just now: the hash of their name, or 0.
uint32_t WorkAskedFor(uint32_t now);

}  // namespace gtav::online::missing
