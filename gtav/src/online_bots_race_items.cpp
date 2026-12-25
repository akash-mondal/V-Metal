// gtav - computer players in races with weapons: what lies on the road is picked up and used, as by
// the player; see online_bots_race.cpp.
//
// The race script makes the pickups (S1859.., from G1622984, 20 words each). The game gives one to a
// player whose vehicle touches it and tells the script (event 158), but only for players. So the touch
// is looked for here: the vehicle has to drive over it. Then it is gone for half a minute for
// everybody, and what the player has taken is not there for them either.
//
// Guns are fired by the game's own shooting from a car; where there is somebody beside the driver, the
// gun is theirs. Rockets leave straight ahead, two at a time, with the script's own command.

#include "online_bots_race.h"

namespace gtav::online::bots::race {

void TendItems(const Race& r, uint32_t now);

namespace {

constexpr uint32_t kHandles = 1859, kHowMany = 1622979, kPickups = 1622984, kMost = 80, kGoneFor = 30000;
constexpr uint32_t kSpecial = 0xA5B8CAA9, kRepair = 0x098D79EF, kPistolKind = 0xA54AE7B7, kSmgKind = 0xB86AEE5B;
constexpr uint32_t kVehicleRocket = 0xBEFDC581, kPistolGun = 0x1B06D571, kSmgGun = 0x13532244, kJetGun = 0xEFFD014B;
constexpr uint32_t kDoesPickupObjectExist = 0x82CE3980, kGetPickupObject = 0x82CE39C0, kGetAmmoInPedWeapon = 0x82D574F8, kStopShooting = 0x82D3D768;
constexpr uint32_t kGetEntityForwardVector = 0x82C9AE40;
std::array<uint32_t, kMost> g_taken{}, g_hidden{};
std::array<Vec, kMaxPlayers> g_was{};
uint32_t g_player_shot_at = 0;

uint32_t HowMany(const Game& g) { return std::min(kMost, g.Global(kHowMany)); }

// What it is for them; nothing: not to be taken.
Bot::Item KindOf(const Game& g, uint32_t i) {
  const uint32_t kind = g.Global(kPickups + 20 * i + 12), what = g.Global(kPickups + 20 * i + 4);
  return kind == kPistolKind ? Bot::kPistol : kind == kSmgKind ? Bot::kSmg : kind == kSpecial && what <= 2 ? what ? Bot::kRocket : Bot::kBoost : Bot::kNothing;
}

// Does it lie there? The thing itself is only there near the player.
bool Lies(const Race& r, uint32_t i, uint32_t now) {
  const Game& g = r.g;
  if (g_taken[i] && now - g_taken[i] < kGoneFor) return false;
  const uint32_t handle = r.Get(kHandles + i);
  if (!handle || !g.Call(kDoesPickupExist, {handle})) return false;
  return Distance(g.GlobalVec(kPickups + 20 * i), g_match.viewer) > 40.0f || g.Call(kDoesPickupObjectExist, {handle});
}

// Over a place on the way from one frame to the next.
bool Over(const Race& r, const Vec& was, const Vec& at, const Vec& place) {
  const Vec way = at - was, d = place - was;
  const float whole = way.x * way.x + way.y * way.y, on = whole > 0.01f ? std::clamp((d.x * way.x + d.y * way.y) / whole, 0.0f, 1.0f) : 1.0f;
  const Vec near = was + way * on;
  return Distance2D(near, place) < (r.OnWater() ? 3.2f : 2.3f) && std::fabs(near.z - place.z) < 3.0f;
}

uint32_t GunOf(const Bot& bot) { return bot.item == Bot::kSmg ? kSmgGun : bot.item == Bot::kPistol ? kPistolGun : 0; }

void TakeGun(const Game& g, Bot& bot, Bot::Item item, uint32_t now) {
  constexpr uint32_t kShootsFromCar = 2, kLeavesCar = 3;
  bot.item = item, bot.item_at = now, bot.shots = 0;
  g.Call(kGiveWeaponToPed, {bot.ped, GunOf(bot), item == Bot::kSmg ? 32u : 24u, 0, 1});  // two magazines, as the player gets
  g.Call(kSetCurrentPedWeapon, {bot.ped, GunOf(bot), 1});
  g.Call(kSetPedCombatAttributes, {bot.ped, kLeavesCar, 0}), g.Call(kSetPedCombatAttributes, {bot.ped, kShootsFromCar, 1});
}

void Collect(const Race& r, uint32_t player, const Vec& was, const Vec& at, uint32_t now) {
  const Game& g = r.g;
  Bot& bot = g_match.bots[player - 1];
  Bot* beside = r.InPairs() && Passenger(r, player ^ 1) ? BotAt(player ^ 1) : nullptr;
  for (uint32_t i = 0; i < HowMany(g); i++) {
    if (!Over(r, was, at, g.GlobalVec(kPickups + 20 * i)) || !Lies(r, i, now)) continue;
    const Bot::Item item = KindOf(g, i);
    const bool repairs = g.Global(kPickups + 20 * i + 12) == kRepair, gun = item == Bot::kPistol || item == Bot::kSmg;
    Bot& whose = gun && beside && beside->ped ? *beside : bot;
    if (!repairs && (item == Bot::kNothing || whose.item != Bot::kNothing)) continue;
    g_taken[i] = now;
    if (repairs) g.Call(kSetVehicleFixed, {bot.vehicle});
    else if (gun) TakeGun(g, whose, item, now);
    else whose.item = item, whose.item_at = now;
    if (static int said = 0; said++ < 20)
      REXLOG_INFO("[online] {} drives over pickup {}: {}", whose.name, i, repairs ? "repair" : item == Bot::kRocket ? "rocket" : item == Bot::kBoost ? "boost" : "gun");
    TendItems(r, now);
    return;
  }
}

// Somebody ahead of them, not too far; the player's turn comes less often.
uint32_t InFront(const Race& r, uint32_t player, const Vec& at, const Vec& ahead, float nearest, float reach, float narrow, uint32_t now, int& who) {
  const Game& g = r.g;
  uint32_t best = 0;
  for (uint32_t other = 0; other <= g_match.bots.size(); other++) {
    if (other == player || (r.InPairs() && other == (player ^ 1)) || (!other && now - g_player_shot_at < 8000)) continue;
    const uint32_t ped = other ? g_match.bots[other - 1].ped : g.Call(kPlayerPedId, {});
    if (!ped || g.Dead(ped) || (other && g_match.bots[other - 1].finished)) continue;
    const uint32_t car = g.Call(kGetVehiclePedIsIn, {ped, 0});
    const Vec to = g.Coords(car ? car : ped) - at;
    const float away = std::max(1.0f, Distance(to, {}));
    if (away > reach || away < nearest || (to.x * ahead.x + to.y * ahead.y + to.z * ahead.z) / away < narrow) continue;
    if (g.Call(kHasEntityClearLosToEntity, {g_match.bots[player - 1].ped, car ? car : ped, 17})) reach = away, best = car ? car : ped, who = int(other);
  }
  return best;
}

void Shoot(const Game& g, const Bot& bot, const Vec& from, const Vec& to, uint32_t damage, uint32_t weapon, float speed) {
  g.Call(kShootBullet, {F(from.x), F(from.y), F(from.z), F(to.x), F(to.y), F(to.z), damage, 1, weapon, bot.ped, 1, 1, F(speed), bot.vehicle, 0});
}

// Out of the window at whoever is ahead or beside them, until the magazines are empty.
void UseGun(const Race& r, uint32_t player, uint32_t car, const Vec& at, uint32_t now) {
  const Game& g = r.g;
  Bot& bot = g_match.bots[player - 1];
  if (now - bot.shot_at < 2500) return;
  bot.shot_at = now;
  const bool empty = !g.Call(kGetAmmoInPedWeapon, {bot.ped, GunOf(bot)}) || now - bot.item_at > 45000;
  Vec ahead;
  g.Call(kGetEntityForwardVector, {car}, &ahead);
  int who = -1;
  const bool drives = !Passenger(r, player);
  const uint32_t target = empty ? 0 : InFront(r, player, at, ahead, 2.0f, 40.0f, drives ? 0.3f : -0.3f, now, who);
  if (!target) {
    if (bot.shots) drives ? g.Call(kStopShooting, {bot.ped}) : g.Call(kClearPedTasks, {bot.ped});
    bot.shots = 0;
    if (empty) g.Call(kRemoveAllPedWeapons, {bot.ped, 1}), bot.item = Bot::kNothing;
    return;
  }
  constexpr uint32_t kInBursts = 0xC6EE6B4C;  // the 1 before it: and drives on meanwhile
  const uint32_t ped = who ? g_match.bots[size_t(who) - 1].ped : g.Call(kPlayerPedId, {});
  LoadLive(g, bot, ped);
  g.Call(kTaskDriveBy, {bot.ped, ped, 0, 0, 0, 0, F(60.0f), uint32_t(10.0f + 35.0f * bot.skill), 1, kInBursts});
  bot.shots++;
  if (!who) g_player_shot_at = now;
}

void Show(const Game& g, uint32_t thing, bool there) {
  g.Call(kSetEntityVisible, {thing, there});
  g.Call(kSetEntityCollision, {thing, there, 0});
}

}  // namespace

void ForgetItems() { g_taken.fill(0), g_hidden.fill(0), g_was.fill({}), g_player_shot_at = 0; }

// What one of them has taken is not there for the player for as long: every few frames.
void TendItems(const Race& r, uint32_t now) {
  const Game& g = r.g;
  for (uint32_t i = 0; i < HowMany(g); i++) {
    if (!g_taken[i]) continue;
    const uint32_t handle = r.Get(kHandles + i);
    const uint32_t thing = handle && g.Call(kDoesPickupExist, {handle}) && g.Call(kDoesPickupObjectExist, {handle}) ? g.Call(kGetPickupObject, {handle}) : 0;
    if (now - g_taken[i] < kGoneFor) {
      if (thing && thing != g_hidden[i]) Show(g, thing, false), g_hidden[i] = thing;
    } else {
      if (thing && thing == g_hidden[i]) Show(g, thing, true);
      g_taken[i] = g_hidden[i] = 0;
    }
  }
}

// The nearest one that lies in front of them, near enough to the way they are going.
bool PickupAhead(const Race& r, uint32_t player, const Vec& at, float reach, uint32_t now, Vec& where) {
  const Game& g = r.g;
  const Bot& bot = g_match.bots[player - 1];
  Vec ahead;
  g.Call(kGetEntityForwardVector, {bot.vehicle}, &ahead);
  bool found = false;
  for (uint32_t i = 0; i < HowMany(g); i++) {
    const Vec place = g.GlobalVec(kPickups + 20 * i), to = place - at;
    const float on = to.x * ahead.x + to.y * ahead.y, aside = std::fabs(to.x * ahead.y - to.y * ahead.x);
    if (on < 10.0f || on > reach || aside > 1.5f + 0.14f * on || std::fabs(to.z) > 5.0f || KindOf(g, i) == Bot::kNothing || !Lies(r, i, now)) continue;
    where = place, reach = on, found = true;
  }
  return found;
}

void UseItems(const Race& r, uint32_t player, uint32_t now, float to_corner) {
  const Game& g = r.g;
  Bot& bot = g_match.bots[player - 1];
  const Vec at = g.Coords(bot.vehicle), was = Distance(g_was[player], at) < 25.0f ? g_was[player] : at;
  g_was[player] = at;
  if (bot.boost_until) {
    if (now > bot.boost_until) g.Call(kSetVehicleBoostActive, {bot.vehicle, 0}), bot.boost_until = 0;
    else if (!r.OnWater() && AsFloat(g.Call(kGetEntitySpeed, {bot.vehicle})) < 60.0f && g.Call(0x82D50260 /* IS_VEHICLE_ON_ALL_WHEELS */, {bot.vehicle}))
      g.Call(0x82C9BBC0 /* APPLY_FORCE_TO_ENTITY */, {bot.vehicle, 0, F(0), F(35.0f), F(0), F(0), F(0), F(0), 0, 1, 1, 1, 0, 1});  // the push the player gets
  }
  Collect(r, player, was, at, now);
  if (bot.item == Bot::kNothing) return;
  if (GunOf(bot)) {
    if (now >= r.Get(kStartTime) + 10000 && now - bot.item_at > 1200) UseGun(r, player, bot.vehicle, at, now);
    return;
  }
  if (now - bot.item_at > 45000) bot.item = Bot::kNothing;  // no good moment for it
  if (now < r.Get(kStartTime) + 10000 || now - bot.item_at < 1200) return;
  if (bot.item == Bot::kBoost) {
    if (to_corner < 80) return;
    g.Call(kSetVehicleBoostActive, {bot.vehicle, 1});
    bot.boost_until = now + 1400, bot.item = Bot::kNothing;
    return;
  }
  if (bot.item != Bot::kRocket || now - bot.shot_at < 120) return;
  bot.shot_at = now;
  Vec ahead;
  g.Call(kGetEntityForwardVector, {bot.vehicle}, &ahead);
  int who = -1;
  const uint32_t target = InFront(r, player, at, ahead, 7.0f, 65.0f, 0.97f, now, who);
  if (!target) return;
  // They fly where the car points, up or down with the road: so the car has to point at somebody.
  const Vec to = g.Coords(target) - at;
  const float flat = std::max(1.0f, std::hypot(ahead.x, ahead.y) * std::hypot(to.x, to.y));
  if (std::fabs(to.x * ahead.y - to.y * ahead.x) > 1.4f + 2.6f * (1.0f - bot.skill)) return;
  const float speed = AsFloat(g.Call(kGetEntitySpeed, {bot.vehicle}));
  for (const float side : {-1.2f, 1.2f}) {
    const Vec from = at + ahead * 3.2f + Vec{ahead.y * side, -ahead.x * side, 0.3f};
    Shoot(g, bot, from, from + Vec{ahead.x * 300.0f, ahead.y * 300.0f, to.z / flat * 300.0f}, 250, kVehicleRocket, std::max(400.0f, speed * speed + 100.0f));
  }
  if (!who) g_player_shot_at = now;
  bot.item = Bot::kNothing;
}

// For somebody beside a driver. The player's own car drives over a gun: then there is one for each.
void PassengerGuns(const Race& r, uint32_t player, uint32_t car, uint32_t now) {
  const Game& g = r.g;
  Bot& bot = g_match.bots[player - 1];
  const Vec at = g.Coords(car), was = Distance(g_was[player], at) < 25.0f ? g_was[player] : at;
  g_was[player] = at;
  if (GunOf(bot)) {
    if (now >= r.Get(kStartTime) + 10000 && now - bot.item_at > 1200) UseGun(r, player, car, at, now);
    return;
  }
  if (player ^ 1) return;  // theirs is driven by one of them, see Collect
  for (uint32_t i = 0; i < HowMany(g); i++) {
    const Bot::Item item = KindOf(g, i);
    if ((item != Bot::kPistol && item != Bot::kSmg) || (g_taken[i] && now - g_taken[i] < kGoneFor)) continue;
    if (Over(r, was, at, g.GlobalVec(kPickups + 20 * i))) return TakeGun(g, bot, item, now);
  }
}

// Jets have their cannon from the beginning: at whoever is right in front of the nose.
void JetGuns(const Race& r, uint32_t player, uint32_t now) {
  const Game& g = r.g;
  Bot& bot = g_match.bots[player - 1];
  if (now < r.Get(kStartTime) + 12000 || int32_t(now - bot.shot_at) < (bot.shots % 6 ? 110 : 1000)) return;
  const Vec at = g.Coords(bot.vehicle);
  Vec ahead;
  g.Call(kGetEntityForwardVector, {bot.vehicle}, &ahead);
  int who = -1;
  bot.shot_at = now;
  const uint32_t target = InFront(r, player, at, ahead, 40.0f, 420.0f, 0.992f, now, who);
  if (!target) return;
  if (++bot.shots % 6 == 0) {
    bot.shot_at = now + 4000;
    if (!who) g_player_shot_at = now;
  }
  const float error = 3.0f + 16.0f * (1.0f - bot.skill);
  Shoot(g, bot, at + ahead * 11.0f, g.Coords(target) + Vec{Random(-error, error), Random(-error, error), Random(-0.4f * error, 0.4f * error)}, 22, kJetGun, -1.0f);
}

}  // namespace gtav::online::bots::race
