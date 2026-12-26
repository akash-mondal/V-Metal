// gtav - computer players who fight: deathmatch, alone or in teams (fm_deathmatch_controler); see
// online_bots.cpp.
//
// S3635 is what the host decides (state S3897, flags S3898), S4915 the array of participants, 24
// words each. The script only knows the player's own kills and deaths; who killed whom is worked
// out here, from the source of each death, and written where every player's console would.

#include "online_bots_mission.h"

#include <chrono>

namespace gtav::online::bots {

bool TakesStreetCar(uint32_t player);  // online_bots_mission.cpp

// ---- for every mode -----------------------------------------------------------------------------

bool Enemies(uint32_t a, uint32_t b) {
  const int x = g_match.side[a], y = g_match.side[b];
  return a != b && x != y && !(x < 4 && y < 4 && g_match.friends >> (4 * x + y) & 1);
}

uint32_t PedOf(const Game& g, uint32_t player) {
  return player ? g_match.bots[player - 1].ped : g.Call(kPlayerPedId, {});
}

int PlayerBehind(const Game& g, uint32_t entity) {
  if (!entity) return -1;
  const uint32_t own = g.Call(kPlayerPedId, {});
  if (entity == own || entity == g.Call(kGetVehiclePedIsIn, {own, 1})) return 0;
  for (size_t i = 0; i < g_match.bots.size(); i++)
    if (entity == g_match.bots[i].ped || entity == g_match.bots[i].vehicle) return int(i + 1);
  return -1;
}

bool KilledBy(const Game& g, Bot& bot, uint32_t now, int& killer) {
  if (!bot.down_at) bot.down_at = now;
  killer = PlayerBehind(g, g.Call(kGetPedSourceOfDeath, {bot.ped}));
  if (killer < 0 && now - bot.down_at < 400) return false;
  bot.down_at = 0;
  return true;
}

void Arm(const Game& g, Bot& bot, uint32_t weapon) {
  if (!weapon || weapon == bot.weapon) return;
  bot.weapon = weapon;
  g.Call(kGiveWeaponToPed, {bot.ped, weapon, 9999, 0, 1});
  g.Call(kSetCurrentPedWeapon, {bot.ped, weapon, 1});
  g.Call(kSetPedInfiniteAmmo, {bot.ped, 1, weapon});
}

// As the game's own job creator sets up the opponents of a test match, by skill.
void MakeFighter(const Game& g, Bot& bot, uint32_t group) {
  g.Call(kSetPedRelationshipGroupHash, {bot.ped, group});
  g.Call(kSetEntityLoadCollisionFlag, {bot.ped, 1});
  g.Call(kSetPedConfigFlag, {bot.ped, 119, 1});
  g.Call(kSetPedConfigFlag, {bot.ped, 281, 1});  // no crawling about when nearly dead
  bot.most = 200;
  g.Call(kSetPedMaxHealth, {bot.ped, 200});
  g.Call(kSetEntityHealth, {bot.ped, 200});
  g.Call(kSetPedArmour, {bot.ped, uint32_t(60.0f * bot.skill)});
  g.Call(kSetPedDropsWeaponsWhenDead, {bot.ped, 0});
  g.Call(kSetPedFleeAttributes, {bot.ped, 512, 1});
  for (uint32_t attribute : {13u, 58u, 5u, 42u, 50u, 46u, 28u, 71u, 79u})
    g.Call(kSetPedCombatAttributes, {bot.ped, attribute, 1});
  g.Call(kSetPedCombatMovement, {bot.ped, 2});
  bot.storm_until = 0, bot.steady_until = 0;
  g.Call(kSetPedCombatAbility, {bot.ped, bot.skill > 0.4f ? 2u : 1u});
  g.Call(kSetPedCombatRange, {bot.ped, uint32_t(Random(3))});
  g.Call(kSetPedSeeingRange, {bot.ped, F(150.0f)});
  g.Call(kSetPedHearingRange, {bot.ped, F(150.0f)});
  g.Call(kSetPedShootRate, {bot.ped, uint32_t(70 + 60 * bot.skill)});
}

// A few of them against many of the game's own people, as players are.
void AgainstMany(const Game& g, uint32_t ped) {
  g.Call(kSetPedSuffersCriticalHits, {ped, 0});  // one shot of the game's own people does not kill a player
  constexpr uint32_t kSetRagdollBlockingFlags = 0x82D0F478, kFromBullets = 1;
  g.Call(kSetRagdollBlockingFlags, {ped, kFromBullets});  // nor does every hit throw one to the ground
  // From cover and from a distance, nobody charges at them.
  constexpr uint32_t kUseCover = 0, kAggressive = 13, kCanCharge = 50, kChargeBeyond = 71;
  g.Call(kSetPedCombatAttributes, {ped, kUseCover, 1});
  for (const uint32_t attribute : {kAggressive, kCanCharge, kChargeBeyond}) g.Call(kSetPedCombatAttributes, {ped, attribute, 0});
}

// What happens to those who fight where the player is not.
void CountFar(const Game& g, const Bot& bot, int lost, uint32_t now) {
  static uint32_t wounds = 0, sum = 0, told_at = 0;
  if (g_match.bots.empty() || lost > 200 || Distance(g.Coords(bot.ped), g_match.viewer) < 90.0f) return;
  wounds++, sum += uint32_t(lost);
  if (now - told_at < 60000) return;
  told_at = now;
  REXLOG_INFO("[online] far from the player: {} wounds so far, {} of health, by what the game itself does", wounds, sum);
}

// Players get half of their health back by themselves once nobody has hit them for a while.
void Recover(const Game& g, Bot& bot, uint32_t now, int whole) {
  const int health = int(g.Call(kGetEntityHealth, {bot.ped}));
  if (health < bot.health) bot.hurt_at = now, CountFar(g, bot, bot.health - health, now);
  bot.health = health;
  if (health <= 100 || health >= whole || now - bot.hurt_at < 5000 || now - bot.healed_at < 500) return;
  bot.health = std::min(whole, health + 5), bot.healed_at = now;
  g.Call(kSetEntityHealth, {bot.ped, uint32_t(bot.health)});
}

// A player on a job for two or four has vests and snacks along and uses them under fire. As many as the
// game lets a player carry of one kind of vest, and of the snacks one is likely to have.
void Refresh(const Game& g, Bot& bot, uint32_t now) {
  if (bot.packed_for != g_match.thread_id) bot.packed_for = g_match.thread_id, bot.vests = 10, bot.snacks = 30, bot.ate_at = bot.dressed_at = now;
  const int health = int(g.Call(kGetEntityHealth, {bot.ped}));
  if (health <= 100 || now - bot.hurt_at > 12000) return;
  if (bot.vests > 0 && now - bot.dressed_at > 6000 && g.Call(kGetPedArmour, {bot.ped}) < 20) {
    bot.vests--, bot.dressed_at = now;
    g.Call(kSetPedArmour, {bot.ped, 100});
    REXLOG_INFO("[online] {} puts on a vest, {} left", bot.name, bot.vests);
  } else if (bot.snacks > 0 && now - bot.ate_at > 1500 && health < bot.most - 30) {
    bot.snacks--, bot.ate_at = now, bot.health = std::min(bot.most, health + 30);
    g.Call(kSetEntityHealth, {bot.ped, uint32_t(bot.health)});
  }
}

// ---- what lies about ----------------------------------------------------------------------------
//
// Guns, armour and health lie at their places in the job and come back after a while. The game hands
// them to players only. So whoever walks over one gets here what is in it, and it is gone from the
// world as after a player.

namespace {

enum : uint32_t { kDoesPickupObjectExist = 0x82CE3980 };
constexpr uint32_t kHowMany = 1592429 + 30550, kThings = 1592429 + 30555, kHealthKind = 0x8F707C18, kArmourKind = 0x4BFB42D1;

// Someone on the way to one of them.
struct Way {
  uint32_t ped = 0, since = 0, again = 0;
  int what = -1, bad = -1;  // bad: did not get there
  float length = 0;
};
std::array<Way, kMaxPlayers> g_ways;

// A function of the game's own that is no command.
uint32_t Engine(const Game& g, uint32_t function, uint32_t r3 = 0, uint32_t r4 = 0) {
  static std::unordered_map<uint32_t, PPCFunc*> functions;
  PPCFunc*& fn = functions[function];
  if (!fn) fn = REX_KERNEL_STATE()->function_dispatcher()->GetFunction(function);
  if (!fn) return 0;
  const PPCContext saved = g.ctx;
  g.ctx.r1.u32 = (g.ctx.r1.u32 - 768) & ~15u;
  g.ctx.r3.u64 = r3, g.ctx.r4.u64 = r4;
  fn(g.ctx, g.base);
  const uint32_t r = g.ctx.r3.u32;
  g.ctx = saved;
  return r;
}

// Where each script keeps what it has laid out, and whether it lies there just now.
bool LiesThere(const Game& g, uint32_t i, uint32_t& pickup) {
  const View s{g};
  pickup = g_match.mode == Mode::kDeathmatch ? s.Get(2211 + i) : g_match.mode == Mode::kSurvival ? s.Get(1494 + i) :
           g_match.mode == Mode::kMission && i < 20 ? s.Get(4200 + i) : 0;
  return pickup && pickup != kNone && g.Call(kDoesPickupExist, {pickup}) && g.Call(kDoesPickupObjectExist, {pickup});
}

// As at the end of the game's own function for a player who takes one (0x825A1958): on the list of those that come back, and away.
bool TakeAway(const Game& g, uint32_t pickup) {
  const uint32_t scripts = Engine(g, 0x82918C78), thing = scripts ? Engine(g, 0x8352A820, scripts, pickup) : 0;
  if (!thing) return false;
  const uint32_t place = thing - 4;
  if (rd(g.base, place + 0x80) >> 2 & 1 && !(Engine(g, 0x8257D698, place) & 0xFF)) Engine(g, 0x8258CB00, place);
  Engine(g, 0x82597300, place, 0);
  return true;
}

// Which gun is worth a detour; 0 for what they are no good with.
int Worth(uint32_t weapon) {
  switch (weapon) {
    case Joaat("weapon_pistol"): return 1;
    case Joaat("weapon_combatpistol"): return 2;
    case Joaat("weapon_appistol"): case Joaat("weapon_microsmg"): case Joaat("weapon_sawnoffshotgun"): return 3;
    case Joaat("weapon_smg"): case Joaat("weapon_assaultsmg"): case Joaat("weapon_pumpshotgun"): case Joaat("weapon_sniperrifle"): return 4;
    case Joaat("weapon_assaultrifle"): case Joaat("weapon_assaultshotgun"): case Joaat("weapon_heavysniper"): return 5;
    case Joaat("weapon_carbinerifle"): case Joaat("weapon_advancedrifle"): case Joaat("weapon_mg"): case Joaat("weapon_combatmg"): return 6;
    default: return 0;
  }
}

bool SomeoneNear(const Game& g, uint32_t player, float reach) {
  if (g_match.mode != Mode::kSurvival) return Pressed(g, player, reach);
  const Vec at = g.Coords(g_match.bots[player - 1].ped);
  return std::any_of(g_match.foes.begin(), g_match.foes.end(), [&](uint32_t ped) { return !g.Dead(ped) && Distance(g.Coords(ped), at) < reach; });
}

}  // namespace

// For who is hurt or has a poor gun: to what would help, if it lies near and nobody is upon them. In a
// quiet moment for less, and farther. True while they are on the way.
bool Fetch(const Game& g, uint32_t player, bool quiet, uint32_t now) {
  Bot& bot = g_match.bots[player - 1];
  Way& w = g_ways[player];
  if (w.ped != bot.ped) w = {}, w.ped = bot.ped;
  if (bot.vehicle || (w.what < 0 && int32_t(now - w.again) < 0)) return false;
  if (g_match.mode == Mode::kMission && Mission{{g}}.Coop()) return false;
  const uint32_t count = std::min(110u, g.Global(kHowMany));
  if (!count) return false;
  const Vec at = g.Coords(bot.ped);
  const bool pressed = !quiet && SomeoneNear(g, player, 14.0f);
  uint32_t pickup = 0;
  if (w.what < 0) {
    w.again = now + 1500 + uint32_t(Random(1500));
    if (pressed) return false;
    const bool hurt = int(g.Call(kGetEntityHealth, {bot.ped})) < (quiet ? 190 : 140), bare = g.Call(kGetPedArmour, {bot.ped}) < (quiet ? 60u : 10u);
    const bool one_gun = g.Global(1592437) >> 18 & 3;  // the first gun is the only one
    const int has = Worth(bot.weapon);
    const Vec you = g.Coords(PedOf(g, 0));
    const Mission::Area area = g_match.mode == Mode::kMission ? Mission{{g}}.AreaOf(g_match.side[player]) : Mission::Area{};  // they have to stay in it
    float best = 1;
    for (uint32_t i = 0; i < count; i++) {
      const Vec there = g.GlobalVec(kThings + 20 * i);
      const float away = Distance(there, at);
      if (away > 90.0f || std::fabs(there.z - at.z) > 15.0f || int(i) == w.bad) continue;
      const uint32_t kind = g.Global(kThings + 20 * i + 12);
      if (area.any && Distance2D(there, area.centre) > 0.9f * area.radius) continue;
      const float reach = kind == kHealthKind ? (hurt ? 80.0f : 0.0f) : kind == kArmourKind ? (bare ? 60.0f : 0.0f) :
                          !one_gun && Worth(g.Call(kGetWeaponFromPickup, {kind})) > has ? 60.0f : 0.0f;
      if (away >= best * reach) continue;
      if (g_match.mode == Mode::kSurvival && Distance(there, you) < 12.0f) continue;  // that one is the player's
      bool taken = false;
      for (uint32_t p = 1; p <= g_match.bots.size(); p++) taken = taken || (p != player && g_ways[p].what == int(i) && g_ways[p].ped == g_match.bots[p - 1].ped);
      if (!taken && LiesThere(g, i, pickup)) best = away / reach, w.what = int(i), w.length = away;
    }
    if (w.what < 0) return false;
    w.since = now, bot.doing = Doing::kNothing;
  }
  const uint32_t i = uint32_t(w.what);
  const Vec there = g.GlobalVec(kThings + 20 * i);
  const bool late = now - w.since > 8000 + uint32_t(450.0f * w.length);
  const float away = Distance2D(there, at);
  if (late || pressed || !LiesThere(g, i, pickup)) {
    if (late) w.bad = w.what;
    w.what = -1, w.again = now + 4000, bot.doing = Doing::kNothing;
    return false;
  }
  if (away < 1.2f && std::fabs(there.z - at.z) < 2.2f) {  // as near as a player has to come
    const uint32_t kind = g.Global(kThings + 20 * i + 12), gun = kind == kHealthKind || kind == kArmourKind ? 0 : g.Call(kGetWeaponFromPickup, {kind});
    w.bad = w.what, w.what = -1, w.again = now + 1000, bot.doing = Doing::kNothing;
    if (!TakeAway(g, pickup)) return false;
    w.bad = -1;
    if (kind == kHealthKind) g.Call(kSetEntityHealth, {bot.ped, uint32_t(bot.most)});
    else if (kind == kArmourKind) g.Call(kSetPedArmour, {bot.ped, 100});
    else Arm(g, bot, gun);
    REXLOG_INFO("[online] {} picks up {}, {:.0f} m from the player", bot.name, kind == kHealthKind ? "health" : kind == kArmourKind ? "armour" : "a better gun",
                Distance(at, g_match.viewer));
    return false;
  }
  if (bot.doing == Doing::kElsewhere && now - bot.tasked_at < (away < 6.0f ? 2000u : 3500u)) return true;
  if (away < 6.0f) g.Call(kTaskGoStraightToCoord, {bot.ped, F(there.x), F(there.y), F(there.z), F(2.0f), 4000, F(40000.0f), F(0.2f)});
  else WalkTo(g, bot, there, now);
  bot.doing = Doing::kElsewhere, bot.tasked_at = now;
  return true;
}

// ---- whom, and how ------------------------------------------------------------------------------

namespace {

// Where most of those are who are far from the player. There is ground to walk on at two places
// besides the player's (KeepWorld), so in a wide arena everybody makes for one of these fights.
struct {
  uint32_t looked_at = 0;
  bool any = false;
  Vec at;
} g_busiest;
bool g_wide = false;  // a deathmatch too wide for one circle of ground

void LookForFight(const Game& g, uint32_t now) {
  if (now - g_busiest.looked_at < 2500) return;
  g_busiest.looked_at = now;
  std::array<Vec, kMaxPlayers> far_off;
  size_t count = 0;
  for (const Bot& bot : g_match.bots) {
    if (count == far_off.size() || !g.Exists(bot.ped) || g.Dead(bot.ped)) continue;
    if (const Vec at = g.Coords(bot.ped); Distance2D(at, g_match.viewer) > 150.0f) far_off[count++] = at;
  }
  const auto crowd = [&](const Vec& at) { return std::count_if(far_off.begin(), far_off.begin() + long(count), [&](const Vec& o) { return Distance2D(o, at) < 110.0f; }); };
  auto most = g_busiest.any ? crowd(g_busiest.at) : 0;
  if (most) most++;  // it stays where it is unless there is much more elsewhere
  g_busiest.any = count > 0;
  for (size_t i = 0; i < count; i++)
    if (const auto n = crowd(far_off[i]); n > most) most = n, g_busiest.at = far_off[i];
}

// How far a place is from both.
float FromFights(const Vec& at) {
  const float away = Distance2D(at, g_match.viewer);
  return std::max(0.0f, (g_busiest.any ? std::min(away, Distance2D(at, g_busiest.at)) : away) - 110.0f);
}

}  // namespace

// Far from the player the game does not keep people where a bullet could find them, in a vehicle or inside a
// building: one goes through the bus and never hurts its driver. As long as they are drawn from that far it does. So
// those somebody shoots at are, for a while.
void Hittable(const Game& g, uint32_t ped) {
  constexpr uint32_t kSetEntityLodDist = 0x82C9C2D0, kAnywhere = 8000, kUsual = 120;
  struct Kept {
    uint32_t ped = 0;
    std::chrono::steady_clock::time_point until;
  };
  static std::array<Kept, 24> kept;
  const auto now = std::chrono::steady_clock::now();
  for (Kept& k : kept)
    if (k.ped && now > k.until) {
      if (g.Exists(k.ped)) g.Call(kSetEntityLodDist, {k.ped, kUsual});
      k.ped = 0;
    }
  if (!ped || Distance(g.Coords(ped), g_match.viewer) < 80.0f) return;
  if (!g.Call(kGetVehiclePedIsIn, {ped, 0}) && !g.Call(kGetInteriorFromEntity, {ped})) return;
  Kept* place = nullptr;
  for (Kept& k : kept)
    if (k.ped == ped || (!k.ped && !place)) place = &k;
  if (!place) return;
  if (place->ped != ped) g.Call(kSetEntityLodDist, {ped, kAnywhere});
  *place = {ped, now + std::chrono::seconds(15)};
}

// The game makes three of four shots of its people blanks when nobody looks at them or the target is
// more than 30 m off (0x82C48198): so those far away fired at each other for ever. Every shot of a computer
// player counts, as with players. Only what comes at the player stays as the game has it.
void LoadLive(const Game& g, const Bot& bot, uint32_t target) {
  constexpr uint32_t kSetPedChanceOfFiringBlanks = 0x82D58150;
  if (g_match.bots.empty()) return;
  Hittable(g, target);
  const bool live = PlayerBehind(g, target) != 0;
  g.Call(kSetPedChanceOfFiringBlanks, {bot.ped, F(live ? -1e30f : 0.0f), F(live ? 0.0f : 0.5f)});
}

// Who someone goes for: whoever is near, and the better they are the sooner the player, who would
// otherwise be one of many.
void ChooseTarget(const Game& g, uint32_t player, uint32_t now) {
  Bot& bot = g_match.bots[player - 1];
  const Vec at = g.Coords(bot.ped);
  LookForFight(g, now);
  float best = 1e9f;
  int choice = -1;
  // Someone a car does not get to, at the foot of a slope: the others first, for a while.
  struct Beyond {
    int who = -1;
    uint32_t since = 0;
  };
  static std::array<Beyond, kMaxPlayers> beyonds;
  Beyond& beyond = beyonds[player];
  if (bot.vehicle && bot.detour >= 3 && bot.target_player >= 0) beyond = {bot.target_player, now};
  const bool avoids = beyond.who >= 0 && now - beyond.since < 45000;
  for (uint32_t other = 0; other <= g_match.bots.size(); other++) {
    if (!Enemies(player, other)) continue;
    const uint32_t ped = PedOf(g, other);
    if (!ped || g.Dead(ped)) continue;
    const Vec there = g.Coords(ped);
    float cost = Distance(there, at) * Random(0.75f, 1.35f) + 0.7f * FromFights(there);
    if (int(other) == bot.target_player) cost *= 0.8f;
    if (!other) cost *= 1.0f - 0.35f * bot.skill;
    if (avoids && int(other) == beyond.who) cost += 1e6f;
    if (cost < best) best = cost, choice = int(other);
  }
  if (choice != bot.target_player) bot.doing = Doing::kNothing;
  bot.target_player = choice;
  bot.chosen_at = now + uint32_t(Random(3000));
  bot.saw_at = now;
}

// After someone. The game's own fighting is for those who can see each other: from
// afar, or with a wall between them, people take cover and stay there. So they go to where the other
// one is until they see them, and leave their cover when nobody has shown up for a while.
// Up to those on a roof, by stairs and ladders, as long as there is a way. Guards on walls and towers, where no way on
// foot leads: to a place below from where they can be hit, one after the other round about until they come into sight.
Vec StandBelow(const Game& g, const Bot& bot, uint32_t target, const Vec& at, const Vec& there, uint32_t now) {
  struct Stand {
    uint32_t target = 0, since = 0, begun = 0;
    int tries = 0;
    float angle = 0;
    Vec at;
  };
  constexpr uint32_t kWayUp = 90000;
  static std::array<Stand, kMaxPlayers> stands;
  Stand& s = stands[size_t(&bot - g_match.bots.data()) % kMaxPlayers];
  if (s.target != target) s = {target, 0, now, -1, std::atan2(at.y - there.y, at.x - there.x), {}};
  const bool no_way = bot.no_way_at && now - bot.no_way_at < 120000 && Distance(bot.no_way_to, there) < 30.0f;
  if (!no_way && now - s.begun < kWayUp) return there;
  if (s.since && now - s.since < 14000 && Distance2D(at, s.at) > 3.0f) return s.at;
  for (int i = 0; i < 6; i++) {
    s.tries++;
    const float turn = float((s.tries + 1) / 2) * (s.tries % 2 ? 0.6f : -0.6f), out = s.tries % 3 == 0 ? 34.0f : s.tries % 3 == 1 ? 46.0f : 25.0f;
    const Vec by = there + Vec{std::cos(s.angle + turn) * out, std::sin(s.angle + turn) * out, at.z - there.z};
    if (Vec safe; SafePlace(g, by, safe) && std::fabs(safe.z - at.z) < 4.0f && Distance2D(safe, by) < 14.0f) {
      s.at = safe, s.since = std::max(now, 1u);
      return s.at;
    }
  }
  s.at = there, s.since = std::max(now, 1u);
  return there;
}

// Out of their cover and at them, firing, for a while; and careful again.
void Storm(const Game& g, Bot& bot, uint32_t until) {
  constexpr uint32_t kUseCover = 0, kCareful = 1, kAdvance = 2, kStorm = 3;
  if (!!until == !!bot.storm_until) return;
  bot.storm_until = until;
  g.Call(kSetPedCombatAttributes, {bot.ped, kUseCover, until ? 0u : 1u});
  const bool crew = g_match.mode == Mode::kMission && Mission{{g}}.Coop();
  g.Call(kSetPedCombatMovement, {bot.ped, until ? kStorm : crew ? kCareful : kAdvance});
  if (crew) g.Call(kSetPedCombatRange, {bot.ped, until ? 0u : uint32_t(1 + Random(2))});
  bot.doing = Doing::kNothing;
  if (until) REXLOG_INFO("[online] {} storms", bot.name);
}

bool HasGun(const Bot& bot) {
  for (const uint32_t hand : {0u, 0xA2719263u, 0x99B507EAu, 0x958A4A8Fu, 0x678B81B1u, 0x84BD7BFDu, 0x440E4788u, 0x4E875F73u})
    if (bot.weapon == hand) return false;
  return true;
}

// Nothing they are hit with takes over for a while.
void Steady(const Game& g, Bot& bot, uint32_t until) {
  constexpr uint32_t kGetIsTaskActive = 0x82D3D338, kFights = 37;
  g.Call(kSetBlockingOfNonTemporaryEvents, {bot.ped, 1});
  bot.steady_until = std::max(until, 1u);
  if (!g.Call(kGetVehiclePedIsIn, {bot.ped, 0}) && g.Call(kGetIsTaskActive, {bot.ped, kFights})) g.Call(kClearPedTasksImmediately, {bot.ped});
}

// The game's own fighting has gone on for long right before somebody and nobody is hurt: they stand there and fire.
void PointBlank(const Game& g, Bot& bot, uint32_t ped, uint32_t time, uint32_t now) {
  constexpr uint32_t kTaskShootAtEntity = 0x82D5A4A0, kFullAuto = 0xC6EE6B4C;
  Steady(g, bot, now + time + 500);
  g.Call(kSetCurrentPedWeapon, {bot.ped, bot.weapon, 1});
  g.Call(kTaskShootAtEntity, {bot.ped, ped, time, kFullAuto});
}

// Somebody on a roof right over them: from under its edge no bullet gets there. Back, to where the edge hides nothing,
// and they shoot from there. True while they are at it.
bool ShootsUp(const Game& g, Bot& bot, uint32_t target, const Vec& at, const Vec& there, uint32_t now) {
  constexpr int kTurns = 16;
  constexpr float kFar[] = {13.0f, 18.0f, 24.0f, 32.0f, 9.0f};
  constexpr uint32_t kPlaces = kTurns * uint32_t(std::size(kFar)), kWalks = 14000, kShoots = 16000;
  struct Spot {
    uint32_t target = 0, seen_at = 0, next = 0, since = 0, shoots_since = 0;
    Vec at;
  };
  static std::array<Spot, kMaxPlayers> spots;
  Spot& s = spots[size_t(&bot - g_match.bots.data()) % kMaxPlayers];
  const float up = there.z - at.z;
  if (bot.target_player >= 0 || up < 2.2f || up > 16.0f || Distance2D(at, there) > 45.0f || !HasGun(bot)) return false;
  if (s.target != target || now - s.seen_at > 30000) s = {target};
  s.seen_at = now;
  const auto hits = [&](const Vec& from) { return LineFree(g, from + Vec{0, 0, 0.6f}, there + Vec{0, 0, 0.3f}, bot.ped); };
  if (s.shoots_since) {
    if (now - s.shoots_since > kShoots && now - bot.prey_hurt_at > 6000) return s.shoots_since = 0, s.since = 0, true;  // not from here
    if (bot.doing != Doing::kFighting || now - bot.tasked_at > 1500) PointBlank(g, bot, target, 2000, now), bot.doing = Doing::kFighting, bot.tasked_at = now;
    return true;
  }
  if (!s.since) {
    if (now - bot.prey_hurt_at < 5000) return false;
    if (hits(at)) return false;  // it is not the roof
    if (s.next >= kPlaces) return false;
    const float first = std::atan2(at.y - there.y, at.x - there.x);
    for (int looks = 0; looks < 8 && s.next < kPlaces; looks++) {
      const uint32_t i = s.next++, turn = i % kTurns;
      const float angle = first + float((turn + 1) / 2) * (turn % 2 ? 0.3927f : -0.3927f), far = kFar[i / kTurns];
      Vec by = there + Vec{std::cos(angle) * far, std::sin(angle) * far, 0};
      if (!g.Call(kGetGroundZ, {F(by.x), F(by.y), F(at.z + 1.5f), g.Scratch()})) continue;
      by.z = AsFloat(rd(g.base, g.Scratch())) + 1.0f;
      if (std::fabs(by.z - at.z) > 2.2f || Distance2D(by, at) > 45.0f || !hits(by)) continue;
      s.at = by, s.since = std::max(now, 1u), bot.doing = Doing::kNothing, bot.point_blank = bot.closes_in = false, bot.push_until = now;
      REXLOG_INFO("[online] {} goes back {:.0f} m, to where they can hit the one {:.0f} m above", bot.name, Distance2D(by, at), up);
      break;
    }
    if (!s.since) return false;
  }
  if (hits(at) && (Distance2D(at, s.at) < 2.0f || now - s.since > 4000)) {
    s.shoots_since = std::max(now, 1u), bot.doing = Doing::kNothing;
    return true;
  }
  if (now - s.since > kWalks) return s.since = 0, true;
  if (bot.doing == Doing::kGoing && now - bot.tasked_at < 3500) return true;
  Steady(g, bot, now + 4000);
  WalkTo(g, bot, s.at, now);
  bot.doing = Doing::kGoing, bot.tasked_at = now;
  return true;
}

// Right before somebody, far from the player, and not one of their bullets has found them: then the wounds are made.
void WoundsAtLast(const Game& g, Bot& bot, uint32_t target, int health, const Vec& there, uint32_t now) {
  constexpr uint32_t kApplyDamageToPed = 0x82D0DFC8, kPatience = 4000, kWound = 45;
  if (!bot.point_blank || bot.target_player >= 0 || now - bot.blank_since < kPatience || Distance(there, g_match.viewer) < 90.0f) return;
  if (health < bot.blank_health && !bot.blank_helped) return;
  if (!bot.blank_helped) REXLOG_WARN("[online] {} HELPED: their bullets do not find the one before them, the wounds are made", bot.name);
  bot.blank_helped = true;
  g.Call(kApplyDamageToPed, {target, kWound, 1});
}

void GoFor(const Game& g, Bot& bot, uint32_t target, uint32_t now) {
  const int health = int(g.Call(kGetEntityHealth, {target})) + int(g.Call(kGetPedArmour, {target}));
  if (bot.prey != target || health < bot.prey_health) bot.prey_hurt_at = now;
  bot.prey_health = health;
  if (bot.prey != target) bot.prey = target, bot.doing = Doing::kNothing, bot.saw_at = now, bot.fought_since = now, bot.closes_in = bot.point_blank = bot.blank_helped = false;
  const Vec at = g.Coords(bot.ped), there = g.Coords(target);
  const float away = Distance(at, there);
  LoadLive(g, bot, target);
  if (Dogfight(g, bot, target, now)) return;
  if (bot.vehicle && g.Call(kGetVehiclePedIsIn, {bot.ped, 0})) {  // what they came in may stand somewhere behind them
    if (bot.doing != Doing::kFighting || int32_t(now - bot.tasked_at) > 9000) {
      g.Call(kTaskCombatPed, {bot.ped, target, 0, 16});
      bot.doing = Doing::kFighting, bot.tasked_at = now;
    }
    return;
  }
  const auto goal = [&] { return bot.target_player < 0 && there.z - at.z > 4.5f ? StandBelow(g, bot, target, at, there, now) : there; };
  const bool sees = away < bot.sight && g.Call(kHasEntityClearLosToEntity, {bot.ped, target, 17});
  if (sees) bot.saw_at = now;
  // Nobody has hurt that one for long: right up to them. The player gets a moment.
  constexpr float kClose = 5.0f;
  if (bot.steady_until && int32_t(now - bot.steady_until) > 0) g.Call(kSetBlockingOfNonTemporaryEvents, {bot.ped, 0}), bot.steady_until = 0, bot.loud = -1;
  if (ShootsUp(g, bot, target, at, there, now)) return;
  const bool storms = bot.target_player < 0 && bot.storm_until && away < 45.0f;  // one of the game's own people, behind their cover
  const bool vain = (bot.target_player >= 0 || storms) && bot.doing == Doing::kFighting && now - bot.prey_hurt_at > (storms ? 6000u : 10000u) && HasGun(bot);
  if (bot.point_blank && (!sees || away > kClose + 1.5f)) bot.point_blank = false, bot.doing = Doing::kNothing;
  if (bot.point_blank || (vain && sees && away < kClose)) {
    if (!bot.point_blank) {
      REXLOG_INFO("[online] {} shoots from {:.0f} m, they have {}", bot.name, away, health);
      bot.blank_since = now, bot.blank_health = health;
    }
    if (bot.point_blank && now - bot.tasked_at < 1500) return;
    WoundsAtLast(g, bot, target, health, there, now);
    PointBlank(g, bot, target, 2000, now);
    bot.point_blank = true, bot.closes_in = false, bot.push_until = now, bot.doing = Doing::kFighting, bot.tasked_at = now;
    return;
  }
  if (vain) {
    REXLOG_INFO("[online] {} closes in over {:.0f} m, sees {}, they have {}", bot.name, away, sees, health);
    bot.push_until = now + 4000 + uint32_t(150.0f * std::min(away, 60.0f)), bot.push_from = at, bot.fought_since = bot.prey_hurt_at = now, bot.closes_in = true, bot.doing = Doing::kNothing;
  }
  // Two people behind their rocks can go on for ever. After a while one of them goes and ends it.
  if (Distance(at, bot.fought_at) > 4.0f) bot.fought_at = at, bot.fought_since = now;
  if (bot.doing == Doing::kFighting && away > 7.0f && now - bot.fought_since > 11000 + (bot.ped >> 8 & 7) * 1000)
    bot.push_until = now + 4000 + uint32_t(150.0f * std::min(away, 60.0f)), bot.push_from = at, bot.fought_since = now, bot.doing = Doing::kNothing;
  if (int32_t(bot.push_until - now) > 0 && (bot.closes_in ? sees && away < kClose - 0.5f : away < 6.0f || (sees && Distance(at, bot.push_from) > 3.0f))) {
    bot.push_until = now;
    if (bot.closes_in) bot.prey_hurt_at = now - 20000;  // from here on at close range
    else if (bot.target_player >= 0) Storm(g, bot, std::max(now + 12000, 1u));
  }
  if (int32_t(bot.push_until - now) <= 0) bot.closes_in = false;
  if (bot.storm_until && int32_t(now - bot.storm_until) > 0) Storm(g, bot, 0);
  if (int32_t(bot.push_until - now) > 0) {
    if (bot.doing == Doing::kGoing && int32_t(now - bot.tasked_at) < 3500) return;
    RunOn(g, bot, bot.push_until);
    WalkTo(g, bot, goal(), now);
    bot.doing = Doing::kGoing, bot.tasked_at = now;
    return;
  }
  const uint32_t patience = uint32_t(9000 - 6000 * bot.skill);
  if (sees || (bot.doing == Doing::kFighting && away < 60.0f && now - bot.saw_at < patience)) {
    if (bot.doing == Doing::kFighting) return;
    EndRun(g, bot);
    g.Call(kTaskCombatPed, {bot.ped, target, 0, 16});
    bot.doing = Doing::kFighting, bot.tasked_at = now, bot.was_at = {};
    return;
  }
  if (bot.doing == Doing::kGoing && int32_t(now - bot.tasked_at) < 3500) return;
  WalkTo(g, bot, goal(), now);
  bot.doing = Doing::kGoing, bot.tasked_at = now;
}

namespace {

// In the jobs of team against team: a long way to somebody is driven, not walked (GoTo finds a car).
// True while they are on it.
bool FarFrom(const Game& g, uint32_t player, uint32_t ped, uint32_t now) {
  if (g_match.mode != Mode::kMission) return false;
  const Mission m{{g}};
  const Bot& bot = g_match.bots[player - 1];
  const bool in_car = InOwnCar(g, player);
  if (m.Coop() || (bot.vehicle && !in_car)) return false;  // what they came in decides for itself
  const Vec there = g.Coords(ped);
  if (Distance2D(g.Coords(bot.ped), there) < (in_car ? 60.0f : TakesStreetCar(player) ? 170.0f : 230.0f)) return false;
  GoTo(m, player, there, now);
  return true;
}

}  // namespace

void Chase(const Game& g, uint32_t player, uint32_t ped, uint32_t now) {
  Bot& bot = g_match.bots[player - 1];
  bot.target_player = PlayerBehind(g, ped), bot.chosen_at = now;
  if (FarFrom(g, player, ped, now)) return;
  GoFor(g, bot, ped, now);
}

// The bullets of the game's own people go through whoever they have nothing against, the driver of a bus who has done
// nothing yet, and a computer player is one of them. He is an enemy from the first shot on: he alone, not those he belongs to.
void Provoke(const Game& g, const Bot& bot, uint32_t ped) {
  constexpr uint32_t kGetRelationshipBetweenPeds = 0x82D0DCB0, kGetPedRelationshipGroupHash = 0x82D0DD30, kDislikes = 4, kHates = 5, kHatesPlayers = 1573773;
  if (!ped || g.Dead(ped) || PlayerBehind(g, ped) >= 0 || !g.Global(kHatesPlayers)) return;
  const uint32_t feels = g.Call(kGetRelationshipBetweenPeds, {ped, bot.ped});
  if (feels == kDislikes || feels == kHates) return;
  g.Call(kSetPedRelationshipGroupHash, {ped, g.Global(kHatesPlayers)});
  if (g.Call(kGetPedRelationshipGroupHash, {ped}) == g.Global(kHatesPlayers)) return;
  REXLOG_INFO("[online] {} has nothing against {} and stays so", ped, bot.name);
}

// An order to shoot can jam: they aim for good at something in plain sight, and every new order goes on with the old one.
bool Jammed(const Game& g, Bot& bot, uint32_t since, uint32_t now) {
  if (!since || g.Call(kIsPedShooting, {bot.ped})) {
    bot.fired_at = now, bot.loads_since = 0;
  } else if (g.Call(kIsPedReloading, {bot.ped})) {  // that counts for a while: who begins anew each time never has it loaded
    if (!bot.loads_since) bot.loads_since = std::max(now, 1u);
    if (now - bot.loads_since < 7000) bot.fired_at = now;
  }
  if (now - std::max(bot.fired_at, since) < 9000) return false;
  REXLOG_INFO("[online] {} has aimed for long enough and begins again", bot.name);
  bot.fired_at = now;
  return true;
}

bool Pressed(const Game& g, uint32_t player, float reach) {
  const Vec at = g.Coords(g_match.bots[player - 1].ped);
  for (uint32_t other = 0; other <= g_match.bots.size(); other++) {
    if (!Enemies(player, other)) continue;
    const uint32_t ped = PedOf(g, other);
    if (ped && !g.Dead(ped) && Distance(g.Coords(ped), at) < reach) return true;
  }
  return false;
}

// Whoever they have chosen, until that one is dead or a while has passed.
void Hunt(const Game& g, uint32_t player, uint32_t now) {
  Bot& bot = g_match.bots[player - 1];
  if (Fetch(g, player, false, now)) return;
  uint32_t target = bot.target_player >= 0 ? PedOf(g, uint32_t(bot.target_player)) : 0;
  if (!target || g.Dead(target) || int32_t(now - bot.chosen_at) > 9000) {
    if (int32_t(now - bot.chosen_at) < 300) return;
    ChooseTarget(g, player, now);
    target = bot.target_player >= 0 ? PedOf(g, uint32_t(bot.target_player)) : 0;
    if (!target) return;
  }
  if (FarFrom(g, player, target, now)) return;
  GoFor(g, bot, target, now);
}

// "killed you", "you killed", "killed".
void KillLine(const Game& g, int killer, uint32_t victim) {
  const auto name = [&](uint32_t player) { return g_match.bots[player - 1].name_at; };
  if (killer < 0 || uint32_t(killer) == victim) return;
  if (!victim) Feed(g, "DM_TICK1", {name(uint32_t(killer))});
  else if (!killer) Feed(g, "DM_TICK2", {name(victim)});
  else Feed(g, "DM_TICK6", {name(uint32_t(killer)), name(victim)});
}

// ---- deathmatch ---------------------------------------------------------------------------------

namespace {

constexpr uint32_t kSlots = 4916, kSlotSize = 24;
constexpr uint32_t kState = 3897, kFlags = 3898, kJoined = 3767, kTeams = 3932, kGroups = 1999;
constexpr uint32_t kSettings = 1330733;     // the host's choices: +0 kind, +1 teams or not, +2 how many, +6 target
constexpr uint32_t kOwnKills = 1590490, kOwnScore = 1590491, kOwnDeaths = 1590497, kOwnDeathsInARow = 1590498;
constexpr uint32_t kOwnLastKiller = 1590500;
enum Stage { kSpawn = 2, kIntro = 3, kPlaying = 4, kDead = 5, kDone = 7, kLeaderboard = 13, kVote = 14, kEnd = 17 };
enum Slot { kStage = 0, kRanked = 1, kFinished = 2, kIntroStep = 3, kRunning = 6, kKills = 8, kScore = 9, kDeaths = 11,
            kRatio = 12, kBits = 17, kTeam = 18 };

struct Fight : View {
  uint32_t Slot(uint32_t player, uint32_t field) const { return Get(kSlots + kSlotSize * player + field); }
  void Slot(uint32_t player, uint32_t field, uint32_t v) const { Set(kSlots + kSlotSize * player + field, v); }
  bool Flag(int bit) const { return Get(kFlags) >> bit & 1; }
  bool InTeams() const { return g.Global(kSettings + 1) == 1; }
  bool InVehicles() const { return g.Global(kSettings) == 2; }
  int TeamCount() const { return InTeams() ? std::clamp(int(g.Global(kSettings + 2)), 2, 4) : 1; }
  int TeamOf(uint32_t player) const {
    if (!InTeams()) return int(player);  // everyone for themselves
    // The script writes the player's own team down only when the match begins.
    return player ? g_match.bots[player - 1].team : std::clamp(int(g_match.started ? Slot(0, kTeam) : g.Global(PlayerInfo(0) + 103)), 0, 3);
  }
  int TargetScore() const {
    const uint32_t i = g.Global(kSettings + 6);
    return i < 7 ? int(10 + 5 * i) : i == 15 ? 5 : 1 << 20;
  }
};

struct Place {
  Vec at;
  float heading = 0;
};
Place FreeForAllPlace(const Game& g, uint32_t i) { return {g.GlobalVec(1643425 + 8 * i), g.GlobalFloat(1643428 + 8 * i)}; }
Place TeamPlace(const Game& g, uint32_t team, uint32_t i) {
  const uint32_t at = 1643899 + 121 * team + 8 * i;
  return {g.GlobalVec(at), g.GlobalFloat(at + 3)};
}

// Teams of the same size, the player's own counted; everyone keeps theirs for the whole match.
void ShareTeams(const Fight& f) {
  // The settings and the player's own team may come only after the script has begun.
  const int own = f.InTeams() ? std::clamp(int(f.g.Global(PlayerInfo(0) + 103)), 0, 3) : 0, shared = 8 * f.TeamCount() + own;
  if (g_match.started || g_match.bots.empty() || g_match.teams_shared == shared) return;
  g_match.teams_shared = shared;
  std::array<int, 4> size{};
  if (f.InTeams()) size[size_t(own)]++;
  for (Bot& bot : g_match.bots) {
    int least = 0;
    for (int t = 1; t < f.TeamCount(); t++)
      if (size[size_t(t)] < size[size_t(least)]) least = t;
    bot.team = least;
    if (bot.ped && f.InTeams()) f.g.Call(kSetPedRelationshipGroupHash, {bot.ped, f.Get(kGroups + uint32_t(least))});
    size[size_t(least)]++;
  }
}

// Where to start or to come back: far from everyone who would shoot, and not before the player's eyes.
Place ChoosePlace(const Fight& f, uint32_t player, bool first) {
  const Game& g = f.g;
  if (g_match.mode == Mode::kImpromptu) {
    Place place;
    DuelPlace(g, first, place.at, place.heading);
    return place;
  }
  const uint32_t team = uint32_t(std::clamp(g_match.bots[player - 1].team, 0, 3));
  if (first && f.InTeams()) {
    const uint32_t count = std::min(15u, g.Global(1643419 + team));
    if (count >= 4) return TeamPlace(g, team, (player + uint32_t(Random(2))) % count);
  }
  const uint32_t count = std::min(59u, g.Global(1643417));
  if (!count) return {g.Coords(g.Call(kPlayerPedId, {})), 0};
  Place best;
  float best_score = -1e9f;
  for (uint32_t i = 0; i < count; i++) {
    const Place place = FreeForAllPlace(g, i);
    float nearest = 200;
    for (uint32_t other = 0; other <= g_match.bots.size(); other++) {
      const uint32_t ped = other ? g_match.bots[other - 1].ped : g.Call(kPlayerPedId, {});
      if (other == player || !ped || g.Dead(ped)) continue;
      const float away = Distance(g.Coords(ped), place.at);
      nearest = std::min(nearest, Enemies(player, other) ? away : away < 4 ? 0.0f : 200.0f);
    }
    float score = std::min(nearest, 60.0f) + Random(0.0f, 25.0f);
    if (nearest < 12) score -= 100;
    if (!first && g.OnScreen(place.at, 1.5f)) score -= 45;
    if (!first && g_wide) score -= std::min(50.0f, 0.15f * FromFights(place.at));  // where the others are
    if (score > best_score) best_score = score, best = place;
  }
  return best;
}

// The gun everyone starts with; better ones lie about (Fetch).
uint32_t StartWeapon(const Fight& f, const Bot& bot) {
  if (g_match.mode == Mode::kImpromptu) return DuelWeapon(f.g);
  const uint32_t flags = f.g.Global(1592437);
  if (flags & (3u << 18)) {  // one gun for everybody, by the job's own list
    switch (f.g.Global(1592429 + 30553)) {
      case 1: return 0x5EF9FEC4;
      case 2: return 0x22D8FE39;
      case 3: return 0x1D073A89;
      case 4: return 0x7846A318;
      case 6: return 0x13532244;
      case 7: return 0x2BE6766B;
      case 10: return 0xBFEFFF6D;
      case 29: return 0xBFD21232;
      case 30: return 0xD205520E;
      case 39: return 0xA89CB99E;
      default: return Joaat("weapon_pistol");
    }
  }
  return OwnGun(f.g, bot);
}
bool CreateFighter(const Fight& f, uint32_t player, bool first) {
  const Game& g = f.g;
  Bot& bot = g_match.bots[player - 1];
  const Place place = ChoosePlace(f, player, first);
  uint32_t vehicle = 0, ped = 0;
  if (f.InVehicles()) {
    vehicle = g.Call(kCreateVehicle, {g_match.vehicle_models[0], F(place.at.x), F(place.at.y), F(place.at.z + 0.5f),
                                      F(place.heading), 0, 0});
    if (!vehicle) return false;
    ped = g.Call(kCreatePedInsideVehicle, {vehicle, 26, bot.woman ? kWoman : kMan, kNone, 0, 0});
    if (!ped) {
      g.Delete(vehicle);
      return false;
    }
    Customise(g, vehicle, g_match.vehicle_models[0]);
    g.Call(kSetVehicleOnGroundProperly, {vehicle});
    g.Call(kSetVehicleEngineOn, {vehicle, 1, 1});
    g.Call(kSetVehicleDoorsLocked, {vehicle, 2});
  } else {
    ped = g.Call(kCreatePed, {26, bot.woman ? kWoman : kMan, F(place.at.x), F(place.at.y), F(place.at.z), F(place.heading), 0, 0});
    if (!ped) return false;
  }
  // The body stays until there is someone to take its place: scripts ask for it at any time.
  ShowTag(g, bot, false);
  RemoveBlip(g, bot);
  g.Delete(bot.ped), g.Delete(bot.vehicle);
  bot.ped = ped, bot.vehicle = vehicle, bot.vehicle_model = vehicle ? g_match.vehicle_models[0] : 0, bot.rolling_since = 0;
  bot.weapon = 0, bot.died_at = 0, bot.target_player = -1, bot.still_since = 0, bot.doing = Doing::kNothing;
  DressUp(g, bot);
  MakeFighter(g, bot, f.Get(kGroups + (f.InTeams() ? uint32_t(bot.team) : player)));
  if (vehicle) {
    g.Call(kSetEntityLoadCollisionFlag, {vehicle, 1});  // the ground under it, wherever the player is
    g.Call(kSetPedCombatAttributes, {ped, 3, 0});  // stays in it
    g.Call(kSetPedCombatAttributes, {ped, 53, 1});
  } else {
    Arm(g, bot, StartWeapon(f, bot));
  }
  AddBlip(g, bot, vehicle ? vehicle : ped, f.InTeams() && !Enemies(0, player) ? 3 : 1, 0.7f);
  if (first) g.Call(kFreezeEntityPosition, {vehicle ? vehicle : ped, 1});
  return true;
}

// Aim by skill; someone far ahead of the player in the ranking misses a little more, so that the
// match stays open, and someone behind a little less.
void Aim(const Fight& f, const Bot& bot, int own_score) {
  const float lead = float(bot.score - own_score);
  const float aim = (32.0f + 38.0f * bot.skill) * std::clamp(1.0f - 0.05f * (lead - 1.0f), 0.55f, 1.15f);
  f.g.Call(kSetPedAccuracy, {bot.ped, uint32_t(aim)});
}

void WriteCounters(const Fight& f, uint32_t player) {
  const Bot& bot = g_match.bots[player - 1];
  f.Slot(player, kKills, uint32_t(bot.kills));
  f.Slot(player, kScore, uint32_t(bot.score));
  f.Slot(player, kDeaths, uint32_t(bot.deaths));
  f.Slot(player, kRatio, F(float(bot.kills) / float(std::max(1, bot.deaths))));
}

void CountDeath(const Fight& f, uint32_t victim, int killer) {
  const Game& g = f.g;
  const bool kill = killer >= 0 && uint32_t(killer) != victim;
  const bool point = kill && Enemies(uint32_t(killer), victim);
  if (victim) {
    Bot& bot = g_match.bots[victim - 1];
    bot.deaths++;
    if (!kill) bot.score = std::max(0, bot.score - 1);
    g.SetGlobal(PlayerInfo(victim) + 165, 0);
  } else {
    // The game itself has counted some of these by now, not all: from what it was in life.
    g.SetGlobal(kOwnDeaths, uint32_t(g_match.own_deaths + 1));
    g.SetGlobal(kOwnDeathsInARow, uint32_t(g_match.own_deaths_in_a_row + 1));
    g.SetGlobal(kOwnScore, uint32_t(kill ? g_match.own_score : std::max(0, g_match.own_score - 1)));
    g.SetGlobal(PlayerInfo(0) + 165, 0);
    if (kill) g.SetGlobal(kOwnLastKiller, uint32_t(killer));
  }
  if (point && killer) {
    Bot& bot = g_match.bots[size_t(killer - 1)];
    bot.kills++;
    bot.score = std::min(bot.score + 1, f.TargetScore());
  } else if (point) {
    g.SetGlobal(kOwnKills, g.Global(kOwnKills) + 1);
    g.SetGlobal(kOwnScore, g.Global(kOwnScore) + 1);
    g.SetGlobal(kOwnDeathsInARow, 0);
    g_match.own_score++, g_match.own_deaths_in_a_row = 0;
  }
  if (kill) g.SetGlobal(PlayerInfo(uint32_t(killer)) + 165, g.Global(PlayerInfo(uint32_t(killer)) + 165) + 1);
  KillLine(g, killer, victim);
  const auto name = [&](int p) { return p > 0 ? g_match.bots[size_t(p - 1)].name : std::string("the player"); };
  const uint32_t dead = PedOf(g, victim), by = kill ? PedOf(g, uint32_t(killer)) : 0;
  if (!by) REXLOG_INFO("[online] {} died, nobody's doing, {:.0f} m from the player", name(int(victim)), Distance(g.Coords(dead), g_match.viewer));
  else REXLOG_INFO("[online] {} killed {}, {:.0f} m apart, {:.0f} m from the player", name(killer), name(int(victim)), Distance(g.Coords(by), g.Coords(dead)), Distance(g.Coords(dead), g_match.viewer));
}

// Under the ground, not just lower down than where they started.
bool FellThrough(const Game& g, const Vec& at) {
  if (at.z > g_match.floor - 40.0f) return false;
  if (at.z < -190.0f) return true;
  return g.Call(kGetGroundZ, {F(at.x), F(at.y), F(at.z + 400.0f), g.Scratch()}) && AsFloat(rd(g.base, g.Scratch())) > at.z + 6.0f;
}

// What the match does to a player with a vehicle that is of no more use (func_b2a11): out after 7 s in
// a wreck or 3 s under water, for a point; and who lies on the roof may ask for a new one.
bool LosesVehicle(const Game& g, Bot& bot, uint32_t now) {
  const bool wreck = !g.Call(kIsVehicleDriveable, {bot.vehicle, 0});
  const bool sunk = AsFloat(g.Call(0x82C9B8F8 /* GET_ENTITY_SUBMERGED_LEVEL */, {bot.vehicle})) >= 0.7f;
  if (!wreck && !sunk && !g.Call(kIsEntityUpsidedown, {bot.vehicle})) {
    bot.still_since = 0;
    return false;
  }
  if (!bot.still_since) bot.still_since = now;
  if (now - bot.still_since < (sunk ? 3000u : 7000u)) return false;
  bot.still_since = 0;
  REXLOG_INFO("[online] {} loses the vehicle by the rules: {}", bot.name, wreck ? "a wreck" : sunk ? "under water" : "on its roof");
  return true;
}

void FightOn(const Fight& f, uint32_t player, uint32_t now, int own_score) {
  const Game& g = f.g;
  Bot& bot = g_match.bots[player - 1];
  if (bot.died_at || !g.Exists(bot.ped)) {
    if (!bot.died_at) bot.died_at = now;
    if (now - bot.died_at > uint32_t(4500 - 1500 * bot.skill) && g_match.frame >= g_match.entity_wait) {
      g_match.entity_wait = g_match.frame + 4;
      if (CreateFighter(f, player, false)) {
        f.Slot(player, kStage, kPlaying);
        Aim(f, bot, own_score);
      }
    }
    return;
  }
  if (g.Dead(bot.ped)) {
    int killer = -1;
    if (!KilledBy(g, bot, now, killer)) return;
    bot.died_at = now;
    f.Slot(player, kStage, kDead);
    CountDeath(f, player, killer);
    ShowTag(g, bot, false);
    RemoveBlip(g, bot);
    return;
  }
  if ((g_match.frame + player) % 8) return;  // the rest is not for every frame
  const Vec at = g.Coords(bot.ped);
  if (!FellThrough(g, at)) bot.home_since = now;
  else if (now - bot.home_since > 5000) {
    REXLOG_WARN("[online] {} HELPED: fell through the world at {:.0f} {:.0f} {:.0f}, starts anew", bot.name, at.x, at.y, at.z);
    g.Call(kSetEntityHealth, {bot.ped, 0});
    return;
  }
  Recover(g, bot, now);
  Hunt(g, player, now);
  if (!((g_match.frame + player) % 256)) Aim(f, bot, own_score);
  if (bot.vehicle && LosesVehicle(g, bot, now)) {
    g.Call(kSetEntityHealth, {bot.ped, 0});
    return;
  }
  const bool friendly = f.InTeams() && !Enemies(0, player);
  ShowTag(g, bot, Distance(at, g_match.viewer) < (friendly ? 80.0f : 25.0f) && g.OnScreen(at, 0.6f));
}

}  // namespace

void DeathmatchTick(const Game& g) {
  const Fight f{{g}};
  const uint32_t state = f.Get(kState), now = g.Call(kGetNetworkTime, {}), count = uint32_t(g_match.bots.size());
  if (!count) return;
  ShareTeams(f);
  for (uint32_t p = 0; p <= count; p++) g_match.side[p] = f.TeamOf(p);
  const uint32_t own_stage = f.Slot(0, kStage);
  for (uint32_t p = 1; p <= count; p++) {
    const Bot& bot = g_match.bots[p - 1];
    Present(g, p);
    g.SetGlobal(PlayerInfo(p), 1);
    g.SetGlobal(PlayerInfo(p) + 103, uint32_t(f.InTeams() ? bot.team : -1));
    const uint32_t place = PlayerState(p) + 208;  // standing where they started
    g.SetGlobal(place, 1);
    if (bot.ped) {
      const Vec at = g.Coords(bot.ped);
      g.SetGlobal(place + 1, F(at.x)), g.SetGlobal(place + 2, F(at.y)), g.SetGlobal(place + 3, F(at.z));
    }
    f.Slot(p, kTeam, uint32_t(f.InTeams() ? bot.team : 0));
    f.Slot(p, kRanked, 1);
    f.Slot(p, kBits, f.Slot(p, kBits) & ~(3u << 5));
    f.Slot(p, kIntroStep, 4);
    if (!g_match.started) f.Slot(p, kStage, own_stage >= kIntro ? kIntro : kSpawn);
  }
  if (state == 0) return;
  if (!g_match.over) {
    f.Set(kJoined, count + 1);
    if (f.InTeams()) {
      int teams = std::min(f.TeamCount(), int(count + 1));
      for (uint32_t p = 0; p <= count; p++) teams = std::max(teams, f.TeamOf(p) + 1);
      f.Set(kTeams, uint32_t(teams));
    }
  }

  if (f.InVehicles() && g_match.vehicle_models.empty()) {
    const uint32_t own = g.Global(1330805);
    g_match.vehicle_models.push_back(own && g.Call(kIsModelInCdimage, {own}) ? own : Joaat("rhino"));
  }
  if (own_stage < kLeaderboard && ModelsReady(g) && !g_match.started && g_match.frame >= g_match.entity_wait) {
    for (uint32_t p = 1; p <= count; p++) {
      Bot& bot = g_match.bots[p - 1];
      if (bot.ped) continue;
      g_match.entity_wait = g_match.frame + 2;
      if (CreateFighter(f, p, true)) g_match.floor = std::min(g_match.floor, g.Coords(bot.ped).z);
      else REXLOG_WARN("[online] {} could not be placed", bot.name);
      break;
    }
  }
  if (!g_match.started && (own_stage == kPlaying || f.Flag(4))) {
    g_match.started = true;
    std::vector<Vec> places;
    for (uint32_t i = 0; i < std::min(59u, g.Global(1643417)); i++) places.push_back(FreeForAllPlace(g, i).at);
    if (g_match.mode != Mode::kImpromptu)
      for (const Vec& place : places) g_match.floor = std::min(g_match.floor, place.z);
    Vec low{1e9f, 1e9f, 0}, high{-1e9f, -1e9f, 0};
    for (const Vec& at : places) low = {std::min(low.x, at.x), std::min(low.y, at.y), 0}, high = {std::max(high.x, at.x), std::max(high.y, at.y), 0};
    g_wide = g_match.mode != Mode::kImpromptu && !places.empty() && 0.5f * Distance2D(low, high) + 30.0f > 330.0f;
    if (g_match.mode != Mode::kImpromptu && !g_wide) KeepGround(g, places);  // of a job file; a duel has none
    if (g_wide) REXLOG_INFO("[online] {:.0f} m from one end to the other, the ground goes with them", Distance2D(low, high));
    REXLOG_INFO("[online] deathmatch with {} computer players, {} teams, to {}", count, f.TeamCount(), f.TargetScore());
    for (uint32_t p = 1; p <= count; p++) {
      Bot& bot = g_match.bots[p - 1];
      f.Slot(p, kStage, kPlaying), f.Slot(p, kRunning, 1);
      if (!bot.ped) continue;
      RemoveBlip(g, bot);  // in the colour of their team, which is certain now
      AddBlip(g, bot, bot.vehicle ? bot.vehicle : bot.ped, f.InTeams() && !Enemies(0, p) ? 3 : 1, 0.7f);
      g.Call(kFreezeEntityPosition, {bot.vehicle ? bot.vehicle : bot.ped, 0});
      if (!bot.vehicle) bot.weapon = 0, Arm(g, bot, StartWeapon(f, bot));
      Aim(f, bot, 0);
    }
  }
  if (!g_match.started) return;

  if (!g_match.over && f.Flag(13)) {
    g_match.over = true;
    REXLOG_INFO("[online] deathmatch over: {} to {}, flags {:X}, {} players, {} teams, stage {}", g.Global(kOwnScore), g_match.bots[0].score, f.Get(kFlags),
                f.Get(3927), f.Get(3928), f.Slot(0, kStage));
    std::array<int, kMaxPlayers> total{};  // of every side
    for (uint32_t p = 0; p <= count; p++) total[size_t(f.TeamOf(p))] += p ? g_match.bots[p - 1].score : int(g.Global(kOwnScore));
    const int best = *std::max_element(total.begin(), total.end());
    for (uint32_t p = 1; p <= count; p++) {
      Bot& bot = g_match.bots[p - 1];
      f.Slot(p, kFinished, 1);
      constexpr uint32_t kRp = 14, kCash = 15;  // for the table of results; their own consoles would work it out
      const int kills = std::max(0, bot.kills), won = total[size_t(f.TeamOf(p))] == best;
      f.Slot(p, kCash, uint32_t(300 + 180 * kills + 1500 * won)), f.Slot(p, kRp, uint32_t(100 + 45 * kills + 400 * won));
      ShowTag(g, bot, false);
      if (!g.Exists(bot.ped)) continue;
      if (g.Dead(bot.ped) && g_match.mode == Mode::kImpromptu) continue;  // stays where they fell, in the street
      if (g.Dead(bot.ped)) g.Call(kResurrectPed, {bot.ped});
      g.Call(kClearPedTasksImmediately, {bot.ped});
      g.Call(kSetBlockingOfNonTemporaryEvents, {bot.ped, 1});
      g.Call(kSetEntityInvincible, {bot.ped, 1});
      g.Call(kTaskStandStill, {bot.ped, kNone});
    }
  }
  if (!g_match.over) {
    if (g_wide) KeepWorld(g, now);
    const uint32_t own = g.Call(kPlayerPedId, {});
    const bool dead = g.Dead(own);
    if (!dead) {
      g_match.own_dead = false, g_match.own_down_at = 0;
      g_match.own_score = int(g.Global(kOwnScore)), g_match.own_deaths = int(g.Global(kOwnDeaths));
      g_match.own_deaths_in_a_row = int(g.Global(kOwnDeathsInARow));
    } else if (!g_match.own_dead) {
      if (!g_match.own_down_at) g_match.own_down_at = now;
      if (now - g_match.own_down_at >= 400) {  // an explosion only says a moment later whose it was
        if (own_stage < kDone) CountDeath(f, 0, PlayerBehind(g, g.Call(kGetPedSourceOfDeath, {own})));
        g_match.own_dead = true;
      }
    }
    for (uint32_t p = 1; p <= count; p++) {
      FightOn(f, p, now, int(g.Global(kOwnScore)));
      WriteCounters(f, p);
    }
    return;
  }
  for (uint32_t p = 1; p <= count; p++) {
    f.Slot(p, kStage, std::max<uint32_t>(kDone, std::min<uint32_t>(own_stage, kVote)));
    Votes(g, p);
  }
  if (own_stage >= kLeaderboard) {
    for (Bot& bot : g_match.bots) {
      RemoveBlip(g, bot);
      g.Delete(bot.ped), g.Delete(bot.vehicle);
    }
  }
}

}  // namespace gtav::online::bots
