// gtav - computer players in races (fm_race_controler); see online_bots.cpp.
//
// S4320 is what the host decides (state S4536, flags S4534), S5414 the array of participants, 125
// words each.
//
// They drive, ride, sail and fly the whole course by themselves, however far from the player: the roads
// of the whole map are loaded, and the ground is asked for around each of them. On land they follow the
// roads, or go straight where the course leaves them; boats go straight; aircraft fly at a point behind
// the ring, and a plane that comes out beside it goes round again. A checkpoint counts only when they
// were as near to it as the job wants the player to be.
//
// Who is stuck, wrecked or has missed one is put back at the last checkpoint, as the job does it with
// the player who asks for it, and it costs them the same time. From there they follow the line of
// somebody who got through that stretch without it. When that has led nowhere three times on one stretch,
// they are put at the checkpoint itself: once for each, and the log says HELPED.

#include "online_bots_race.h"

namespace gtav::online::bots {

using namespace race;

void KeepWorld(const Game& g, uint32_t now);  // online_bots_world.cpp

namespace race {  // online_bots_race_items.cpp
bool PickupAhead(const Race& r, uint32_t player, const Vec& at, float reach, uint32_t now, Vec& where);
void TendItems(const Race& r, uint32_t now);
}  // namespace race

namespace {

// How long the job takes to put the player back: the button is held for 2.5 s; a wreck is seen for
// 3 s and faded out for 1.5; and then it is a moment before they can go.
constexpr uint32_t kHolds = 2500, kWrecked = 3000, kFades = 1500, kUntilGo = 1200;

enum Why { kOverMany, kNoGround, kMissed, kStuck, kWhys };
constexpr const char* kWhyText[] = {"", "the ground does not come", "does not get through it", "stuck again and again"};

struct Mark {
  Vec at;
  float speed = 0;
};
struct Runner {
  int restarts = 0, misses = 0;     // on the way to this checkpoint
  bool helped = false;              // has been put at this one
  Why why = kStuck;                 // they have asked to be put back
  uint32_t back_at = 0, go_at = 0;  // when that happens, and when they may go
  uint32_t rest_until = 0;          // stands still: too little ground can be loaded
  bool outbound = false;            // have missed it and are not on the way back yet: how far they have come
  float peak = 0;
  bool round = false;               // in a plane: on and away first, to turn round to the ring
  bool fetches = false;             // on the way over something that lies ahead
  Vec fetch;
  uint32_t fetch_at = 0, looked_at = 0;
  uint32_t waits_since = 0;         // for the ground
  float told = 0;                   // how fast
  uint32_t told_at = 0;
  bool shot = false, gone = false;  // by somebody else; out of sight after the race
  Vec was;                          // a frame ago
  float alone = 0, led = 0;         // seconds by themselves, and after having been put at a checkpoint
  int led_through = 0;              // checkpoints
  std::vector<Mark> trail;          // where they have been since the last checkpoint
  bool follows = false;             // somebody's line to this checkpoint, from this point of it
  size_t point = 0, sent = 0;
};
struct {
  std::array<Runner, kMaxPlayers> runners;
  std::array<uint8_t, 70> hard{};   // in the air: how often somebody did not get through a ring
  std::array<std::vector<Mark>, 70> lines;  // to each checkpoint: of the first who was not put back on the way
  std::array<int, kWhys> helped{};
  uint32_t late_since = 0, told_at = 0;
} g_field;

void Hard(uint32_t ring) {
  if (uint8_t& times = g_field.hard[ring % 70]; times < 200) times++;
}

uint32_t NumberOf(const Bot& bot) { return uint32_t(&bot - g_match.bots.data()) + 1; }

// The game's own vehicles of each class (S4474), in the game's order: the job file leaves some out by
// their number.
const std::vector<const char*>& ClassVehicles(const Race& r) {
  static const std::vector<const char*> land[] = {
      {"blista", "dilettante", "issi2", "prairie"},
      {"asea", "asterope", "fugitive", "premier", "primo", "schafter2", "stanier", "superd", "surge", "tailgater", "washington"},
      {"baller", "baller2", "bjxl", "cavalcade2", "crusader", "dubsta", "granger", "gresley", "landstalker", "mesa", "pranger", "radi", "seminole",
       "serrano"},
      {"cogcabrio", "exemplar", "f620", "felon2", "jackal", "oracle2", "sentinel2"},
      {"buccaneer", "dominator", "gauntlet", "phoenix", "picador", "ruiner", "sabregt", "vigero", "hotknife"},
      {"jb700", "monroe", "stinger", "ztype"},
      {"ninef2", "banshee", "carbonizzare", "comet2", "coquette", "feltzer2", "fusilade", "rapidgt2", "sultan", "khamelion"},
      {"adder", "bullet", "cheetah", "entityxf", "infernus", "vacca", "voltic"},
      {"akuma", "bagger", "bati", "bati2", "blazer", "daemon", "double", "nemesis", "pcj", "ruffian", "sanchez2", "sanchez", "vader", "carbonrs"},
      {"bfinjection", "baller", "blazer", "dloader", "dune", "patriot", "sanchez2", "sandking", "bodhi2", "dubsta", "mesa", "rebel", "sandking2",
       "tornado4", "sanchez"},
      {"bulldozer", "cutter", "dump", "handler", "mixer"},
      {"airtug", "caddy", "faggio2", "tractor2", "mower"},
      {"boxville", "burrito2", "camper", "speedo2", "journey", "pony", "rumpo", "surfer", "taco", "youga", "mule3"},
      {"bmx", "cruiser", "scorcher", "tribike", "tribike2", "tribike3"}};
  static const std::vector<const char*> water = {"seashark", "jetmax", "squalo", "suntrap", "tropic", "dinghy2"};
  static const std::vector<const char*> air[] = {{"frogger", "maverick", "cargobob", "annihilator", "buzzard", "buzzard2", "polmav"},
                                                 {"cuban800", "duster", "luxor", "mammatus", "shamal", "stunt", "velum"},
                                                 {"lazer"}};
  const uint32_t cls = r.Get(kClass);
  if (r.OnWater()) return water;
  if (r.InAir()) return air[std::min(cls, 2u)];
  return land[std::min<uint32_t>(cls, uint32_t(std::size(land)) - 1)];
}

// A few models for the whole field (memory), the player's own among them.
void ChooseVehicles(const Race& r) {
  constexpr uint32_t kGetSeats = 0x82D31548;
  auto& models = g_match.vehicle_models;
  models.clear();
  const uint32_t own = r.g.Global(1330805), left_out = r.g.Global(1618906 + std::min(15u, r.Get(kClass)));
  const bool all = (r.g.Global(1618904) | left_out) >> 31 & 1;
  if (own && r.g.Call(kIsModelInCdimage, {own})) models.push_back(own);
  const auto& names = ClassVehicles(r);
  std::vector<uint32_t> fit;
  for (size_t i = 0; i < names.size(); i++)
    if (const uint32_t model = Joaat(names[i]); (all || !(left_out >> i & 1)) && r.g.Call(kIsModelInCdimage, {model}) &&
                                               (!r.InPairs() || r.g.Call(kGetSeats, {model}) >= 2))
      fit.push_back(model);
  for (size_t i = fit.size(); i > 1; i--) std::swap(fit[i - 1], fit[size_t(Random(int(i)))]);
  for (const uint32_t model : fit)
    if (models.size() < 3 && std::find(models.begin(), models.end(), model) == models.end()) models.push_back(model);
  for (const char* name : names)
    if (models.empty() && r.g.Call(kIsModelInCdimage, {Joaat(name)})) models.push_back(Joaat(name));
}

void BlankSlot(const Race& r, uint32_t player) {
  for (uint32_t i = 0; i < kSlotSize; i++) r.Slot(player, i, 0);
  r.Slot(player, 3, kNone);   // no partner
  r.Slot(player, 4, kNone);   // no team
  r.Slot(player, 6, 70);      // an array's length
  r.Slot(player, 79, kNone);
  r.Slot(player, 84, 1);
  r.Slot(player, 0, kMakeVehicle);
}

// The place on the grid the script gave this player.
bool GridPlace(const Race& r, uint32_t player, Vec& at, float& heading) {
  uint32_t slot = r.Get(kGridSlot + player);
  if (slot >= uint32_t(kMaxPlayers)) return false;
  const auto place = [&](uint32_t n) { return r.g.GlobalVec(1623809 + 104 * n); };
  uint32_t behind = 0;
  at = place(slot);
  while (at.x == 0 && at.y == 0 && slot > 0) at = place(--slot), behind++;  // not placed: behind the last one
  if (at.x == 0 && at.y == 0) return false;
  heading = r.g.GlobalFloat(1623812 + 104 * slot);
  const float radians = heading * 0.01745329f;
  at.x += std::sin(radians) * 7.0f * float(behind);
  at.y -= std::cos(radians) * 7.0f * float(behind);
  return true;
}

// What every vehicle of theirs needs, new or in place of a wreck.
void Equip(const Race& r, uint32_t player) {
  const Game& g = r.g;
  Bot& bot = g_match.bots[player - 1];
  Customise(g, bot.vehicle, bot.vehicle_model);
  if (!r.InAir()) g.Call(kSetVehicleOnGroundProperly, {bot.vehicle});
  g.Call(kSetVehicleEngineOn, {bot.vehicle, 1, 1});
  if (r.InAir()) g.Call(kSetHeliBladesFullSpeed, {bot.vehicle});
  if (r.InAir() && r.Get(kClass) > 0) g.Call(kControlLandingGear, {bot.vehicle, 3});
  g.Call(kSetEntityLoadCollisionFlag, {bot.vehicle, 1});
  const uint32_t colour = g.Scratch();
  g.Call(kGetVehicleColor, {bot.vehicle, colour, colour + 4, colour + 8});
  for (uint32_t i = 0; i < 3; i++) r.Slot(player, 92 + i, rd(g.base, colour + 4 * i));
}

// Whole again; and where that does not help a wreck, a new one, as the job gives the player.
void Repair(const Race& r, uint32_t player) {
  const Game& g = r.g;
  Bot& bot = g_match.bots[player - 1];
  g.Call(kSetEntityHealth, {bot.vehicle, 1000});
  g.Call(kSetVehicleFixed, {bot.vehicle});
  if (!g.Dead(bot.vehicle)) return;
  const Vec at = g.Coords(bot.vehicle);
  const uint32_t fresh = g.Call(kCreateVehicle, {bot.vehicle_model, F(at.x), F(at.y), F(at.z + 3.0f), g.Call(kGetEntityHeading, {bot.vehicle}), 0, 0});
  if (!fresh) return;
  RemoveBlip(g, bot);
  g.Call(kSetPedIntoVehicle, {bot.ped, fresh, kNone});
  if (Bot* beside = r.InPairs() && Passenger(r, player ^ 1) ? BotAt(player ^ 1) : nullptr; beside && g.Exists(beside->ped)) {
    if (g.Dead(beside->ped)) g.Call(kResurrectPed, {beside->ped}), g.Call(kClearPedTasksImmediately, {beside->ped});
    g.Call(kSetPedIntoVehicle, {beside->ped, fresh, 0});
  }
  g.Delete(bot.vehicle);
  bot.vehicle = fresh;
  Equip(r, player);
  AddBlip(g, bot, bot.vehicle, 0, 0.7f);
  REXLOG_INFO("[online] {} has a new vehicle for the wreck", bot.name);
}

bool CreateRacer(const Race& r, uint32_t player) {
  const Game& g = r.g;
  Bot& bot = g_match.bots[player - 1];
  if (Passenger(r, player)) {
    bot.ped = CreatePassenger(r, player);
    if (!bot.ped) return false;
    DressUp(g, bot);
    g.Call(kSetBlockingOfNonTemporaryEvents, {bot.ped, 1});
    r.Slot(player, 95, 1), r.Slot(player, 88, 1), r.Slot(player, 0, kPreStart);
    return true;
  }
  Vec at;
  float heading = 0;
  if (!GridPlace(r, player, at, heading) || g_match.vehicle_models.empty()) return false;
  bot.vehicle_model = g_match.vehicle_models[Random(int(g_match.vehicle_models.size()))];
  bot.vehicle = g.Call(kCreateVehicle, {bot.vehicle_model, F(at.x), F(at.y), F(at.z), F(heading), 0, 0});
  if (!bot.vehicle) return false;
  bot.ped = g.Call(kCreatePedInsideVehicle, {bot.vehicle, 26, bot.woman ? kWoman : kMan, kNone, 0, 0});
  if (!bot.ped) {
    g.Delete(bot.vehicle);
    return false;
  }
  DressUp(g, bot);
  if (g.Call(kIsThisModelABike, {bot.vehicle_model}) && !r.OnBicycles()) PutOnHelmet(g, bot);
  Equip(r, player);
  g.Call(kFreezeEntityPosition, {bot.vehicle, 1});
  g.Call(kSetBlockingOfNonTemporaryEvents, {bot.ped, 1});
  g.Call(kSetPedCanBeKnockedOffVehicle, {bot.ped, 1});
  g.Call(kSetDriverAbility, {bot.ped, F(0.5f + 0.5f * bot.skill)});
  g.Call(kSetDriverAggressiveness, {bot.ped, F(Random(0.4f, 1.0f))});
  g.Call(kSetDriverRacingModifier, {bot.ped, F(bot.skill)});
  AddBlip(g, bot, bot.vehicle, 0, 0.7f);
  r.Slot(player, 113, bot.vehicle_model);
  r.Slot(player, 95, 1);
  r.Slot(player, 88, 1);  // on the grid
  r.Slot(player, 0, kPreStart);
  return true;
}

// What the driver gets out of the vehicle, in metres a second; never more than it can do.
float TopSpeed(const Race& r, const Bot& bot) {
  if (r.InAir()) {
    static constexpr float kSlow[] = {35, 50, 72}, kFast[] = {60, 82, 105};
    const uint32_t cls = std::min(2u, r.Get(kClass));
    return (kSlow[cls] + (kFast[cls] - kSlow[cls]) * bot.skill) * std::min(1.0f, bot.pace);
  }
  constexpr uint32_t kGetModelMaxSpeed = 0x82D322E8;
  float most = AsFloat(r.g.Call(kGetModelMaxSpeed, {bot.vehicle_model}));
  if (!(most > 5 && most < 120)) most = r.OnWater() ? 36.0f : 45.0f;
  if (r.OnBicycles()) most = std::min(most, 16.0f);
  return most * std::min(1.0f, (0.72f + 0.26f * bot.skill) * bot.pace);
}

// The checkpoint before one, or the grid for the first of the race.
Vec Before(const Race& r, const Bot& bot, uint32_t player) {
  if (bot.target) return r.Checkpoint(uint32_t(bot.target - 1));
  Vec at;
  float heading;
  if (bot.lap == 1 && GridPlace(r, player, at, heading)) return at;
  return r.Checkpoint(r.Count() - 1);
}

bool LastOne(const Race& r, const Bot& bot) { return uint32_t(bot.target) + 1 >= r.Count() && uint32_t(bot.lap) >= std::max(1u, r.Get(kLaps)); }

float Between(const Vec& a, const Vec& b) { return std::fabs(std::remainder(HeadingOf(b) - HeadingOf(a), 360.0f)) * 0.01745329f; }

// With more care where it has gone wrong before.
float Care(const Race& r, const Bot& bot) {
  const Runner& me = g_field.runners[NumberOf(bot)];
  const int hard = r.InAir() ? g_field.hard[size_t(bot.target) % 70] : 0;
  return 1.0f - 0.08f * float(std::min(3, std::max(me.restarts + me.misses, hard)));
}

// How fast on land and on water: slower in time for the turn at the next checkpoint. The bends of the
// road before it are the driver's own business.
float GroundSpeed(const Race& r, const Bot& bot, const Vec& at) {
  const float top = TopSpeed(r, bot) * Care(r, bot);
  if (LastOne(r, bot)) return top;
  const Vec to = r.Checkpoint(uint32_t(bot.target)), next = r.Checkpoint(uint32_t(bot.target) + 1);
  const float away = Distance2D(at, to), turn = Between(away > 20.0f ? to - at : to - Before(r, bot, NumberOf(bot)), next - to);
  if (turn < 0.35f) return top;
  const float grip = r.OnWater() ? 6.0f + 2.0f * bot.skill : r.OnBicycles() ? 5.0f + 1.5f * bot.skill : 9.0f + 3.0f * bot.skill;
  const float brakes = r.OnWater() ? 3.0f : r.OnBicycles() ? 4.0f : 7.0f, corner = grip / std::sin(0.5f * turn);
  return std::clamp(std::sqrt(corner * corner + 2.0f * brakes * std::max(0.0f, away - 10.0f)), std::min(5.0f, top), top);
}

float Sideways(const Race& r, const Bot& bot) {  // metres a second, every second
  const uint32_t cls = std::min(2u, r.Get(kClass));
  return cls == 0 ? 9.0f : cls == 1 ? 14.0f + 8.0f * bot.skill : 18.0f + 12.0f * bot.skill;
}

// How fast in the air: as fast as lets them round the next ring, and slower while the nose is not
// towards it yet.
float AirSpeed(const Race& r, const Bot& bot, const Vec& at, const Vec& to, const Vec& next, float off) {
  const uint32_t cls = std::min(2u, r.Get(kClass));
  const float top = TopSpeed(r, bot), least = cls == 0 ? 14.0f : cls == 1 ? 38.0f : 46.0f;
  const float bend = std::tan(0.5f * std::min(2.7f, Between(to - at, next - to)));
  const float radius = (0.45f * Distance(to, next) + 35.0f) / std::max(0.05f, bend), away = Distance(at, to);
  float speed = std::sqrt(Sideways(r, bot) * radius + 12.0f * std::max(0.0f, away - 60.0f)) * Care(r, bot);  // braking on the way there
  if (off > 0.7f) speed = std::min(speed, 1.15f * least);
  return std::clamp(speed, least, std::max(least, top));
}

// In the air they are sent to a point behind the ring, on the line through it: sent to the ring itself
// they would slow down and circle.
void Fly(const Race& r, Bot& bot, uint32_t now) {
  const Game& g = r.g;
  const uint32_t player = NumberOf(bot), t = uint32_t(bot.target);
  Runner& me = g_field.runners[player];
  const Vec at = g.Coords(bot.vehicle), ring = r.Checkpoint(t), in = ring - at;
  const Vec next = LastOne(r, bot) ? ring + in : r.Checkpoint(t + 1);
  const float nose = AsFloat(g.Call(kGetEntityHeading, {bot.vehicle})) * 0.01745329f, away = std::hypot(in.x, in.y);
  const Vec ahead{-std::sin(nose), std::cos(nose), 0};
  const float off = Between(ahead, in), speed = AirSpeed(r, bot, at, ring, next, off), flat = std::max(1.0f, away);
  const bool heli = g.Call(kIsThisModelAHeli, {bot.vehicle_model}) != 0;
  // A ring inside the smallest circle they can fly is never reached by turning towards it.
  if (const float circle = speed * speed / Sideways(r, bot); heli || away > 2.3f * circle + 80.0f) me.round = false;
  else if (off > 0.5f && away < 2.2f * circle * std::sin(std::min(off, 1.5708f))) me.round = true;
  bot.tasked_at = now;
  const float lane = (float(player % 5) - 2.0f) * 4.0f;
  const Vec mid = ring + Vec{in.y / flat * lane, -in.x / flat * lane, (float(player % 3) - 1.0f) * 4.0f}, way = mid - at;
  const float on = 260.0f / std::max(1.0f, Distance(at, mid));
  const Vec aim = me.round ? Vec{at.x + ahead.x * 700.0f, at.y + ahead.y * 700.0f, std::max(at.z, ring.z) + 15.0f}
                           : mid + Vec{way.x * on, way.y * on, std::clamp(way.z * on, -45.0f, 60.0f)};
  if (heli)
    g.Call(kTaskHeliMission, {bot.ped, bot.vehicle, 0, 0, F(aim.x), F(aim.y), F(aim.z), 4, F(speed), F(5.0f), F(-1.0f), uint32_t(std::max(10, int(aim.z))), 8, F(-1.0f), 0});
  else
    g.Call(kTaskPlaneMission, {bot.ped, bot.vehicle, 0, 0, F(aim.x), F(aim.y), F(aim.z), 4, F(speed), F(1.0f), F(-1.0f), uint32_t(std::max(10, int(aim.z))), me.round ? 40u : 10u});
}

// Round cars, standing or not, people and things, beside the road or in the other lane; the short way,
// from lane to lane, roads that are switched off. Or straight at it.
constexpr uint32_t kRoads = 4 | 8 | 16 | 32 | 256 | 512 | 1u << 18 | 1u << 19 | 1u << 21, kStraight = 1u << 24 | 4 | 8 | 16 | 32 | 256;

void GoTo(const Race& r, const Bot& bot, const Vec& to, float speed, bool straight) {
  if (r.OnWater())
    r.g.Call(kTaskBoatMission, {bot.ped, bot.vehicle, 0, 0, F(to.x), F(to.y), F(to.z), 4, F(speed), 786469, F(10.0f), 1071});
  else
    r.g.Call(kTaskVehicleDriveToCoord, {bot.ped, bot.vehicle, F(to.x), F(to.y), F(to.z), F(speed), F(1.0f), 0, straight ? kStraight : kRoads, F(4.0f),
                                        F(straight ? 400.0f : 30.0f)});
}

void Drive(const Race& r, Bot& bot, uint32_t now) {
  if (r.InAir()) return Fly(r, bot, now);
  Runner& me = g_field.runners[NumberOf(bot)];
  me.told = GroundSpeed(r, bot, r.g.Coords(bot.vehicle)), me.told_at = bot.tasked_at = now, me.fetches = me.follows = false;
  GoTo(r, bot, r.Checkpoint(uint32_t(bot.target) + (bot.ahead && !LastOne(r, bot))), me.told, bot.straight);
}

// ---- somebody else's line ------------------------------------------------------------------------

constexpr float kStep = 6.0f;

void Leave(Runner& me, const Vec& at, float speed) {
  if (me.trail.empty() || (Distance2D(me.trail.back().at, at) > kStep && me.trail.size() < 600)) me.trail.push_back({at, speed});
}

// The shortest line anybody has driven through a leg, without the rounds they made on it.
void Remember(const Race& r, const Runner& me, std::vector<Mark>& line) {
  const float same = r.OnWater() ? 13.0f : 7.0f;
  std::vector<Mark> way;
  for (size_t i = 0; i < me.trail.size(); i++) {
    way.push_back(me.trail[i]);
    for (size_t j = me.trail.size() - 1; j > i + 3; j--)
      if (Distance2D(me.trail[j].at, me.trail[i].at) < same && std::fabs(me.trail[j].at.z - me.trail[i].at.z) < 2.5f) {
        i = j - 1;
        break;
      }
  }
  if (line.empty() || way.size() < line.size()) line = way;
}
// On along the line, to a point some way ahead, as fast as the other was there: a jump needs its run-up.
// False at its end.
bool Follow(const Race& r, Bot& bot, const Vec& at, uint32_t now) {
  Runner& me = g_field.runners[NumberOf(bot)];
  const auto& line = g_field.lines[size_t(bot.target) % 70];
  const float reach = r.OnWater() ? 22.0f : r.OnBicycles() ? 8.0f : 14.0f;
  const size_t from = me.point;
  while (me.point < line.size() && Distance2D(at, line[me.point].at) < reach) me.point++;
  if (me.point >= line.size()) return false;
  if (me.point != from) bot.nearest_at = now;  // it may lead away from the checkpoint at first
  if (int32_t(now - me.told_at) < 0 || now - bot.tasked_at < (me.point != me.sent ? 700u : 3000u)) return true;
  me.sent = me.point;
  const Vec to = line[me.point].at, on = to - at;
  float fast = r.OnWater() ? 13.0f : r.OnBicycles() ? 7.0f : 11.0f;
  for (size_t i = me.point; i < std::min(line.size(), me.point + 4); i++) fast = std::max(fast, line[i].speed);
  me.told = std::min(1.1f * fast, TopSpeed(r, bot));
  bot.tasked_at = me.told_at = now;
  GoTo(r, bot, to + on * ((r.OnWater() ? 45.0f : 8.0f) / std::max(1.0f, Distance2D(to, at))), me.told, true);  // past it, not to brake
  return true;
}

void TakeLine(const Race& r, Bot& bot, const Vec& at, uint32_t now) {
  Runner& me = g_field.runners[NumberOf(bot)];
  const auto& line = g_field.lines[size_t(bot.target) % 70];
  if (r.InAir() || !me.restarts || line.size() < 3) return;
  me.point = 0;
  for (size_t i = 1; i < line.size(); i++)
    if (Distance(at, line[i].at) < Distance(at, line[me.point].at)) me.point = i;
  if (Distance(at, line[me.point].at) > 40.0f) return;
  me.told_at = now, bot.tasked_at = now - 3000;
  me.follows = Follow(r, bot, at, now);
  if (me.follows) REXLOG_INFO("[online] {} follows somebody's line to checkpoint {}, {} points", bot.name, bot.target, line.size() - me.point);
}

// Roads or not on the way to the next checkpoint: not where the roads go a long way round, or do not
// lead there. The other way when they have been stuck twice.
void NewLeg(const Race& r, Bot& bot, const Vec& at, uint32_t now) {
  const Game& g = r.g;
  Runner& me = g_field.runners[NumberOf(bot)];
  bot.nearest = 1e9f, bot.nearest_at = now;
  bot.ahead = me.outbound = me.round = me.follows = false;
  me.trail.clear();
  if (r.InAir() || r.OnWater()) return;
  const Vec to = r.Checkpoint(uint32_t(bot.target));
  const float straight = Distance(at, to);
  const float road = AsFloat(g.Call(kCalculateTravelDistance, {F(at.x), F(at.y), F(at.z), F(to.x), F(to.y), F(to.z)}));
  if (road < 90000.0f) {
    bot.straight = road > straight * (r.OnBicycles() ? 1.15f : 1.35f) + 15.0f;
  } else {
    const uint32_t out = g.Scratch();
    bot.straight = !g.Call(kGetClosestVehicleNodeWithHeading, {F(to.x), F(to.y), F(to.z), out, out + 12, 1, F(3.0f), 0}) ||
                   Distance2D({AsFloat(rd(g.base, out)), AsFloat(rd(g.base, out + 4)), 0}, to) > 15.0f;
  }
  if (me.restarts == 2) bot.straight = !bot.straight;
  if (straight < 25.0f) bot.straight = true;
}

// ---- put back ------------------------------------------------------------------------------------

void AskBack(Runner& me, uint32_t now, uint32_t after, Why why, bool counts = true) {
  if (me.back_at || me.go_at) return;
  me.back_at = now + after, me.why = why, me.restarts += counts;
}

// Where the job puts somebody after a checkpoint.
void PlaceAfter(const Race& r, uint32_t i, uint32_t player, Vec& at, float& heading) {
  if (r.InAir() || !r.WayBack(i, player, at, heading)) at = r.Checkpoint(i), heading = r.g.GlobalFloat(1614856 + i % r.Count());
  if (r.InAir() || heading == 0) heading = HeadingOf(r.Checkpoint(i + 1) - r.Checkpoint(i));
}

// At the last checkpoint again, whole and from a standstill; and after three times in vain at the next
// one, a plane on the way into it.
void PutBack(const Race& r, uint32_t player, uint32_t now) {
  const Game& g = r.g;
  Bot& bot = g_match.bots[player - 1];
  Runner& me = g_field.runners[player];
  const uint32_t t = uint32_t(bot.target);
  const bool help = me.restarts > 3 && !me.helped;
  Vec at;
  float heading = 0;
  if (help && r.InAir()) {
    const Vec ring = r.Checkpoint(t), way = ring - Before(r, bot, player);
    const float whole = std::max(1.0f, Distance(way, {}));
    at = ring - way * (std::min(0.8f * whole, r.Get(kClass) ? 260.0f : 90.0f) / whole), heading = HeadingOf(way);
  } else if (help) {
    PlaceAfter(r, t, player, at, heading);
  } else if (t || bot.lap > 1 || !GridPlace(r, player, at, heading)) {
    PlaceAfter(r, t ? t - 1 : r.Count() - 1, player, at, heading);
  }
  if (!r.InAir() && now - me.back_at < 5000) {  // not into somebody who stands there
    if (Distance(at, g_match.viewer) < 8.0f && !DrivesPlayer(r, player)) return;
    for (uint32_t p = 1; p <= g_match.bots.size(); p++)
      if (p != player && !g_match.bots[p - 1].finished && Distance(at, g_field.runners[p].was) < 4.5f) return;
  }
  const Vec here = g.Coords(bot.vehicle);
  if (g.Dead(bot.ped)) {
    g.Call(kResurrectPed, {bot.ped});
    g.Call(kClearPedTasksImmediately, {bot.ped});
    r.Slot(player, 108, r.Slot(player, 108) + 1);
  }
  Repair(r, player);
  g.Call(kSetEntityCoords, {bot.vehicle, F(at.x), F(at.y), F(at.z + 0.5f), 0, 0, 0, 1});
  g.Call(kSetEntityHeading, {bot.vehicle, F(heading)});
  if (!r.InAir() && !r.OnWater()) g.Call(kSetVehicleOnGroundProperly, {bot.vehicle});
  g.Call(kFreezeEntityPosition, {bot.vehicle, 1});
  me.back_at = 0, me.go_at = now + kUntilGo, me.was = at;
  me.misses = 0, me.waits_since = 0, bot.detour = 0;
  if (!help) {
    REXLOG_INFO("[online] {} is put back {:.0f} m, on the way to checkpoint {}, {:.0f} m from the player: {} ({})", bot.name, Distance(here, at), t,
                Distance(at, g_match.viewer), me.shot ? "shot" : kWhyText[me.why], me.restarts);
    return;
  }
  me.helped = true, me.led_through++;
  g_field.helped[me.why]++;
  REXLOG_WARN("[online] HELPED: {} is put at checkpoint {}, {:.0f} m on and {:.0f} m from the player: {}, {} times in vain", bot.name, t, Distance(here, at),
              Distance(at, g_match.viewer), kWhyText[me.why], me.restarts - 1);
}

// The job lets go of them.
void Go(const Race& r, uint32_t player, uint32_t now) {
  const Game& g = r.g;
  Bot& bot = g_match.bots[player - 1];
  Runner& me = g_field.runners[player];
  me.go_at = 0, me.shot = false;
  g.Call(kFreezeEntityPosition, {bot.vehicle, 0});
  if (!g.Call(kIsPedInVehicle, {bot.ped, bot.vehicle, 0})) g.Call(kSetPedIntoVehicle, {bot.ped, bot.vehicle, kNone});
  g.Call(kSetVehicleEngineOn, {bot.vehicle, 1, 1});
  if (r.InAir()) {  // with the speed the job gives the player then
    g.Call(kSetHeliBladesFullSpeed, {bot.vehicle});
    g.Call(kSetVehicleForwardSpeed, {bot.vehicle, F(g.Call(kIsThisModelAHeli, {bot.vehicle_model}) ? 1.0f : 60.0f)});
  } else if (!r.OnWater()) {
    g.Call(kSetVehicleOnGroundProperly, {bot.vehicle});
  }
  bot.still_since = 0;
  const Vec at = g.Coords(bot.vehicle);
  NewLeg(r, bot, at, now);
  Drive(r, bot, now);
  TakeLine(r, bot, at, now);
}

// How far into the race someone is, in checkpoints.
float Progress(const Race& r, int passed, uint32_t target, const Vec& at) {
  const Vec to = r.Checkpoint(target), from = r.Checkpoint(target ? target - 1 : r.Count() - 1);
  const float leg = std::max(20.0f, Distance2D(from, to));
  return float(passed) + 1.0f - std::min(1.0f, Distance2D(at, to) / leg);
}

// How near a checkpoint the job wants the player to be, in metres.
float Width(const Race& r) { return r.InAir() ? 35.0f : r.OnWater() ? 14.0f : r.Get(kMode) == kRally ? 18.0f : 12.0f; }

// Through a checkpoint, as the job itself looks at the player every frame: so near to it, not far above
// it and not below. Between two frames they may have gone past it.
bool Through(const Race& r, const Vec& was, const Vec& at, uint32_t i, float width) {
  const Vec to = r.Checkpoint(i), way = at - was, d = to - was;
  const float whole = way.x * way.x + way.y * way.y + way.z * way.z;
  const Vec near = was + way * (whole > 0.01f ? std::clamp((d.x * way.x + d.y * way.y + d.z * way.z) / whole, 0.0f, 1.0f) : 1.0f);
  if (r.InAir()) return Distance(near, to) < width;
  return Distance2D(near, to) < width && near.z - to.z < r.Reach(i) && near.z - to.z > -3.0f;
}

// Counts a checkpoint; false at the end of the race. There is no other way to the next one or to the
// finish: whoever is home has been through every checkpoint of every lap.
bool Passed(const Race& r, uint32_t player, uint32_t now) {
  Bot& bot = g_match.bots[player - 1];
  Runner& me = g_field.runners[player];
  const uint32_t race_time = now - r.Get(kStartTime);
  if (!bot.lap_start) bot.lap_start = r.Get(kStartTime);
  r.g.Call(kScriptRacePlayerHitCheckpoint, {player, uint32_t(bot.target), uint32_t(bot.lap), race_time});
  bot.passed++;
  r.Slot(player, 97, uint32_t(bot.passed));
  if (!me.restarts && !me.misses && !me.helped) Remember(r, me, g_field.lines[size_t(bot.target) % 70]);
  me.restarts = me.misses = 0, me.helped = false, bot.detour = 0;
  if (uint32_t(bot.target) + 1 >= r.Count()) {
    const uint32_t lap_time = now - bot.lap_start;
    if (!bot.best_lap || lap_time < bot.best_lap) bot.best_lap = lap_time;
    r.Slot(player, 112, bot.best_lap);
    if (const uint32_t laps = std::max(1u, r.Get(kLaps)); uint32_t(bot.lap) >= laps) {
      REXLOG_INFO("[online] {} is home after {:.1f} s: {} of {} checkpoints, {} of them moved along; {:.0f} s by themselves, {:.0f} s moved along", bot.name,
                  0.001f * float(race_time), bot.passed, r.Count() * laps, me.led_through, me.alone, me.led);
      Finish(r, player, std::max(1u, race_time));
      return false;
    }
    bot.lap++, bot.target = 0, bot.lap_start = now;
  } else {
    bot.target++;
  }
  r.Slot(player, 95, uint32_t(bot.lap));
  r.Slot(player, 96, uint32_t(bot.target));
  const Vec next = r.Place(uint32_t(bot.target));
  r.Slot(player, 98, F(next.x)), r.Slot(player, 99, F(next.y)), r.Slot(player, 100, F(next.z));
  return true;
}

// Whoever is far ahead of the player takes it a little easier, whoever is behind drives a little
// harder: with the pedal only, and never faster than the vehicle can go.
void Pace(const Race& r, Bot& bot, float lead) {
  const float pace = lead > 2.0f ? std::max(0.87f, 1.0f - 0.04f * (lead - 2.0f)) : lead < -1.0f ? std::min(1.1f, 1.0f - 0.03f * (lead + 1.0f)) : 1.0f;
  if (std::fabs(pace - bot.pace) < 0.02f) return;
  bot.pace = pace;
  r.g.Call(kSetDriverAbility, {bot.ped, F(std::min(1.0f, 0.5f + 0.5f * bot.skill + std::max(0.0f, pace - 1.0f)))});
}

// On past the line, out of the way of who comes next; the first the farthest.
void DriveOn(const Race& r, const Bot& bot, const Vec& line, float speed) {
  const Game& g = r.g;
  int home = 0;
  for (const Bot& other : g_match.bots) home += other.finished;
  float course = g.GlobalFloat(1614856 + uint32_t(bot.target) % r.Count());
  if (course == 0) course = HeadingOf(line - Before(r, bot, NumberOf(bot)));
  const float way = course * 0.01745329f, on = std::max(25.0f, 75.0f - 6.0f * float(home)), side = home & 1 ? 2.5f : -2.5f;
  const Vec past = line + Vec{-std::sin(way) * on + std::cos(way) * side, std::cos(way) * on + std::sin(way) * side, 0};
  if (r.InAir()) {  // away, and up a little
    const float nose = AsFloat(g.Call(kGetEntityHeading, {bot.vehicle})) * 0.01745329f;
    const Vec there{line.x - std::sin(nose) * 3000.0f, line.y + std::cos(nose) * 3000.0f, line.z + 160.0f};
    if (g.Call(kIsThisModelAHeli, {bot.vehicle_model}))
      g.Call(kTaskHeliMission, {bot.ped, bot.vehicle, 0, 0, F(there.x), F(there.y), F(there.z), 4, F(40.0f), F(5.0f), F(-1.0f), uint32_t(int(there.z)), 30, F(-1.0f), 0});
    else
      g.Call(kTaskPlaneMission, {bot.ped, bot.vehicle, 0, 0, F(there.x), F(there.y), F(there.z), 4, F(70.0f), F(1.0f), F(-1.0f), uint32_t(int(there.z)), 60});
  } else {
    GoTo(r, bot, past, speed, bot.straight);
  }
}

// A hit on someone, whose it was; known a moment later.
void CountLoss(const Race& r, uint32_t player, uint32_t now) {
  const Game& g = r.g;
  Bot& bot = g_match.bots[player - 1];
  int killer = -1;
  if (bot.died_at || !KilledBy(g, bot, now, killer)) return;
  bot.died_at = now;
  g_field.runners[player].shot = r.Armed() && killer >= 0 && killer != int(player);
  if (!killer) g.SetGlobal(1590490, g.Global(1590490) + 1);  // the player's kills
  else if (killer > 0 && killer != int(player)) r.Slot(uint32_t(killer), 107, r.Slot(uint32_t(killer), 107) + 1);
}

// Every frame. What the player drives on comes first: when that comes late, the four farthest away stand
// still for a while and ask for no ground. And a line in the log at times.
void WatchField(const Race& r, uint32_t now) {
  const Game& g = r.g;
  const uint32_t own = r.InAir() || r.Slot(0, 0) != kRacing ? 0 : g.Call(kGetVehiclePedIsIn, {g.Call(kPlayerPedId, {}), 0});
  if (!own || !g.Call(kIsEntityWaitingForWorldCollision, {own})) g_field.late_since = 0;
  else if (!g_field.late_since) g_field.late_since = now;
  const bool late = g_field.late_since && now - g_field.late_since > 1500;
  if (!late && now - g_field.told_at < 15000) return;
  std::vector<std::pair<float, uint32_t>> order;
  int waiting = 0, resting = 0, back = 0;
  for (uint32_t p = 1; p <= g_match.bots.size(); p++) {
    const Bot& bot = g_match.bots[p - 1];
    const Runner& me = g_field.runners[p];
    if (bot.finished || bot.out || !bot.vehicle || !g.Exists(bot.vehicle)) continue;
    waiting += me.waits_since != 0, resting += me.rest_until != 0, back += me.back_at || me.go_at;
    order.emplace_back(Distance(me.was, g_match.viewer), p);
  }
  std::sort(order.begin(), order.end());
  if (late) {
    g_field.late_since = 0;
    int more = 0;
    for (size_t i = order.size(); i-- > 0 && more < 4 && order[i].first > 300.0f;) {
      Runner& me = g_field.runners[order[i].second];
      if (me.rest_until || me.back_at || me.go_at || DrivesPlayer(r, order[i].second)) continue;
      const uint32_t vehicle = g_match.bots[order[i].second - 1].vehicle;
      g.Call(kFreezeEntityPosition, {vehicle, 1});
      g.Call(kSetEntityLoadCollisionFlag, {vehicle, 0});
      me.rest_until = now + 12000, more++;
    }
    if (more) {
      g_field.helped[kOverMany]++;
      REXLOG_WARN("[online] the ground comes late under the player: {} of the others stand still for 12 s", more);
    }
  }
  if (order.empty() || now - g_field.told_at < 15000) return;
  g_field.told_at = now;
  const auto& [farthest, who] = order.back();
  REXLOG_INFO("[online] race: {} on the way, the farthest {:.0f} m from the player at {:.0f} m/s; {} wait for the ground, {} are being put back, {} stand still", order.size(),
              farthest, AsFloat(g.Call(kGetEntitySpeed, {g_match.bots[who - 1].vehicle})), waiting, back, resting);
}

// Over what lies ahead, straight on and a little past it, so that they do not brake for it.
void Fetch(const Race& r, uint32_t player, const Vec& at, const Vec& was, float speed, float away, uint32_t now) {
  Bot& bot = g_match.bots[player - 1];
  Runner& me = g_field.runners[player];
  if (me.fetches) {
    const Vec way = me.fetch - at, moved = at - was;
    if (bot.item == Bot::kNothing && way.x * moved.x + way.y * moved.y > 0 && now - me.fetch_at < 5000) return;
    Drive(r, bot, now);
  } else if (bot.item == Bot::kNothing && !me.misses && now - me.looked_at > 500) {
    me.looked_at = now;
    const float reach = std::min(std::clamp(1.6f * speed, 20.0f, 60.0f), bot.ahead ? 60.0f : away + 4.0f);
    if (!PickupAhead(r, player, at, reach, now, me.fetch)) return;
    me.fetches = true, me.fetch_at = now;
    const Vec way = me.fetch - at;
    GoTo(r, bot, me.fetch + way * (30.0f / std::max(5.0f, Distance2D(me.fetch, at))), me.told, true);
  }
}

void RaceOn(const Race& r, uint32_t player, uint32_t now, float own_progress, float seconds) {
  const Game& g = r.g;
  Bot& bot = g_match.bots[player - 1];
  Runner& me = g_field.runners[player];
  if (!g.Exists(bot.vehicle) || !g.Exists(bot.ped)) {  // taken away by the game: out of the race
    if (!bot.finished) Finish(r, player, kNone);
    return;
  }
  const Vec at = g.Coords(bot.vehicle), was = Distance(me.was, at) < 25.0f ? me.was : at;  // or they have been put somewhere
  me.was = at;
  (me.helped ? me.led : me.alone) += seconds;
  if (me.rest_until) {
    if (int32_t(now - me.rest_until) < 0 && Distance(at, g_match.viewer) > 250.0f) return;
    me.rest_until = 0, bot.still_since = 0, bot.nearest_at = now;
    g.Call(kSetEntityLoadCollisionFlag, {bot.vehicle, 1});
    g.Call(kFreezeEntityPosition, {bot.vehicle, 0});
  }
  if (me.back_at) {
    if (int32_t(now - me.back_at) >= 0) PutBack(r, player, now);
    return;
  }
  if (me.go_at) {
    if (int32_t(now - me.go_at) >= 0) Go(r, player, now);
    return;
  }
  if (g.Dead(bot.ped) || g.Dead(bot.vehicle)) {
    CountLoss(r, player, now);
    if (!bot.still_since) bot.still_since = now;
    if (now - bot.still_since < kWrecked) return;
    if (r.InAir() && !me.shot) Hard(uint32_t(bot.target));
    AskBack(me, now, kFades, r.InAir() ? kMissed : kStuck, !me.shot);
    return;
  }
  const float speed = AsFloat(g.Call(kGetEntitySpeed, {bot.vehicle}));
  if (!r.InAir()) Leave(me, at, speed);
  if (speed < 1.0f && g.Call(kIsEntityWaitingForWorldCollision, {bot.vehicle})) {
    if (!me.waits_since) me.waits_since = now;
    bot.still_since = 0, bot.nearest_at = now;
    if (now - me.waits_since > 15000) AskBack(me, now, kHolds, kNoGround);
    return;
  }
  if (me.waits_since) {
    me.waits_since = 0;
    if (!r.InAir() && !r.OnWater()) g.Call(kSetVehicleOnGroundProperly, {bot.vehicle});
  }
  Pace(r, bot, Progress(r, bot.passed, uint32_t(bot.target), at) - own_progress);
  const bool chauffeur = DrivesPlayer(r, player), last = LastOne(r, bot);
  const uint32_t t = uint32_t(bot.target);
  const Vec to = r.Checkpoint(t), next = r.Checkpoint(t + 1);
  const float away = r.InAir() ? Distance(at, to) : Distance2D(at, to), width = Width(r) - (chauffeur ? 1.0f : 0.0f);  // the player beside them has to be there too
  if (me.outbound) {
    me.peak = std::max(me.peak, away);
    if (away < me.peak - 25.0f) me.outbound = false, bot.nearest = away, bot.nearest_at = now;
  } else if (away < bot.nearest - 2.0f) {
    bot.nearest = away, bot.nearest_at = now;
  }
  // Told of the next checkpoint in time not to brake for this one, but only where the way there still
  // leads through this one: straight on, or in a corner they can no longer cut. After the last one: on.
  if (!r.InAir() && !bot.ahead && !me.misses && away < std::max(28.0f, speed * 1.4f)) {
    const Vec way = to - at, onward = next - to, past = next - at;
    const float turn = std::cos(std::atan2(way.y, way.x) - std::atan2(onward.y, onward.x));
    const float aside = std::fabs(way.x * past.y - way.y * past.x) / std::max(1.0f, std::hypot(past.x, past.y));
    if (last || (turn > 0.75f && aside < 0.7f * width) || away < std::min(std::min(18.0f, width + 4.0f), 4.0f + 0.1f * speed * speed)) {
      bot.ahead = true;
      if (last) DriveOn(r, bot, to, me.told), bot.tasked_at = now, me.fetches = false;
      else Drive(r, bot, now);
    }
  }
  bot.died_at = 0;
  if (Through(r, was, at, t, width) || (chauffeur && int(r.Slot(0, 97)) > bot.passed)) {
    if (!Passed(r, player, now)) return DriveOn(r, bot, to, std::min(30.0f, TopSpeed(r, bot)));
    const bool told = bot.ahead, was_straight = bot.straight;
    NewLeg(r, bot, at, now);
    if (!told || was_straight != bot.straight) Drive(r, bot, now);
    return;
  }
  if (!me.outbound && bot.nearest < (r.InAir() ? 200.0f : width + 12.0f) && away > bot.nearest + (r.InAir() ? 90.0f : 20.0f)) {
    // Past it but not through it: back to it, as anyone would have to; and the third time, in the air the
    // second, from the last one again.
    me.misses++, me.outbound = true, me.peak = away;
    bot.ahead = false, bot.nearest_at = now;
    REXLOG_INFO("[online] {} has missed checkpoint {} by {:.0f} m and turns back", bot.name, t, std::max(0.0f, bot.nearest - Width(r)));
    if (r.InAir()) Hard(t);
    else bot.straight = away < 90.0f;
    if (me.misses > (r.InAir() ? 1 : 2)) AskBack(me, now, kHolds, kMissed);
    Drive(r, bot, now);
    return;
  }
  if (r.Armed() && r.InAir() && r.Get(kClass) == 2) JetGuns(r, player, now);
  if (r.Armed() && !r.InAir()) {
    UseItems(r, player, now, away);
    if (!me.follows) Fetch(r, player, at, was, speed, away, now);
  }
  const bool still = speed < (r.OnBicycles() ? 0.8f : 2.0f) || g.Call(kIsEntityUpsidedown, {bot.vehicle});
  if (!still) {
    bot.still_since = 0;
  } else if (!bot.still_since) {
    bot.still_since = now;
  } else if (now - bot.still_since > 3500) {
    // Against a wall: back a little, twice at most. A new task follows, see below.
    bot.still_since = 0;
    if (!r.InAir() && !r.OnBicycles() && bot.detour < 2 && !g.Call(kIsEntityUpsidedown, {bot.vehicle}) &&
        g.Call(kIsPedInVehicle, {bot.ped, bot.vehicle, 0})) {
      constexpr uint32_t kBackLeft = 13, kBack = 28;
      g.Call(kTaskVehicleTempAction, {bot.ped, bot.vehicle, bot.detour ? kBackLeft : kBack, r.OnWater() ? 2500u : 1500u});
      bot.detour++, bot.tasked_at = now - (r.OnWater() ? 5400 : 6400), me.told_at = now + (r.OnWater() ? 2600 : 1600), me.fetches = false;
    } else {
      AskBack(me, now, kHolds, r.InAir() ? kMissed : kStuck);
    }
    return;
  }
  if (now - bot.nearest_at > (r.InAir() ? 25000u : 18000u)) {  // round and round
    if (r.InAir()) Hard(t);
    AskBack(me, now, kHolds, r.InAir() ? kMissed : kStuck);
  } else if (r.InAir()) {
    if (now - bot.tasked_at > 900 && away > 70.0f) Drive(r, bot, now);
  } else if (me.follows) {
    if (!Follow(r, bot, at, now)) Drive(r, bot, now);
  } else if (now - bot.tasked_at > 8000 && !me.fetches) {
    Drive(r, bot, now);  // tasks can end early
  } else if (int32_t(now - me.told_at) > 300) {
    me.told_at = now;
    if (const float now_so = GroundSpeed(r, bot, at); std::fabs(now_so - me.told) > std::max(1.0f, 0.05f * me.told))
      me.told = now_so, g.Call(kSetDriveTaskCruiseSpeed, {bot.ped, F(now_so)});
  }
}

// Through the last ring and away, and out of sight some time later.
void FlyOn(const Race& r, uint32_t player, uint32_t now) {
  const Game& g = r.g;
  Bot& bot = g_match.bots[player - 1];
  Runner& me = g_field.runners[player];
  if (me.gone || !g.Exists(bot.vehicle) || g.Dead(bot.vehicle) || g.Dead(bot.ped)) return;  // or shot down on the last metres
  if (!bot.still_since) bot.still_since = now;
  if (now - bot.still_since < 12000) return;
  me.gone = true;
  g.Call(kSetEntityVisible, {bot.vehicle, 0});
  g.Call(kSetEntityCollision, {bot.vehicle, 0, 0});
  g.Call(kFreezeEntityPosition, {bot.vehicle, 1});
}

// In a race without contact they drive through each other and through the player. Aircraft do so in every
// race, or a pilot who does not look round would end it for others; those with guns can still be hit.
void KeepApart(const Race& r) {
  const Game& g = r.g;
  const uint32_t own = g.Call(kGetVehiclePedIsIn, {g.Call(kPlayerPedId, {}), 0});
  const auto apart = [&](uint32_t a, uint32_t b) {
    g.Call(kSetEntityNoCollisionEntity, {a, b, 1});
    g.Call(kSetEntityNoCollisionEntity, {b, a, 1});
  };
  std::array<Vec, kMaxPlayers> places{};
  std::array<bool, kMaxPlayers> there{};
  for (size_t i = 0; i < g_match.bots.size(); i++)
    if (there[i] = g_match.bots[i].vehicle && g.Exists(g_match.bots[i].vehicle); there[i]) places[i] = g.Coords(g_match.bots[i].vehicle);
  for (size_t i = 0; i < g_match.bots.size(); i++) {
    const uint32_t vehicle = g_match.bots[i].vehicle;
    if (!there[i]) continue;
    if (own && Distance(places[i], g_match.viewer) < 90.0f) apart(vehicle, own);
    for (size_t k = i + 1; k < g_match.bots.size(); k++)
      if (there[k] && g_match.bots[k].vehicle != vehicle && Distance(places[i], places[k]) < (r.InAir() ? 45.0f : 15.0f)) apart(vehicle, g_match.bots[k].vehicle);
  }
}

void DeleteRacers(const Game& g) {
  for (Bot& bot : g_match.bots) {
    ShowTag(g, bot, false);
    RemoveBlip(g, bot);
    g.Delete(bot.ped), g.Delete(bot.vehicle);
  }
}

}  // namespace

void race::Finish(const Race& r, uint32_t player, uint32_t time) {
  Bot& bot = g_match.bots[player - 1];
  if (bot.finished) return;
  bot.finished = true;
  bot.finish_time = time, bot.still_since = 0;
  r.Slot(player, 111, time);
  if (time != kNone) r.Slot(player, 112, bot.best_lap ? bot.best_lap : time);
  r.Slot(player, 87, 1);
  r.Slot(player, 0, kFinished);
  const uint32_t other = player ^ 1;
  if (r.InPairs() && other && other <= g_match.bots.size() && !Passenger(r, player)) {
    g_match.bots[other - 1].best_lap = bot.best_lap;
    Finish(r, other, time);
  }
}

namespace {

// What the others have earned, for the table of results: their own consoles would work it out.
// By place and length, a little more than half of the first one's for the second and so on.
void Winnings(const Race& r) {
  const uint32_t own_time = r.Slot(0, 87) ? r.Slot(0, 111) : kNone;
  for (uint32_t p = 1; p <= g_match.bots.size(); p++) {
    const Bot& bot = g_match.bots[p - 1];
    if (!bot.finished || bot.finish_time == kNone) continue;
    int ahead = own_time < bot.finish_time;
    for (const Bot& other : g_match.bots) ahead += other.finished && other.finish_time < bot.finish_time;
    if (r.InPairs()) ahead /= 2;
    const float minutes = std::clamp(float(bot.finish_time) / 60000.0f, 1.0f, 20.0f), share = std::max(0.12f, std::pow(0.62f, float(ahead)));
    r.Slot(p, 102, uint32_t(1900.0f * minutes * share) / 10 * 10);
    r.Slot(p, 103, uint32_t(290.0f * minutes * share) / 5 * 5);
  }
}

}  // namespace

void RaceTick(const Game& g) {
  const Race r{{g}};
  const uint32_t state = r.Get(kState), now = g.Call(kGetNetworkTime, {}), count = uint32_t(g_match.bots.size());
  if (!count || r.Flag(23)) return;  // the tutorial race has its own opponent
  for (uint32_t p = 1; p <= count; p++) {
    if (r.Slot(p, 6) != 70) BlankSlot(r, p);
    Present(g, p);
    g.SetGlobal(PlayerInfo(p), 2);
  }
  if (state >= 1 && state < 5) r.Set(kJoined, count + 1);
  if (state == 1 && !r.Flag(10)) r.Set(kGridMethod, 0);
  PairSlots(r);
  if (state == 0) return;

  if (g_match.vehicle_models.empty()) {
    ChooseVehicles(r);
    // Nobody is there yet: this loads the roads of the whole map, until the match ends.
    if (!r.InAir() && !r.OnWater()) KeepWorld(g, now);
  }
  const bool ready = ModelsReady(g);
  bool all = true;
  for (uint32_t p = 1; p <= count; p++) {
    Bot& bot = g_match.bots[p - 1];
    if (bot.ped || bot.out) continue;
    all = false;
    if (!r.Flag(10) || !ready || g_match.frame < g_match.entity_wait) continue;
    g_match.entity_wait = g_match.frame + 3;
    const bool alone = Passenger(r, p) && (p ^ 1) && ((p ^ 1) > count || g_match.bots[(p ^ 1) - 1].out);  // nobody to sit beside
    if (!alone && (CreateRacer(r, p) || Passenger(r, p) || ++bot.tries < 30)) continue;
    REXLOG_WARN("[online] no place on the grid for {}", bot.name);
    bot.out = true;
    r.Slot(p, 88, 1), r.Slot(p, 0, kPreStart);
  }
  const uint32_t own_stage = r.Slot(0, 0);
  if (state < 3 || own_stage < kRacing) {
    for (uint32_t p = 1; p <= count; p++) {
      const Bot& bot = g_match.bots[p - 1];
      if (bot.ped || bot.out) r.Slot(p, 120, all && r.Flag(14) ? 6 : 1), r.Slot(p, 91, 3);
    }
    return;
  }
  if (!g_match.started) {
    g_match.started = true;
    ForgetItems();
    g_field = {};
    REXLOG_INFO("[online] race with {} computer players, kind {} class {} mode {}{}", count, r.Get(kType), r.Get(kClass), r.Get(kMode),
                r.InPairs() ? ", in pairs" : "");
    for (uint32_t p = 1; p <= count; p++) {
      Bot& bot = g_match.bots[p - 1];
      r.Slot(p, 120, 7), r.Slot(p, 0, kRacing);
      if (bot.out) {
        Finish(r, p, kNone);
        continue;
      }
      if (Passenger(r, p)) continue;
      g.Call(kFreezeEntityPosition, {bot.vehicle, 0});
      if (r.InAir()) {  // from the air above the grid, as the job lets go of the player
        const bool heli = g.Call(kIsThisModelAHeli, {bot.vehicle_model}) != 0;
        if (heli) g.Call(kSetHeliBladesFullSpeed, {bot.vehicle}), g.Call(0x82D4EF68 /* SET_HELI_TURBULENCE_SCALAR */, {bot.vehicle, F(0.3f)});
        else g.Call(0x82D52EC0 /* SET_PLANE_TURBULENCE_MULTIPLIER */, {bot.vehicle, 0});
        g.Call(kSetVehicleForwardSpeed, {bot.vehicle, F(heli ? 1.0f : 35.0f)});  // the player's: 25
      }
      g_field.runners[p].was = g.Coords(bot.vehicle);
      NewLeg(r, bot, g.Coords(bot.vehicle), now);
      Drive(r, bot, now);
    }
  }
  const float seconds = std::clamp(float(now - g_match.last_time) / 1000.0f, 0.0f, 0.25f);
  g_match.last_time = now;
  const uint32_t own = g.Call(kPlayerPedId, {});
  const float own_progress = r.Slot(0, 87) ? 1e6f : Progress(r, int(r.Slot(0, 97)), std::min(r.Slot(0, 96), 69u), g.Coords(own));
  const bool time_up = r.Flag(11), over = r.Flag(3);
  if (!over) WatchField(r, now);
  if (r.Armed() && !r.InAir() && g_match.frame % 8 == 0) TendItems(r, now);
  for (uint32_t p = 1; p <= count; p++) {
    Bot& bot = g_match.bots[p - 1];
    if (!bot.finished && time_up) Finish(r, p, kNone);
    if (Passenger(r, p)) Ride(r, p, now);
    else if (!bot.finished) RaceOn(r, p, now, own_progress, seconds);
    else if (r.InAir()) FlyOn(r, p, now);
    if (over) r.Slot(p, 0, kLeaderboard), r.Slot(p, 122, 4);
    if ((g_match.frame + p) % 16 == 0 && bot.ped)
      ShowTag(g, bot, !over && Distance(g.Coords(bot.ped), g_match.viewer) < 90.0f);
    Votes(g, p);
  }
  if (over && !g_match.over) {
    g_match.over = true;
    uint32_t home = 0, ahead = 0;
    int least = 1 << 20;
    const uint32_t own_time = r.Slot(0, 87) ? r.Slot(0, 111) : kNone;
    for (const Bot& bot : g_match.bots) {
      const bool there = bot.finished && bot.finish_time != kNone;
      home += there, ahead += there && bot.finish_time < own_time;
      least = std::min(least, bot.passed);
    }
    Winnings(r);
    float alone = 0, helped = 0;
    int led = 0;
    for (const Runner& me : g_field.runners) alone += me.alone, helped += me.led, led += me.led_through;
    REXLOG_INFO("[online] race: by themselves {:.1f} % of the time; HELPED {} times over the number, {} without ground, {} missed rings, {} stuck; {} checkpoints moved along",
                100.0f * alone / std::max(1.0f, alone + helped), g_field.helped[kOverMany], g_field.helped[kNoGround], g_field.helped[kMissed], g_field.helped[kStuck], led);
    REXLOG_INFO("[online] race over: place {} of {}, {} computer players home, the last one passed {} of {}", ahead + 1, count + 1, home, least,
                r.Count() * std::max(1u, r.Get(kLaps)));
  }
  if (r.Get(kMode) == kNoContact || r.InAir()) KeepApart(r);
  if (own_stage == kLeaving) DeleteRacers(g);  // for the next job or for free roam
}

}  // namespace gtav::online::bots
