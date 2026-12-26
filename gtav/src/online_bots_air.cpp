// V Metal - computer players in the offline online world: at the stick of a fighter or a gunship, at the
// guns of one, and at the wheel or on foot against somebody up there.
//
// The game's own pilots chase well, but only the army's fire at people. So the flying is theirs and
// the trigger is pulled here, of the aircraft's own guns: when the nose is on someone, with an aim as
// good as the player's skill.
//
// In the jobs for one side (AirAct, GunnerAct, AirDestroy; called all the time) nothing up there breaks
// by itself. Who has guns uses them, who has gunners on board flies so that they can shoot, and who has
// neither flies low, away, and past somebody who has.

#include "online_bots_errands.h"

namespace gtav::online::bots {
namespace {

enum : uint32_t {
  kGetEntityForwardVector = 0x82C9AE40,
  kShootSingleBullet = 0x82CB2F50,
  kSetEntityVelocity = 0x82C9C2A0,
  kIsEntityAVehicle = 0x82C9B5E8,
  kGetRelationship = 0x82D0DCB0,
  kIsTurretSeat = 0x82D4E3A0,
  kSetNozzle = 0x82D514A8,     // 1 = straight down, 0 = back; bit by bit
  kSetNozzleNow = 0x82D514B8,  // the same at once
  kGetVehicleWeapon = 0x82D57420,
  kSetVehicleWeapon = 0x82D5BFF0,
  kFireVehicleWeapon = 0x82D52990,  // of the seat someone sits in: who, at what, where that is
  kTaskVehicleShootAtPed = 0x82D3DD08,
  kTaskDriveBy = 0x82D3D730,
  kTaskShootAtEntity = 0x82D5A4A0,
  kIsWeaponValid = 0x82D32E88,
  kIsOnAllWheels = 0x82D50260,
};
enum : uint32_t { kGo = 4, kAttack = 6, kProtectIt = 23 };  // what an aircraft is told

constexpr uint32_t kHydra = Joaat("hydra"), kLazer = Joaat("lazer"), kBuzzard = Joaat("buzzard"), kSavage = Joaat("savage"), kValkyrie = Joaat("valkyrie");
// Never the pattern for single shots (0x5D60E4E0): after the first they aim for good.
constexpr uint32_t kInBursts = 0xC6EE6B4C;

float Turned(float from, float to) { return std::remainder(to - from, 360.0f); }
float Whole(float heading) { return heading < 0 ? heading + 360.0f : heading >= 360.0f ? heading - 360.0f : heading; }
Vec Level(const Vec& v) {  // its direction over the ground
  const float length = std::hypot(v.x, v.y);
  return length > 0.01f ? Vec{v.x / length, v.y / length, 0} : Vec{0, 1, 0};
}
float Height(const Game& g, uint32_t entity) { return AsFloat(g.Call(kGetHeightAboveGround, {entity})); }
bool IsPlane(const Game& g, uint32_t vehicle) { return g.Call(kIsThisModelAPlane, {g.Call(kGetEntityModel, {vehicle})}) != 0; }
bool Sees(const Game& g, uint32_t from, uint32_t to) { return g.Call(kHasEntityClearLosToEntity, {from, to, 17}) != 0; }
// On its wheels: on the deck of a ship the height may be the one above the bottom of the sea.
bool Stands(const Game& g, uint32_t vehicle) { return Height(g, vehicle) < 4.5f || g.Call(kIsOnAllWheels, {vehicle}); }
bool Passed(uint32_t now, uint32_t at) { return int32_t(now - at) >= 0; }

// Does whoever flies it have guns?
}  // namespace

bool HasGuns(uint32_t model) { return model == kHydra || model == kLazer || model == kBuzzard || model == kSavage; }

namespace {

// Is one of ours that near to a place?
bool FriendAt(const Game& g, uint32_t player, const Vec& at, float reach) {
  for (uint32_t other = 0; other <= g_match.bots.size(); other++) {
    if (other == player || Enemies(player, other)) continue;
    const uint32_t ped = PedOf(g, other);
    if (ped && !g.Dead(ped) && Distance(g.Coords(ped), at) < reach) return true;
  }
  return false;
}

// Does one of ours fly or stand where that shot goes, or one of the vehicles that have to be brought home?
bool MatesInLine(const Game& g, uint32_t player, const Bot& bot, const Vec& from, const Vec& to, uint32_t target) {
  const Vec way = to - from;
  const float far = std::max(1.0f, Distance(from, to));
  const auto in_it = [&](const Vec& at) {
    const Vec off = at - from;
    const float along = (off.x * way.x + off.y * way.y + off.z * way.z) / far;
    return along > 2.0f && along < far + 60.0f && Distance(from + way * (along / far), at) < 7.0f + 0.05f * along;
  };
  for (uint32_t other = 0; other <= g_match.bots.size(); other++) {
    const uint32_t ped = other == player || Enemies(player, other) ? 0 : PedOf(g, other);
    if (ped && !g.Dead(ped) && !g.Call(kIsPedInVehicle, {ped, bot.vehicle, 0}) && in_it(g.Coords(ped))) return true;
  }
  const auto& things = g_things[size_t(g_match.side[player])];
  return std::any_of(things.begin(), things.end(), [&](const Thing& t) { return t.what == Class::kVehicle && t.kind != kDestroy && t.entity && t.entity != target && t.entity != bot.vehicle && g.Exists(t.entity) && in_it(g.Coords(t.entity)); });
}

// What they fly fires its own gun or rocket, a rocket after somebody if it is to follow them. False when it has none.
bool Fire(const Game& g, const Bot& bot, uint32_t weapon, uint32_t follows, const Vec& to) {
  if (!(g.Call(kGetVehicleWeapon, {bot.ped, g.Scratch()}) && rd(g.base, g.Scratch()) == weapon) && !g.Call(kSetVehicleWeapon, {bot.ped, weapon})) return false;
  g.Call(kFireVehicleWeapon, {bot.ped, follows, F(to.x), F(to.y), F(to.z)});
  return true;
}

// What came of it, for each of them (the first is for those of free roam).
struct Aimed {
  uint32_t target = 0, since = 0;
  int bursts = 0, health = 0;
  bool hit = false, made = false;
};
std::array<Aimed, kMaxPlayers> g_aimed;

// Only for who has fired in vain for long, see Trigger.
void Shoot(const Game& g, const Bot& bot, const Vec& nose, const Vec& to, uint32_t weapon, uint32_t damage) {
  const Vec from = g.Coords(bot.vehicle) + nose * 9.0f + Vec{0, 0, -0.8f};
  g.Call(kShootSingleBullet, {F(from.x), F(from.y), F(from.z), F(to.x), F(to.y), F(to.z), damage, 1, weapon, bot.ped, 1, 0, F(-1.0f)});
}

}  // namespace

void Trigger(const Game& g, Bot& bot, uint32_t target, uint32_t now) {
  const uint32_t model = g.Call(kGetEntityModel, {bot.vehicle});
  if (!HasGuns(model)) return;
  const bool plane = g.Call(kIsThisModelAPlane, {model});
  const Vec at = g.Coords(bot.vehicle), there = g.Coords(target), way = there - at;
  const float away = Distance(at, there), seconds = 0.001f * float(now - bot.aimed_at);
  const Vec speed = seconds > 0.0f && seconds < 0.5f ? (there - bot.aimed_there) * (1.0f / seconds) : Vec{};
  bot.aimed_at = now, bot.aimed_there = there;
  if (away > 900.0f || away < 25.0f) return;
  Vec nose;
  g.Call(kGetEntityForwardVector, {bot.vehicle}, &nose);
  const float ahead = (nose.x * way.x + nose.y * way.y + nose.z * way.z) / away;
  // A gunship's guns turn.
  const bool guns = away < 420.0f && ahead > (plane ? 0.975f : 0.80f);
  const uint32_t aloft = g.Call(kIsEntityAVehicle, {target}) ? target : g.Call(kGetVehiclePedIsIn, {target, 0});
  const float nearest = aloft && Height(g, aloft) > 25.0f ? 160.0f : 90.0f;  // it comes on fast, and burning
  bool rocket = away > nearest && ahead > (plane ? 0.93f : 0.88f) && int32_t(now - bot.rocket_at) > 0;
  // Not beside one of ours; those of free roam are nobody's.
  const Bot* first = g_match.bots.data();
  const uint32_t player = first && &bot >= first && &bot < first + g_match.bots.size() ? uint32_t(&bot - first) + 1 : 0;
  if (rocket && player) rocket = !FriendAt(g, player, there, 22.0f);
  if (!guns && !rocket) return;
  const bool crew = player && g_match.mode == Mode::kMission && !Enemies(0, player);  // against the people of a job, not against the player
  if (crew && MatesInLine(g, player, bot, at, there, g.Call(kIsEntityAVehicle, {target}) ? target : g.Call(kGetVehiclePedIsIn, {target, 0}))) return;
  Aimed& a = g_aimed[player];
  const uint32_t sits = g.Call(kIsEntityAVehicle, {target}) ? target : g.Call(kGetVehiclePedIsIn, {target, 0}), body = sits ? sits : target;
  const int health = int(g.Call(kGetEntityHealth, {body}));
  if (a.target != body) a = {body, now, 0, health};
  constexpr uint32_t kHasEntityBeenDamagedByEntity = 0x82C9AB38;
  if (health < a.health && (g.Call(kHasEntityBeenDamagedByEntity, {body, bot.ped, 1}) || g.Call(kHasEntityBeenDamagedByEntity, {body, bot.vehicle, 1}))) {
    if (!a.hit) REXLOG_INFO("[online] {} hits with the aircraft's own guns, {:.0f} m away, {} of health", bot.name, away, a.health - health);
    a.hit = true, a.bursts = 0, a.since = now;
  }
  a.health = health;
  if (int32_t(now - bot.burst_end) > 0) {  // the next burst
    if (int32_t(now - bot.burst_at) < 0) return;
    if (!g.Call(kHasEntityClearLosToEntity, {bot.vehicle, target, 17})) {
      bot.burst_at = now + 400;
      return;
    }
    bot.burst_end = now + uint32_t(700 + 900 * bot.skill);
    bot.burst_at = bot.burst_end + uint32_t(Random(900.0f, 2600.0f - 1200.0f * bot.skill));
    if (++a.bursts > (crew ? 40 : 14) && now - a.since > (crew ? 150000u : 45000u) && !a.made) {  // the nose on them all that time
      a.made = true;
      REXLOG_WARN("[online] {} HELPED: {} bursts of the aircraft's own guns did nothing, from here on they are made", bot.name, a.bursts);
    }
  }
  const auto near = [&](float spread, float pace) {
    const float turn = Random(0.0f, 6.2832f), off = std::sqrt(Random(0.0f, 1.0f)) * spread;
    return there + speed * (away / pace) + Vec{std::cos(turn) * off, std::sin(turn) * off, Random(-0.4f, 0.4f) * off};
  };
  if (rocket) {
    bot.rocket_at = now + uint32_t(crew ? Random(4000.0f, 6500.0f) : Random(8000.0f, 15000.0f) - 5000.0f * bot.skill);  // as fast as a player has the next one
    const uint32_t kind = plane ? Joaat("vehicle_weapon_plane_rocket") : Joaat("vehicle_weapon_space_rocket");
    const Vec to = near(3.0f + 16.0f * (1.0f - bot.skill), 190.0f);
    if (a.made) Shoot(g, bot, nose, to, kind, 250);
    else Fire(g, bot, kind, crew || Random(0.0f, 1.0f) < 0.2f + 0.5f * bot.skill ? body : 0, to);  // not everyone waits until it has a lock
    REXLOG_INFO("[online] {} fires a rocket, {:.0f} m, ahead {:.2f}, they have {} of health", bot.name, away, ahead, health);
  } else if (guns && int32_t(now - bot.round_at) > 0) {
    bot.round_at = now + 85;
    const uint32_t gun = plane ? Joaat("vehicle_weapon_player_lazer") : model == kSavage ? Joaat("vehicle_weapon_player_savage") : Joaat("vehicle_weapon_player_buzzard");
    const Vec to = near(1.5f + away * (0.012f + 0.028f * (1.0f - bot.skill)) * (crew ? 0.4f : 1.0f), 900.0f);
    if (a.made) Shoot(g, bot, nose, to, gun, 40);
    else Fire(g, bot, gun, 0, to);
  }
}

bool Dogfight(const Game& g, Bot& bot, uint32_t target, uint32_t now) {
  if (!bot.vehicle) return false;
  const uint32_t model = g.Call(kGetEntityModel, {bot.vehicle});
  const bool plane = g.Call(kIsThisModelAPlane, {model});
  if (!plane && !g.Call(kIsThisModelAHeli, {model})) return false;
  if (plane && TakesOff(g, bot, now)) return true;
  if (bot.doing != Doing::kFighting || int32_t(now - bot.tasked_at) > 9000) {
    const uint32_t theirs = g.Call(kGetVehiclePedIsIn, {target, 0});
    g.Call(kSetPedSeeingRange, {bot.ped, F(2000.0f)});
    for (const uint32_t attribute : {52u, 53u, 86u}) g.Call(kSetPedCombatAttributes, {bot.ped, attribute, 1});  // with the vehicle's guns, others in the air first
    if (plane) g.Call(kTaskPlaneMission, {bot.ped, bot.vehicle, theirs, target, 0, 0, 0, 6, F(75.0f), F(-1.0f), F(-1.0f), 400, 60});
    else g.Call(kTaskCombatPed, {bot.ped, target, 0, 16});
    bot.doing = Doing::kFighting, bot.tasked_at = now;
  }
  Trigger(g, bot, target, now);
  return true;
}

namespace {

// ---- who is up there ----------------------------------------------------------------------------

struct Foe {
  uint32_t pilot = 0, craft = 0;
  uint32_t teams = 0;  // whose job it is to bring them down, a bit each
  Vec at, speed;
  uint32_t beside = 0;  // the one of the crew's aircraft that it goes through and does not run into
  uint32_t wrecked_at = 0;
};
struct {
  uint32_t looked_at = 0;
  std::vector<Foe> foes;
  std::array<Thing, 4> held;  // the last place each team had to hold: from there they cover the others
  std::array<bool, 4> holds{};
} g_sky;

// One of the job's people who is after the crew.
bool IsHostile(const Game& g, uint32_t ped) {
  if (!ped || g.Dead(ped) || PlayerBehind(g, ped) >= 0) return false;
  const uint32_t feels = g.Call(kGetRelationship, {ped, PedOf(g, 0)});  // 4 dislikes, 5 hates
  return feels == 4 || feels == 5 || g.Call(kIsPedInCombat, {ped, PedOf(g, 0)});
}

void LookUp(const Mission& m, uint32_t now) {
  const Game& g = m.g;
  if (g_sky.looked_at && now - g_sky.looked_at < 300) return;
  const float seconds = 0.001f * float(now - g_sky.looked_at);
  g_sky.looked_at = now;
  const std::vector<Foe> before = std::move(g_sky.foes);
  g_sky.foes.clear();
  const auto add = [&](uint32_t craft, uint32_t teams) {
    if (!craft || !Flies(g, craft) || !g.Call(kIsVehicleDriveable, {craft, 0})) return;
    for (Foe& f : g_sky.foes)
      if (f.craft == craft) return void(f.teams |= teams);
    const uint32_t pilot = g.Call(kGetPedInVehicleSeat, {craft, kNone});
    if (!pilot || g.Dead(pilot) || PlayerBehind(g, pilot) >= 0 || (!teams && !IsHostile(g, pilot))) return;
    Foe foe{pilot, craft, teams, g.Coords(craft), {}};
    for (const Foe& f : before) {
      if (f.craft == craft && seconds > 0.05f && seconds < 1.5f) foe.speed = (foe.at - f.at) * (1.0f / seconds);
      if (f.craft == craft) foe.beside = f.beside, foe.wrecked_at = f.wrecked_at;
    }
    // Shot to pieces it goes down. The game lets it fly on with the engine it has left, and nobody else may come near it again.
    constexpr uint32_t kSetVehicleEngineHealth = 0x82D50A58, kLongest = 8000;
    if (int(g.Call(kGetEntityHealth, {craft})) > 0) foe.wrecked_at = 0;
    else if (!foe.wrecked_at) foe.wrecked_at = std::max(now, 1u);
    else if (now - foe.wrecked_at > kLongest) {
      g.Call(kSetVehicleEngineHealth, {craft, F(-1.0f)});
      REXLOG_INFO("[online] an enemy aircraft goes down, it had nothing left for {} s", (now - foe.wrecked_at) / 1000);
      return;
    }
    // Those who fly for the job come straight at what they are after and turn too late.
    uint32_t mate = 0;
    float least = 450.0f;
    for (uint32_t p = 0; p <= g_match.bots.size(); p++) {
      const uint32_t ped = PedOf(g, p), in = ped && !g.Dead(ped) ? g.Call(kGetVehiclePedIsIn, {ped, 0}) : 0;
      if (in && Flies(g, in))
        if (const float away = Distance(g.Coords(in), foe.at); away < least) least = away, mate = in;
    }
    if (mate && mate != foe.beside) g.Call(kSetEntityNoCollisionEntity, {craft, mate, 0}), foe.beside = mate;
    g_sky.foes.push_back(foe);
  };
  for (size_t t = 0; t < 4; t++)
    for (const Thing& th : g_things[t]) {
      if (th.what == Class::kPlace && th.kind == kHold) g_sky.held[t] = th, g_sky.holds[t] = true;
      if (th.what == Class::kPlace && th.kind == kLeave) g_sky.holds[t] = false;  // that is over: the others come out somewhere else
      if (th.kind != kDestroy || !th.entity || g.Dead(th.entity)) continue;
      if (th.what == Class::kVehicle) add(th.entity, 1u << t);
      if (th.what == Class::kPerson) add(g.Call(kGetVehiclePedIsIn, {th.entity, 0}), 1u << t);
    }
  for (uint32_t p = 0; p < std::min(60u, m.Get(kLists[1].count)); p++) {
    const uint32_t ped = m.Thing(m.Get(kLists[1].net + p));
    if (!ped || g.Dead(ped)) continue;
    if (const uint32_t in = g.Call(kGetVehiclePedIsIn, {ped, 0}); in && g.Call(kIsPedInCombat, {ped, 0})) add(in, 0);
  }
}

// ---- where to be --------------------------------------------------------------------------------

struct Flyer {
  uint32_t vehicle = 0;
  bool busy = false;                 // was, when last asked
  uint32_t asked_at = 0;             // the way they were last sent
  Vec goal;
  float heading = -1;
  bool rises = false, forward = false;  // straight up from where it stood
  uint32_t rises_since = 0;
  float rises_from = 0, speed = 0;
  uint32_t leg_at = 0, legs = 0, evades_since = 0, said_at = 0;  // nobody can hit what is not there
  int health = 0, most_health = 0;
  Vec leg, area;
  uint32_t called_at = 0;            // since when somebody down there wants to be fetched
  uint32_t rocket_at = 0, rockets = 0;
  Vec stays;                         // where they were when there was nothing to do but to stay up there
  bool stay = false;
  uint32_t unseen_since = 0, avoid = 0, avoid_until = 0;  // a target that never shows itself
  uint32_t rule = kNone;
  uint32_t hunts_at = 0;             // last sent after something by AirDestroy
  int doing = 0;                     // for the log
  // A helicopter against people with rifles: from how far, from which side, and how much it has taken.
  float side = 0;
  uint32_t side_at = 0, sound_at = 0, away_until = 0, clear_until = 0;
  int sound = 0;
  Vec clear;
  uint32_t beside = 0;               // another aircraft of the crew that they cannot run into
  uint32_t foe = 0;                  // nor into this one, which they fight and which flies straight at them
};
std::array<Flyer, kMaxPlayers> g_flyers;

void Say(uint32_t player, int what, const char* text) {
  Flyer& f = g_flyers[player];
  if (f.doing == what) return;
  f.doing = what;
  REXLOG_INFO("[online] {} {}", g_match.bots[player - 1].name, text);
}

// To a place in the air, and to stay there, with the nose in a certain direction when that matters.
void Go(const Game& g, uint32_t player, const Vec& to, float speed, float heading, uint32_t now) {
  Bot& bot = g_match.bots[player - 1];
  Flyer& f = g_flyers[player];
  const float left = Distance(g.Coords(bot.vehicle), to), off = Distance(f.goal, to);
  const bool same = f.asked_at && bot.doing == Doing::kElsewhere && off < std::max(9.0f, 0.12f * left) &&
                    (heading < 0) == (f.heading < 0) && std::fabs(Turned(f.heading, heading)) < 16.0f;
  if (f.asked_at && now - f.asked_at < (same ? 5000u : 900u) && bot.doing == Doing::kElsewhere) return;
  LeaveGround(player);  // what they were told as a pilot is over
  if (bot.prey) bot.prey = 0;
  f.asked_at = now, f.goal = to, f.heading = heading;
  bot.post = to, bot.posted = true;
  bot.doing = Doing::kElsewhere, bot.tasked_at = now;
  if (g.Call(kIsThisModelAPlane, {bot.vehicle_model}))
    g.Call(kTaskPlaneMission, {bot.ped, bot.vehicle, 0, 0, F(to.x), F(to.y), F(to.z), kGo, F(std::max(speed, 60.0f)), F(1.0f), F(-1.0f), uint32_t(std::max(60, int(to.z))), 45});
  else  // the last word: 1 = turn as asked for on arrival
    g.Call(kTaskHeliMission, {bot.ped, bot.vehicle, 0, 0, F(to.x), F(to.y), F(to.z), kGo, F(left > 200 ? std::max(speed, 40.0f) : speed), F(4.0f),
                              F(heading), uint32_t(std::max(30, int(to.z))), 20, F(-1.0f), heading >= 0 ? 1u : 0u});
}

// The seats somebody can shoot from: 1 the one in the nose, 2 on the left, 4 on the right.
uint32_t GunsManned(const Game& g, uint32_t vehicle) {
  uint32_t manned = 0;
  const uint32_t seats = std::min(6u, g.Call(kGetVehicleMaxNumberOfPassengers, {vehicle}));
  const bool nose = g.Call(kGetEntityModel, {vehicle}) == kValkyrie;
  for (uint32_t s = 0; s < seats; s++) {
    const uint32_t ped = g.Call(kGetPedInVehicleSeat, {vehicle, s});
    if (ped && !g.Dead(ped)) manned |= s == 0 && nose ? 1u : s % 2 ? 2u : 4u;
  }
  return manned;
}

// Which way the nose has to be for one of the guns on board to bear, with the least turning.
float Bearing(const Game& g, uint32_t vehicle, uint32_t manned, const Vec& at, const Vec& target) {
  const float now = AsFloat(g.Call(kGetEntityHeading, {vehicle})), there = HeadingOf(target - at);
  float best = Whole(there), least = 1e9f;
  for (const auto& [gun, side] : {std::pair{2u, -90.0f}, std::pair{4u, 90.0f}, std::pair{1u, 0.0f}})
    if (const float turn = std::fabs(Turned(now, there + side)); manned & gun && turn < least) least = turn, best = Whole(std::remainder(there + side, 360.0f));
  return best;
}

int IndexOf(const Mission& m, uint32_t vehicle) {
  for (uint32_t v = 0; v < std::min(30u, m.Get(kLists[2].count)); v++)
    if (m.Vehicle(v) == vehicle) return int(v);
  return -1;
}

// Is somebody missing on board: now, because it is their turn to get in, or only later? In between a
// helicopter stays up: down there it would only be shot at.
enum class Missing { kNobody, kLater, kNow };
Missing WhoIsMissing(const Mission& m, uint32_t vehicle, Vec& where) {
  const Game& g = m.g;
  const int v = IndexOf(m, vehicle);
  Missing missing = Missing::kNobody;
  if (v < 0 || !WantsAll(m, uint32_t(v))) return missing;
  for (uint32_t p = 0; p <= g_match.bots.size(); p++) {
    const uint32_t ped = PedOf(g, p);
    const int t = g_match.side[p];
    if (!ped || g.Dead(ped) || t < 0 || t > 3 || m.TeamDone(t) || !InMask(m, uint32_t(v), t) || g.Call(kIsPedInVehicle, {ped, vehicle, 0})) continue;
    const uint32_t rule = m.Get(kLists[2].rule + 5 * uint32_t(v) + uint32_t(t));
    if (rule >= Mission::kRules || rule < m.Rule(t)) continue;
    if (rule == m.Rule(t)) {
      where = g.Coords(ped);
      return Missing::kNow;
    }
    missing = Missing::kLater;
  }
  return missing;
}

// Those of the job's people who fight, near a place on the ground.
int Threats(const Mission& m, const Vec& near, float reach, uint32_t* nearest = nullptr) {
  const Game& g = m.g;
  int many = 0;
  for (uint32_t p = 0; p < std::min(60u, m.Get(kLists[1].count)); p++) {
    const uint32_t ped = m.Thing(m.Get(kLists[1].net + p));
    if (!ped || g.Dead(ped)) continue;
    const float away = Distance(g.Coords(ped), near);
    if (away > reach || !IsHostile(g, ped) || !g.Call(kIsPedInCombat, {ped, 0}) || Height(g, ped) > 15.0f) continue;
    many++;
    if (nearest) *nearest = ped, reach = away;
  }
  return many;
}

// Where those on the ground come out into the open next, or false when nobody can say.
bool Meeting(const Mission& m, int team, Vec& at) {
  const Game& g = m.g;
  for (const int first : {g_match.side[0], 0, 1, 2, 3}) {
    if (first == team || first < 0 || first > 3) continue;
    for (const Thing& t : g_things[size_t(first)]) {
      if (t.what != Class::kPlace || t.kind != kGet || OverGround(g, t.at)) continue;
      // Nothing above it, as far as the ground there is known.
      if (!g.Call(kGetGroundZ, {F(t.at.x), F(t.at.y), F(t.at.z + 90.0f), g.Scratch()}) || std::fabs(AsFloat(rd(g.base, g.Scratch())) - t.at.z) > 5.0f) continue;
      at = t.at;
      return true;
    }
  }
  return false;
}

// ---- straight up --------------------------------------------------------------------------------

// The one plane that needs no runway: up from where it stands, then the nozzles back and away. The
// deck of a ship is too short for anything else.
bool Rises(const Game& g, uint32_t player, uint32_t now) {
  Bot& bot = g_match.bots[player - 1];
  Flyer& f = g_flyers[player];
  if (bot.vehicle_model != kHydra) return false;
  const Vec at = g.Coords(bot.vehicle);
  if (!f.rises) {
    if (!Stands(g, bot.vehicle) || AsFloat(g.Call(kGetEntitySpeed, {bot.vehicle})) > 14.0f) return false;
    f.rises = true, f.forward = false, f.rises_since = now, f.rises_from = at.z, f.speed = 0;
    LeaveGround(player);
    g.Call(kClearPedTasks, {bot.ped});
    g.Call(kSetVehicleEngineOn, {bot.vehicle, 1, 1});
    g.Call(kSetNozzleNow, {bot.vehicle, F(1.0f)});
    REXLOG_INFO("[online] {} takes off straight up from {:.0f} {:.0f} {:.0f}", bot.name, at.x, at.y, at.z);
    return true;
  }
  const uint32_t since = now - f.rises_since;
  if (since < 1600) return true;  // the engine comes up
  if (!f.forward) {
    if (at.z - f.rises_from < 42.0f && since < 16000) {
      g.Call(kSetEntityVelocity, {bot.vehicle, 0, 0, F(std::min(10.0f, 2.0f + 0.004f * float(since - 1600)))});
      return true;
    }
    if (at.z - f.rises_from < 12.0f) {  // it does not come up: along the deck, then
      REXLOG_WARN("[online] {} does not get off the ground straight up, rolls", bot.name);
      g.Call(kSetNozzleNow, {bot.vehicle, 0});
      f.rises = false, bot.rolling_since = 0;
      return TakesOff(g, bot, now);
    }
    f.forward = true, f.leg_at = now, f.speed = 6.0f;
    g.Call(kSetNozzle, {bot.vehicle, 0});
    g.Call(kControlLandingGear, {bot.vehicle, 1});
    const float way = AsFloat(g.Call(kGetEntityHeading, {bot.vehicle})) * 0.01745329f;
    g.Call(kTaskPlaneMission, {bot.ped, bot.vehicle, 0, 0, F(at.x - std::sin(way) * 1600), F(at.y + std::cos(way) * 1600), F(at.z + 160), kGo, F(70.0f), F(1.0f), F(-1.0f), 150, 60});
    return true;
  }
  f.speed = std::max(AsFloat(g.Call(kGetEntitySpeed, {bot.vehicle})), 6.0f + 0.014f * float(now - f.leg_at));
  if (f.speed < 64.0f) {
    g.Call(kSetVehicleForwardSpeed, {bot.vehicle, F(f.speed)});
    return true;
  }
  f.rises = false, f.leg_at = 0, bot.rolling_since = 0, bot.doing = Doing::kNothing;
  REXLOG_INFO("[online] {} is up, {:.0f} m above the ground", bot.name, Height(g, bot.vehicle));
  return true;
}

// ---- fighting from the pilot's seat -------------------------------------------------------------

// The aircraft's own rockets, which follow what they are fired at.
void Launch(const Game& g, uint32_t player, uint32_t craft, uint32_t now) {
  Bot& bot = g_match.bots[player - 1];
  Flyer& f = g_flyers[player];
  if (!Passed(now, f.rocket_at)) return;
  const Vec at = g.Coords(bot.vehicle), there = g.Coords(craft), way = there - at;
  const float away = Distance(at, there);
  Vec nose;
  g.Call(kGetEntityForwardVector, {bot.vehicle}, &nose);
  if (away < 110.0f || away > 850.0f || (nose.x * way.x + nose.y * way.y + nose.z * way.z) / away < 0.90f || !Sees(g, bot.vehicle, craft)) return;
  if (FriendAt(g, player, there, 25.0f)) return;
  const bool plane = g.Call(kIsThisModelAPlane, {bot.vehicle_model}) != 0;
  f.rocket_at = now + uint32_t(Enemies(0, player) ? Random(9000.0f, 15000.0f) - 5000.0f * bot.skill : Random(4000.0f, 6500.0f));
  if (!g.Call(kSetVehicleWeapon, {bot.ped, plane ? Joaat("vehicle_weapon_plane_rocket") : Joaat("vehicle_weapon_space_rocket")})) return;
  g.Call(kFireVehicleWeapon, {bot.ped, craft, F(there.x), F(there.y), F(there.z)});
  REXLOG_INFO("[online] {}'s rocket {}, {:.0f} m, they have {} of health", bot.name, f.rockets + 1, away, g.Call(kGetEntityHealth, {craft}));
  if (!f.rockets++) REXLOG_INFO("[online] {} fires rockets of the aircraft at somebody {:.0f} m away", bot.name, away);
}

// What is left of the aircraft, of 1000: of the engine or of the whole, whichever is less.
int Soundness(const Game& g, uint32_t vehicle) {
  return std::min(int(g.Call(kGetEntityHealth, {vehicle})), int(AsFloat(g.Call(kGetVehicleEngineHealth, {vehicle}))));
}

// A helicopter over people with rifles does not last. From outside their reach, then, never long on
// the same side; away for a while when they hit it all the same, and further off once it is damaged.
void FromAfar(const Game& g, uint32_t player, uint32_t ped, uint32_t now) {
  Bot& bot = g_match.bots[player - 1];
  Flyer& f = g_flyers[player];
  const Vec here = g.Coords(bot.vehicle), there = g.Coords(ped);
  const int sound = Soundness(g, bot.vehicle);
  if (!f.sound_at || now - f.sound_at > 2500) {
    if (f.sound_at && now - f.sound_at < 8000 && f.sound - sound > 35) {
      f.away_until = now + 9000, f.side += Random(0.0f, 1.0f) < 0.5f ? 1.7f : -1.7f, f.side_at = now;
      REXLOG_INFO("[online] {} is hit and turns away, {} of the helicopter left", bot.name, sound);
    }
    f.sound = sound, f.sound_at = now;
  }
  if (!f.side_at || now - f.side_at > 30000) f.side = std::atan2(here.y - there.y, here.x - there.x), f.side_at = now;
  else if (now - f.side_at > 7000) f.side += Random(-0.5f, 0.5f), f.side_at = now;
  const float reach = !Passed(now, f.away_until) ? 420.0f : sound < 450 ? 320.0f : 175.0f;
  const Vec stand = there + Vec{std::cos(f.side) * reach, std::sin(f.side) * reach, 0.2f * reach + 30.0f};
  Go(g, player, stand, 34.0f, Whole(HeadingOf(there - stand)), now);
  bot.prey = ped;
  Trigger(g, bot, ped, now);
}

// The nearest aircraft with somebody of the crew at the controls, up there like them.
uint32_t MateAloft(const Game& g, uint32_t player, float reach) {
  const uint32_t own = g_match.bots[player - 1].vehicle;
  uint32_t mate = 0;
  for (uint32_t p = 0; p <= g_match.bots.size(); p++) {
    const uint32_t ped = p == player ? 0 : PedOf(g, p), in = ped && !g.Dead(ped) ? g.Call(kGetVehiclePedIsIn, {ped, 0}) : 0;
    if (!in || in == own || !Flies(g, in) || Height(g, in) < 15.0f) continue;
    if (const float away = Distance(g.Coords(in), g.Coords(own)); away < reach) reach = away, mate = in;
  }
  return mate;
}

// Two of the crew after the same enemy, or one before and one behind him, cross each other's way at
// full speed. They steer clear of each other, and where that comes too late nothing happens.
void KeepsApart(const Game& g, uint32_t player) {
  Bot& bot = g_match.bots[player - 1];
  Flyer& f = g_flyers[player];
  const uint32_t mate = Height(g, bot.vehicle) < 15.0f ? 0 : MateAloft(g, player, 350.0f);
  if (mate == f.beside) return;
  if (f.beside && g.Exists(f.beside)) g.Call(kSetEntityNoCollisionEntity, {bot.vehicle, f.beside, 1});  // until they are apart
  if (mate) g.Call(kSetEntityNoCollisionEntity, {bot.vehicle, mate, 0});
  f.beside = mate;
}

// Before a helicopter fights something in the air it gets away from those on the ground who shoot at it.
bool GetsClear(const Game& g, uint32_t player, uint32_t now) {
  Bot& bot = g_match.bots[player - 1];
  Flyer& f = g_flyers[player];
  const Vec here = g.Coords(bot.vehicle);
  uint32_t threat = 0;
  if (Passed(now, f.clear_until) && Threats(Mission{{g}}, here, 200.0f, &threat)) {
    const Vec there = g.Coords(threat);
    f.clear = there + Level(here - there) * 380.0f, f.clear.z = there.z + 140.0f, f.clear_until = now + 14000;
  } else if (const uint32_t mate = Passed(now, f.clear_until) ? MateAloft(g, player, 170.0f) : 0) {
    const Vec there = g.Coords(mate);
    f.clear = here + Level(here - there) * 150.0f + Vec{0, 0, here.z > there.z || here.z < 90.0f ? 60.0f : -30.0f}, f.clear_until = now + 3500;
  }
  if (Passed(now, f.clear_until) || Distance(here, f.clear) < 70.0f) return false;
  Go(g, player, f.clear, 45.0f, -1.0f, now);
  return true;
}

// After somebody, in the air or on the ground, with the guns of what they fly.
void Attack(const Game& g, uint32_t player, uint32_t ped, uint32_t craft, uint32_t now) {
  Bot& bot = g_match.bots[player - 1];
  const bool plane = g.Call(kIsThisModelAPlane, {bot.vehicle_model}) != 0;
  const bool from_afar = !craft && !plane && Height(g, ped) < 40.0f;
  if (Distance(g.Coords(ped), g.Coords(bot.vehicle)) < 350.0f) Provoke(g, bot, ped);
  if (!plane && !from_afar && GetsClear(g, player, now)) {
    if (craft) Launch(g, player, craft, now);
    return void(bot.prey = ped);
  }
  if (!from_afar) g_flyers[player].asked_at = 0;
  if (craft && craft != g_flyers[player].foe) {
    g_flyers[player].foe = craft;
  }
  if (bot.prey != ped) {
    LeaveGround(player);
    g.Call(kSetPedCombatAttributes, {bot.ped, 3, 0});  // stays in it
    bot.prey = ped, bot.target_player = -1, bot.doing = Doing::kNothing;
    REXLOG_INFO("[online] {} goes after {} {:.0f} m away", bot.name, craft ? "an aircraft" : "somebody on the ground", Distance(g.Coords(bot.vehicle), g.Coords(ped)));
  }
  if (from_afar) return FromAfar(g, player, ped, now);
  if (craft) Launch(g, player, craft, now);
  if (bot.doing == Doing::kElsewhere) bot.doing = Doing::kNothing;  // clear of them: now the fight
  Dogfight(g, bot, ped, now);
}

// Something that nobody sits in.
void Bombard(const Game& g, uint32_t player, uint32_t thing, uint32_t now) {
  Bot& bot = g_match.bots[player - 1];
  const Vec at = g.Coords(bot.vehicle), there = g.Coords(thing);
  if (IsPlane(g, bot.vehicle)) {
    if (TakesOff(g, bot, now)) return;
    if (bot.doing != Doing::kFighting || now - bot.tasked_at > 9000) {
      const bool vehicle = g.Call(kIsEntityAVehicle, {thing}) != 0;
      g.Call(kTaskPlaneMission, {bot.ped, bot.vehicle, vehicle ? thing : 0u, 0, F(there.x), F(there.y), F(there.z), vehicle ? kAttack : kGo, F(75.0f), F(-1.0f), F(-1.0f), 150, 50});
      bot.doing = Doing::kFighting, bot.tasked_at = now;
    }
  } else {
    const Vec stand = there + Level(at - there) * 115.0f + Vec{0, 0, 38.0f};
    Go(g, player, stand, 24.0f, Whole(HeadingOf(there - stand)), now);
  }
  Trigger(g, bot, thing, now);
}

// Beside an enemy, so that those at the doors have a clear shot.
void Beside(const Game& g, uint32_t player, const Foe& foe, uint32_t manned, uint32_t now) {
  Bot& bot = g_match.bots[player - 1];
  const Vec at = g.Coords(bot.vehicle);
  const float top = at.z - Height(g, bot.vehicle) + 130.0f;  // both want to be the higher one, and there is no end to that
  const float away = Distance(at, foe.at), pace = std::hypot(foe.speed.x, foe.speed.y);
  if (away > 330.0f) {
    Vec behind = foe.at + foe.speed * 2.0f + Vec{0, 0, 12.0f};
    behind.z = std::min(behind.z, top);
    return Go(g, player, behind, 52.0f, -1.0f, now);
  }
  if (pace < 11.0f || pace > 60.0f) {  // it stands, or is too fast to go along with: turn with it
    Vec stand = foe.at + Level(at - foe.at) * 105.0f;
    if (pace > 60.0f) stand = at;
    stand.z = std::min(top, std::max(foe.at.z + 6.0f, top - 95.0f));
    return Go(g, player, stand, 20.0f, Bearing(g, bot.vehicle, manned, at, foe.at), now);
  }
  const Vec way = Level(foe.speed), right{way.y, -way.x, 0};
  const bool on_right = (at - foe.at).x * right.x + (at - foe.at).y * right.y > 0;
  // A gun on the left wants them on the enemy's right.
  const float side = manned & 6u ? (manned & 6u) == 2u ? 1.0f : (manned & 6u) == 4u ? -1.0f : on_right ? 1.0f : -1.0f : 0.0f;
  Vec stand = foe.at + foe.speed * 2.2f + (side != 0.0f ? right * (55.0f * side) : way * -75.0f);
  stand.z = std::min(top, std::max(foe.at.z + 7.0f, top - 100.0f));
  Go(g, player, stand, std::clamp(pace + 0.12f * Distance(at, stand), 16.0f, 58.0f), Whole(HeadingOf(way)), now);
}

// People to take out, and nobody on board who does it: down beside them, and on foot like anybody else.
struct Tally {
  uint32_t rule = kNone, since = 0, asked = 0;
  size_t left = 0;
  bool down = false;
  Vec patch;
};
std::array<Tally, kMaxPlayers> g_tallies;

bool GoesDown(const Mission& m, uint32_t player, const std::vector<Thing>& things, bool manned, uint32_t now) {
  const Game& g = m.g;
  Bot& bot = g_match.bots[player - 1];
  Tally& t = g_tallies[player];
  if (things.empty() || !std::all_of(things.begin(), things.end(), [](const Thing& x) { return x.what == Class::kPerson && x.kind == kDestroy; })) return t = {}, false;
  const uint32_t rule = m.Rule(g_match.side[player]);
  if (t.rule != rule || things.size() < t.left || (!t.down && now - t.asked > 60000)) t = {rule, now, now, things.size(), t.down && t.rule == rule, t.patch};
  t.asked = now;
  // Not with the player beside them, who came to shoot from up here, and not where a wreck would end a heist.
  if (const uint32_t you = PedOf(g, 0); (you && g.Call(kIsPedInVehicle, {you, bot.vehicle, 0})) || (m.Heist() && JobVehicle(m, bot.vehicle) != kNone)) return t.down = false;
  if (!t.down) {
    if (now - t.since < (manned ? 50000u : 15000u)) return false;
    const Vec here = g.Coords(bot.vehicle);
    float least = 1e9f;
    t.down = true, t.patch = here;
    for (const Thing& x : things) {
      const uint32_t in = x.entity ? g.Call(kGetVehiclePedIsIn, {x.entity, 0}) : 0;
      if (!x.entity || (in && Flies(g, in))) continue;
      const Vec foe = g.Coords(x.entity);
      if (const float away = Distance2D(foe, here); away < least) least = away, t.patch = foe + Level(here - foe) * 110.0f, t.patch.z = foe.z;
    }
    REXLOG_INFO("[online] {} goes down to fight on foot: {} are left and nobody hits them from up here", bot.name, things.size());
  }
  if (!FlyTo(m, player, t.patch, 25.0f, true, now)) return true;
  if (bot.doing != Doing::kStopping || now - bot.tasked_at > 5000) g.Call(kTaskLeaveVehicle, {bot.ped, bot.vehicle, 0}), bot.doing = Doing::kStopping, bot.tasked_at = now;
  return true;
}

// Someone who flies for their life throws off the aim of those behind them. The game's own flying does
// not do that for the crew's pilots, so it is said to the pursuers: no missiles, and a poor aim.
std::array<uint32_t, 16> g_eased;  // the pilots who have been told, for this job
size_t g_eased_next = 0;
void ThrowsOff(const Game& g) {
  constexpr uint32_t kDisableVehicleWeapon = 0x82D5B060;
  for (const Foe& f : g_sky.foes) {
    if (std::find(g_eased.begin(), g_eased.end(), f.pilot) != g_eased.end()) continue;
    g_eased[g_eased_next++ % g_eased.size()] = f.pilot;
    g.Call(kSetPedAccuracy, {f.pilot, 4}), g.Call(kSetPedShootRate, {f.pilot, 25});
    for (const uint32_t rocket : {Joaat("vehicle_weapon_plane_rocket"), Joaat("vehicle_weapon_space_rocket")}) g.Call(kDisableVehicleWeapon, {1, rocket, f.craft, f.pilot});
  }
}

// Nothing to shoot with, and somebody after them: low over the ground, never straight on for long,
// and past one of ours who has guns when there is one.
// Where the others are busy on the ground.
bool CrewBelow(const Game& g, uint32_t player, Vec& centre) {
  Vec sum;
  int count = 0;
  for (uint32_t p = 0; p <= g_match.bots.size(); p++) {
    const uint32_t ped = p == player || Enemies(player, p) ? 0 : PedOf(g, p), in = ped && !g.Dead(ped) ? g.Call(kGetVehiclePedIsIn, {ped, 0}) : 0;
    if (ped && !g.Dead(ped) && !(in && Flies(g, in))) sum = sum + g.Coords(ped), count++;
  }
  if (count) centre = sum * (1.0f / float(count));
  return count > 0;
}

// Online every part of a plane goes with the first explosion near it, unless the job says otherwise; and a job that
// gives an aircraft ten times the health leaves its engine and its tank as they are, which go with the third shell.
// Somebody at the controls sees it come and gets out of the way. A bot has to last for as long as the others need:
// with one of them at the controls all of it lasts as long as its health does.
void Lasts(const Game& g, uint32_t vehicle, Flyer& f) {
  constexpr uint32_t kSetPlaneResistToExplosion = 0x82D53BB8, kSetVehicleEngineHealth = 0x82D50A58, kTankHealth = 0x82D50A68, kSetTankHealth = 0x82D50AA8,
                     kSetVehicleCanBreak = 0x82D4FEE0, kSetBrokenPartsDontAffectAiHandling = 0x82D53AF8;
  const int health = int(g.Call(kGetEntityHealth, {vehicle}));
  if (!f.most_health) {  // a rudder shot off sends a computer pilot into the ground, where a person still gets down
    if (IsPlane(g, vehicle)) g.Call(kSetPlaneResistToExplosion, {vehicle, 1});
    g.Call(kSetVehicleCanBreak, {vehicle, 0});
    g.Call(kSetBrokenPartsDontAffectAiHandling, {vehicle, 1});
  }
  f.most_health = std::max(f.most_health, health);
  if (health <= 0) return;
  const float part = 1000.0f * float(health) / float(f.most_health);
  if (AsFloat(g.Call(kGetVehicleEngineHealth, {vehicle})) < part) g.Call(kSetVehicleEngineHealth, {vehicle, F(part)});
  if (AsFloat(g.Call(kTankHealth, {vehicle})) < part) g.Call(kSetTankHealth, {vehicle, F(part)});
}

void Evade(const Game& g, uint32_t player, const Foe* foe, uint32_t now) {
  Bot& bot = g_match.bots[player - 1];
  Flyer& f = g_flyers[player];
  const Vec at = g.Coords(bot.vehicle);
  const bool plane = IsPlane(g, bot.vehicle);
  if (!f.evades_since) f.evades_since = f.said_at = now, f.area = at, f.legs = 0, f.leg_at = 0;
  ThrowsOff(g);
  if (const int health = int(g.Call(kGetEntityHealth, {bot.vehicle})); health != f.health) {
    if (f.health > health + 40) {
      constexpr uint32_t kHasEntityBeenDamagedByWeapon = 0x82D57720, kGetVehiclePetrolTankHealth = 0x82D50A68;
      std::string by;
      for (const char* weapon : {"vehicle_weapon_player_laser", "vehicle_weapon_enemy_laser", "vehicle_weapon_player_lazer", "vehicle_weapon_plane_rocket", "vehicle_weapon_player_bullet", "vehicle_weapon_space_rocket", "vehicle_weapon_rotors",
                                 "weapon_explosion", "weapon_rammed_by_car", "weapon_run_over_by_car", "weapon_airstrike_rocket", "weapon_vehicle_rocket", "weapon_passenger_rocket", "weapon_stinger", "weapon_heli_crash", "weapon_fall"})
        if (g.Call(kHasEntityBeenDamagedByWeapon, {bot.vehicle, Joaat(weapon), 0})) by += fmt::format(" {}", weapon);
      REXLOG_INFO("[online] {} is hit, {} of health instead of {}, engine {:.0f} tank {:.0f}, can fly {}, {:.0f} m above the ground at {:.0f} m/s, the nearest {:.0f} m away, run into something {}, by{}", bot.name, health, f.health,
                  AsFloat(g.Call(kGetVehicleEngineHealth, {bot.vehicle})), AsFloat(g.Call(kGetVehiclePetrolTankHealth, {bot.vehicle})), g.Call(kIsVehicleDriveable, {bot.vehicle, 0}), Height(g, bot.vehicle),
                  AsFloat(g.Call(kGetEntitySpeed, {bot.vehicle})), foe ? Distance(foe->at, at) : -1.0f, g.Call(0x82C9AC20 /* HAS_ENTITY_COLLIDED_WITH_ANYTHING */, {bot.vehicle}), by);
    }
    f.health = health;
  }
  if (now - f.said_at > 15000) {
    f.said_at = now;
    REXLOG_INFO("[online] {} evades for {} s, {:.0f} m above the ground, the nearest {:.0f} m behind, engine {:.0f}, health {}", bot.name, (now - f.evades_since) / 1000, Height(g, bot.vehicle), foe ? Distance(foe->at, at) : -1.0f,
                AsFloat(g.Call(kGetVehicleEngineHealth, {bot.vehicle})), int(g.Call(kGetEntityHealth, {bot.vehicle})));
  }
  if (plane && TakesOff(g, bot, now)) return;
  const float turned = std::fabs(Turned(AsFloat(g.Call(kGetEntityHeading, {bot.vehicle})), HeadingOf(f.leg - at)));
  const bool there = f.leg_at && Distance2D(at, f.leg) < (plane ? 260.0f : 80.0f);
  // Right behind: hard to one side, and not on until he has overshot.
  Vec nose;
  g.Call(kGetEntityForwardVector, {bot.vehicle}, &nose);
  const Vec theirs = foe ? foe->at - at : Vec{};
  const float gap = foe ? Distance(foe->at, at) : 1e9f;
  const bool breaks = plane && gap < 420.0f && nose.x * theirs.x + nose.y * theirs.y < -0.45f * gap && now - f.leg_at > 5000 && Height(g, bot.vehicle) > 45.0f;
  if (!breaks && f.leg_at && !there && now - f.leg_at < (turned < 40.0f ? 9000u : 14000u)) return;
  uint32_t helper = 0;
  float nearest = 7000.0f;
  for (uint32_t p = 0; p <= g_match.bots.size(); p++) {
    const uint32_t ped = p == player || Enemies(player, p) ? 0 : PedOf(g, p), in = ped && !g.Dead(ped) ? g.Call(kGetVehiclePedIsIn, {ped, 0}) : 0;
    if (!in || in == bot.vehicle || !Flies(g, in) || !HasGuns(g.Call(kGetEntityModel, {in})) || g.Call(kGetPedInVehicleSeat, {in, kNone}) != ped) continue;
    if (const float away = Distance(g.Coords(in), at); away < nearest) nearest = away, helper = in;
  }
  // Round about those on the ground: whoever has the guns is needed there as well.
  if (Vec below; CrewBelow(g, player, below) && Distance2D(below, at) < 5000.0f) f.area = below;
  const bool strays = helper && Distance2D(g.Coords(helper), f.area) > 1700.0f && Distance2D(at, f.area) > 1300.0f;
  const float length = plane ? 1100.0f : 420.0f;
  // Of a few ways the one with the lowest hills under it, a turn's width to both sides. What the ground is like
  // where they are now says nothing about the next slope.
  Vec to;
  float over = 1e9f;
  for (int i = 0; i < (plane ? 5 : 3); i++) {
    const float side = (f.legs + uint32_t(i)) % 2 ? 1.0f : -1.0f;
    Vec leg;
    if (breaks) {
      leg = at + Level(nose).Turned(side * (1.35f + 0.3f * float(i / 2))) * 650.0f;
    } else if (strays) {
      leg = at + Level(f.area - at).Turned(side * (0.2f + 0.2f * float(i / 2))) * length;
    } else if (helper && Height(g, helper) > 10.0f) {
      const Vec theirs = g.Coords(helper), way = Level(theirs - at);
      leg = theirs + way * (nearest > 900.0f ? 150.0f : 700.0f) + Vec{way.y, -way.x, 0} * (side * (160.0f + 120.0f * float(i / 2)));
    } else {
      Vec way = foe ? Level(at - foe->at) : Level(f.area - at);
      // Not further and further away: somebody down there needs them soon.
      if (const float out = Distance2D(at, f.area); out > 2200.0f) way = Level(way + Level(f.area - at) * (out > 3200.0f ? 4.0f : 1.6f));
      leg = at + way.Turned(side * Random(0.45f, 0.9f)) * length;
    }
    if (std::fabs(leg.x) > 3900.0f || leg.y > 7600.0f || leg.y < -5200.0f) leg = at + Level(Vec{200.0f, 1800.0f, 0} - at) * length;
    const Vec way = Level(leg - at), beside = Vec{way.y, -way.x, 0} * (plane ? 260.0f : 60.0f), beyond = leg + way * (plane ? 350.0f : 80.0f);
    const float most = std::max({HighestOn(g, at, beyond), HighestOn(g, at + beside, beyond + beside), HighestOn(g, at - beside, beyond - beside)});
    if (most < over) over = most, to = leg;
  }
  f.legs++;
  to.z = std::max(plane ? 44.0f : 28.0f, std::max(over, at.z - Height(g, bot.vehicle)) + (plane ? 55.0f : 34.0f));  // a plane needs room for its turns
  LeaveGround(player);
  f.leg = to, f.leg_at = now, f.asked_at = 0;
  bot.doing = Doing::kElsewhere, bot.tasked_at = now, bot.prey = 0;
  if (plane) g.Call(kControlLandingGear, {bot.vehicle, 1});
  if (plane) g.Call(kTaskPlaneMission, {bot.ped, bot.vehicle, 0, 0, F(to.x), F(to.y), F(to.z), kGo, F(85.0f), F(1.0f), F(-1.0f), uint32_t(int(to.z)), 38});
  else g.Call(kTaskHeliMission, {bot.ped, bot.vehicle, 0, 0, F(to.x), F(to.y), F(to.z), kGo, F(60.0f), F(5.0f), F(-1.0f), uint32_t(int(to.z)), 14, F(-1.0f), 0});
}

// ---- looking after others -----------------------------------------------------------------------

// Above those who are down there, near enough for the guns on board, inside the place they have to
// hold, and never lower than that. False when there is nobody to cover and nothing to hold.
bool Covers(const Mission& m, uint32_t player, uint32_t manned, uint32_t now) {
  const Game& g = m.g;
  const Bot& bot = g_match.bots[player - 1];
  const size_t team = size_t(g_match.side[player]);
  const Vec here = g.Coords(bot.vehicle);
  const Thing& held = g_sky.held[team];
  const bool holds = g_sky.holds[team];
  uint32_t foe = 0;
  float least = holds ? 650.0f : 1500.0f;
  bool guards = false;
  for (const Thing& t : g_things[team]) {
    guards = guards || (t.kind == kProtect && (t.what != Class::kVehicle || t.entity == bot.vehicle));
    if (t.kind != kDestroy || !t.entity || g.Dead(t.entity) || Height(g, t.entity) > 15.0f) continue;
    const float away = Distance2D(t.at, holds ? held.at : here);
    if (away < least) least = away, foe = t.entity;
  }
  if (!foe && holds) Threats(m, held.at, 300.0f, &foe);
  if (!foe && !(guards && holds)) return false;
  if (!foe) {
    Go(g, player, held.at, 25.0f, -1.0f, now);
    return true;
  }
  const Vec there = g.Coords(foe), middle = holds ? held.at : there + Vec{0, 0, 45.0f};
  Vec at = there + Level((holds ? middle : here) - there) * std::min(holds ? Distance2D(middle, there) : 70.0f, 70.0f);
  if (holds && Distance2D(at, middle) > 0.7f * held.radius) at = middle + Level(at - middle) * (0.7f * held.radius);
  at.z = std::max(holds ? middle.z : 0.0f, there.z + 38.0f);
  // Not another way for every step of theirs.
  Flyer& f = g_flyers[player];
  if (f.asked_at && Distance2D(at, f.goal) < 24.0f && std::fabs(at.z - f.goal.z) < 12.0f) at = f.goal;
  Go(g, player, at, 25.0f, Bearing(g, bot.vehicle, manned, at, there), now);
  return true;
}

// A place they have to get away from: out of it, on the side where they will be needed next.
bool FliesOut(const Mission& m, uint32_t player, uint32_t now) {
  const Game& g = m.g;
  const Bot& bot = g_match.bots[player - 1];
  const int team = g_match.side[player];
  for (const Thing& t : g_things[size_t(team)]) {
    if (t.what != Class::kPlace || t.kind != kLeave) continue;
    const Vec here = g.Coords(bot.vehicle);
    if (Distance2D(here, t.at) > t.radius + 60.0f) return false;
    Vec next;
    float radius = 0;
    if (!Meeting(m, team, next) && !GoalOf(m, g_match.side[0], next, radius)) next = here;
    Vec at = Distance2D(next, t.at) > t.radius + 70.0f ? next : t.at + Level(Distance2D(next, t.at) > 30.0f ? next - t.at : here - t.at) * (t.radius + 90.0f);
    at.z = std::max(20.0f, t.at.z) + 55.0f;
    Go(g, player, at, 40.0f, -1.0f, now);
    Say(player, 2, "leaves the place");
    return true;
  }
  return false;
}

// Somebody on the ground whom the job wants gone, for one who has guns: the nearest in sight. Those under
// a roof are not for them; who does not show up for a while is left to the others.
uint32_t GroundFoe(const Mission& m, uint32_t player, bool of_all, float reach, uint32_t now) {
  const Game& g = m.g;
  const Bot& bot = g_match.bots[player - 1];
  Flyer& f = g_flyers[player];
  const Vec here = g.Coords(bot.vehicle);
  uint32_t foe = 0;
  float least = reach;
  for (size_t t = 0; t < 4; t++) {
    if (!of_all && int(t) != g_match.side[player]) continue;
    for (const Thing& th : g_things[t]) {
      if (th.kind != kDestroy || th.what == Class::kPlace || !th.entity || g.Dead(th.entity) || Height(g, th.entity) > 15.0f) continue;
      if (th.entity == f.avoid && !Passed(now, f.avoid_until)) continue;
      if (of_all && (th.what != Class::kPerson || !g.Call(kIsPedInCombat, {th.entity, 0}))) continue;
      const float away = Distance(th.at, here) - (th.entity == bot.prey ? 40.0f : 0.0f);
      if (away < least && away + (Sees(g, bot.vehicle, th.entity) ? 0.0f : 250.0f) < least) least = away + (Sees(g, bot.vehicle, th.entity) ? 0.0f : 250.0f), foe = th.entity;
    }
  }
  if (!foe || Sees(g, bot.vehicle, foe) || Distance(here, g.Coords(foe)) > 300.0f) f.unseen_since = 0;
  else if (!f.unseen_since) f.unseen_since = now;
  else if (now - f.unseen_since > 15000) f.avoid = foe, f.avoid_until = now + 40000, f.unseen_since = 0;
  return foe;
}

// Beside a vehicle of ours: between it and whoever comes near. Down there: circles over it.
bool Guards(const Mission& m, uint32_t player, uint32_t now) {
  const Game& g = m.g;
  Bot& bot = g_match.bots[player - 1];
  Flyer& f = g_flyers[player];
  for (const Thing& t : g_things[size_t(g_match.side[player])]) {
    if (t.kind != kProtect || t.what != Class::kVehicle || !t.entity || g.Dead(t.entity) || t.entity == bot.vehicle) continue;
    const uint32_t driver = g.Call(kGetPedInVehicleSeat, {t.entity, kNone});
    const Vec there = g.Coords(t.entity);
    if (HasGuns(bot.vehicle_model)) {
      // Somebody shoots at it, or those who are to come with it have their hands full.
      uint32_t foe = 0;
      if (!Threats(m, there, 160.0f, &foe) || (foe == f.avoid && !Passed(now, f.avoid_until))) foe = GroundFoe(m, player, true, 3500.0f, now);
      if (foe) {
        Attack(g, player, foe, 0, now);
        Say(player, 3, "helps those on the ground from the air");
        return true;
      }
    }
    const bool up_there = driver && Flies(g, t.entity) && Height(g, t.entity) > 12.0f;
    if (!up_there && IsPlane(g, bot.vehicle)) return false;
    Say(player, 4, "looks after a vehicle of the crew");
    if (up_there) {
      if (bot.doing == Doing::kElsewhere && f.asked_at && f.goal.z == -1.0f && now - f.asked_at < 6000) return true;
      LeaveGround(player);
      f.asked_at = now, f.goal = {0, 0, -1.0f}, f.heading = -1, bot.prey = 0;
      bot.doing = Doing::kElsewhere, bot.tasked_at = now;
      if (IsPlane(g, bot.vehicle)) g.Call(kTaskPlaneMission, {bot.ped, bot.vehicle, 0, 0, F(there.x), F(there.y), F(there.z + 60.0f), kGo, F(70.0f), F(1.0f), F(-1.0f), uint32_t(std::max(80, int(there.z) + 60)), 50});
      else g.Call(kTaskHeliMission, {bot.ped, bot.vehicle, 0, driver, F(there.x), F(there.y), F(there.z), kProtectIt, F(60.0f), F(25.0f), F(-1.0f), 35, 35, F(-1.0f), 0});
      return true;
    }
    const float turn = 0.6283f * float(now / 4000 % 10);
    Go(g, player, there + Vec{std::cos(turn) * 85.0f, std::sin(turn) * 85.0f, 48.0f}, 20.0f, -1.0f, now);
    return true;
  }
  return false;
}

}  // namespace

// Along with an aircraft of the crew; over it as long as it stands.
void FliesBeside(const Mission& m, uint32_t player, uint32_t lead, uint32_t now) {
  const Game& g = m.g;
  Bot& bot = g_match.bots[player - 1];
  Flyer& f = g_flyers[player];
  const Vec there = g.Coords(lead);
  const uint32_t pilot = g.Call(kGetPedInVehicleSeat, {lead, kNone});
  Say(player, 13, "comes along with an aircraft of the crew");
  if (!pilot || Height(g, lead) < 12.0f) {
    const float turn = 0.6283f * float(now / 4000 % 10);
    return Go(g, player, there + Vec{std::cos(turn) * 85.0f, std::sin(turn) * 85.0f, 55.0f}, 20.0f, -1.0f, now);
  }
  if (bot.doing == Doing::kElsewhere && f.asked_at && f.goal.z == -1.0f && now - f.asked_at < 6000) return;
  LeaveGround(player);
  f.asked_at = now, f.goal = {0, 0, -1.0f}, f.heading = -1, bot.prey = 0;
  bot.doing = Doing::kElsewhere, bot.tasked_at = now;
  g.Call(kTaskHeliMission, {bot.ped, bot.vehicle, 0, pilot, F(there.x), F(there.y), F(there.z), kProtectIt, F(62.0f), F(35.0f), F(-1.0f), 45, 35, F(-1.0f), 0});
}

namespace {

// Somebody of the crew comes down there, or has just jumped.
bool UnderParachutes(const Game& g, uint32_t player, const Vec& at, float reach) {
  for (uint32_t p = 0; p <= g_match.bots.size(); p++) {
    const uint32_t ped = p == player ? 0 : PedOf(g, p);
    if (!ped || g.Dead(ped) || g.Call(kGetVehiclePedIsIn, {ped, 0})) continue;
    if (Height(g, ped) > 6.0f && Distance2D(g.Coords(ped), at) < reach + 200.0f) return true;
  }
  return false;
}

// Everybody of theirs meets somewhere on the ground: they come down there, and get out when nobody
// needs the helicopter any more.
bool LandsWithTheTeam(const Mission& m, uint32_t player, uint32_t now) {
  const Game& g = m.g;
  Bot& bot = g_match.bots[player - 1];
  const int team = g_match.side[player];
  for (const Thing& t : g_things[size_t(team)]) {
    if (t.what != Class::kPlace || t.kind != kGet || !g.Global(InFile(t) + 68 + uint32_t(team)) || t.radius > 45.0f || OverGround(g, t.at)) continue;
    static std::array<Vec, kMaxPlayers> patches;
    Vec& patch = patches[player];
    const Vec here = g.Coords(bot.vehicle);
    if (Distance2D(patch, t.at) > 90.0f && (Distance(here, t.at) > 250.0f || !PatchNear(g, bot.vehicle, t.at, here, patch))) patch = {};
    // Not among those who are still coming down under their parachutes: beside them until they stand.
    if (Height(g, bot.vehicle) > 12.0f && UnderParachutes(g, player, t.at, 190.0f)) {
      Vec aside = t.at + Level(here - t.at) * 210.0f;
      aside.z = std::max(t.at.z, 0.0f) + 60.0f;
      Go(g, player, aside, 25.0f, -1.0f, now);
      return true;
    }
    g_flyers[player].asked_at = 0;
    if (!FlyTo(m, player, patch.x || patch.y ? patch : t.at, 12.0f, true, now)) return true;
    const int v = IndexOf(m, bot.vehicle);
    const uint32_t rule = v < 0 ? kNone : m.Get(kLists[2].rule + 5 * uint32_t(v) + uint32_t(team));
    if (rule < Mission::kRules && rule >= m.Rule(team)) return true;  // needs it again: stays at the controls
    REXLOG_INFO("[online] {} gets out where the team meets", bot.name);
    GetOut(g, bot);
    return true;
  }
  return false;
}

// Which of those up there they deal with, or none.
const Foe* ChooseFoe(const Mission& m, uint32_t player, bool delivers) {
  const Game& g = m.g;
  const Bot& bot = g_match.bots[player - 1];
  const uint32_t team = 1u << g_match.side[player], yours = g_match.side[0] >= 0 ? 1u << g_match.side[0] : 0;
  const Vec at = g.Coords(bot.vehicle);
  Vec looked_after;
  bool guards = false;
  for (const Thing& t : g_things[size_t(g_match.side[player])])
    if (t.kind == kProtect && t.what == Class::kVehicle && t.entity && !g.Dead(t.entity)) looked_after = g.Coords(t.entity), guards = true;
  if (const uint32_t lead = WingLead(m, player)) looked_after = g.Coords(lead), guards = true;
  const Foe* best = nullptr;
  float least = 1e9f;
  for (const Foe& f : g_sky.foes) {
    const float away = Distance(f.at, at), from_it = guards ? Distance(f.at, looked_after) : 1e9f;
    const float reach = f.teams & team ? 9000.0f : delivers ? 420.0f : f.teams & yours ? 3500.0f : f.teams ? 2500.0f : 900.0f;
    if (away > reach && from_it > 2500.0f) continue;
    const float cost = std::min(away, from_it + 100.0f) - (f.pilot == bot.prey ? 180.0f : 0.0f);
    if (cost < least) least = cost, best = &f;
  }
  return best;
}

bool Pilots(const Mission& m, uint32_t player, uint32_t vehicle, uint32_t now) {
  const Game& g = m.g;
  Bot& bot = g_match.bots[player - 1];
  Flyer& f = g_flyers[player];
  const int team = g_match.side[player];
  const auto& things = g_things[size_t(team)];
  const bool plane = g.Call(kIsThisModelAPlane, {bot.vehicle_model}) != 0, guns = HasGuns(bot.vehicle_model);
  if (f.rises) return Rises(g, player, now);
  if (f.rule != m.Rule(team)) f.rule = m.Rule(team), f.stay = false;
  const Vec here = g.Coords(vehicle);
  const float height = Height(g, vehicle);
  const bool aloft = height > 8.0f && !Stands(g, vehicle);
  const uint32_t manned = GunsManned(g, vehicle);
  const bool delivers = std::any_of(things.begin(), things.end(), [&](const Thing& t) { return t.what == Class::kVehicle && t.kind == kDeliver && t.entity == vehicle; });

  // Somebody is to come aboard. They go down when the others are there and ask for it, and first make
  // sure that nobody shoots at them there.
  Vec where;
  const Missing missing = WhoIsMissing(m, vehicle, where);
  if (missing == Missing::kNow) {
    if (!f.called_at) f.called_at = now;
    uint32_t threat = 0;
    if (!plane && height > 14.0f && (guns || manned) && now - f.called_at < 30000 && Distance2D(here, where) < 450.0f && Threats(m, where, 85.0f, &threat)) {
      Say(player, 5, "covers those who want to come aboard before going down to them");
      if (guns) return Attack(g, player, threat, 0, now), true;
      const Vec there = g.Coords(threat);
      Vec at = where + Level(where - there) * 25.0f;
      at.z = std::max(where.z, there.z) + 34.0f;
      if (f.asked_at && Distance(at, f.goal) < 25.0f) at = f.goal;
      Go(g, player, at, 25.0f, Bearing(g, vehicle, manned, at, there), now);
      return true;
    }
    return false;
  }
  f.called_at = 0;

  if (!plane && !guns && !delivers && GoesDown(m, player, things, manned, now)) return true;

  // Up there.
  if (const Foe* foe = ChooseFoe(m, player, delivers)) {
    if (aloft && (MustLast(m, vehicle) ? Distance(foe->at, here) < 4000.0f : (delivers || !guns) && Distance(foe->at, here) < 1200.0f)) ThrowsOff(g);  // one missile, and the job is lost
    const bool ours = foe->teams >> team & 1;
    if (guns) {
      if (Rises(g, player, now)) return true;
      if (!plane && height < 14.0f) return Go(g, player, here + Vec{0, 0, 32.0f}, 20.0f, -1.0f, now), true;
      Say(player, 6, "fights in the air");
      Attack(g, player, foe->pilot, foe->craft, now);
      return true;
    }
    if (!plane && manned && (ours || (!delivers && Distance(foe->at, here) < 900.0f))) {
      if (height < 14.0f) return Go(g, player, here + Vec{0, 0, 32.0f}, 20.0f, -1.0f, now), true;
      // Not away from those on the ground, who would be alone and could not be fetched: the enemies come after them.
      constexpr float kLeash = 900.0f;
      if (Vec below; CrewBelow(g, player, below) && Distance2D(here, below) > kLeash && Distance2D(foe->at, below) > Distance2D(here, below) - 150.0f) {
        Say(player, 13, "goes no further from the others");
        Go(g, player, below + Vec{0, 0, 130.0f}, 50.0f, -1.0f, now);
        return true;
      }
      Say(player, 7, "flies beside an enemy for those at the guns");
      Beside(g, player, *foe, manned, now);
      return true;
    }
    const float away = Distance(foe->at, here);
    if ((ours || (away < 700.0f && !delivers && things.empty())) && (aloft || (plane && ours))) {
      Say(player, 8, "has nothing to shoot with and evades");
      Evade(g, player, foe, now);
      return true;
    }
  }
  if (f.evades_since) {
    REXLOG_INFO("[online] {} has got rid of the pursuers after {} s", bot.name, (now - f.evades_since) / 1000);
    f.evades_since = 0, f.leg_at = 0, f.asked_at = 0;
  }
  // The deck of a ship: the way from there begins straight up.
  if (bot.vehicle_model == kHydra && !aloft)
    if (const Drop drop = DropOf(m, team); delivers && drop.any && Distance2D(drop.at, here) > 300.0f && Rises(g, player, now)) return true;

  if (FliesOut(m, player, now)) return true;
  if (Guards(m, player, now)) return true;
  const auto attacks = [&](float reach) {
    const uint32_t foe = GroundFoe(m, player, false, reach, now);
    if (!foe) return false;
    if (!plane && height < 14.0f) return Go(g, player, here + Vec{0, 0, 32.0f}, 20.0f, -1.0f, now), true;
    Say(player, 10, "attacks from the air");
    const uint32_t driver = g.Call(kIsEntityAVehicle, {foe}) ? g.Call(kGetPedInVehicleSeat, {foe, kNone}) : 0;
    const bool person = g.Call(0x82C9B568 /* IS_ENTITY_A_PED */, {foe}) != 0;
    if (person || (driver && !g.Dead(driver))) Attack(g, player, person ? foe : driver, 0, now);
    else Bombard(g, player, foe, now);
    return true;
  };
  if (plane) return guns && aloft && attacks(5000.0f);
  for (const Thing& t : things)
    if (t.what == Class::kPlace && t.kind == kHold) {
      Say(player, 9, "stays where the team has to hold out");
      if (!Covers(m, player, manned, now)) Go(g, player, t.at, 25.0f, -1.0f, now);
      return true;
    }
  if (guns && attacks(3000.0f)) return true;
  if (!delivers && (aloft || manned) && Covers(m, player, manned, now)) return Say(player, 11, "covers the others from the air"), true;
  if (LandsWithTheTeam(m, player, now)) return true;

  // Nothing down there is for them yet: a safe height, near where the others will come out, until they
  // are called.
  const bool stands_by = !things.empty() && std::all_of(things.begin(), things.end(), [](const Thing& t) { return t.kind == kProtect || t.kind == kDestroy; });
  if (aloft && (missing == Missing::kLater || stands_by)) {
    Vec at;
    if (!stands_by && Meeting(m, team, at)) at = at + Vec{0, 0, 62.0f}, f.stays = at, f.stay = true;
    if (!f.stay) f.stays = here, f.stays.z = std::max(here.z, here.z - height + 55.0f), f.stay = true;
    Say(player, 12, "stays up there until somebody needs them");
    uint32_t threat = 0;
    const bool shot_at = manned && !stands_by && Threats(m, f.stays, 260.0f, &threat);
    Go(g, player, f.stays, 25.0f, shot_at ? Bearing(g, vehicle, manned, f.stays, g.Coords(threat)) : -1.0f, now);
    return true;
  }
  f.stay = false;
  return false;
}

}  // namespace

bool AirAct(const Mission& m, uint32_t player, uint32_t vehicle, uint32_t now) {
  const Game& g = m.g;
  Bot& bot = g_match.bots[player - 1];
  Flyer& f = g_flyers[player];
  if (vehicle && f.vehicle == vehicle && AtTheControls(g, bot, vehicle)) Lasts(g, vehicle, f);
  if (!vehicle || g_match.side[player] < 0 || g_match.side[player] > 3 || !Flies(g, vehicle) || !AtTheControls(g, bot, vehicle) || !g.Call(kIsVehicleDriveable, {vehicle, 0})) {
    if (f.vehicle) f = {};
    return false;
  }
  if (f.vehicle != vehicle) f = {}, f.vehicle = vehicle;
  if (bot.vehicle != vehicle) bot.vehicle = vehicle, bot.vehicle_model = g.Call(kGetEntityModel, {vehicle}), bot.doing = Doing::kNothing;
  bot.lent = true;
  LookUp(m, now);
  KeepsApart(g, player);
  const bool busy = Pilots(m, player, vehicle, now);
  if (busy) f.hunts_at = 0;
  const bool hunted = f.hunts_at && now - f.hunts_at > 1000;  // and nobody sends them after it any more
  if (hunted) f.hunts_at = 0;
  if (!busy && (f.busy || hunted)) {  // whoever sends them on finds them as if they had never been told anything
    LeaveGround(player);
    bot.doing = Doing::kNothing, bot.prey = 0;
    f.asked_at = 0, f.doing = 0;
  }
  f.busy = busy;
  return busy;
}

// ---- the other seats ----------------------------------------------------------------------------

namespace {

// Someone in a seat that is not the driver's. The game's own people aim and fire such guns, and their
// own from a window, once they are told whom to fight. When that comes to nothing they are told more
// plainly, then the gun is fired for them, and in the end the rounds are made here; that says so.
struct Gunner {
  uint32_t vehicle = 0, target = 0, chosen_at = 0, asked_at = 0;
  uint32_t bears = 0, looked_at = 0;  // how long the target has been in their sights, without a result
  uint32_t weapon = 0;                // of the seat; 0 = they only have their own
  uint32_t burst_end = 0, burst_at = 0, blind_until = 0, seat = kNone;
  int step = 0, rounds = 0, health = 0;
  uint32_t leaves_at = 0, passed_over = 0, passed_until = 0;
  bool fights = false, told = false, silent = false;
};
std::array<Gunner, kMaxPlayers> g_gunners;

uint32_t SeatOf(const Game& g, uint32_t vehicle, uint32_t ped) {
  const uint32_t seats = std::min(15u, g.Call(kGetVehicleMaxNumberOfPassengers, {vehicle}));
  for (uint32_t s = 0; s < seats; s++)
    if (g.Call(kGetPedInVehicleSeat, {vehicle, s}) == ped) return s;
  return kNone;
}

bool IsGunSeat(const Game& g, uint32_t vehicle, uint32_t seat) {
  if (g.Call(kIsTurretSeat, {vehicle, seat})) return true;
  return seat == 0 && g.Call(kGetEntityModel, {vehicle}) == kValkyrie;  // the gun in the nose is not one that people stand at
}

uint32_t WeaponOfSeat(const Game& g, uint32_t ped) {
  wr(g.base, g.Scratch(), 0);
  return g.Call(kGetVehicleWeapon, {ped, g.Scratch()}) ? rd(g.base, g.Scratch()) : 0;
}

// Can the seat's gun, or a window on that side, be turned to there? Only aircraft have sides.
bool Bears(const Game& g, uint32_t vehicle, uint32_t seat, const Vec& there) {
  if (!Flies(g, vehicle)) return true;
  const Vec at = g.Coords(vehicle);
  const float heading = AsFloat(g.Call(kGetEntityHeading, {vehicle})), to = HeadingOf(there - at);
  const bool nose = seat == 0 && g.Call(kGetEntityModel, {vehicle}) == kValkyrie;
  return std::fabs(Turned(heading + (nose ? 0.0f : seat % 2 ? 90.0f : -90.0f), to)) < (nose ? 110.0f : 82.0f);
}

// Whom they shoot at: those the job wants gone, their own first, then whoever fights with the crew.
// As long as it is quiet nobody on the ground hears a shot from the ground.
uint32_t GunTarget(const Mission& m, uint32_t player, uint32_t vehicle, uint32_t seat, float reach, bool fight, uint32_t now) {
  const Game& g = m.g;
  const Vec at = g.Coords(vehicle);
  const bool aloft = Height(g, vehicle) > 20.0f;
  std::vector<std::pair<float, uint32_t>> all;
  const auto add = [&](uint32_t ped, float extra) {
    if (!ped || g.Dead(ped) || PlayerBehind(g, ped) >= 0) return;
    const Vec there = g.Coords(ped);
    const float away = Distance(there, at);
    if (const Gunner& own = g_gunners[player]; ped == own.passed_over && !Passed(now, own.passed_until)) extra += 400.0f;
    if (away > reach || std::any_of(all.begin(), all.end(), [&](const auto& a) { return a.second == ped; })) return;
    all.push_back({away + extra + (Bears(g, vehicle, seat, there) ? 0.0f : 300.0f) - (ped == g_gunners[player].target ? 25.0f : 0.0f), ped});
  };
  for (const Foe& f : g_sky.foes)
    if (f.teams || fight || aloft) add(f.pilot, f.teams ? 0.0f : 40.0f);
  if (const int team = g_match.side[player]; AlarmRuns(m, team))  // those who have noticed the crew before all others, whether they fight or run
    for (uint32_t p = 0; p < std::min(60u, m.Get(kLists[1].count)); p++)
      if (HasNoticed(m, team, p)) add(m.Thing(m.Get(kLists[1].net + p)), -60.0f);
  // Whoever drives off with what the crew is after, quiet or not: they are here to stop him.
  for (uint32_t v = 0; v < 30; v++)
    if (const uint32_t car = m.Vehicle(v); car && g.Exists(car) && !Flies(g, car) && (AfterIt(m, v, g_match.side[player]) || AfterIt(m, v, g_match.side[0])))
      if (const uint32_t driver = g.Call(kGetPedInVehicleSeat, {car, kNone}); driver && IsHostile(g, driver)) add(driver, 10.0f);
  if (fight || aloft)
    for (const int t : {g_match.side[player], g_match.side[0]})
      for (const Thing& th : g_things[size_t(std::clamp(t, 0, 3))])
        if (th.kind == kDestroy && th.entity) {
          if (th.what == Class::kPerson) add(th.entity, 10.0f);
          if (th.what == Class::kVehicle && !Flies(g, th.entity)) add(g.Call(kGetPedInVehicleSeat, {th.entity, kNone}), 10.0f);
        }
  if (fight)
    for (uint32_t p = 0; p < std::min(60u, m.Get(kLists[1].count)); p++)
      if (const uint32_t ped = m.Thing(m.Get(kLists[1].net + p)); ped && !g.Dead(ped) && g.Call(kIsPedInCombat, {ped, 0}) && IsHostile(g, ped)) add(ped, 40.0f);
  std::sort(all.begin(), all.end());
  for (size_t i = 0; i < std::min<size_t>(all.size(), 6); i++)
    if (Sees(g, vehicle, all[i].second)) return all[i].second;
  return 0;
}

void AskToShoot(const Game& g, Bot& bot, Gunner& gun, uint32_t vehicle, float reach) {
  for (const uint32_t attribute : {1u, 2u, 52u, 53u}) g.Call(kSetPedCombatAttributes, {bot.ped, attribute, 1});  // from vehicles, with their guns
  g.Call(kSetPedCombatAttributes, {bot.ped, 3, 0});  // and stays in it
  g.Call(kSetPedSeeingRange, {bot.ped, F(std::max(150.0f, 1.2f * reach))});
  LoadLive(g, bot, gun.target);
  if (gun.step == 0) g.Call(kTaskCombatPed, {bot.ped, gun.target, 0, 16});
  else if (gun.weapon) g.Call(kTaskVehicleShootAtPed, {bot.ped, gun.target, F(20.0f)});
  else g.Call(kTaskDriveBy, {bot.ped, gun.target, 0, 0, 0, 0, F(reach), uint32_t(25 + 50 * bot.skill), 0, kInBursts});
}

// The rounds of a gun that is manned but does nothing, out of its barrel and as good as they aim.
void FireFor(const Game& g, Bot& bot, Gunner& gun, uint32_t vehicle, uint32_t now) {
  if (Passed(now, gun.burst_end)) {
    if (!Passed(now, gun.burst_at)) return;
    gun.burst_end = now + uint32_t(700 + 900 * bot.skill), gun.burst_at = gun.burst_end + uint32_t(Random(500.0f, 1500.0f));
  }
  const Vec there = g.Coords(gun.target);
  if (gun.step == 2) {
    g.Call(kFireVehicleWeapon, {bot.ped, gun.target, F(there.x), F(there.y), F(there.z)});
    return;
  }
  const Vec at = g.Coords(bot.ped);
  const float away = std::max(1.0f, Distance(there, at)), spread = 0.6f + away * (0.008f + 0.022f * (1.0f - bot.skill));
  const Vec from = at + (there - at) * (std::min(2.2f, 0.5f * away) / away) + Vec{0, 0, 0.35f};
  for (int i = 0; i < 2; i++) {
    const Vec to = there + Vec{Random(-spread, spread), Random(-spread, spread), Random(-spread, spread) * 0.4f};
    g.Call(kShootBullet, {F(from.x), F(from.y), F(from.z), F(to.x), F(to.y), F(to.z), 35, 1, gun.weapon, bot.ped, 1, 0, F(-1.0f), vehicle});
  }
}

}  // namespace

uint32_t GunSeat(const Game& g, uint32_t vehicle) {
  if (!vehicle) return kNone;
  const uint32_t seats = std::min(15u, g.Call(kGetVehicleMaxNumberOfPassengers, {vehicle}));
  uint32_t nose = kNone;
  for (uint32_t s = 0; s < seats; s++) {
    if (!g.Call(kIsVehicleSeatFree, {vehicle, s}) || !IsGunSeat(g, vehicle, s)) continue;
    // Those at the doors first: they cover both sides.
    if (s == 0 && Flies(g, vehicle)) nose = 0;
    else return s;
  }
  return nose;
}

bool GunnerAct(const Mission& m, uint32_t player, uint32_t vehicle, uint32_t now) {
  const Game& g = m.g;
  Bot& bot = g_match.bots[player - 1];
  Gunner& gun = g_gunners[player];
  const auto rest = [&] {
    if (gun.fights) {
      g.Call(kClearPedTasks, {bot.ped});
      bot.doing = Doing::kNothing, bot.prey = 0;
    }
    gun.fights = false, gun.target = 0;
    return false;
  };
  if (!vehicle || !g.Call(kIsPedInVehicle, {bot.ped, vehicle, 0}) || AtTheControls(g, bot, vehicle)) {
    gun = {};
    return false;
  }
  if (gun.vehicle != vehicle) {
    gun = {}, gun.vehicle = vehicle, gun.seat = SeatOf(g, vehicle, bot.ped);
    if (gun.seat == kNone) {  // still at the door
      gun.vehicle = 0;
      return false;
    }
    const bool mounted = IsGunSeat(g, vehicle, gun.seat);
    gun.weapon = mounted ? WeaponOfSeat(g, bot.ped) : 0;
    if (!gun.weapon) {  // something that can be fired out of a window
      g.Call(kGiveWeaponToPed, {bot.ped, Joaat("weapon_microsmg"), 9999, 0, 1});
      g.Call(kSetPedInfiniteAmmo, {bot.ped, 1, Joaat("weapon_microsmg")});
      g.Call(kSetCurrentPedWeapon, {bot.ped, Joaat("weapon_microsmg"), 1});
    }
    REXLOG_INFO("[online] {} sits in seat {} of {:X}: {} (weapon {:X})", bot.name, gun.seat, g.Call(kGetEntityModel, {vehicle}), mounted ? "at a gun" : "a window", gun.weapon);
  }
  if (gun.leaves_at && now - gun.leaves_at < 5000) return true;
  LookUp(m, now);
  const bool fight = g_match.fight_until && int32_t(g_match.fight_until - now) > 0, aloft = Height(g, vehicle) > 20.0f;
  const float reach = gun.weapon ? aloft ? 420.0f : 230.0f : aloft ? 160.0f : 110.0f;
  const uint32_t passed = std::min(500u, gun.looked_at ? now - gun.looked_at : 0u);
  gun.looked_at = now;
  if (!gun.weapon && !Passed(now, gun.blind_until)) return rest();
  if (!gun.target || now - gun.chosen_at > 2200 || !g.Exists(gun.target) || g.Dead(gun.target)) {
    const uint32_t target = GunTarget(m, player, vehicle, gun.seat, reach, fight, now);
    if (target != gun.target) {
      gun.asked_at = 0, gun.bears = 0, gun.health = target ? int(g.Call(kGetEntityHealth, {target})) : 0;
      if (gun.step > 1 && !gun.silent) gun.step = 1;  // it fired: perhaps this one is easier to hit
      gun.target = target;
    }
    gun.chosen_at = now;
  }
  if (!gun.target) {
    // The police and others who are not the job's: the game knows them.
    if (!fight) return rest();
    if (bot.doing != Doing::kFighting || (now - bot.tasked_at > 5000 && !g.Call(kIsPedInCombat, {bot.ped, 0}))) {
      g.Call(kSetPedCombatAttributes, {bot.ped, 3, 0});
      g.Call(kTaskCombatHatedTargets, {bot.ped, F(reach), 0});
      bot.doing = Doing::kFighting, bot.tasked_at = now;
    }
    gun.fights = true;
    return true;
  }
  if (!gun.asked_at || now - gun.asked_at > 7000 || bot.doing != Doing::kFighting) {
    AskToShoot(g, bot, gun, vehicle, reach);
    gun.asked_at = now, gun.fights = true;
    bot.doing = Doing::kFighting, bot.tasked_at = now, bot.prey = gun.target;
  }
  // Does anything come of it?
  const uint32_t craft = g.Call(kGetVehiclePedIsIn, {gun.target, 0});
  const int health = int(g.Call(kGetEntityHealth, {gun.target})) + (craft ? int(g.Call(kGetEntityHealth, {craft})) : 0);
  const Vec there = g.Coords(gun.target);
  if (!Bears(g, vehicle, gun.seat, there) || !Sees(g, vehicle, gun.target)) return true;
  if (health < gun.health - 4 && gun.step < 3) {
    if (!gun.told) {
      gun.told = true;
      REXLOG_INFO("[online] {} hits from seat {} (step {})", bot.name, gun.seat, gun.step);
    }
    gun.bears = 0;
  }
  gun.health = health;
  gun.bears += passed;
  const bool shoots = g.Call(kIsPedShooting, {bot.ped}) != 0;
  if (shoots && gun.step < 3) gun.rounds++;
  // Those who fire get more time to hit than those who do nothing.
  // Once it is known that the gun works at its own trigger (step 2), this target is only hard to hit: another one then.
  const uint32_t patience = gun.step == 2 ? 20000u : gun.rounds > 3 ? 11000u : 4500u;
  if (gun.step == 2 && gun.told && gun.bears > patience) gun.bears = 0, gun.passed_over = gun.target, gun.passed_until = now + 15000, gun.target = 0;
  if (!gun.target) return true;
  if (gun.bears > patience && gun.step < 3) {
    gun.bears = 0, gun.asked_at = 0, gun.step++;
    gun.silent = gun.rounds <= 3;
    if (!gun.weapon && gun.step == 2) {  // no way to shoot from this seat
      REXLOG_INFO("[online] {} cannot shoot from seat {}", bot.name, gun.seat);
      gun.step = 0, gun.blind_until = now + 20000;
      // An aircraft over a car that stands: out, and at it from the ground (AirDestroy).
      if (craft && Flies(g, craft) && !Flies(g, vehicle) && AsFloat(g.Call(kGetEntitySpeed, {vehicle})) < 3.0f) {
        g.Call(kTaskLeaveVehicle, {bot.ped, vehicle, 0});
        gun.leaves_at = now, gun.fights = false, bot.doing = Doing::kNothing;
        return true;
      }
      return rest();
    }
    if (gun.step == 3) REXLOG_WARN("[online] HELPED: the gun of {} in seat {} {}, its rounds are made for it", bot.name, gun.seat, gun.rounds > 3 ? "hits nothing" : "is silent");
    gun.rounds = 0;
  }
  if (gun.weapon && gun.step >= 2) FireFor(g, bot, gun, vehicle, now);
  return true;
}

// ---- from the ground ----------------------------------------------------------------------------

namespace {

struct Shooter {
  uint32_t craft = 0, shot_at = 0, seen_at = 0, left_at = 0, shots = 0, since = 0;
  uint32_t picked_at = 0, harmed_at = 0, burst_at = 0;  // when they chose it; when it was last hit by anybody; their next made rounds
  float whole = 0;
  bool told = false;
};
std::array<Shooter, kMaxPlayers> g_shooters;

// On foot or in a car, at an aircraft: rockets that follow it, and between them what they carry.
bool FromTheGround(const Mission& m, uint32_t player, uint32_t craft, uint32_t now) {
  constexpr uint32_t kHoming = 0x63AB0442, kRockets = 0xB1CA77B1, kGetVehiclePetrolTankHealth = 0x82D50A68;
  const Game& g = m.g;
  Bot& bot = g_match.bots[player - 1];
  Shooter& s = g_shooters[player];
  // Several of them up there, and asked about one after the other: first the one they have begun with, as long as they see it.
  constexpr uint32_t kSticks = 6000;
  if (s.craft && s.craft != craft && now - std::max(s.picked_at, s.seen_at) < kSticks && g.Exists(s.craft) && !g.Dead(s.craft) && Height(g, s.craft) > 8.0f && Distance(g.Coords(bot.ped), g.Coords(s.craft)) < 260.0f)
    if (const uint32_t pilot = g.Call(kGetPedInVehicleSeat, {s.craft, kNone}); pilot && !g.Dead(pilot)) craft = s.craft;
  // Too far off for anything they carry, and not theirs to go after: whatever is nearer.
  if (g_match.side[player] == g_match.side[0] && Distance(g.Coords(bot.ped), g.Coords(craft)) > 300.0f) return false;
  if (s.craft != craft) {
    s = {}, s.craft = craft, s.picked_at = now;
    REXLOG_INFO("[online] {} shoots at an aircraft from the ground, {:.0f} m away", bot.name, Distance(g.Coords(bot.ped), g.Coords(craft)));
  }
  const uint32_t in = g.Call(kGetVehiclePedIsIn, {bot.ped, 0});
  const Vec at = g.Coords(bot.ped), there = g.Coords(craft);
  const float away = Distance(at, there);
  // Not away from the player for it, when they are together.
  const bool with_you = g_match.side[player] == g_match.side[0];
  if (with_you && Distance(at, g.Coords(PedOf(g, 0))) > 220.0f) return false;
  if (in) {
    if (!AtTheControls(g, bot, in)) return GunnerAct(m, player, in, now);
    if (away > 170.0f) {
      if (with_you) return false;
      GoTo(m, player, {there.x, there.y, at.z}, now);
      return true;
    }
    if (bot.vehicle != in) bot.vehicle = in, bot.vehicle_model = g.Call(kGetEntityModel, {in});
    if (!Halt(g, bot, now)) return true;
    if (now - s.left_at > 4000) g.Call(kTaskLeaveVehicle, {bot.ped, in, 256}), s.left_at = now;
    return true;
  }
  const bool sees = away < 260.0f && Sees(g, bot.ped, craft);
  if (sees) s.seen_at = now;
  if (!sees || !s.since) s.since = std::max(now, 1u);
  if (Jammed(g, bot, s.since, now)) g.Call(kClearPedTasksImmediately, {bot.ped}), s.shot_at = 0;
  const float whole = AsFloat(g.Call(kGetVehicleEngineHealth, {craft})) + AsFloat(g.Call(kGetVehiclePetrolTankHealth, {craft})) + float(int32_t(g.Call(kGetEntityHealth, {craft})));
  if (!s.harmed_at || whole < s.whole - 3.0f) s.harmed_at = std::max(now, 1u);
  s.whole = whole;
  const uint32_t in_vain = now - s.harmed_at;
  // High up or far off, where nothing they carry gets to: below it, and at it again from there.
  if (sees && s.shots > 1 && in_vain > 12000 && in_vain % 24000 > 12000 && away > 135.0f && Distance2D(at, there) > 40.0f) {
    s.shot_at = 0, s.since = now;
    GoTo(m, player, {there.x, there.y, at.z}, now);
    return true;
  }
  if (sees && in_vain > 45000 && Passed(now, s.burst_at)) {
    if (!s.told) REXLOG_WARN("[online] {} HELPED: nothing they fire gets up to the aircraft, {:.0f} m away, its rounds are made for it", bot.name, away);
    s.told = true, s.burst_at = now + uint32_t(Random(120.0f, 700.0f));
    const float spread = 0.6f + away * (0.006f + 0.016f * (1.0f - bot.skill));
    const Vec from = at + (there - at) * (1.5f / std::max(away, 1.0f)) + Vec{0, 0, 0.5f}, to = there + Vec{Random(-spread, spread), Random(-spread, spread), Random(-spread, spread) * 0.4f};
    g.Call(kShootSingleBullet, {F(from.x), F(from.y), F(from.z), F(to.x), F(to.y), F(to.z), 60, 1, bot.weapon, bot.ped, 1, 0, F(-1.0f)});
  }
  if (s.shot_at && now - s.shot_at < 4600 && (sees || now - s.seen_at < 1500)) return true;
  if (!sees) {
    if (with_you && away > 200.0f) return false;
    if (now - s.seen_at > 2500) GoTo(m, player, {there.x, there.y, at.z}, now);
    return true;
  }
  const bool safe = away > 25.0f && !FriendAt(g, player, there, 20.0f);
  const bool homes = safe && s.shots % 3 != 2 && g.Call(kIsWeaponValid, {kHoming});
  const bool rocket = homes || (safe && s.shots % 3 != 2 && away < 130.0f);
  const uint32_t with = homes ? kHoming : rocket ? kRockets : bot.weapon;
  if (rocket) g.Call(kGiveWeaponToPed, {bot.ped, with, 10, 0, 1});
  g.Call(kSetCurrentPedWeapon, {bot.ped, with, 1});
  g.Call(kTaskShootAtEntity, {bot.ped, craft, 4500, kInBursts});
  s.shot_at = now, s.shots++;
  bot.doing = Doing::kFighting, bot.tasked_at = now;
  return true;
}

}  // namespace

// An aircraft with gunmen that circles over them: nobody lives long under it, wanted down by the job or not. Two at a time
// look after it, the others go on with their work.
bool ClearsSky(const Mission& m, uint32_t player, uint32_t now) {
  constexpr float kNear = 130.0f;
  constexpr uint32_t kFirst = 5000;
  struct Over {
    uint32_t craft = 0, since = 0, seen = 0;
  };
  static std::array<Over, kMaxPlayers> overs;
  const Game& g = m.g;
  const Bot& bot = g_match.bots[player - 1];
  Over& o = overs[player];
  if (!bot.ped || g.Dead(bot.ped) || g.Call(kGetVehiclePedIsIn, {bot.ped, 0}) || Swims(g, bot.ped) || g.Call(kGetInteriorFromEntity, {bot.ped})) return false;
  LookUp(m, now);
  const Vec at = g.Coords(bot.ped);
  uint32_t craft = 0;
  float least = kNear;
  for (const Foe& f : g_sky.foes)
    if (const float away = Distance(f.at, at); !f.teams && !f.wrecked_at && away < least + (f.craft == o.craft ? 40.0f : 0.0f) && f.at.z - at.z > 8.0f) least = away, craft = f.craft;
  if (!craft) return false;
  if (o.craft != craft || now - o.seen > 6000) o = {craft, now, now};
  o.seen = now;
  if (now - o.since < kFirst) return false;
  int others = 0;
  for (uint32_t p = 1; p <= g_match.bots.size(); p++)
    if (p != player && g_shooters[p].craft == craft && g_shooters[p].shot_at && now - g_shooters[p].shot_at < 9000) others++;
  return others < 2 && FromTheGround(m, player, craft, now);
}

// Without a target: whatever the job wants down that is up there, near them.
bool AirDestroy(const Mission& m, uint32_t player, uint32_t target, uint32_t now) {
  const Game& g = m.g;
  Bot& bot = g_match.bots[player - 1];
  LookUp(m, now);
  const uint32_t in = g.Call(kGetVehiclePedIsIn, {bot.ped, 0});
  const bool flies = in && Flies(g, in) && AtTheControls(g, bot, in);
  if (!target) {
    float least = flies ? 9000.0f : 300.0f;
    const Vec at = g.Coords(bot.ped);
    for (const Foe& f : g_sky.foes)
      if (const float away = Distance(f.at, at); f.teams && away < least) least = away, target = f.craft;
  }
  if (!target || !g.Exists(target) || g.Dead(target)) return false;
  const uint32_t craft = g.Call(kIsEntityAVehicle, {target}) ? target : g.Call(kGetVehiclePedIsIn, {target, 0});
  const uint32_t pilot = craft ? g.Call(kGetPedInVehicleSeat, {craft, kNone}) : target;
  const bool up_there = craft && Flies(g, craft) && pilot && !g.Dead(pilot) && Height(g, craft) > 8.0f;
  if (flies) {
    if (AirAct(m, player, in, now)) return true;  // knows better who comes first
    if (!HasGuns(g.Call(kGetEntityModel, {in}))) {
      if (!up_there || Height(g, in) < 8.0f) return false;
      Foe behind;  // nothing to shoot with: away from it, never after it
      behind.craft = craft, behind.pilot = pilot, behind.at = g.Coords(craft);
      Evade(g, player, &behind, now);
      return true;
    }
    if (Rises(g, player, now)) return true;
    if (!IsPlane(g, in) && Height(g, in) < 14.0f) return Go(g, player, g.Coords(in) + Vec{0, 0, 32.0f}, 20.0f, -1.0f, now), true;
    if (pilot && !g.Dead(pilot)) Attack(g, player, pilot, up_there ? craft : 0, now);
    else Bombard(g, player, target, now);
    g_flyers[player].hunts_at = now;
    return true;
  }
  if (!up_there) return false;
  return FromTheGround(m, player, craft, now);
}

bool FightsOnFoot(const Mission& m, uint32_t player) { return g_tallies[player].down && g_tallies[player].rule == m.Rule(g_match.side[player]); }

void ForgetAir(uint32_t player) { g_tallies[player] = {}, g_flyers[player] = {}, g_gunners[player] = {}, g_shooters[player] = {}; }
void ForgetAir() { g_tallies = {}, g_sky = {}, g_flyers = {}, g_gunners = {}, g_shooters = {}, g_eased = {}, g_eased_next = 0; }

}  // namespace gtav::online::bots
