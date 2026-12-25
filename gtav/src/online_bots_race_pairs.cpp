// gtav - computer players in races with two in a car: rally, and races with weapons in teams; see
// online_bots_race.cpp.
//
// Participants 0 and 1 are a team, 2 and 3 the next, and so on. The first of each two is at the
// wheel; the player chooses which of the two they are.
//
// Nobody walks to a car here, people do not either: the script puts the second one into the seat, at the
// start (func_9dd76) and after a fall (func_101db), by TASK_ENTER_VEHICLE with the flag to be in at once.

#include "online_bots_race.h"

namespace gtav::online::bots {

bool PairLobby(const Game& g) {
  return g.Global(1592429) == 2 && (g.Global(2397049) == race::kRally || (g.Global(2397049) == race::kGta && g.Global(2397060) == 1));
}

void PairLobbyTick(const Game& g, uint32_t bots) {
  constexpr uint32_t kPartner = 88, kRole = 102, kTeam = 103;
  g.SetGlobal(2397047 + 14, 0);  // no changing places on the way
  if (g.Global(PlayerInfo(0) + kTeam) > 7) g.SetGlobal(PlayerInfo(0) + kTeam, 0);
  g.SetGlobal(PlayerInfo(0) + kPartner, 1);
  for (uint32_t p = 1; p <= bots; p++) {
    g.SetGlobal(PlayerInfo(p) + kPartner, p ^ 1);
    g.SetGlobal(PlayerInfo(p) + kRole, p == 1 ? 1 - std::min(1u, g.Global(PlayerInfo(0) + kRole)) : p & 1);
    g.SetGlobal(PlayerInfo(p) + kTeam, p / 2);
  }
}

namespace race {

void PassengerGuns(const Race& r, uint32_t player, uint32_t car, uint32_t now);  // online_bots_race_items.cpp

bool Passenger(const Race& r, uint32_t player) {
  if (!r.InPairs() || !player) return false;
  if (player > 1) return player & 1;
  const uint32_t role = r.Slot(0, 1);
  return role & 3 ? role & 1 : !r.g.Global(PlayerInfo(0) + 102);
}

bool DrivesPlayer(const Race& r, uint32_t player) { return player == 1 && r.InPairs() && !Passenger(r, 1); }

void PairSlots(const Race& r) {
  constexpr uint32_t kTeams = 4440, kKnown = 1u << 20, kHasPartner = 1u << 22, kRows = 4580;
  const Game& g = r.g;
  const uint32_t count = uint32_t(g_match.bots.size());
  if (r.Get(kState) <= 1 && r.Get(kMode) == kGta && g.Global(2397060) == 1) r.Set(kTeamOption, 1);
  if (!r.InPairs()) return;
  if (r.Get(kState) <= 1 && !r.Flag(10)) r.Set(kTeams, (count + 1) / 2);
  for (uint32_t p = 1; p <= count; p++) {
    const bool passenger = Passenger(r, p);
    const uint32_t other = p ^ 1, ped = other ? other <= count ? g_match.bots[other - 1].ped : 0 : g.Call(kPlayerPedId, {});
    r.Slot(p, 1, passenger ? 2 : 1);
    r.Slot(p, 2, ped);
    r.Slot(p, 3, other), r.Slot(p, 4, p / 2);
    r.Slot(p, 90, (r.Slot(p, 90) & ~kHasPartner) | kKnown | (passenger ? 0 : kHasPartner));
    if (passenger) r.Slot(p, 92, kNone);
    for (uint32_t row = 0; row < 18; row++)
      if (r.Get(kRows + 35 * row) == p) r.Slot(p, 114, r.Get(kRows + 35 * row + 13));
  }
  if (count && Passenger(r, 1) && r.Slot(0, 87) && !g_match.bots[0].finished) {  // the player has brought them home
    g_match.bots[0].best_lap = r.Slot(0, 112);
    Finish(r, 1, r.Slot(0, 111));
  }
}

namespace {
uint32_t CarOf(const Race& r, uint32_t player) {
  const Game& g = r.g;
  if ((player ^ 1) > g_match.bots.size()) return 0;
  return player ^ 1 ? g_match.bots[(player ^ 1) - 1].vehicle : g.Call(kGetVehiclePedIsIn, {g.Call(kPlayerPedId, {}), 0});
}
}  // namespace

uint32_t CreatePassenger(const Race& r, uint32_t player) {
  const Bot& bot = g_match.bots[player - 1];
  const uint32_t car = CarOf(r, player);
  return car ? r.g.Call(kCreatePedInsideVehicle, {car, 26, bot.woman ? kWoman : kMan, 0, 0, 0}) : 0;
}

// Beside the driver; back in the seat after as long as it takes the player. They are as far as the driver
// has come: the script of somebody who sits beside one counts the same checkpoints from the same seat,
// and takes the driver's word for them while it is not in the car, and for the time at the end (func_c3bcf).
void Ride(const Race& r, uint32_t player, uint32_t now) {
  const Game& g = r.g;
  Bot& bot = g_match.bots[player - 1];
  if (!g.Exists(bot.ped)) return;
  const uint32_t car = CarOf(r, player), other = player ^ 1;
  if (car && !g.Dead(car)) {
    const bool dead = g.Dead(bot.ped);
    if (!dead && g.Call(kIsPedInVehicle, {bot.ped, car, 0})) {
      bot.still_since = 0;
      if (r.Armed() && !r.InAir() && !bot.finished) PassengerGuns(r, player, car, now);
    } else if (!bot.still_since) {
      bot.still_since = now;
    } else if (now - bot.still_since > (dead ? 5700u : 2700u) && (dead || g.Call(kIsVehicleSeatFree, {car, 0}))) {
      if (dead) g.Call(kResurrectPed, {bot.ped}), g.Call(kClearPedTasksImmediately, {bot.ped}), bot.item = Bot::kNothing;
      g.Call(kSetPedIntoVehicle, {bot.ped, car, 0});
      bot.still_since = 0;
    }
  }
  if (bot.finished) return;
  for (uint32_t field : {95u, 96u, 97u, 98u, 99u, 100u, 112u}) r.Slot(player, field, r.Slot(other, field));
  bot.passed = int(r.Slot(other, 97));
}

}  // namespace race
}  // namespace gtav::online::bots
