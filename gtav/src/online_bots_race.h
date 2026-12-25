// gtav - the race script (fm_race_controler) as the files that make computer players see it; see
// online_bots_race.cpp.
#pragma once

#include "online_bots_game.h"

namespace gtav::online::bots {
namespace race {

constexpr uint32_t kSlots = 5415, kSlotSize = 125;
constexpr uint32_t kState = 4536, kFlags = 4534, kJoined = 4449, kGridMethod = 4475, kClass = 4474, kType = 4473;
constexpr uint32_t kLaps = 4486, kCheckpoints = 4487, kStartTime = 4530, kGridSlot = 4559, kMode = 4472, kTeamOption = 4483;
enum RaceMode { kStandard = 0, kGta = 1, kRally = 2, kNoContact = 3 };
enum Stage { kMakeVehicle = 1, kPreStart = 2, kRacing = 3, kFinished = 4, kLeaderboard = 7, kLeaving = 12 };

struct Race : View {
  uint32_t Slot(uint32_t player, uint32_t field) const { return Get(kSlots + kSlotSize * player + field); }
  void Slot(uint32_t player, uint32_t field, uint32_t v) const { Set(kSlots + kSlotSize * player + field, v); }
  bool Flag(int bit) const { return Get(kFlags) >> bit & 1; }
  bool OnWater() const { return Get(kType) == 2 || Get(kType) == 3; }
  bool InAir() const { return Get(kType) == 4 || Get(kType) == 5; }
  bool Armed() const { return Get(kMode) == kGta; }
  bool OnBicycles() const { return !OnWater() && !InAir() && Get(kClass) == 13; }
  uint32_t Count() const { return std::clamp(Get(kCheckpoints), 1u, 70u); }
  bool InPairs() const { return Get(kMode) != kNoContact && (Get(kTeamOption) == 1 || Get(kMode) == kRally); }
  Vec Place(uint32_t i) const { return g.GlobalVec(1614574 + 3 * (i % Count())); }
  Vec Checkpoint(uint32_t i) const {  // the rings in the air stand above their place
    const Vec at = Place(i);
    return InAir() ? at + Vec{0, 0, 15} : at;
  }
  // In a tunnel or under a bridge height counts.
  float Reach(uint32_t i) const { return g.Global(1614785 + i % Count()) ? 6.0f : 28.0f; }
  // Where the job puts back who has asked for it after a checkpoint; up to three places.
  bool WayBack(uint32_t i, uint32_t player, Vec& at, float& heading) const {
    for (uint32_t n = 0; n < 3; n++) {
      at = g.GlobalVec(1613874 + 10 * (i % Count()) + 3 * ((player + n) % 3));
      if (at.x != 0 || at.y != 0) {
        heading = g.GlobalFloat(1614856 + i % Count());
        return true;
      }
    }
    return false;
  }
};

void Finish(const Race& r, uint32_t player, uint32_t time);

// Rockets, boosts and guns (online_bots_race_items.cpp); for someone at the wheel, off the rail.
void UseItems(const Race& r, uint32_t player, uint32_t now, float to_corner);
void ForgetItems();
void JetGuns(const Race& r, uint32_t player, uint32_t now);

// Two in a car (online_bots_race_pairs.cpp).
void PairSlots(const Race& r);  // every tick, before the script
bool Passenger(const Race& r, uint32_t player);
uint32_t CreatePassenger(const Race& r, uint32_t player);  // their ped, once there is something to sit in
void Ride(const Race& r, uint32_t player, uint32_t now);
bool DrivesPlayer(const Race& r, uint32_t player);

}  // namespace race
}  // namespace gtav::online::bots
