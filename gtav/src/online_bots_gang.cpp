// gtav - computer players in gang attacks (fm_hideout_controler): two to four people of the session who
// are not far away come by car, fight the gang beside the player and open some of the boxes; see
// online_bots.cpp.
//
// These attacks have no lobby and no teams. Whoever comes near takes part, with a slot of nine words
// from S616; the more take part, the tougher the gang (S392). The host makes the gang, six at a time,
// and counts its dead itself, whoever shot them. A box opens when it is really broken, and what was in
// it then lies there for whoever comes first.

#include "online_bots_mission.h"

namespace gtav::online::bots {

namespace {

constexpr uint32_t kSlots = 617, kSlotSize = 9;
enum Field : uint32_t { kState = 0, kStageSeen = 2, kDeaths = 3, kKills = 4, kPointedOut = 8 };
enum State : uint32_t { kPlaying = 2, kResults = 3 };
constexpr uint32_t kHostState = 166, kStage = 170, kCentre = 367, kRadius = 370, kDeadSoFar = 371, kGoal = 372;
enum Stage : uint32_t { kQuiet = 2, kFight = 3, kWon = 4 };  // quiet: the gang has seen nobody yet
constexpr uint32_t kEnemies = 172, kMaxEnemies = 6;          // network ids
constexpr uint32_t kBoxes = 460, kBoxSize = 15, kMaxBoxes = 5;
enum BoxField : uint32_t { kBoxId = 0, kBoxAt = 2, kBoxBits = 6, kBoxHolds = 7, kBoxGun = 8, kBoxThings = 11 };

struct Guest {
  uint32_t due = 0;        // when they come, or come back
  uint32_t car = 0, car_model = 0;
  float nearest = 1e9f;    // to the place, by car
  uint32_t nearest_at = 0, leaving_at = 0;
  uint32_t here_at = 0;    // on foot near the place
  uint32_t misses = 0;     // no road or no way to walk that nobody looks at
  int box = -1;
  uint32_t box_since = 0, shooting_since = 0;
  bool had_box = false;
  Vec stood;
  uint32_t stood_since = 0;
  bool again = false;      // has been lost on the way once
};

struct {
  uint32_t thread_id = 0, began_at = 0, fight_at = 0;
  std::array<Guest, kMaxPlayers> guests;
  bool gone = false;       // over: everyone goes their way
} g_gang;

struct Gang : View {
  uint32_t Slot(uint32_t p, uint32_t field) const { return Get(kSlots + kSlotSize * p + field); }
  void Slot(uint32_t p, uint32_t field, uint32_t v) const { Set(kSlots + kSlotSize * p + field, v); }
  uint32_t Box(uint32_t i, uint32_t field) const { return Get(kBoxes + kBoxSize * i + field); }
  Vec BoxAt(uint32_t i) const { return VecAt(kBoxes + kBoxSize * i + kBoxAt); }
  Vec VecAt(uint32_t s) const { return {GetFloat(s), GetFloat(s + 1), GetFloat(s + 2)}; }
  Vec Centre() const { return VecAt(kCentre); }
  uint32_t Thing(uint32_t id) const { return id && id != kNone && g.Call(kNetworkDoesNetworkIdExist, {id}) ? g.Call(kNetToEntity, {id}) : 0; }
  bool IsBox(uint32_t i) const {
    const Vec at = BoxAt(i);
    return at.x != 0 || at.y != 0;
  }
};

void Unneeded(const Game& g, uint32_t& entity) {
  if (g.Exists(entity)) wr(g.base, g.Scratch(), entity), g.Call(kSetEntityAsNoLongerNeeded, {g.Scratch()});
  entity = 0;
}

// The script lets go of each of the gang when it dies, so they are remembered from before.
void SeeGang(const Gang& s) {
  for (uint32_t i = 0; i < kMaxEnemies; i++)
    if (const uint32_t ped = s.Thing(s.Get(kEnemies + i)); ped && std::find(g_match.foes.begin(), g_match.foes.end(), ped) == g_match.foes.end())
      g_match.foes.push_back(ped);
  std::erase_if(g_match.foes, [&](uint32_t ped) {
    if (!s.g.Exists(ped)) return true;
    if (!s.g.Dead(ped)) return false;
    if (const int who = PlayerBehind(s.g, s.g.Call(kGetPedSourceOfDeath, {ped})); who > 0) {
      Bot& bot = g_match.bots[size_t(who - 1)];
      s.Slot(uint32_t(who), kKills, uint32_t(++bot.kills));
      REXLOG_INFO("[online] gang: {} has shot one of them, {} so far; {} of {} dead", bot.name, bot.kills, s.Get(kDeadSoFar), s.Get(kGoal));
    }
    return true;
  });
}

// Somewhere around the place that the player does not see: on a road, or where one can walk.
bool ComesFrom(const Gang& s, bool by_car, Vec& at, float& heading) {
  const Game& g = s.g;
  const Vec centre = s.Centre(), you = g.Coords(g.Call(kPlayerPedId, {}));
  const float turn = Random(0.0f, 6.2832f), away = by_car ? Random(170.0f, 290.0f) : Random(80.0f, 140.0f);
  const Vec near = centre + Vec{away * std::cos(turn), away * std::sin(turn), 0};
  if (by_car) {
    const uint32_t out = g.Scratch();
    if (!g.Call(kGetClosestVehicleNodeWithHeading, {F(near.x), F(near.y), F(near.z), out, out + 12, 1, F(3.0f), 0})) return false;
    at = {AsFloat(rd(g.base, out)), AsFloat(rd(g.base, out + 4)), AsFloat(rd(g.base, out + 8))};
    heading = HeadingOf(centre - at);
  } else {
    if (!SafePlace(g, near, at)) return false;
    heading = HeadingOf(centre - at);
  }
  const float off = Distance2D(at, centre);
  if (off < (by_car ? 120.0f : 60.0f) || off > (by_car ? 360.0f : 190.0f) || std::fabs(at.z - centre.z) > 70.0f) return false;
  const float from_you = Distance(at, you);
  if (from_you < (by_car ? 90.0f : 50.0f) || (from_you < 260.0f && g.OnScreen(at, 4.0f))) return false;
  return std::none_of(g_match.bots.begin(), g_match.bots.end(), [&](const Bot& b) { return b.ped && !b.died_at && Distance(g.Coords(b.ped), at) < 12.0f; });
}

bool Create(const Gang& s, uint32_t player, uint32_t now) {
  const Game& g = s.g;
  Bot& bot = g_match.bots[player - 1];
  Guest& guest = g_gang.guests[player];
  static constexpr uint32_t kCars[] = {Joaat("granger"), Joaat("sultan"), Joaat("baller"), Joaat("buffalo"), Joaat("sandking")};
  const bool by_car = (guest.misses / 24 + (bot.deaths ? 1 : 0)) % 2 == 0;  // on foot when they come back; the other way when that finds no place
  const uint32_t model = kCars[(player + bot.name.size()) % std::size(kCars)];
  if (by_car ? !ModelsReady(g, {model}) : !ModelsReady(g)) return false;
  Vec at;
  float heading = 0;
  if (!ComesFrom(s, by_car, at, heading)) {
    if (++guest.misses % 40 == 0) REXLOG_INFO("[online] gang: {} has nowhere to come from yet", bot.name);
    return false;
  }
  uint32_t car = 0, ped = 0;
  const uint32_t body = bot.woman ? kWoman : kMan;
  if (by_car) {
    car = g.Call(kCreateVehicle, {model, F(at.x), F(at.y), F(at.z + 0.4f), F(heading), 0, 0});
    if (!car) return false;
    ped = g.Call(kCreatePedInsideVehicle, {car, 26, body, kNone, 0, 0});
    if (!ped) {
      g.Delete(car);
      return false;
    }
    Customise(g, car, model);
    g.Call(kSetVehicleOnGroundProperly, {car});
    g.Call(kSetVehicleEngineOn, {car, 1, 1});
    guest.car_model = model;
  } else {
    ped = g.Call(kCreatePed, {26, body, F(at.x), F(at.y), F(at.z), F(heading), 0, 0});
    if (!ped) return false;
  }
  ShowTag(g, bot, false), RemoveBlip(g, bot);
  Unneeded(g, bot.ped), Unneeded(g, guest.car);
  bot.ped = ped, bot.vehicle = guest.car = car, bot.vehicle_model = car ? model : 0;
  bot.weapon = 0, bot.died_at = bot.down_at = 0, bot.prey = 0, bot.doing = Doing::kNothing;
  bot.detour = 0, bot.backing_until = 0, bot.boarding_at = 0, bot.nearer_at = 0;
  guest.nearest = 1e9f, guest.nearest_at = now, guest.leaving_at = guest.here_at = 0, guest.misses = 0;
  guest.box = -1, guest.stood = at, guest.stood_since = now;
  DressUp(g, bot);
  // On the player's side for the gang and for each other.
  const uint32_t side = g.Call(0x82D0DD30 /* GET_PED_RELATIONSHIP_GROUP_HASH */, {g.Call(kPlayerPedId, {})});
  MakeFighter(g, bot, side ? side : g.Global(1573775));
  AgainstMany(g, ped);
  g.Call(kSetPedAccuracy, {ped, uint32_t(18.0f + 22.0f * bot.skill)});
  Arm(g, bot, OwnGun(g, bot));
  g.Call(kSetBlockingOfNonTemporaryEvents, {ped, car != 0});  // keeps driving when shots fall
  AddBlip(g, bot, ped, 3, 0.7f);
  REXLOG_INFO("[online] gang: {} {} {}, {:.0f} m from the place", bot.name, bot.deaths ? "comes back" : "comes", car ? "by car" : "on foot", Distance2D(at, s.Centre()));
  return true;
}

uint32_t NearestFoe(const Game& g, const Vec& at, float reach) {
  uint32_t best = 0;
  for (uint32_t ped : g_match.foes)
    if (const float away = Distance(g.Coords(ped), at); away < reach && !g.Dead(ped)) best = ped, reach = away;
  return best;
}

// At the wheel: near to the place, and out. A road that does not lead there is walked from its end.
void Arrive(const Gang& s, Bot& bot, Guest& guest, uint32_t in, const Vec& at, uint32_t now) {
  const Game& g = s.g;
  const float left = Distance2D(at, s.Centre());
  if (left < guest.nearest - 4.0f) guest.nearest = left, guest.nearest_at = now;
  const bool stands = now - guest.nearest_at > (left < 170.0f ? 10000u : 45000u);
  const bool there = left < 48.0f || (left < 110.0f && NearestFoe(g, at, 40.0f));
  if (!guest.leaving_at && !there && !stands && bot.vehicle && g.Call(kIsVehicleDriveable, {in, 0})) {
    RoadTo(g, bot, s.Centre(), 18.0f + 7.0f * bot.skill, now);
    return;
  }
  if (guest.leaving_at && now - guest.leaving_at < 5000) return;
  if (!guest.leaving_at) REXLOG_INFO("[online] gang: {} gets out, {:.0f} m from the place", bot.name, left);
  guest.leaving_at = now, bot.doing = Doing::kNothing;
  g.Call(kTaskLeaveVehicle, {bot.ped, in, 0});
}

// How many of the boxes the computer players may have: about half, the rest is the player's.
int BoxesForThem(const Gang& s) {
  int all = 0;
  for (uint32_t i = 0; i < kMaxBoxes; i++) all += s.IsBox(i);
  return all / 2;
}

bool WantsBox(const Gang& s, uint32_t player, const Vec& at, uint32_t now) {
  Guest& guest = g_gang.guests[player];
  if (guest.box >= 0) return true;
  if (guest.had_box || now - g_gang.fight_at < 20000) return false;
  int taken = 0;
  for (const Guest& other : g_gang.guests) taken += other.had_box || other.box >= 0;
  if (taken >= BoxesForThem(s)) return false;
  const Vec you = s.g.Coords(s.g.Call(kPlayerPedId, {}));
  float reach = 90.0f;
  for (uint32_t i = 0; i < kMaxBoxes; i++) {
    if (!s.IsBox(i) || (s.Box(i, kBoxBits) & 1) || !s.Thing(s.Box(i, kBoxId))) continue;
    const Vec box = s.BoxAt(i);
    if (std::any_of(g_gang.guests.begin(), g_gang.guests.end(), [&](const Guest& other) { return other.box == int(i); })) continue;
    if (const float away = Distance(at, box); away < reach && Distance(you, box) > 10.0f && !NearestFoe(s.g, box, 20.0f)) reach = away, guest.box = int(i);
  }
  if (guest.box < 0) return false;
  guest.box_since = now, guest.shooting_since = 0;
  REXLOG_INFO("[online] gang: {} goes for box {}, {:.0f} m", g_match.bots[player - 1].name, guest.box, reach);
  return true;
}

// Breaks a box from a few steps away and walks over what was in it. The game gives such things only to
// people at the controls of a console: for the others it is taken away here once they stand on it.
void OpenBox(const Gang& s, uint32_t player, const Vec& at, uint32_t now) {
  constexpr uint32_t kTaskShootAtEntity = 0x82D5A4A0, kInBursts = 0xC6EE6B4C;
  const Game& g = s.g;
  Bot& bot = g_match.bots[player - 1];
  Guest& guest = g_gang.guests[player];
  const uint32_t i = uint32_t(guest.box);
  const auto done = [&](const char* how) {
    REXLOG_INFO("[online] gang: {} {} box {}", bot.name, how, i);
    guest.box = -1, guest.had_box = true, bot.doing = Doing::kNothing, bot.prey = 0;
  };
  if (now - guest.box_since > 75000) return done("gives up");
  const auto walk = [&](const Vec& to) {
    if (bot.doing == Doing::kGoing && now - bot.tasked_at < 3000) return;
    WalkTo(g, bot, to, now);
    bot.doing = Doing::kGoing, bot.tasked_at = now;
  };
  if (!(s.Box(i, kBoxBits) & 1)) {
    const uint32_t box = s.Thing(s.Box(i, kBoxId));
    if (!box) return done("has lost");
    const Vec there = g.Coords(box);
    const float away = Distance(at, there);
    const bool sees = away < 9.0f && g.Call(kHasEntityClearLosToEntity, {bot.ped, box, 17});
    if (!sees && !(away < 3.0f && guest.shooting_since)) return walk(there);
    if (bot.doing == Doing::kStopping && now - bot.tasked_at < 2600) return;
    if (!guest.shooting_since) guest.shooting_since = now;
    if (now - guest.shooting_since > 25000) return done("cannot break");
    if (Distance(g.Coords(g.Call(kPlayerPedId, {})), there) < 4.0f) return;  // not with the player beside it
    g.Call(kSetCurrentPedWeapon, {bot.ped, bot.weapon, 1});
    g.Call(kTaskShootAtEntity, {bot.ped, box, 2400, kInBursts});
    bot.doing = Doing::kStopping, bot.tasked_at = now;
    return;
  }
  for (uint32_t k = 0; k < 3; k++) {
    uint32_t thing = s.Box(i, kBoxThings + k);
    if (!g.Exists(thing)) continue;
    const Vec there = g.Coords(thing);
    if (Distance2D(at, there) > 1.1f || std::fabs(at.z - there.z) > 1.8f) return walk(there);
    const uint32_t kind = s.Box(i, kBoxHolds);
    g.Delete(thing);
    if (kind == 2 && k < 2)
      if (const uint32_t gun = g.Call(kGetWeaponFromPickup, {s.Box(i, kBoxGun)})) Arm(g, bot, gun);
    REXLOG_INFO("[online] gang: {} takes {} out of box {}", bot.name, k == 2 || kind == 0 ? "money" : kind == 2 ? "a gun" : "ammunition", i);
    return;  // the next one after this
  }
  done("has emptied");
}

void Fight(const Gang& s, uint32_t player, const Vec& at, uint32_t now) {
  const Game& g = s.g;
  Bot& bot = g_match.bots[player - 1];
  const bool gone = !bot.prey || !g.Exists(bot.prey) || g.Dead(bot.prey);
  if (gone || now - bot.chosen_at > 7000) {
    uint32_t best = 0;
    float least = 1e9f;
    for (uint32_t ped : g_match.foes) {
      if (g.Dead(ped)) continue;
      float cost = Distance(g.Coords(ped), at) * (ped == bot.prey ? 0.7f : Random(0.85f, 1.2f));
      for (const Bot& other : g_match.bots) cost *= &other != &bot && other.prey == ped ? 1.3f : 1.0f;  // not all at one
      if (cost < least) least = cost, best = ped;
    }
    bot.chosen_at = now;
    if (!best) {  // between two groups of them: into the middle
      bot.prey = 0;
      if (Distance2D(at, s.Centre()) < 22.0f || (bot.doing == Doing::kElsewhere && now - bot.tasked_at < 5000)) return;
      WalkTo(g, bot, s.Centre() + Vec{Random(-9.0f, 9.0f), Random(-9.0f, 9.0f), 0}, now);
      bot.doing = Doing::kElsewhere, bot.tasked_at = now;
      return;
    }
    GoFor(g, bot, best, now);
    return;
  }
  GoFor(g, bot, bot.prey, now);
}

void Act(const Gang& s, uint32_t player, uint32_t stage, uint32_t now) {
  const Game& g = s.g;
  Bot& bot = g_match.bots[player - 1];
  Guest& guest = g_gang.guests[player];
  const Vec at = g.Coords(bot.ped);
  if (Distance(at, guest.stood) > 3.0f) guest.stood = at, guest.stood_since = now;
  if (!guest.again && now - guest.stood_since > 60000 && Distance2D(at, s.Centre()) > 90.0f && !g.OnScreen(at, 3.0f)) {
    guest.again = true, guest.due = now, bot.vehicle = 0;
    ShowTag(g, bot, false), RemoveBlip(g, bot);
    REXLOG_WARN("[online] {} HELPED: stuck for a minute {:.0f} m from the gang, sets out again from another road", bot.name, Distance2D(at, s.Centre()));
    return Unneeded(g, bot.ped);
  }
  Recover(g, bot, now);
  if (const uint32_t in = g.Call(kGetVehiclePedIsIn, {bot.ped, 0})) return Arrive(s, bot, guest, in, at, now);
  if (bot.vehicle) {  // out of it
    bot.vehicle = 0, bot.doing = Doing::kNothing, bot.detour = 0, bot.nearer_at = 0;
    g.Call(kSetBlockingOfNonTemporaryEvents, {bot.ped, 0});
  }
  const float left = Distance2D(at, s.Centre());
  if (!guest.here_at && left < 75.0f) guest.here_at = now;
  // They do not begin without the player, but nor do they wait for ever.
  if (stage == kQuiet && !NearestFoe(g, at, 24.0f) && !(guest.here_at && now - guest.here_at > 35000)) {
    if (left > 60.0f) {
      if (bot.doing == Doing::kGoing && now - bot.tasked_at < 3500) return;
      WalkTo(g, bot, s.Centre(), now);
      bot.doing = Doing::kGoing, bot.tasked_at = now;
    } else if (bot.doing != Doing::kStopping) {
      g.Call(kTaskStandStill, {bot.ped, kNone});
      bot.doing = Doing::kStopping, bot.tasked_at = now;
    }
    return;
  }
  if (WantsBox(s, player, at, now) && (stage >= kWon || !NearestFoe(g, at, 14.0f))) return OpenBox(s, player, at, now);
  if (stage <= kFight) return Fight(s, player, at, now);
  if (bot.doing != Doing::kStopping) g.Call(kTaskStandStill, {bot.ped, kNone}), bot.doing = Doing::kStopping, bot.tasked_at = now;
}

void Down(const Gang& s, uint32_t player, uint32_t now) {
  Bot& bot = g_match.bots[player - 1];
  Guest& guest = g_gang.guests[player];
  bot.died_at = now, bot.deaths++;
  s.Slot(player, kDeaths, uint32_t(bot.deaths));
  guest.due = now + uint32_t(9000 + Random(7000)), guest.box = -1;
  bot.vehicle = 0;
  ShowTag(s.g, bot, false);
  RemoveBlip(s.g, bot);
  REXLOG_INFO("[online] gang: {} is down, {} times", bot.name, bot.deaths);
}

void AllGo(const Game& g) {
  g_gang.gone = true;
  for (uint32_t p = 1; p <= g_match.bots.size(); p++) {
    Bot& bot = g_match.bots[p - 1];
    Guest& guest = g_gang.guests[p];
    if (bot.vehicle && !g.Call(kIsPedInVehicle, {bot.ped, bot.vehicle, 0})) bot.vehicle = 0;
    if (bot.vehicle) guest.car = 0;
    Release(g, bot, bot.vehicle != 0);
    Unneeded(g, guest.car);
    if (guest.car_model) g.Call(kSetModelAsNoLongerNeeded, {guest.car_model}), guest.car_model = 0;
  }
  ForgetWorld(g);
  REXLOG_INFO("[online] gang: over, everyone goes their way");
}

}  // namespace

void GangTick(const Game& g) {
  const Gang s{{g}};
  const uint32_t count = uint32_t(g_match.bots.size()), now = g.Call(kGetNetworkTime, {});
  if (!count) return;
  if (g_gang.thread_id != g_match.thread_id) g_gang = {}, g_gang.thread_id = g_match.thread_id;
  g_match.side = {};
  const uint32_t state = s.Slot(0, kState), stage = s.Get(kStage);
  for (uint32_t p = 1; p <= count; p++) {
    s.Slot(p, kState, std::min<uint32_t>(state, kPlaying));
    s.Slot(p, kStageSeen, s.Slot(0, kStageSeen));
    s.Slot(p, kPointedOut, kNone);
  }
  if (g_gang.gone || s.Get(kHostState) == 0) return;
  if (state >= kResults) return AllGo(g);  // won, or the player has left the place
  if (state != kPlaying) return;
  if (!g_gang.began_at) {
    g_gang.began_at = now;
    for (uint32_t p = 1; p <= count; p++) g_gang.guests[p].due = now + 2500 * p + uint32_t(Random(9000));
    const Vec centre = s.Centre();
    REXLOG_INFO("[online] gang attack at {:.0f} {:.0f} {:.0f}, {:.0f} m around it, {} to fight, {} boxes for {} computer players", centre.x, centre.y,
                centre.z, s.GetFloat(kRadius), s.Get(kGoal), BoxesForThem(s), count);
  }
  if (stage != g_match.stage) {
    REXLOG_INFO("[online] gang attack: stage {}, {} of {} dead", stage, s.Get(kDeadSoFar), s.Get(kGoal));
    g_match.stage = stage, g_match.stage_at = now;
    if (stage >= kFight && !g_gang.fight_at) g_gang.fight_at = now;
  }
  KeepWorld(g, now);
  if (g_match.frame % 8 == 0) SeeGang(s);

  // They come one at a time, and those who fell come back as long as there is something left to fight.
  const bool worth_it = stage <= kFight && int(s.Get(kGoal)) - int(s.Get(kDeadSoFar)) > 2;
  if (worth_it && g_match.frame >= g_match.entity_wait) {
    for (uint32_t p = 1; p <= count; p++) {
      const Bot& bot = g_match.bots[p - 1];
      if ((bot.ped && !bot.died_at) || int32_t(now - g_gang.guests[p].due) < 0) continue;
      g_match.entity_wait = g_match.frame + 10;
      Create(s, p, now);
      break;
    }
  }
  for (uint32_t p = 1; p <= count; p++) {
    Bot& bot = g_match.bots[p - 1];
    if (!bot.ped || bot.died_at) continue;
    if (!g.Exists(bot.ped) || g.Dead(bot.ped)) {
      Down(s, p, now);
      continue;
    }
    if ((g_match.frame + p) % 8) continue;
    Act(s, p, stage, now);
    if (!bot.ped) continue;
    const Vec at = g.Coords(bot.ped);
    ShowTag(g, bot, Distance(at, g_match.viewer) < 80.0f && g.OnScreen(at, 0.6f));
  }
}

}  // namespace gtav::online::bots
