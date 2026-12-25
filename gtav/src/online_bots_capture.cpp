// gtav - computer players in capture: bags and cases to carry home, cars and planes to steal; see
// online_bots_mission.cpp.
//
// The host looks at the world itself for who carries what: a bag on someone's back, someone at the
// wheel. Being home with it is told to it in an event by everyone's own console, together with the
// points; for these people that is done here, on the script's own terms: the bag on their back and
// they inside the circle, or the vehicle standing in it. The game hands bags only to real players who
// touch them; for the others the touch is looked for here.

#include "online_bots_mission.h"

namespace gtav::online::bots {

namespace {

constexpr uint32_t kObjects = 12, kVehicles = 30;
enum Kind : uint32_t { kDeliver = 1, kKeep = 11 };

struct Capture : Mission {
  explicit Capture(const Mission& m) : Mission(m) {}
  // The things of the job and what a team has to do with them, now.
  uint32_t Object(uint32_t o) const { return Thing(Get(14014 + o)); }
  uint32_t ObjectKind(uint32_t o, int t) const {
    return Get(16257 + 5 * o + uint32_t(t)) == Rule(t) && Rule(t) < kRules ? Get(11338 + 5 * o + uint32_t(t)) : 0;
  }
  int Holder(uint32_t o) const { return int(Get(12191 + o)); }
  int Driver(uint32_t v) const { return int(Get(10274 + v)); }
  bool Home(uint32_t o, int t) const { return Get(11398 + uint32_t(t)) >> o & 1; }  // a bag that lies in the base
  Vec Base(int t) const { return g.GlobalVec(1594726 + 5254 * uint32_t(t) + 3 * Rule(t)); }
  float BaseRadius(int t) const {
    const float r = g.GlobalFloat(1594830 + 5254 * uint32_t(t) + Rule(t));
    return r > 0 ? r : 10.0f;
  }
};

bool OnBack(const Game& g, uint32_t object, uint32_t ped) { return g.Call(kIsEntityAttachedToEntity, {object, ped}) != 0; }

// Points for a team are the slot's (the total) and the rule's own count (the target).
void Score(const Capture& c, uint32_t player) {
  const int team = g_match.side[player];
  const uint32_t points = Mission::Points(c.g.Global(c.TeamAt(team) + 1628 + c.Rule(team)));
  c.Add(player, Mission::kScore, points);
  c.Set(uint32_t(11962 + team), c.Get(uint32_t(11962 + team)) + points);
  REXLOG_INFO("[online] {} has brought one home, team {} has {}", g_match.bots[player - 1].name, team, c.Get(uint32_t(11957 + team)) + points);
}

void LetGo(const Capture& c, uint32_t player) {
  Bot& bot = g_match.bots[player - 1];
  if (bot.cargo >= 0 && !bot.lent) {
    const uint32_t object = c.Object(uint32_t(bot.cargo));
    if (object && OnBack(c.g, object, bot.ped)) c.g.Call(kDetachPortablePickup, {object});
  }
  bot.cargo = -1;
  c.Slot(player, Mission::kObjectsHeld, 0);
}

// ---- bags and cases -----------------------------------------------------------------------------

// Nobody goes for something that is a whole county away, nor on foot after someone who flies.
constexpr float kOutOfReach = 3000.0f, kFlownOff = 500.0f;

bool BeyondReach(const Game& g, uint32_t me, uint32_t who, float away) {
  return away > kOutOfReach || (away > kFlownOff && g.Call(kIsPedInFlyingVehicle, {who}) && !g.Call(kIsPedInFlyingVehicle, {me}));
}

// Which one to go for: near ones first, those of the enemy only when nothing lies about.
int ChooseObject(const Capture& c, uint32_t player) {
  const int team = g_match.side[player];
  const Vec at = c.g.Coords(g_match.bots[player - 1].ped);
  int best = -1;
  float least = 1e9f;
  for (uint32_t o = 0; o < kObjects; o++) {
    const uint32_t kind = c.ObjectKind(o, team);
    if (kind != kDeliver && kind != kKeep) continue;
    const uint32_t object = c.Object(o);
    if (!object || (kind == kKeep && c.Home(o, team))) continue;
    const int holder = c.Holder(o);
    if (holder >= 0 && !Enemies(player, uint32_t(holder))) continue;
    float cost = Distance(c.g.Coords(object), at);
    for (uint32_t p = 1; p <= g_match.bots.size(); p++)  // one each, as far as there are enough
      if (p != player && g_match.side[p] == team && g_match.bots[p - 1].wants == int(o)) cost += 120;
    for (int t = 0; t < c.Teams(); t++)
      if (t != team && kind == kKeep && c.Home(o, t)) cost += 80;
    if (holder >= 0) cost += 60;
    if (cost < least) least = cost, best = int(o);
  }
  return best;
}

bool Carry(const Capture& c, uint32_t player, uint32_t now) {
  const Game& g = c.g;
  Bot& bot = g_match.bots[player - 1];
  const int team = g_match.side[player];
  const uint32_t o = uint32_t(bot.cargo), object = c.Object(o);
  if (!object || !OnBack(g, object, bot.ped)) {
    if (object && now - bot.took_at < 1500) return true;  // it takes a moment to be on their back
    bot.cargo = -1;
    c.Slot(player, Mission::kObjectsHeld, 0);
    return false;
  }
  const Vec at = g.Coords(bot.ped), base = c.Base(team);
  const float radius = c.BaseRadius(team);
  const bool keep = c.ObjectKind(o, team) == kKeep;
  if (Distance2D(at, base) < radius * (keep ? 0.5f : 0.9f) && std::fabs(at.z - base.z) < 2.0f) {
    if (keep) {
      if (!bot.home_since) bot.home_since = now;
      if (!c.Home(o, team) && now - bot.home_since < 1500) return true;
      LetGo(c, player);
    } else if (c.Holder(o) == int(player)) {
      uint32_t gone = object;
      g.Call(kDetachPortablePickup, {object});
      Score(c, player);
      g.Delete(gone);
      bot.cargo = -1;
      c.Slot(player, Mission::kObjectsHeld, 0);
    }
    return true;
  }
  bot.home_since = 0;
  GoTo(c, player, base, now);
  return true;
}

// The last steps to a bag.
struct Reach {
  uint32_t object = 0, since = 0, asked_at = 0;
};
std::array<Reach, kMaxPlayers> g_reach;

bool Fetch(const Capture& c, uint32_t player, uint32_t now) {
  const Game& g = c.g;
  Bot& bot = g_match.bots[player - 1];
  if (bot.cargo >= 0) return Carry(c, player, now);
  if (bot.wants < 0 || now - bot.wanted_at > 4000) bot.wants = ChooseObject(c, player), bot.wanted_at = now;
  if (bot.wants < 0) return false;
  const uint32_t o = uint32_t(bot.wants), object = c.Object(o);
  if (!object) {
    bot.wants = -1;
    return false;
  }
  if (g.Call(kIsEntityAttachedToAnyPed, {object})) {
    const uint32_t owner = g.Call(kGetEntityAttachedTo, {object});
    if (owner && !g.Dead(owner)) {
      if (const int who = PlayerBehind(g, owner); who >= 0 && !Enemies(player, uint32_t(who))) {  // one of ours has it
        bot.wants = -1;
        return false;
      }
      Chase(g, player, owner, now);
      return true;
    }
    g.Call(kDetachPortablePickup, {object});
    return true;
  }
  const Vec at = g.Coords(bot.ped), there = g.Coords(object);
  const float away = Distance2D(at, there), up = std::fabs(at.z - there.z);
  const uint32_t in = g.Call(kGetVehiclePedIsIn, {bot.ped, 0});
  Reach& reach = g_reach[player];
  if (reach.object != object || away > 8.0f) reach = {object};
  const bool touches = !in && away < 1.2f && up < 1.7f;
  const bool helped = !touches && !in && reach.since && now - reach.since > 40000 && away < 3.0f && up < 3.0f;
  if (touches || helped) {
    if (helped) REXLOG_WARN("[online] HELPED: {} takes object {} from {:.1f} m, found no way to touch it", bot.name, o, Distance(at, there));
    reach = {};
    g.Call(kAttachPortablePickup, {object, bot.ped});
    bot.cargo = int(o), bot.lent = false, bot.took_at = now, bot.wants = -1, bot.doing = Doing::kNothing;
    c.Slot(player, Mission::kObjectsHeld, 1);
    REXLOG_INFO("[online] {} has picked up object {}", bot.name, o);
    return true;
  }
  if (away < 6.0f && up < 3.0f) {  // right up to it; every other time round whatever is in the way
    if (!reach.since) reach.since = now;
    if ((now - reach.since) % 16000 < 8000) {
      if (now - reach.asked_at < (in ? 4000u : 2000u)) return true;
      reach.asked_at = now;
      if (in) g.Call(kTaskLeaveVehicle, {bot.ped, in, 0});
      else g.Call(kTaskGoStraightToCoord, {bot.ped, F(there.x), F(there.y), F(there.z), F(2.0f), 4000, F(40000.0f), F(0.2f)});
      bot.doing = Doing::kGoing, bot.tasked_at = now;
      return true;
    }
  }
  if (Pressed(g, player, 26.0f) && (now + 977 * player) % 14000 < 10000) Hunt(g, player, now);
  else GoTo(c, player, there, now);
  return true;
}

// ---- cars and planes ----------------------------------------------------------------------------

int ChooseVehicle(const Capture& c, uint32_t player) {
  const int team = g_match.side[player];
  const Vec at = c.g.Coords(g_match.bots[player - 1].ped);
  int best = -1;
  float least = 1e9f;
  for (uint32_t v = 0; v < kVehicles; v++) {
    if (c.VehicleKind(v, team) != kDeliver) continue;
    const uint32_t vehicle = c.Vehicle(v);
    if (!vehicle || !c.g.Call(kIsVehicleDriveable, {vehicle, 0})) continue;
    const uint32_t driver = c.g.Call(kGetPedInVehicleSeat, {vehicle, kNone});
    const int who = PlayerBehind(c.g, driver);
    if (who >= 0 && !Enemies(player, uint32_t(who))) continue;
    float cost = Distance(c.g.Coords(vehicle), at) + (who >= 0 ? 60.0f : 0.0f);
    if (who >= 0 ? BeyondReach(c.g, g_match.bots[player - 1].ped, driver, cost) : cost > kOutOfReach) continue;
    for (uint32_t p = 1; p <= g_match.bots.size(); p++)
      if (p != player && g_match.side[p] == team && g_match.bots[p - 1].wants == int(v)) cost += 150;
    if (cost < least) least = cost, best = int(v);
  }
  return best;
}

// Someone who brings an aircraft home: down on a runway or a clear spot, then into the base.
struct Homing {
  uint32_t vehicle = 0, took_at = 0;
  uint32_t near_at = 0;                  // when they came near the base
  uint32_t up_until = 0;                 // a helicopter that came down beside it goes up again
  uint32_t rolled_at = 0, gained_at = 0;  // a plane on its wheels: the last step, and when it last got nearer
  float least = 0;
  bool stands = false, helped = false;
};
std::array<Homing, kMaxPlayers> g_homing;

// From where the plane has come to a stop to the base, as slowly as anyone would.
void RollHome(const Game& g, Bot& bot, Homing& h, const Vec& base, uint32_t now) {
  const Vec at = g.Coords(bot.vehicle);
  const float away = Distance2D(at, base);
  if (!h.rolled_at) {
    g.Call(kClearPedTasks, {bot.ped});  // off the brakes
    h.rolled_at = h.gained_at = now, h.least = away;
    REXLOG_INFO("[online] {} rolls to the base, {:.0f} m", bot.name, away);
  }
  const float seconds = std::min(0.3f, 0.001f * float(now - h.rolled_at));
  h.rolled_at = now;
  if (away < h.least - 1.0f) h.least = away, h.gained_at = now;
  // Something in the way: past it, on one side and then on the other.
  const uint32_t stuck = now - h.gained_at;
  const float aside = stuck < 14000 ? 0.0f : stuck / 7000 % 2 ? 60.0f : -60.0f;
  const float heading = AsFloat(g.Call(kGetEntityHeading, {bot.vehicle}));
  const float turn = std::remainder(HeadingOf(base - at) + aside - heading, 360.0f);
  if (std::fabs(turn) > 0.5f) g.Call(kSetEntityHeading, {bot.vehicle, F(heading + std::clamp(turn, -24.0f * seconds, 24.0f * seconds))});
  g.Call(kSetVehicleForwardSpeed, {bot.vehicle, F(std::fabs(turn) > 30.0f ? 2.5f : std::clamp(0.4f * away, 2.5f, 8.0f))});
}

// True when it stands in the base.
bool LandHome(const Capture& c, uint32_t player, const Vec& base, float radius, bool plane, uint32_t now) {
  const Game& g = c.g;
  Bot& bot = g_match.bots[player - 1];
  Homing& h = g_homing[player];
  const uint32_t vehicle = bot.vehicle;
  if (h.vehicle != vehicle || h.took_at != bot.took_at) h = {}, h.vehicle = vehicle, h.took_at = bot.took_at;
  const float away = Distance2D(g.Coords(vehicle), base);
  if (h.stands && away < radius) return true;
  h.stands = false, bot.doing = Doing::kNothing;
  if (!h.near_at && away < 1500.0f) h.near_at = now;
  const bool late = h.near_at && now - h.near_at > (plane ? 420000u : 240000u), blocked = h.rolled_at && now - h.gained_at > 60000;
  if ((late || blocked) && !h.helped) {
    REXLOG_WARN("[online] HELPED: {} is put down at the base, {:.0f} m, {}", bot.name, away, blocked ? "cannot roll there" : "has found no way to land");
    g.Call(kSetEntityCoords, {vehicle, F(base.x), F(base.y), F(base.z), 1, 0, 0, 1});
    g.Call(kSetVehicleForwardSpeed, {vehicle, 0});
    g.Call(kSetVehicleOnGroundProperly, {vehicle});
    h.helped = h.stands = true;
    return true;
  }
  const float inside = 0.8f * radius;
  if (h.rolled_at) {
    if (away < inside) return h.stands = true;
    RollHome(g, bot, h, base, now);
    return false;
  }
  if (int32_t(now - h.up_until) < 0 || !FlyTo(c, player, base, inside, true, now)) return false;
  if (away < inside) return h.stands = true;
  if (plane) {
    RollHome(g, bot, h, base, now);
    return false;
  }
  constexpr uint32_t kGo = 4;
  const float over = base.z + 25.0f;
  g.Call(kTaskHeliMission, {bot.ped, vehicle, 0, 0, F(base.x), F(base.y), F(over), kGo, F(15.0f), F(3.0f), F(-1.0f), uint32_t(std::max(40, int(over))), 20, F(-1.0f), 0});
  h.up_until = now + 10000;
  LeaveGround(player);
  REXLOG_INFO("[online] {} has landed {:.0f} m from the base, tries again", bot.name, away);
  return false;
}

bool Drive(const Capture& c, uint32_t player, uint32_t now) {
  const Game& g = c.g;
  Bot& bot = g_match.bots[player - 1];
  const int team = g_match.side[player];
  const uint32_t v = uint32_t(bot.cargo), vehicle = c.Vehicle(v);
  if (!vehicle || vehicle != bot.vehicle || g.Call(kGetPedInVehicleSeat, {vehicle, kNone}) != bot.ped) {
    if (vehicle && now - bot.took_at < 2000) return true;
    bot.cargo = -1, bot.vehicle = 0, bot.lent = false;
    c.Slot(player, Mission::kVehicle, kNone), c.Slot(player, Mission::kVehiclesHeld, 0);
    return false;
  }
  const Vec at = g.Coords(vehicle), base = c.Base(team);
  const float away = Distance2D(at, base), radius = c.BaseRadius(team);
  const bool plane = g.Call(kIsThisModelAPlane, {bot.vehicle_model}) != 0;
  if (plane || g.Call(kIsThisModelAHeli, {bot.vehicle_model})) {  // they land: planes where there is a runway, helicopters anywhere
    if (!LandHome(c, player, base, radius, plane, now)) return true;
  } else if (away >= radius * 0.8f) {
    GoTo(c, player, base, now);
    return true;
  }
  if (bot.doing != Doing::kStopping) {
    g.Call(kTaskVehicleTempAction, {bot.ped, vehicle, 1, 3000});
    bot.doing = Doing::kStopping, bot.tasked_at = now;
  }
  if (AsFloat(g.Call(kGetEntitySpeed, {vehicle})) > 1.5f && now - bot.tasked_at < 4000) return true;
  // Nobody's any more: the host puts the next one where this one was.
  bot.arrival = 0;
  Tell(c, player, kVehicleHome, v, c.Get(16106 + 5 * v + uint32_t(team)), now);
  Score(c, player);
  g.Call(kTaskLeaveVehicle, {bot.ped, vehicle, 0});
  g.Call(kSetVehicleDoorsLockedForAllPlayers, {vehicle, 1});
  c.Add(player, Mission::kVehiclesHome, 1);
  c.Slot(player, Mission::kVehicle, kNone), c.Slot(player, Mission::kVehiclesHeld, 0);
  bot.cargo = -1, bot.vehicle = 0, bot.lent = false, bot.wants = -1, bot.busy_until = now + 3000, bot.doing = Doing::kNothing;
  return true;
}

bool Steal(const Capture& c, uint32_t player, uint32_t now) {
  const Game& g = c.g;
  Bot& bot = g_match.bots[player - 1];
  if (bot.cargo >= 0) return Drive(c, player, now);
  if (bot.wants < 0 || (now - bot.wanted_at > 5000 && !bot.boarding_at)) bot.wants = ChooseVehicle(c, player), bot.wanted_at = now;
  if (bot.wants < 0) return false;
  const uint32_t v = uint32_t(bot.wants), vehicle = c.Vehicle(v);
  if (!vehicle) {
    bot.wants = -1, bot.boarding_at = 0;
    return false;
  }
  const uint32_t driver = g.Call(kGetPedInVehicleSeat, {vehicle, kNone});
  if (driver == bot.ped) {
    bot.cargo = int(v), bot.lent = true, bot.vehicle = vehicle, bot.vehicle_model = g.Call(kGetEntityModel, {vehicle});
    bot.took_at = now, bot.boarding_at = 0, bot.doing = Doing::kNothing;
    c.Slot(player, Mission::kVehicle, v), c.Slot(player, Mission::kVehiclesHeld, 1);
    REXLOG_INFO("[online] {} has taken vehicle {}", bot.name, v);
    return true;
  }
  if (driver && !g.Dead(driver)) {
    bot.boarding_at = 0;
    if (PlayerBehind(g, driver) < 0 || Enemies(player, uint32_t(PlayerBehind(g, driver)))) Chase(g, player, driver, now);
    else bot.wants = -1;
    return true;
  }
  const Vec at = g.Coords(bot.ped), there = g.Coords(vehicle);
  if (Distance(at, there) > 12.0f) {
    bot.boarding_at = 0;
    if (Pressed(g, player, 26.0f) && (now + 977 * player) % 14000 < 10000) Hunt(g, player, now);
    else GoTo(c, player, there, now);
    return true;
  }
  if (!bot.boarding_at) {
    g.Call(kTaskEnterVehicle, {bot.ped, vehicle, kNone, kNone, F(2.0f), 1, 0});
    bot.boarding_at = bot.tasked_at = now, bot.doing = Doing::kElsewhere;
  } else if (now - bot.boarding_at > 45000) {
    REXLOG_WARN("[online] HELPED: {} is put into vehicle {}, the door has not let them in for 45 s", bot.name, v);
    g.Call(kSetPedIntoVehicle, {bot.ped, vehicle, kNone});
    bot.boarding_at = bot.tasked_at = now;
  } else if (now - bot.tasked_at > 9000) {  // once more
    g.Call(kTaskEnterVehicle, {bot.ped, vehicle, kNone, kNone, F(2.0f), 1, 0});
    bot.tasked_at = now;
  }
  return true;
}

// A free one stands close by, and home is far off: whoever is here takes one, nobody walks home to
// guard an empty base.
bool OneAtHand(const Capture& c, uint32_t player) {
  constexpr float kFarFromHome = 1200.0f, kAtHand = 300.0f;
  const int team = g_match.side[player];
  const Vec at = c.g.Coords(g_match.bots[player - 1].ped);
  if (Distance2D(at, c.Base(team)) < kFarFromHome) return false;
  const int v = ChooseVehicle(c, player);
  if (v < 0) return false;
  const uint32_t vehicle = c.Vehicle(uint32_t(v));
  return !c.g.Call(kGetPedInVehicleSeat, {vehicle, kNone}) && Distance(c.g.Coords(vehicle), at) < kAtHand;
}

// The enemy who has something of value, or nobody.
uint32_t EnemyCarrier(const Capture& c, uint32_t player, const Vec& at) {
  uint32_t best = 0;
  float nearest = 1e9f;
  const auto look = [&](int who) {
    if (who < 0 || who > int(g_match.bots.size()) || !Enemies(player, uint32_t(who))) return;
    const uint32_t ped = PedOf(c.g, uint32_t(who));
    if (!ped || c.g.Dead(ped)) return;
    if (const float away = Distance(c.g.Coords(ped), at); away < nearest && !BeyondReach(c.g, g_match.bots[player - 1].ped, ped, away)) nearest = away, best = ped;
  };
  for (uint32_t o = 0; o < kObjects; o++)
    if (c.Object(o)) look(c.Holder(o));
  for (uint32_t v = 0; v < kVehicles; v++)
    if (c.Vehicle(v)) look(c.Driver(v));
  return best;
}

}  // namespace

// Half of a team fetches, the other half guards the base or is after whoever carries something. As
// people do, those who lead by two guard more and those who are behind by two fetch more.
bool CaptureAct(const Mission& m, uint32_t player, uint32_t now) {
  const Capture c(m);
  const Game& g = m.g;
  Bot& bot = g_match.bots[player - 1];
  const int team = g_match.side[player];
  if (m.Rule(team) >= Mission::kRules) return false;
  if (int32_t(now - bot.busy_until) < 0) return true;
  if (bot.cargo >= 0) return bot.lent ? Drive(c, player, now) : Carry(c, player, now);
  int before = 0, size = 0;
  for (uint32_t p = 0; p <= g_match.bots.size(); p++)
    if (g_match.side[p] == team) size++, before += p < player && p;
  int other = 0;
  for (int t = 0; t < c.Teams(); t++)
    if (t != team) other = std::max(other, int(m.Get(uint32_t(11957 + t))));
  const int lead = int(m.Get(uint32_t(11957 + team))) - other;
  bool fetches = lead >= 2 ? before % 3 == 0 : lead <= -2 ? before % 3 != 2 : size < 4 || before % 2 == 0;
  fetches = fetches || OneAtHand(c, player);
  if (!fetches && !bot.boarding_at) {  // not from the door of a car they are getting into
    bot.wants = -1;
  } else {
    bool objects = false, vehicles = false;
    for (uint32_t o = 0; o < kObjects; o++) objects = objects || c.ObjectKind(o, team) == kDeliver || c.ObjectKind(o, team) == kKeep;
    for (uint32_t v = 0; v < kVehicles; v++) vehicles = vehicles || c.VehicleKind(v, team) == kDeliver;
    if (objects && Fetch(c, player, now)) return true;
    if (vehicles && Steal(c, player, now)) return true;
  }
  const Vec at = g.Coords(bot.ped);
  // With planes home is at the other end of the map, and where they begin is where the enemy has to
  // land: whoever has got none stays and waits for them there.
  Vec base = c.Base(team);
  if (Distance2D(at, base) > kOutOfReach)
    for (int t = 0; t < c.Teams(); t++)
      if (t != team && Distance2D(at, c.Base(t)) < 1500.0f) base = c.Base(t);
  if (const uint32_t carrier = EnemyCarrier(c, player, at)) {
    Chase(g, player, carrier, now);
    return true;
  }
  if (Distance2D(at, base) > 45.0f && !Pressed(g, player, 30.0f)) {
    GoTo(m, player, base, now);
    return true;
  }
  // Nobody to fight on this side of the map: they walk about where the enemy would come down.
  float nearest = 1e9f;
  for (uint32_t other = 0; other <= g_match.bots.size(); other++)
    if (const uint32_t ped = Enemies(player, other) ? PedOf(g, other) : 0; ped && !g.Dead(ped)) nearest = std::min(nearest, Distance2D(g.Coords(ped), at));
  if (nearest < kOutOfReach || nearest > 1e8f) return false;
  if (bot.doing == Doing::kElsewhere && now - bot.tasked_at < 12000 + 500 * player) return true;
  const float turn = Random(0.0f, 6.28f), away = Random(8.0f, 35.0f);
  Vec to = base + Vec{away * std::cos(turn), away * std::sin(turn), 0};
  if (!SafePlace(g, to, to)) to = base;
  WalkTo(g, bot, to, now);
  bot.doing = Doing::kElsewhere, bot.tasked_at = now;
  return true;
}

bool DriveHome(const Mission& m, uint32_t player, uint32_t now) { return Drive(Capture(m), player, now); }

void CaptureDied(const Mission& m, uint32_t player) {
  const Capture c(m);
  Bot& bot = g_match.bots[player - 1];
  LetGo(c, player);
  if (bot.lent) bot.vehicle = 0, bot.lent = false;
  bot.wants = -1, bot.boarding_at = 0, bot.busy_until = 0;
  c.Slot(player, Mission::kVehicle, kNone), c.Slot(player, Mission::kVehiclesHeld, 0);
}

}  // namespace gtav::online::bots
