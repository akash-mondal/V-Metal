// gtav - who sits where in the vehicles of a job, and who drives them; see online_bots_errands.cpp.
//
// The job file says which teams have to sit in a vehicle before it counts, and for some of them which
// seat is theirs. The host only hears of a vehicle that has come home from whoever is at the wheel. So
// somebody always is: the player, who has the first choice, or else a team mate, who waits for
// everybody, takes them where they have to be, and says so. Whoever drives stays driving.

#include "online_bots_errands.h"

namespace gtav::online::bots {

void TakeOut(const Mission& m, uint32_t player, uint32_t ped, uint32_t now);  // online_bots_errands.cpp

namespace {

enum : uint32_t {
  kOffsetInWorld = 0x82C9B0D0,  // of an entity, to a place in the world
  kTaskShuffleSeat = 0x82D3D3F0,
  kIsPedGettingIntoAVehicle = 0x82D0E490,
  kGetSeatPedIsTryingToEnter = 0x82D0DA48,
  // The helicopter with the hook.
  kHasRope = 0x82D53060,
  kMakeRope = 0x82D530A0,
  kRopeLength = 0x82D530C0,
  kAttachToCargobob = 0x82D52FA8,
  kKeepAttached = 0x82D52FE8,
};

constexpr uint32_t kSeatBack = uint32_t(-2);  // any but the driver's
constexpr uint32_t kDriverSeat = kNone;

uint32_t VehicleFile(uint32_t v) { return kLists[size_t(Class::kVehicle)].file + kLists[size_t(Class::kVehicle)].stride * v; }
uint32_t VehicleCount(const Mission& m) { return std::min(30u, m.Get(kLists[size_t(Class::kVehicle)].count)); }

// The seat the job file has for a team: 0 any, 1 the wheel, 2 beside it, 3 and 4 in the back, 5 one of the two in front.
uint32_t SeatOf(const Mission& m, uint32_t v, int team) { return v < 30 ? m.g.Global(VehicleFile(v) + 85 + uint32_t(team)) : 0; }

bool Trailer(uint32_t model) {
  constexpr uint32_t kTrailers[] = {Joaat("tanker"), Joaat("tanker2"), Joaat("armytanker"), Joaat("trailers"), Joaat("trailers2")};
  return std::find(std::begin(kTrailers), std::end(kTrailers), model) != std::end(kTrailers);
}
bool Tows(uint32_t model) { return model == Joaat("phantom") || model == Joaat("hauler") || model == Joaat("packer"); }

uint32_t LivingDriver(const Game& g, uint32_t vehicle) {
  const uint32_t ped = g.Call(kGetPedInVehicleSeat, {vehicle, kDriverSeat});
  return ped && !g.Dead(ped) ? ped : 0;
}
bool SitsIn(const Game& g, uint32_t player, uint32_t vehicle) {
  const uint32_t ped = PedOf(g, player);
  return ped && g.Call(kIsPedInVehicle, {ped, vehicle, 0});
}
bool Alive(const Game& g, uint32_t player) {
  const uint32_t ped = PedOf(g, player);
  return g.Exists(ped) && !g.Dead(ped);
}
std::string_view NameOf(uint32_t player) { return player ? std::string_view(g_match.bots[player - 1].name) : "the player"; }

}  // namespace

// ---- who has to be aboard -----------------------------------------------------------------------

uint32_t Aboard(const Mission& m, uint32_t v, int team) {
  constexpr uint32_t kByRule = 1627035;  // five words for a rule, one of them for each team
  const uint32_t bits = m.g.Global(VehicleFile(v) + 36), all = (1u << m.Teams()) - 1;
  if (bits >> 31 & 1) {
    const uint32_t rule = m.Get(kLists[size_t(Class::kVehicle)].rule + 5 * v + uint32_t(team));
    if (rule >= Mission::kRules) return 0;
    const uint32_t w = m.g.Global(kByRule + 5 * rule + uint32_t(team));
    return w & 1 ? 1u << team : w & 6 ? all : w & 8 ? w >> 4 & all : 0;
  }
  return bits >> 20 & 1 ? 1u << team : (bits >> 23 | bits >> 24) & 1 ? all : bits >> 26 & 1 ? bits >> 27 & all : 0;
}

bool NearIsEnough(const Mission& m, uint32_t v) { return m.g.Global(VehicleFile(v) + 32) != 0; }

bool AfterIt(const Mission& m, uint32_t v, int team) {
  if (v >= 30 || m.TeamDone(team)) return false;
  const uint32_t kind = m.VehicleKind(v, team);
  return kind == kDeliver || (kind == kGet && !NearIsEnough(m, v));
}

uint32_t WantedAboard(const Mission& m, uint32_t v) {
  uint32_t all = 0;
  for (int t = 0; t < m.Teams(); t++)
    if (AfterIt(m, v, t)) all |= Aboard(m, v, t);
  return all;
}
bool WantsAll(const Mission& m, uint32_t v) { return WantedAboard(m, v) != 0; }
bool InMask(const Mission& m, uint32_t v, int team) {
  const uint32_t all = WantedAboard(m, v);
  return !all || all >> team & 1;
}

uint32_t JobVehicle(const Mission& m, uint32_t vehicle) {
  for (uint32_t v = 0; vehicle && v < VehicleCount(m); v++)
    if (m.Vehicle(v) == vehicle) return v;
  return kNone;
}

uint32_t JobVehicleWith(const Mission& m, uint32_t ped) {
  const uint32_t in = m.g.Call(kGetVehiclePedIsIn, {ped, 0}), v = JobVehicle(m, in);
  return in && v == kNone && Tows(m.g.Call(kGetEntityModel, {in})) ? JobVehicle(m, TrailerOf(m.g, in)) : v;
}

uint32_t FreeSeats(const Game& g, uint32_t vehicle) {
  const uint32_t seats = std::min(15u, g.Call(kGetVehicleMaxNumberOfPassengers, {vehicle}));
  uint32_t free = 0;
  for (uint32_t s = 0; s < seats; s++) free += g.Call(kIsVehicleSeatFree, {vehicle, s}) != 0;
  return free;
}

namespace {

// In another one of the same kind that their rule has as well: four people on four jet skis.
bool InOneOfThem(const Mission& m, uint32_t player, uint32_t v) {
  const uint32_t ped = PedOf(m.g, player), other = ped ? JobVehicle(m, m.g.Call(kGetVehiclePedIsIn, {ped, 0})) : kNone;
  const int team = g_match.side[player];
  return other != kNone && other != v && AfterIt(m, other, team) && m.VehicleKind(other, team) == m.VehicleKind(v, team);
}

}  // namespace

// Is everybody there who has to be? Those for whom there is no seat left come behind.
bool AllAboard(const Mission& m, uint32_t v, int team) {
  const uint32_t crew = Aboard(m, v, team), vehicle = m.Vehicle(v);
  if (!crew || !vehicle) return true;
  const bool full = FreeSeats(m.g, vehicle) == 0 && LivingDriver(m.g, vehicle);
  for (uint32_t p = 0; p <= g_match.bots.size(); p++) {
    if (!(crew >> g_match.side[p] & 1) || m.TeamDone(g_match.side[p]) || (p && g_match.bots[p - 1].lifeless)) continue;
    if (!Alive(m.g, p)) return false;  // back in a moment
    if (JobVehicleWith(m, PedOf(m.g, p)) != v && !InOneOfThem(m, p, v) && !full) return false;
  }
  return true;
}

bool MayRide(const Mission& m, uint32_t vehicle, int team) {
  const uint32_t v = JobVehicle(m, vehicle);
  return v == kNone || team == g_match.side[0] || AfterIt(m, v, team) || InMask(m, v, team);
}

namespace {

// The seat each of them is on the way to: sent to just any, they go in by the driver's door and pull out whoever is there.
struct Claim {
  uint32_t vehicle = 0, seat = kNone, at = 0;
};
std::array<Claim, kMaxPlayers> g_claims{};

// Who is called aboard by the pilot, into what, and how long that is meant.
struct Called {
  uint32_t vehicle = 0, until = 0;
};
std::array<Called, kMaxPlayers> g_called{};

}  // namespace

// Into a seat of it where nobody looks: from inside nobody sees who gets in behind.
bool PutAboard(const Mission& m, uint32_t player, uint32_t vehicle) {
  const Game& g = m.g;
  const Bot& bot = g_match.bots[player - 1];
  if (!bot.ped || g.Dead(bot.ped) || !FreeSeats(g, vehicle) || !Unseen(g, bot.ped) || !(SitsIn(g, 0, vehicle) || !g.OnScreen(g.Coords(vehicle), 4.0f))) return false;
  const float away = Distance(g.Coords(bot.ped), g.Coords(vehicle));
  g.Call(kClearPedTasksImmediately, {bot.ped});
  g.Call(kSetPedIntoVehicle, {bot.ped, vehicle, SeatToTake(m, vehicle, g_match.side[player], player)});
  REXLOG_WARN("[online] {} HELPED aboard, was {:.0f} m away", bot.name, away);
  return true;
}

// Called aboard: into it, before anything else. True while they are on the way to a seat.
bool ComesAboard(const Mission& m, uint32_t player, uint32_t now) {
  const Game& g = m.g;
  Bot& bot = g_match.bots[player - 1];
  Called& c = g_called[player];
  if (!c.vehicle) return false;
  if (int32_t(c.until - now) <= 0 || !g.Exists(c.vehicle) || g.Call(kGetVehiclePedIsIn, {bot.ped, 0}) == c.vehicle) {
    c = {}, bot.boarding_at = 0;
    return false;
  }
  Board(m, player, c.vehicle, SeatToTake(m, c.vehicle, g_match.side[player], player), now);
  return true;
}

// Where the job has them, at a gun, or anywhere. The guns are left to the player as long as they are not aboard.
uint32_t SeatToTake(const Mission& m, uint32_t vehicle, int team, uint32_t player) {
  constexpr uint32_t kHolds = 3000;
  const Game& g = m.g;
  const uint32_t seats = std::min(15u, g.Call(kGetVehicleMaxNumberOfPassengers, {vehicle})), gun = GunSeat(g, vehicle), now = std::max(1u, g.Call(kGetNetworkTime, {}));
  const auto empty = [&](uint32_t s) { return s < seats && g.Call(kIsVehicleSeatFree, {vehicle, s}) != 0; };
  const auto free = [&](uint32_t s) {
    if (!empty(s)) return false;
    for (uint32_t p = 1; player && p <= g_match.bots.size(); p++)
      if (const Claim& c = g_claims[p]; p != player && c.vehicle == vehicle && c.seat == s && now - c.at < kHolds) return false;
    return true;
  };
  const auto takes = [&](uint32_t s) {
    if (player) g_claims[player] = {vehicle, s, now};
    return s;
  };
  const auto first = [&](uint32_t from, uint32_t but) {
    if (const Claim& c = g_claims[player]; player && c.vehicle == vehicle && now - c.at < kHolds && c.seat >= from && c.seat != but && free(c.seat)) return takes(c.seat);
    for (uint32_t s = from; s < seats; s++)
      if (s != but && free(s)) return takes(s);
    for (uint32_t s = 0; s < seats; s++)  // sooner any other than pulling a mate out of theirs
      if (free(s)) return takes(s);
    for (uint32_t s = 0; s < seats; s++)
      if (empty(s)) return takes(s);
    return kSeatBack;
  };
  if (const uint32_t v = JobVehicle(m, vehicle); v != kNone) {
    const uint32_t seat = SeatOf(m, v, team);
    if (seat == 3 || seat == 4) return first(1, kNone);
    if (seat == 2 || seat == 5) return first(0, kNone);
  }
  if (gun == kNone) return player ? first(0, kNone) : kSeatBack;
  return SitsIn(g, 0, vehicle) ? gun : first(0, gun);
}

// ---- who drives ---------------------------------------------------------------------------------

namespace {

struct Wheel {
  uint32_t pulled = 0, pulled_at = 0, yard_since = 0;  // the trailer behind it, and when last; since when it is before the place it belongs
  uint32_t vehicle = 0;
  uint32_t who = 0;    // the team mate who drives, or is on the way to that seat
  bool duty = false;   // somebody has to do with it now
  uint32_t chosen_at = 0, in_since = 0;
  uint32_t empty_since = 0, near_since = 0, nearer_at = 0;  // nobody there; the player beside it; on their way to it
  float least = 1e9f;
  bool players = false;  // the player drove it last
  uint32_t slides_since = 0;
  uint32_t waits_for = kNone, waits_since = 0, said_at = 0;
  uint32_t told_rule = kNone, told_at = 0, hook_since = 0;
  uint32_t with_since = 0;  // the player sits in it
  float whole = 0;          // how whole it was when they got in
  uint32_t whole_since = 0;
  uint32_t creeps_since = 0;
  Vec goes_to;  // and whether they get any nearer to it
  float nearest = 1e9f;
  uint32_t nearest_at = 0, drives_at = 0;
  Vec left_from;  // on the way out of somewhere: where it was when it last got on
};
constexpr uint32_t kOther = 30;  // what the player sits in when it is none of the job's
constexpr uint32_t kRelationshipBetweenPeds = 0x82D0DCB0;
std::array<Wheel, 31> g_wheels;
std::array<Wheel, kMaxPlayers> g_other_wheels;  // of those at the controls of something that does not count now

bool FightIsOn(uint32_t now) { return g_match.fight_until && int32_t(g_match.fight_until - now) > 0; }

// Is the seat at the wheel somebody else's than the player's team's?
bool Reserved(const Mission& m, uint32_t v) {
  const int own = g_match.side[0];
  if (const uint32_t seat = SeatOf(m, v, own); seat >= 2 && seat <= 4) return true;
  for (int t = 0; t < m.Teams(); t++)
    if (t != own && AfterIt(m, v, t) && SeatOf(m, v, t) == 1) return true;
  return false;
}

// Does someone's own part lie beside them, while the player's team has other things to do?
bool OwnWorkNear(const Mission& m, uint32_t player) {
  const int team = g_match.side[player];
  if (team == g_match.side[0] || !MayFinish(m, team)) return false;
  const Vec at = m.g.Coords(g_match.bots[player - 1].ped);
  const auto& all = g_things[size_t(team)];
  return std::any_of(all.begin(), all.end(), [&](const Thing& t) {
    return t.what != Class::kVehicle && (t.kind == kGet || t.kind == kWork || t.kind == kCrowd || t.kind == kDestroy) && !IsClock(m, t) && !Shared(t) && Distance(t.at, at) < 70.0f;
  });
}

// The trailer a team has to take or to bring now, for which this is the truck: the one that stands nearest to it.
uint32_t LoadFor(const Mission& m, uint32_t truck, int team) {
  const Game& g = m.g;
  if (!Tows(g.Call(kGetEntityModel, {truck}))) return kNone;
  for (uint32_t v = 0; v < VehicleCount(m); v++) {
    const uint32_t trailer = AfterIt(m, v, team) ? m.Vehicle(v) : 0;
    if (!trailer || !Trailer(g.Call(kGetEntityModel, {trailer}))) continue;
    if (TrailerOf(g, truck) == trailer) return v;
    const Vec at = g.Coords(trailer);
    uint32_t nearest = 0, yours = 0;
    float least = 400.0f;
    bool pulled = false, stays = false;
    // Of several trucks the one it was given to keeps it: on its way round to the front another one is nearer.
    struct Given {
      uint32_t trailer = 0, truck = 0;
    };
    static std::array<Given, 32> s_given;
    Given& given = s_given[v % s_given.size()];
    if (given.trailer != trailer) given = {trailer};
    for (uint32_t u = 0; u < VehicleCount(m); u++) {
      const uint32_t other = m.Vehicle(u);
      if (!other || !Tows(g.Call(kGetEntityModel, {other})) || !g.Call(kIsVehicleDriveable, {other, 0})) continue;
      pulled |= TrailerOf(g, other) == trailer;
      const float away = Distance(g.Coords(other), at);
      if (away < 400.0f) stays |= other == given.truck, yours = SitsIn(g, 0, other) ? other : yours;
      if (away < least) least = away, nearest = other;
    }
    if (yours) given.truck = yours;
    else if (!stays) given.truck = nearest;
    if (!pulled && given.truck == truck) return v;
  }
  return kNone;
}
// Who flies along with those who bring something by air.
struct Wing {
  uint32_t vehicle = 0, since = 0, sat_at = 0, idle_since = 0;
};
std::array<Wing, kMaxPlayers> g_wings;

// Does a team need this driven now, for itself or for what it pulls?
bool Needs(const Mission& m, uint32_t v, int team) { return v < 30 && (AfterIt(m, v, team) || (m.Vehicle(v) && LoadFor(m, m.Vehicle(v), team) != kNone)); }

// Whoever may take the wheel: a team that is after it, or anyone when the player sits in it.
int Fitness(const Mission& m, uint32_t p, uint32_t v, uint32_t vehicle, bool you_ride) {
  const Game& g = m.g;
  const Bot& bot = g_match.bots[p - 1];
  const int team = g_match.side[p], own = g_match.side[0];
  if (!Alive(g, p) || Jumps(p) || AtWork(p) || g_wings[p].vehicle || !MayRide(m, vehicle, team) || (Flies(g, vehicle) && FightsOnFoot(m, p))) return -1;
  const bool after = Needs(m, v, team);
  if (!you_ride && !after) return -1;
  const float far = Distance(g.Coords(bot.ped), g.Coords(vehicle));
  if (!after && (OwnWorkNear(m, p) || far > 200.0f)) return -1;  // nobody comes from the other end of the town
  if (!after && team != own && (HasErrands(m, team) || far > 150.0f)) return -1;  // nor leaves the part of their own team
  for (uint32_t u = 0; u < g_wheels.size(); u++)
    if (u != v && g_wheels[u].who == p && g_wheels[u].duty) return -1;
  const uint32_t in = g.Call(kGetVehiclePedIsIn, {bot.ped, 0});
  if (in && in != vehicle && AtTheControls(g, bot, in) && KeepsSeat(m, p)) return -1;
  // What they have to do lies beside the car: the player may sit there meanwhile.
  if (!after && OnErrand(p) && Distance(g_errands[p].thing.at, g.Coords(vehicle)) < 60.0f && PlayerIdles(g.Call(kGetNetworkTime, {}))) return -1;
  int score = 100000 - std::min(50000, int(far));
  if (after) score += 200000;
  if (after && SeatOf(m, v, team) == 1) score += 800000;
  if (const uint32_t seat = SeatOf(m, v, team); after && seat >= 2 && seat <= 4) score -= 100000;
  if (after) score += 10000 * (3 - team);  // of several teams the first brings it
  if (team == own) score += 5000;
  if (in == vehicle) score += 3000;
  if (OnErrand(p) && !(g_errands[p].thing.what == Class::kVehicle && g_errands[p].thing.which == v)) score -= 40000;
  return score;
}

// May a team mate sit down there? The player has the first choice: some seconds beside it, a while on
// the way to it. Not when they have taken another seat, or when the job has somebody else there.
bool LeftToThem(const Mission& m, uint32_t v, Wheel& w, bool you_ride, uint32_t now) {
  constexpr uint32_t kBeside = 12000, kAfterDriving = 120000, kOnTheWay = 45000, kInFight = 15000, kStays = 25000;
  const Game& g = m.g;
  const int own = g_match.side[0];
  if (you_ride) {  // they may be about to slide over
    const bool falls = Flies(g, w.vehicle) && AsFloat(g.Call(kGetHeightAboveGround, {w.vehicle})) > 3.0f;
    return falls || now - w.empty_since > (Reserved(m, v) ? 600u : 2500u);
  }
  if (!Needs(m, v, own)) {
    for (int t = 0; t < m.Teams(); t++)
      if (Needs(m, v, t) && !EnoughForAll(m, t, {Class::kVehicle, v, m.VehicleKind(v, t), {}, 0, w.vehicle})) return true;
    return false;  // each takes one: see Choose
  }
  const Thing it{Class::kVehicle, v, m.VehicleKind(v, own), g.Coords(w.vehicle), 0, w.vehicle};
  if (EnoughForAll(m, own, it) && !PlayersPart(m, it)) return false;
  if (Reserved(m, v)) return true;
  if (!Alive(g, 0)) return false;
  const bool mates = std::any_of(g_match.side.begin() + 1, g_match.side.begin() + 1 + ptrdiff_t(g_match.bots.size()), [&](int side) { return side == own; });
  if (SeatOf(m, v, own) == 1 && !mates) return false;  // theirs alone
  const float away = Distance(g.Coords(PedOf(g, 0)), it.at);
  if (away < (w.near_since ? 40.0f : 25.0f)) {
    if (PlayerStays(now, kStays) || ChangesPlaces()) return true;  // beside it, but not about to get in: a helicopter overhead can keep a fight going for ever
    if (!w.near_since || FightIsOn(now)) w.near_since = now;
    w.nearer_at = now, w.least = away;
    return now - w.near_since > (w.players ? kAfterDriving : kBeside);
  }
  w.near_since = 0;
  if (!w.nearer_at || away < w.least - 3.0f) w.least = away, w.nearer_at = now;
  if (PlayerStays(now, kStays) || ChangesPlaces()) return true;  // not on the way to it at all
  if (FightIsOn(now) && now - w.nearer_at > kInFight) w.nearer_at = now - kInFight;
  return now - w.nearer_at > kOnTheWay;
}

// Upstairs, or behind what a car does not get round: they leave it here and walk, and nobody drives it on.
struct {
  uint32_t vehicle = 0;
  Vec at, goal;
} g_parked;
bool Parked(const Mission& m, uint32_t vehicle) {
  if (g_parked.vehicle != vehicle || !vehicle || Distance2D(m.g.Coords(vehicle), g_parked.at) > 12.0f) return false;
  Vec from;
  float radius = 0;
  if (LeavesArea(m, g_match.side[0], from, radius) && Distance(from, g_parked.goal) < 5.0f) return true;
  const Goal goal = GoalFor(m, g_match.side[0]);
  return goal && Distance(goal.at, g_parked.goal) < 5.0f;
}

// Somebody else is at that door first: whoever was on the way to the wheel does not pull them out of it.
void CallBack(const Game& g, Wheel& w) {
  if (!w.who || !w.duty) return;
  Bot& bot = g_match.bots[w.who - 1];
  if (bot.boarding_at && bot.ped && !g.Call(kGetVehiclePedIsIn, {bot.ped, 0})) g.Call(kClearPedTasks, {bot.ped}), bot.doing = Doing::kNothing;
  bot.boarding_at = 0;
  w.who = 0, w.duty = false;
}

}  // namespace

void ShareWheels(const Mission& m, uint32_t now) {
  const Game& g = m.g;
  const uint32_t you = PedOf(g, 0), rides = you && !g.Dead(you) ? g.Call(kGetVehiclePedIsIn, {you, 0}) : 0;
  const uint32_t yours = JobVehicle(m, rides);
  const bool you_enter = you && !rides && g.Call(kIsPedGettingIntoAVehicle, {you}) && g.Call(kGetSeatPedIsTryingToEnter, {you}) == kDriverSeat;  // the player opens a driver's door
  for (uint32_t v = 0; v < g_wheels.size(); v++) {
    Wheel& w = g_wheels[v];
    const uint32_t vehicle = v == kOther ? (yours == kNone ? rides : 0) : v < VehicleCount(m) ? m.Vehicle(v) : 0;
    if (!vehicle || !g.Call(kIsVehicleDriveable, {vehicle, 0}) || Trailer(g.Call(kGetEntityModel, {vehicle}))) {
      w = {};
      continue;
    }
    if (w.vehicle != vehicle) w = {}, w.vehicle = vehicle;
    const bool you_ride = rides == vehicle;
    bool wanted = false;
    for (int t = 0; t < m.Teams() && v != kOther; t++) wanted |= Needs(m, v, t);
    const uint32_t there = LivingDriver(g, vehicle);
    const int who = there ? PlayerBehind(g, there) : -1;
    if (who <= 0 && you_enter && Distance(g.Coords(you), g.Coords(vehicle)) < 7.0f) {
      CallBack(g, w), w.empty_since = w.near_since = w.nearer_at = now, w.least = 0;
      continue;
    }
    if (there && (who >= 0 || !wanted)) {
      if (!w.in_since && w.who != uint32_t(who)) CallBack(g, w);
      w.empty_since = w.near_since = w.nearer_at = 0, w.slides_since = 0;
      if (who <= 0) {  // the player, or one of the game's own people in something nobody wants
        w.players = who == 0, w.who = 0, w.duty = false, w.in_since = 0;
        continue;
      }
      if (w.who != uint32_t(who) || !w.in_since) w.who = uint32_t(who), w.in_since = now, w.waits_for = kNone;
      w.players = false;
      // They leave it to others when it is not theirs any more and they have something else to do, or when
      // their own part lies beside it.
      const int team = g_match.side[size_t(who)];
      const bool after = Needs(m, v, team);
      w.duty = after || (you_ride ? AsFloat(g.Call(kGetEntitySpeed, {vehicle})) > 2.0f || !OwnWorkNear(m, uint32_t(who)) : wanted && team != g_match.side[0] && !HasErrands(m, team));
      continue;
    }
    w.in_since = 0;
    if (!wanted && (!you_ride || Parked(m, vehicle))) {
      w.who = 0, w.duty = false, w.empty_since = 0;
      continue;
    }
    if (!w.empty_since) w.empty_since = now;
    if (w.who && now - w.chosen_at < 90000 && Fitness(m, w.who, v, vehicle, you_ride) >= 0) continue;  // on their way
    const uint32_t before = w.who;
    w.who = 0, w.duty = false;
    if (!before && !LeftToThem(m, v, w, you_ride, now)) continue;
    int best = -1;
    for (uint32_t p = 1; p <= g_match.bots.size(); p++)
      if (const int score = Fitness(m, p, v, vehicle, you_ride); score > best) best = score, w.who = p;
    if (!w.who) continue;
    w.duty = true, w.chosen_at = now, w.slides_since = 0;
    REXLOG_INFO("[online] {} (team {}) takes the wheel of vehicle {}{}", NameOf(w.who), g_match.side[w.who], v == kOther ? -1 : int(v), you_ride ? " for the player" : "");
  }
}

// An aircraft a team has to bring now.
bool ToBringByAir(const Mission& m, uint32_t v, int team) { return m.Vehicle(v) && m.VehicleKind(v, team) == kDeliver && AfterIt(m, v, team) && Flies(m.g, m.Vehicle(v)); }

void ShareWings(const Mission& m, uint32_t now) {
  constexpr uint32_t kGetsIn = 90000;
  constexpr float kBeside = 250.0f;
  const Game& g = m.g;
  for (int t = 0; t < m.Teams(); t++) {
    uint32_t brings = 0;
    for (uint32_t v = 0; v < VehicleCount(m); v++) brings += ToBringByAir(m, v, t);
    bool has = false;
    int crew = 0;
    for (uint32_t p = 1; p <= g_match.bots.size(); p++) {
      if (g_match.side[p] != t) continue;
      Wing& w = g_wings[p];
      const bool alive = Alive(g, p);
      crew += alive;
      if (!w.vehicle) continue;
      const uint32_t driver = g.Exists(w.vehicle) ? LivingDriver(g, w.vehicle) : 0;
      if (!alive || !brings || !g.Exists(w.vehicle) || !g.Call(kIsVehicleDriveable, {w.vehicle, 0}) || (driver && driver != PedOf(g, p)) || (!w.sat_at && now - w.since > kGetsIn)) w = {};
      else has = true;
    }
    for (uint32_t p = 1; !has && brings && crew > 1 && p <= g_match.bots.size(); p++) {  // the player has left them at the controls of one
      const uint32_t in = g_match.side[p] == t && Alive(g, p) ? g.Call(kGetVehiclePedIsIn, {PedOf(g, p), 0}) : 0;
      if (!in || LivingDriver(g, in) != PedOf(g, p) || !HasGuns(g.Call(kGetEntityModel, {in})) || !g.Call(kIsThisModelAHeli, {g.Call(kGetEntityModel, {in})})) continue;
      const uint32_t v = JobVehicle(m, in);
      if (v != kNone && Needs(m, v, t)) continue;
      g_wings[p] = {in, std::max(now, 1u), std::max(now, 1u), 0}, has = true;
    }
    if (has || !brings || crew < 2) continue;
    uint32_t best = 0, craft = 0;
    float least = kBeside;
    for (uint32_t v = 0; v < VehicleCount(m); v++) {
      const uint32_t vehicle = m.Vehicle(v);
      const uint32_t model = vehicle ? g.Call(kGetEntityModel, {vehicle}) : 0;
      if (!vehicle || !HasGuns(model) || !g.Call(kIsThisModelAHeli, {model}) || !g.Call(kIsVehicleDriveable, {vehicle, 0}) || LivingDriver(g, vehicle)) continue;
      bool wanted = false;
      for (int u = 0; u < m.Teams(); u++) wanted |= Needs(m, v, u);
      if (wanted) continue;
      for (uint32_t p = 1; p <= g_match.bots.size(); p++) {
        if (g_match.side[p] != t || !Alive(g, p) || AtWork(p) || Jumps(p)) continue;
        const uint32_t ped = PedOf(g, p), in = g.Call(kGetVehiclePedIsIn, {ped, 0});
        if (in && (Flies(g, in) || SitsIn(g, 0, in))) continue;
        if (const float away = Distance(g.Coords(ped), g.Coords(vehicle)); away < least) least = away, best = p, craft = vehicle;
      }
    }
    if (!best) continue;
    for (Wheel& w : g_wheels)
      if (w.who == best && !w.in_since) CallBack(g, w);
    g_wings[best] = {craft, std::max(now, 1u), 0, 0};
    REXLOG_INFO("[online] {} takes the armed helicopter, {:.0f} m away, to come along with those who fly", NameOf(best), least);
  }
}

uint32_t WingLead(const Mission& m, uint32_t player) {
  const Game& g = m.g;
  if (!g_wings[player].vehicle || !g.Exists(g_wings[player].vehicle)) return 0;
  const Vec at = g.Coords(g_wings[player].vehicle);
  uint32_t lead = 0;
  float least = 1e9f;
  for (uint32_t v = 0; v < VehicleCount(m); v++) {
    if (!ToBringByAir(m, v, g_match.side[player])) continue;
    const uint32_t craft = m.Vehicle(v), driver = LivingDriver(g, craft);
    if (!driver || PlayerBehind(g, driver) < 0) continue;
    const bool aloft = AsFloat(g.Call(kGetHeightAboveGround, {craft})) > 12.0f;
    if (const float cost = Distance(g.Coords(craft), at) + (aloft ? 0.0f : 3000.0f); cost < least) least = cost, lead = craft;
  }
  return lead;
}

bool HasWing(const Mission& m, uint32_t player) {
  const Game& g = m.g;
  const uint32_t in = g.Call(kGetVehiclePedIsIn, {PedOf(g, player), 0});
  for (uint32_t p = 1; in && p <= g_match.bots.size(); p++)
    if (g_wings[p].sat_at && g.Exists(g_wings[p].vehicle) && Distance(g.Coords(g_wings[p].vehicle), g.Coords(in)) < 1500.0f && WingLead(m, p) == in) return true;
  return false;
}

bool IsWing(uint32_t player) { return g_wings[player].vehicle != 0; }

bool FliesWing(const Mission& m, uint32_t player, uint32_t now) {
  const Game& g = m.g;
  Bot& bot = g_match.bots[player - 1];
  Wing& w = g_wings[player];
  if (!w.vehicle || !g.Exists(w.vehicle)) return false;
  if (g_errands[player].on) DropErrand(m, player);
  if (!Board(m, player, w.vehicle, kDriverSeat, now)) return true;
  if (!w.sat_at) w.sat_at = std::max(now, 1u);
  if (AirAct(m, player, w.vehicle, now)) return w.idle_since = 0, true;
  if (const uint32_t lead = WingLead(m, player)) return w.idle_since = 0, FliesBeside(m, player, lead, now), true;
  // Nobody is up there any more: down beside what still has to be flown, and over into that.
  if (!w.idle_since) w.idle_since = std::max(now, 1u);
  const Vec here = g.Coords(w.vehicle);
  Vec next;
  float least = 1e9f;
  for (uint32_t v = 0; v < VehicleCount(m); v++)
    if (ToBringByAir(m, v, g_match.side[player]) && !DriverOf(v))
      if (const Vec there = g.Coords(m.Vehicle(v)); Distance2D(there, here) < least) least = Distance2D(there, here), next = there;
  if (least > 1e8f || now - w.idle_since < 8000) return AsFloat(g.Call(kGetHeightAboveGround, {w.vehicle})) < 12.0f;  // in the air what they do then is to wait
  static std::array<Vec, kMaxPlayers> patches;
  Vec& patch = patches[player];
  if (Distance2D(patch, next) > 90.0f && (least > 250.0f || !PatchNear(g, w.vehicle, next, here, patch))) patch = {};
  if (!FlyTo(m, player, patch.x || patch.y ? patch : next + (here - next) * (45.0f / std::max(45.0f, least)), 12.0f, true, now)) return true;
  REXLOG_INFO("[online] {} lands beside the next aircraft", bot.name);
  w = {};
  GetOut(g, bot);
  return true;
}

uint32_t DriverOf(uint32_t v) { return v < 30 && g_wheels[v].duty ? g_wheels[v].who : 0; }

bool WheelWaits(const Mission& m, int team) {
  return std::any_of(g_wheels.begin(), g_wheels.end(), [&](const Wheel& w) { return w.duty && w.who && g_match.side[w.who] == team && w.in_since && w.waits_for == 0 && m.g.Exists(w.vehicle); });
}

void ForgetWheels() { g_called = {}, g_wheels = {}, g_other_wheels = {}, g_wings = {}, g_parked = {}; }

// ---- at the wheel -------------------------------------------------------------------------------

namespace {

// Into the driver's seat: from the one beside it they slide over, from the back they get out and
// walk round. True when they are there.
bool TakesSeat(const Mission& m, uint32_t player, Wheel& w, uint32_t now) {
  const Game& g = m.g;
  Bot& bot = g_match.bots[player - 1];
  if (AtTheControls(g, bot, w.vehicle)) {
    if (bot.vehicle != w.vehicle) bot.vehicle = w.vehicle, bot.vehicle_model = g.Call(kGetEntityModel, {w.vehicle}), bot.doing = Doing::kNothing;
    bot.lent = true, bot.boarding_at = 0, w.slides_since = 0;
    return true;
  }
  if (g.Call(kIsPedGroupMember, {bot.ped, g.Call(kGetPlayerGroup, {0})})) g.Call(kRemovePedFromGroup, {bot.ped});
  if (!g.Call(kIsPedInVehicle, {bot.ped, w.vehicle, 0})) {
    w.slides_since = 0;
    // One of the other side drives it: they have to stop him first. Anybody else is pulled out of it.
    if (const uint32_t there = LivingDriver(g, w.vehicle); there && PlayerBehind(g, there) < 0) {
      const uint32_t feels = g.Call(kRelationshipBetweenPeds, {there, bot.ped});
      const bool rolls = AsFloat(g.Call(kGetEntitySpeed, {w.vehicle})) > 4.0f && !Flies(g, w.vehicle);  // no door opens at that speed
      if (feels == 4 || feels == 5 || rolls || g.Call(kIsPedInCombat, {there, 0})) return TakeOut(m, player, there, now), false;
    }
    Board(m, player, w.vehicle, kDriverSeat, now);
    return false;
  }
  if (!w.slides_since) w.slides_since = now, bot.doing = Doing::kNothing;
  const bool falls = Flies(g, w.vehicle) && AsFloat(g.Call(kGetHeightAboveGround, {w.vehicle})) > 3.0f;
  // Whoever drove is dead and still sits there: nobody slides over him. From outside they pull him out.
  const uint32_t body = g.Call(kGetPedInVehicleSeat, {w.vehicle, kDriverSeat});
  const bool blocked = body && body != bot.ped && g.Dead(body);
  if (falls || now - w.slides_since > 9000) {  // no time, or no way between the seats
    if (blocked) {
      const Vec out = g.Coords(w.vehicle) + Vec{0, 0, -4.0f};
      g.Call(kSetEntityCoords, {body, F(out.x), F(out.y), F(out.z), 0, 0, 0, 1});
    }
    w.slides_since = now;  // not again at once when it does not help
    g.Call(kSetPedIntoVehicle, {bot.ped, w.vehicle, kDriverSeat});
    REXLOG_WARN("[online] {} HELPED to the driver's seat", bot.name);
    return false;
  }
  if (bot.doing == Doing::kStopping && now - bot.tasked_at < 4000) return false;
  if (g.Call(kGetPedInVehicleSeat, {w.vehicle, 0}) == bot.ped && !blocked) {
    g.Call(kTaskShuffleSeat, {bot.ped, w.vehicle});
  } else {
    if (AsFloat(g.Call(kGetEntitySpeed, {w.vehicle})) > 1.5f) return false;
    g.Call(kTaskLeaveVehicle, {bot.ped, w.vehicle, 0});
  }
  bot.doing = Doing::kStopping, bot.tasked_at = now, bot.boarding_at = 0;
  return false;
}

// On the way there with what they sit in, on the road, in the air or on the water.
void Steer(const Mission& m, uint32_t player, const Vec& to, uint32_t now) {
  const Game& g = m.g;
  Bot& bot = g_match.bots[player - 1];
  if (!g.Call(kIsThisModelABoat, {bot.vehicle_model})) return GoTo(m, player, to, now);
  struct Course {
    uint32_t boat = 0, planned_at = 0;
    Vec to;
    std::vector<Vec> way;
    size_t next = 0, fine = 0;  // the first of them lead out of a bay: slowly, and to each of them
  };
  // Where it has come along, for one that has run aground: the job gives up what lies on a beach for a while.
  struct Wake {
    uint32_t boat = 0, moved_at = 0;
    Vec was;
    std::array<Vec, 6> behind;
    uint32_t many = 0;
  };
  static std::array<Course, kMaxPlayers> s_courses;
  static std::array<Wake, kMaxPlayers> s_wakes;
  Course& c = s_courses[player - 1];
  Wake& k = s_wakes[player - 1];
  const Vec at = g.Coords(bot.vehicle);
  if (k.boat != bot.vehicle) {
    k = {bot.vehicle, now, at};
    if (OverWater(g, at)) k.behind[k.many++] = at;
  }
  if (Distance2D(at, k.was) > 12.0f) {
    k.was = at, k.moved_at = now;
    if (OverWater(g, at)) k.behind[k.many++ % k.behind.size()] = at;
  } else if (now - k.moved_at > 60000) {
    k.moved_at = now;  // somebody has only just told them to go on
  } else if (now - k.moved_at > 9000 && k.many && Distance2D(at, to) > 40.0f) {
    constexpr uint32_t kResetVehicleStuckTimer = 0x82D50B60;
    Vec back = k.behind[(k.many - std::min(k.many, 3u)) % k.behind.size()];
    if (Distance2D(at, back) > 90.0f)  // where they were with it long ago: rather the nearest open water
      for (int i = 0; i < 96; i++) {
        const float turn = 0.5236f * float(i % 12), far = 12.0f * float(i / 12 + 1);
        const Vec near = at + Vec{std::cos(turn), std::sin(turn), 0} * far, farther = at + Vec{std::cos(turn), std::sin(turn), 0} * (far + 14.0f);
        if (OverWater(g, near) && OverWater(g, farther)) { back = near; break; }
      }
    const Vec ahead = c.next < c.way.size() ? c.way[c.next] : to;
    g.Call(kSetEntityCoords, {bot.vehicle, F(back.x), F(back.y), F(back.z + 0.5f), 1, 0, 0, 1});
    g.Call(kSetEntityHeading, {bot.vehicle, F(HeadingOf(ahead - back))});
    for (uint32_t how = 0; how < 4; how++) g.Call(kResetVehicleStuckTimer, {bot.vehicle, how});
    REXLOG_WARN("[online] {} HELPED: the boat had run aground at {:.0f} {:.0f} and is afloat again, {:.0f} m from there", bot.name, at.x, at.y, Distance2D(at, back));
    k.moved_at = now, k.was = back, c.planned_at = 0, bot.doing = Doing::kNothing;
    return;
  }
  if (c.boat != bot.vehicle || Distance2D(c.to, to) > std::max(15.0f, 0.2f * Distance2D(at, to)) || now - c.planned_at > 45000) {
    c = {bot.vehicle, now, to, ByWater(g, at, to)};
    if (const std::vector<Vec> out = OutOfBay(g, at, c.way.empty() ? to : c.way[0]); !out.empty()) {
      c.way = ByWater(g, out.back(), to), c.way.insert(c.way.begin(), out.begin(), out.end()), c.fine = out.size();
      REXLOG_INFO("[online] {} takes the boat out from the shore at {:.0f} {:.0f} by {} points, to {:.0f} {:.0f}", bot.name, at.x, at.y, out.size(), out.back().x, out.back().y);
    }
    bot.doing = Doing::kNothing;
    if (c.way.size() > 1) REXLOG_INFO("[online] {} takes the boat round the land in {} legs, first to {:.0f} {:.0f}", bot.name, c.way.size(), c.way[0].x, c.way[0].y);
  }
  while (c.next + 1 < c.way.size() && Distance2D(at, c.way[c.next]) < (c.next < c.fine ? 11.0f : 60.0f)) ++c.next, bot.doing = Doing::kNothing;
  const bool slowly = c.next < c.fine;
  const Vec leg = c.next < c.way.size() ? c.way[c.next] : to;
  if (bot.doing == Doing::kElsewhere && now - bot.tasked_at < 5000 && Distance2D(bot.asked, leg) < 15.0f) return;
  constexpr uint32_t kSetBoatAnchor = 0x82D4EA48;
  g.Call(kSetBoatAnchor, {bot.vehicle, 0});  // a job lets its boats lie at anchor
  const float away = Distance2D(at, to);
  // Straight to the end of the leg: on the game's own way over the water they turn round the first of its points for minutes.
  // Out of a bay without a wide berth to the shore, or they never leave it.
  constexpr uint32_t kStraight = 1071 | 64, kOutOfTheBay = kStraight & ~6u;
  g.Call(kTaskBoatMission, {bot.ped, bot.vehicle, 0, 0, F(leg.x), F(leg.y), F(leg.z), 4, F(slowly ? 9.0f : away > 60.0f ? 32.0f : 8.0f), 786469, F(slowly ? 3.0f : 6.0f), slowly ? kOutOfTheBay : kStraight});
  bot.asked = leg, bot.doing = Doing::kElsewhere, bot.tasked_at = now;
}

}  // namespace

// Where a helicopter sets them down for a place: on a clear patch beside it. With guards all over it, or no room between
// what stands there, well outside, and the rest is on foot.
Vec SetsDown(const Mission& m, uint32_t player, uint32_t vehicle, const Vec& to) {
  constexpr uint32_t kRelationshipBetweenPeds = 0x82D0DCB0;
  constexpr float kOutside = 135.0f;
  struct Spot {
    Vec to, patch;
    bool found = false, hot = false;
    int tries = 0;
  };
  static std::array<Spot, kMaxPlayers> s_spots;
  const Game& g = m.g;
  Spot& s = s_spots[player];
  const Vec here = g.Coords(vehicle);
  if (Distance(s.to, to) > 5.0f) s = {to, to};
  if (s.found) return s.patch;
  const float away = Distance2D(here, to), turn = std::atan2(here.y - to.y, here.x - to.x);
  const auto outside = [&](float by, float far) { return to + Vec{std::cos(turn + by) * far, std::sin(turn + by) * far, 0}; };
  if (!s.hot) {
    int guards = 0;
    const Lists& people = kLists[size_t(Class::kPerson)];
    for (uint32_t i = 0; i < std::min(60u, m.Get(people.count)); i++) {
      const uint32_t ped = m.Thing(m.Get(people.net + i));
      if (!ped || g.Dead(ped) || Distance(g.Coords(ped), to) > 85.0f) continue;
      guards += g.Call(kRelationshipBetweenPeds, {ped, PedOf(g, 0)}) >= 3;  // those who have not seen anybody yet think nothing of them
    }
    s.hot = guards >= 3;
  }
  if (away > (s.hot ? 380.0f : 250.0f)) return s.hot ? outside(0, kOutside) : to;
  if (!s.hot) {
    if (PatchNear(g, vehicle, to, here, s.patch)) return s.found = true, s.patch;
    s.hot = true;  // no room there
  }
  // One place a time, from this side to the far one, and once more farther off.
  constexpr int kWays = 8;
  const int way = s.tries % kWays;
  const Vec want = outside((way + 1) / 2 * (way % 2 ? 0.7854f : -0.7854f), s.tries < kWays ? kOutside : 190.0f);
  if (Vec patch; PatchNear(g, vehicle, want, here, patch) && std::fabs(patch.z - to.z) < 7.0f) {
    s.patch = patch, s.found = true;
    REXLOG_INFO("[online] {} comes down outside, {:.0f} m from {:.0f} {:.0f}", g_match.bots[player - 1].name, Distance2D(patch, to), to.x, to.y);
  } else if (++s.tries >= 2 * kWays) {
    s.patch = to, s.found = true;
  }
  return s.found ? s.patch : outside(0, kOutside);
}

bool Sails(const Mission& m, uint32_t player, const Vec& to, uint32_t now) {
  const Game& g = m.g;
  Bot& bot = g_match.bots[player - 1];
  const uint32_t in = g.Call(kGetVehiclePedIsIn, {bot.ped, 0});
  if (!in || !AtTheControls(g, bot, in)) return false;
  const uint32_t model = g.Call(kGetEntityModel, {in});
  if (!g.Call(kIsThisModelABoat, {model})) return false;
  if (bot.vehicle != in) bot.vehicle = in, bot.vehicle_model = model, bot.lent = true, bot.doing = Doing::kNothing;
  Steer(m, player, to, now);
  return true;
}

// After somebody who gets away over the water. From the bank they shoot at him as long as he is near; then into a boat the
// job has lying about, two in one when there are not enough of them, up to him, and shooting on the way. True while they do.
bool BoatHunt(const Mission& m, uint32_t player, uint32_t ped, uint32_t now) {
  constexpr float kFromTheBank = 75.0f, kFarthest = 2600.0f, kShootsFrom = 85.0f;
  constexpr uint32_t kOneHanded = 0x13532244, kFullAuto = 0xC6EE6B4C, kIsShootingAsDriver = 0x82D3D778, kSetBoatAnchor = 0x82D4EA48, kDriver = kNone;
  struct Hunt {
    uint32_t boat = 0, seat = 0, looked_at = 0, told_at = 0, shot_at = 0, seen_at = 0, waits_since = 0, moved_at = 0, back_until = 0;
    Vec was;
  };
  static std::array<Hunt, kMaxPlayers> hunts;
  const Game& g = m.g;
  Bot& bot = g_match.bots[player - 1];
  Hunt& h = hunts[player];
  const auto is_boat = [&](uint32_t vehicle) { return vehicle && g.Call(kIsThisModelABoat, {g.Call(kGetEntityModel, {vehicle})}); };
  const uint32_t theirs = g.Call(kGetVehiclePedIsIn, {ped, 0}), in = g.Call(kGetVehiclePedIsIn, {bot.ped, 0});
  if (!is_boat(theirs)) return false;
  if (now - h.seen_at > 20000) h = {};
  h.seen_at = now;
  const Vec at = g.Coords(bot.ped), there = g.Coords(ped);
  const float away = Distance(at, there);
  if (is_boat(in)) {
    const bool drives = AtTheControls(g, bot, in);
    if (h.boat != in) h.boat = in, h.waits_since = 0;
    if (bot.weapon != kOneHanded) bot.weapon = kOneHanded, g.Call(kGiveWeaponToPed, {bot.ped, kOneHanded, 600, 0, 1});
    if (away < kShootsFrom && now - h.shot_at > 700 && (!drives || now - h.told_at > 600) && !g.Call(kIsShootingAsDriver, {bot.ped})) {
      h.shot_at = now;
      LoadLive(g, bot, ped);
      g.Call(kSetCurrentPedWeapon, {bot.ped, kOneHanded, 1});
      g.Call(kTaskDriveBy, {bot.ped, ped, 0, F(0.0f), F(0.0f), F(0.35f), F(130.0f), 100, 1, kFullAuto});
    }
    if (!drives) return true;
    if (bot.vehicle != in) bot.vehicle = in, bot.vehicle_model = g.Call(kGetEntityModel, {in}), bot.lent = true, bot.doing = Doing::kNothing;
    // Whoever wants to come along and is nearly there does.
    if (!h.waits_since) h.waits_since = std::max(now, 1u), h.moved_at = now, h.was = at;
    for (uint32_t p = 1; p <= g_match.bots.size() && now - h.waits_since < 14000; p++)
      if (p != player && hunts[p].boat == in && now - hunts[p].seen_at < 3000 && !SitsIn(g, p, in) && Distance(g.Coords(g_match.bots[p - 1].ped), at) < 40.0f) return h.moved_at = now, true;
    if (h.back_until && int32_t(now - h.back_until) < 0) return true;
    if (h.back_until) h.back_until = h.told_at = 0, h.moved_at = now, h.was = at;
    if (Distance2D(at, h.was) > 6.0f || away < 22.0f) h.was = at, h.moved_at = now;
    if (now - h.moved_at > 7000) {  // aground
      const uint32_t ways[] = {28, 13, 14};
      g.Call(kTaskVehicleTempAction, {bot.ped, in, ways[now / 1000 % 3], 2600});
      h.back_until = std::max(now + 2600, 1u);
      return true;
    }
    if (h.told_at && now - h.told_at < 7000) return true;
    if (!h.told_at) REXLOG_INFO("[online] {} goes after somebody by boat, {:.0f} m behind", bot.name, away);
    h.told_at = now;
    g.Call(kSetBoatAnchor, {in, 0});
    g.Call(kSetDriverAbility, {bot.ped, F(1.0f)});
    g.Call(kTaskBoatMission, {bot.ped, in, theirs, 0, F(0.0f), F(0.0f), F(0.0f), 4, F(38.0f), 786469, F(9.0f), 1071});
    bot.doing = Doing::kElsewhere, bot.tasked_at = now;
    return true;
  }
  if (away < kFromTheBank) return false;
  const auto fits = [&](uint32_t boat, uint32_t seat) { return g.Exists(boat) && boat != theirs && g.Call(kIsVehicleDriveable, {boat, 0}) && g.Call(kIsVehicleSeatFree, {boat, seat}); };
  if (h.boat && !fits(h.boat, h.seat)) h.boat = 0;
  if (!h.boat) {
    if (h.looked_at && now - h.looked_at < 3000) return false;
    h.looked_at = std::max(now, 1u);
    float least = kFarthest;
    for (uint32_t v = 0; v < 30; v++) {
      const uint32_t boat = m.Vehicle(v);
      if (!is_boat(boat)) continue;
      if (const uint32_t who = LivingDriver(g, boat); who && Enemies(player, uint32_t(std::max(0, PlayerBehind(g, who))))) continue;
      if (const uint32_t who = LivingDriver(g, boat); who && PlayerBehind(g, who) < 0) continue;
      uint32_t seat = kDriver;
      for (uint32_t p = 1; p <= g_match.bots.size(); p++)
        if (p != player && hunts[p].boat == boat && hunts[p].seat == kDriver && now - hunts[p].seen_at < 15000) seat = 0;
      if (!fits(boat, seat)) continue;
      const float far = Distance(g.Coords(boat), at) + (seat == kDriver ? 0.0f : 60.0f);
      if (far < least) least = far, h.boat = boat, h.seat = seat;
    }
    if (!h.boat) return false;
    REXLOG_INFO("[online] {} goes for a boat {:.0f} m away, seat {}, to get after somebody {:.0f} m off", bot.name, least, int(h.seat), away);
  }
  if (Distance(g.Coords(h.boat), at) > 700.0f && away < 400.0f) return false;  // he comes this way
  Board(m, player, h.boat, h.seat, now);
  return true;
}

namespace {

// The last metres, straight and at walking pace: backwards when it lies behind them, and when that does
// not bring them nearer, away from what they stand against and once more.
void Creep(const Game& g, Bot& bot, const Vec& to, uint32_t now) {
  constexpr uint32_t kStraight = 1u << 24 | 4 | 16 | 32, kReverse = 1u << 10, kBack = 28, kAhead = 23, kBackLeft = 13, kBackRight = 14;
  struct Metres {
    Vec to;
    float least = 1e9f;
    uint32_t nearer_at = 0, tries = 0, away_until = 0;
  };
  static std::array<Metres, kMaxPlayers> metres;
  Metres& c = metres[size_t(&bot - g_match.bots.data()) % kMaxPlayers];
  const Vec at = g.Coords(bot.vehicle);
  const float left = Distance2D(at, to);
  if (Distance2D(c.to, to) > 3.0f || now - c.nearer_at > 20000) c = {to, left, now};
  if (left < c.least - 0.5f) c.least = left, c.nearer_at = now;
  if (c.away_until && int32_t(now - c.away_until) < 0) return;
  if (c.away_until) c.away_until = 0, c.least = left, c.nearer_at = now, bot.doing = Doing::kNothing;
  const float turn = AsFloat(g.Call(kGetEntityHeading, {bot.vehicle})) / 57.29578f;
  const bool behind = ((to - at).x * -std::sin(turn) + (to - at).y * std::cos(turn)) < -0.25f * left;
  if (now - c.nearer_at > 5000) {
    const uint32_t ways[] = {behind ? kAhead : kBack, kBackLeft, kBackRight};
    g.Call(kTaskVehicleTempAction, {bot.ped, bot.vehicle, ways[c.tries++ % 3], 1700});
    c.away_until = now + 1700, bot.doing = Doing::kGoing, bot.tasked_at = now;
    return;
  }
  if (bot.doing == Doing::kGoing && now - bot.tasked_at < 3000) return;
  g.Call(kTaskVehicleDriveToCoord, {bot.ped, bot.vehicle, F(to.x), F(to.y), F(to.z), F(4.0f), F(1.0f), 0, kStraight | (behind ? kReverse : 0), F(0.8f), F(0.8f)});
  bot.doing = Doing::kGoing, bot.tasked_at = now;
}

// Who should be in it and is not: 0 the player, -1 nobody.
int Missing(const Mission& m, uint32_t player, uint32_t v, const Wheel& w, uint32_t now) {
  constexpr uint32_t kForThePlayer = 40000;
  const Game& g = m.g;
  if (v >= 30 || FreeSeats(g, w.vehicle) == 0) return -1;
  const uint32_t crew = WantedAboard(m, v);
  if (!SitsIn(g, 0, w.vehicle) && !InOneOfThem(m, 0, v) && AfterIt(m, v, g_match.side[0])) {
    if (crew >> g_match.side[0] & 1) return 0;
    // It would count without them, but it is their part: they get the time to come along.
    const uint32_t you = PedOf(g, 0);
    const Thing it{Class::kVehicle, v, m.VehicleKind(v, g_match.side[0]), g.Coords(w.vehicle), 0, w.vehicle};
    if (!g.Call(kGetVehiclePedIsIn, {you, 0}) && Distance(g.Coords(you), it.at) < 150.0f && now - w.in_since < kForThePlayer && PlayersPart(m, it)) return 0;
  }
  for (uint32_t p = 1; p <= g_match.bots.size(); p++)
    if (p != player && !g_match.bots[p - 1].lifeless && crew >> g_match.side[p] & 1 && AfterIt(m, v, g_match.side[p]) && !SitsIn(g, p, w.vehicle) && !InOneOfThem(m, p, v)) return int(p);
  return -1;
}

// A plane waits on a runway: where it stands already when that is in reach of those who come to it, or on the one
// nearest to them. Not at the last place it was told to be, which can be far behind it by now.
void PlaneWaits(const Mission& m, uint32_t player, uint32_t vehicle, const Vec& for_them, uint32_t now) {
  constexpr float kInReach = 4500.0f, kMoved = 2500.0f;
  const Game& g = m.g;
  struct Wait {
    uint32_t vehicle = 0, asked_at = 0;
    Vec at;
  };
  static std::array<Wait, kMaxPlayers> waits;
  Wait& w = waits[player];
  Bot& bot = g_match.bots[player - 1];
  const Vec here = g.Coords(vehicle);
  const bool stands = AsFloat(g.Call(kGetHeightAboveGround, {vehicle})) < 4.0f && AsFloat(g.Call(kGetEntitySpeed, {vehicle})) < 3.0f && Distance2D(here, for_them) < kInReach;
  const bool goes_on = w.vehicle == vehicle && now - w.asked_at < 8000;
  if (!goes_on || (!stands && Distance2D(w.at, for_them) > kMoved)) w.at = stands ? here : for_them;
  w.vehicle = vehicle, w.asked_at = now;
  bot.post = w.at, bot.posted = true;
  FlyTo(m, player, w.at, 60.0f, true, now);
}

// Whoever comes nearer is on the way by themselves, by car mostly: an aircraft that stands stays where it is as long as
// they do. Off to fetch them it would only pass them.
bool OnTheirWay(const Game& g, uint32_t player, uint32_t who, const Vec& there, const Vec& at, bool by_foot, uint32_t now) {
  struct Way {
    uint32_t who = kNone, nearer_at = 0, seen_at = 0;
    float least = 1e9f;
  };
  static std::array<Way, kMaxPlayers> ways;
  Way& w = ways[player];
  const float away = Distance2D(there, at);
  if (w.who != who || now - w.seen_at > 10000) w = {who, now, now, away};
  w.seen_at = now;
  if (away < w.least - 15.0f) w.least = away, w.nearer_at = now;
  return now - w.nearer_at < (by_foot ? 20000u : 45000u);
}

// With the aircraft or the car to where someone stands who has to come along. Whoever is near comes
// by themselves: only when they do not, it goes to them.
void PickUp(const Mission& m, uint32_t player, uint32_t who, uint32_t vehicle, uint32_t waited, uint32_t now) {
  const Game& g = m.g;
  Bot& bot = g_match.bots[player - 1];
  if (!Alive(g, who)) {
    if (!Flies(g, vehicle)) Halt(g, bot, now);
    return;
  }
  const uint32_t ped = PedOf(g, who);
  const Vec there = g.Coords(ped), at = g.Coords(vehicle);
  const bool by_foot = !g.Call(kGetVehiclePedIsIn, {ped, 0});
  static std::array<Vec, kMaxPlayers> patches;
  Vec& patch = patches[player];
  if (!Flies(g, vehicle)) {
    const float away = Distance2D(at, there);
    if (by_foot && g.Call(kIsThisModelABoat, {bot.vehicle_model}) && !Swims(g, ped)) {
      // Never at someone on land, over the bank: the crew comes to the boat, and for the player it goes to the water next to them.
      const Vec bank = who ? at : Landing(g, there, at);
      if (Distance2D(at, bank) > 25.0f && away < 3000.0f && waited > 15000) Steer(m, player, bank, now);
      else Halt(g, bot, now);
      return;
    }
    if (by_foot && away < 3000.0f && (away > 120.0f || (!who && away > 18.0f && waited > 15000))) Steer(m, player, there, now);
    else Halt(g, bot, now);
    return;
  }
  if (g.Call(kIsThisModelAPlane, {bot.vehicle_model})) return PlaneWaits(m, player, vehicle, there, now);
  if (AsFloat(g.Call(kGetHeightAboveGround, {ped})) > 8.0f && by_foot && !Swims(g, ped)) {  // still under a parachute; over a swimmer the ground is the bottom
    FlyTo(m, player, Vec{there.x + 60.0f, there.y + 60.0f, there.z + 90.0f}, 60.0f, false, now);
    return;
  }
  const bool stands = AsFloat(g.Call(kGetHeightAboveGround, {vehicle})) < 5.0f && AsFloat(g.Call(kGetEntitySpeed, {vehicle})) < 3.0f;
  if (stands && Distance2D(at, there) > 60.0f && OnTheirWay(g, player, who, there, at, by_foot, now)) {
    FlyTo(m, player, at, 9.0f, true, now);  // stays
    return;
  }
  // Down where it is, but not when it hangs over the water beside the shore: it would go up again for that.
  const bool lands = AsFloat(g.Call(kGetHeightAboveGround, {vehicle})) < 5.0f && Distance2D(at, there) < (waited < 40000 ? 200.0f : 70.0f) && !OverWater(g, at);
  if (!lands && Distance2D(patch, there) > 48.0f && !PatchNear(g, vehicle, there, at, patch)) {
    // Nowhere beside them: on the way back from there, or as near as it goes.
    const Vec back = (at - there) * (1.0f / std::max(1.0f, Distance2D(at, there)));
    if (!PatchNear(g, vehicle, there + back * 90.0f, at, patch) && !PatchNear(g, vehicle, there + back * 170.0f, at, patch)) patch = there + back * 22.0f;
  }
  FlyTo(m, player, lands ? at : patch, 9.0f, true, now);
}

void WaitFor(const Mission& m, uint32_t player, uint32_t who, Wheel& w, uint32_t now) {
  const Game& g = m.g;
  if (w.waits_for != who) w.waits_for = who, w.waits_since = now, w.said_at = 0;
  const float away = Alive(g, who) ? Distance(g.Coords(PedOf(g, who)), g.Coords(w.vehicle)) : -1.0f;
  if (!w.said_at || now - w.said_at > 60000) {
    REXLOG_INFO("[online] {} waits for {}, {:.0f} m away", NameOf(player), NameOf(who), away);
    w.said_at = now;
  }
  struct Comes {
    uint32_t who = kNone, nearer_at = 0;
    float least = 1e9f;
  };
  static std::array<Comes, kMaxPlayers> comes;
  Comes& c = comes[player];
  if (c.who != who || c.nearer_at < w.waits_since) c = {who, now, away};
  if (away < c.least - 6.0f) c.least = away, c.nearer_at = now;
  // A team mate who has found no way to it and come no nearer for a minute and a half, where nobody looks: from
  // inside nobody sees who gets in behind.
  if (who && away >= 0 && now - c.nearer_at > 90000 && AsFloat(g.Call(kGetHeightAboveGround, {w.vehicle})) < 6.0f && Unseen(g, PedOf(g, who)) &&
      (SitsIn(g, 0, w.vehicle) || !g.OnScreen(g.Coords(w.vehicle), 4.0f))) {
    g.Call(kSetPedIntoVehicle, {PedOf(g, who), w.vehicle, SeatToTake(m, w.vehicle, g_match.side[who], who)});
    REXLOG_WARN("[online] {} HELPED aboard, was {:.0f} m away", NameOf(who), away);
    w.waits_since = now;
    return;
  }
  PickUp(m, player, who, w.vehicle, now - w.waits_since, now);
}

// ---- under the hook -----------------------------------------------------------------------------

uint32_t CargobobOf(const Mission& m, int team) {
  const uint32_t it = VehicleOfDrop(m, team), model = it ? m.g.Call(kGetEntityModel, {it}) : 0;
  return model == Joaat("cargobob") || model == Joaat("cargobob2") || model == Joaat("cargobob3") ? it : 0;
}

// When a car or a trailer does not go where it belongs, that is a fault, and says so.
void SaysStuck(const Bot& bot, Wheel& w, std::string_view what, uint32_t now) {
  if (!w.hook_since || now - w.hook_since < 60000 || (w.said_at && now - w.said_at < 60000)) return;
  REXLOG_WARN("[online] SKIPPED: {} tries for {} s and does not get {}", bot.name, (now - w.hook_since) / 1000, what);
  w.said_at = now;
}

// A helicopter that does not wait but flies on, low over the road: after it, in line with it, then as fast as it is until
// the car is under the hook. True when it is, and stays there.
bool KeepsUnder(const Mission& m, uint32_t player, const Wheel& w, uint32_t cargobob, const Vec& under, uint32_t now) {
  constexpr uint32_t kStraight = 1u << 24 | 4 | 16 | 32, kGetEntityForwardVector = 0x82C9AE40, kIsVehicleOnAllWheels = 0x82D50260;
  struct Chase {
    uint32_t car = 0, told_at = 0, said_at = 0;
  };
  static std::array<Chase, kMaxPlayers> chases;
  const Game& g = m.g;
  Bot& bot = g_match.bots[player - 1];
  Chase& c = chases[player];
  if (c.car != w.vehicle) c = {w.vehicle};
  Vec nose, front;
  g.Call(kGetEntityForwardVector, {cargobob}, &nose), g.Call(kGetEntityForwardVector, {w.vehicle}, &front);
  const float flies = AsFloat(g.Call(kGetEntitySpeed, {cargobob})), drives = AsFloat(g.Call(kGetEntitySpeed, {w.vehicle})), flat = std::max(0.1f, std::hypot(nose.x, nose.y));
  nose = {nose.x / flat, nose.y / flat, 0};
  const Vec at = g.Coords(w.vehicle), gap = under - at;
  const float along = gap.x * nose.x + gap.y * nose.y, aside = std::fabs(gap.x * nose.y - gap.y * nose.x), away = Distance2D(at, under);
  if (now - c.said_at > 3000) {
    c.said_at = now;
    REXLOG_INFO("[online] {} goes after the hook: {:.0f} m behind it, {:.0f} m aside, {:.0f} m/s, it flies {:.0f} m/s", bot.name, along, aside, drives, flies);
  }
  bot.hurries_until = now + 3000;
  // By the road as long as it is far off or round a corner, to where it will be by then.
  if (away > 140.0f || (away > 40.0f && aside > 0.45f * away)) {
    c.told_at = 0;
    GoTo(m, player, under + nose * (flies * std::min(8.0f, away / 30.0f)), now);
    return false;
  }
  if (std::fabs(along) < 4.0f && aside < 2.8f && std::fabs(drives - flies) < std::max(2.5f, 0.34f * flies)) return true;
  const float want = std::clamp(flies + 0.5f * along, std::max(0.0f, flies - 7.0f), 42.0f);
  if (!c.told_at || now - c.told_at > 500) {
    const Vec to = under + nose * (15.0f + 1.5f * flies);
    g.Call(kTaskVehicleDriveToCoord, {bot.ped, w.vehicle, F(to.x), F(to.y), F(at.z), F(std::max(want, 3.0f)), F(1.0f), 0, kStraight, F(2.0f), F(2.0f)});
    c.told_at = std::max(now, 1u), bot.doing = Doing::kGoing, bot.tasked_at = now;
  }
  g.Call(kSetDriveTaskCruiseSpeed, {bot.ped, F(std::max(want, 3.0f))});
  // The last metres want a finer foot than the game's drivers have.
  if (away < 45.0f && front.x * nose.x + front.y * nose.y > 0.9f && std::fabs(drives - want) < 14.0f && g.Call(kIsVehicleOnAllWheels, {w.vehicle}))
    g.Call(kSetVehicleForwardSpeed, {w.vehicle, F(drives + std::clamp(want - drives, -0.4f, 0.4f))});
  return false;
}

// Under its hook and on it, as the script does it for a player at the wheel; true when the car hangs there.
bool HookUp(const Mission& m, uint32_t player, Wheel& w, uint32_t cargobob, uint32_t now) {
  const Game& g = m.g;
  Bot& bot = g_match.bots[player - 1];
  const uint32_t car = w.vehicle;
  if (g.Call(kIsEntityAttachedToEntity, {car, cargobob})) return true;
  Vec under;
  g.Call(kOffsetInWorld, {cargobob, F(0.0f), F(1.8f), F(-6.0f)}, &under);
  if (g.Call(kGetGroundZ, {F(under.x), F(under.y), F(under.z), g.Scratch()})) under.z = AsFloat(rd(g.base, g.Scratch()));
  const float aside = Distance2D(g.Coords(car), under);
  const bool flies_on = AsFloat(g.Call(kGetEntitySpeed, {cargobob})) > 3.0f;
  if (flies_on) {
    if (!KeepsUnder(m, player, w, cargobob, under, now)) return false;
  } else if (aside > 30.0f) {
    w.hook_since = 0;
    GoTo(m, player, under, now);
    return false;
  }
  if (!flies_on) {
    if (!w.hook_since) w.hook_since = now, bot.doing = Doing::kNothing;
    SaysStuck(bot, w, "the car on the hook", now);
    if (aside > 1.8f && (aside > 5.0f || now - w.hook_since < 15000)) {
      Creep(g, bot, under, now);
      return false;
    }
    if (!Halt(g, bot, now)) return false;
  }
  if (!g.Call(kHasRope, {cargobob})) g.Call(kMakeRope, {cargobob, 0}), g.Call(kRopeLength, {cargobob, F(6.0f), F(4.0f), 1});
  g.Call(kAttachToCargobob, {cargobob, car, kNone, F(0.0f), F(0.0f), F(1.0f)});
  g.Call(kKeepAttached, {cargobob, 1});
  const bool hangs = g.Call(kIsEntityAttachedToEntity, {car, cargobob}) != 0;
  if (hangs) REXLOG_INFO("[online] {} has the car on the hook", bot.name);
  return hangs;
}

// ---- a trailer ----------------------------------------------------------------------------------

// Both in line and coupled: a trailer that is taken on crosswise tears off again at once and breaks the truck.
bool Couple(const Game& g, uint32_t truck, uint32_t trailer, const Vec& at, float heading) {
  const float turn = heading / 57.29578f;
  const Vec way{-std::sin(turn), std::cos(turn), 0};
  g.Call(kSetEntityCoords, {truck, F(at.x), F(at.y), F(at.z + 0.6f), 1, 0, 0, 1});
  g.Call(kSetEntityHeading, {truck, F(heading)});
  g.Call(kSetEntityCoords, {trailer, F(at.x - way.x * kHitched), F(at.y - way.y * kHitched), F(at.z + 0.8f), 1, 0, 0, 1});
  g.Call(kSetEntityHeading, {trailer, F(heading)});
  return HitchUp(g, truck, trailer, 20.0f);
}
// Is there room for a truck, and behind it for a trailer?
bool RoomFor(const Game& g, uint32_t truck, const Vec& at, float heading, float behind) {
  const float turn = heading / 57.29578f;
  const Vec way{-std::sin(turn), std::cos(turn), 0}, over = at + Vec{0, 0, 1.6f}, side = Vec{way.y, -way.x, 0} * 1.3f;
  return LineFree(g, over - way * behind + side, over + way * 5.0f + side, truck) && LineFree(g, over - way * behind - side, over + way * 5.0f - side, truck);
}
float Askew(const Game& g, uint32_t truck, uint32_t trailer) {
  return std::fabs(std::remainder(AsFloat(g.Call(kGetEntityHeading, {truck})) - AsFloat(g.Call(kGetEntityHeading, {trailer})), 360.0f));
}

// A trailer that has to be brought, when a truck is there for it: in front of it, back, and on.
bool Hitch(const Mission& m, uint32_t player, Wheel& w, uint32_t trailer, uint32_t now) {
  const Game& g = m.g;
  Bot& bot = g_match.bots[player - 1];
  const float heading = AsFloat(g.Call(kGetEntityHeading, {trailer})) / 57.29578f;
  const Vec ahead{-std::sin(heading), std::cos(heading), 0}, on = g.Coords(trailer) + ahead * kHitched, before = on + ahead * 13.0f, at = g.Coords(w.vehicle);
  const float along = (at - on).x * ahead.x + (at - on).y * ahead.y, aside = std::fabs((at - on).x * ahead.y - (at - on).y * ahead.x);
  const float off = std::fabs(std::remainder(AsFloat(g.Call(kGetEntityHeading, {w.vehicle})) - heading * 57.29578f, 360.0f));
  const uint32_t tried = w.hook_since ? now - w.hook_since : 0;
  const auto hangs = [&](float within) {
    if (!HitchUp(g, w.vehicle, trailer, within)) return false;
    REXLOG_INFO("[online] {} hitches the trailer: {:.1f} m from it, {:.0f} degrees off, {} s", bot.name, Distance2D(at, on), off, tried / 1000);
    w.hook_since = 0, w.said_at = 0, bot.doing = Doing::kNothing, bot.detour = 0;
    return true;
  };
  if (std::fabs(along) < 2.6f && aside < 1.6f && off < 40.0f) {
    if (!Halt(g, bot, now)) return false;
    if (hangs(4.0f)) return true;
  }
  if (Distance2D(at, before) < 60.0f && !w.hook_since) w.hook_since = now;
  // No room before it to do that, against a wall or after a crash, or wedged in on the way round to it: before it at once,
  // or, where a truck does not fit, both on the next road.
  if ((tried > 30000 && Distance2D(at, on) < 16.0f) || (tried > 50000 && (tried > 80000 || Unseen(g, bot.ped)))) {
    Vec to = on;
    float way = heading * 57.29578f;
    if (g.Call(kGetGroundZ, {F(on.x), F(on.y), F(on.z + 3.0f), g.Scratch()})) to.z = AsFloat(rd(g.base, g.Scratch()));
    if (!RoomFor(g, w.vehicle, to, way, 3.0f)) {
      const uint32_t out = g.Scratch();
      if (g.Call(kGetClosestVehicleNodeWithHeading, {F(on.x), F(on.y), F(on.z), out, out + 12, 1, F(3.0f), 0})) {
        to = {AsFloat(rd(g.base, out)), AsFloat(rd(g.base, out + 4)), AsFloat(rd(g.base, out + 8))}, way = AsFloat(rd(g.base, out + 12));
      }
    }
    if (Couple(g, w.vehicle, trailer, to, way)) {
      REXLOG_WARN("[online] {} HELPED to get the trailer behind the truck, {:.0f} m from it, {:.0f} degrees off, {} s", bot.name, Distance2D(at, on), off, tried / 1000);
      w.hook_since = 0, w.said_at = 0, bot.doing = Doing::kNothing, bot.detour = 0;
      return true;
    }
  }
  SaysStuck(bot, w, "the trailer behind the truck", now);
  if (Distance2D(at, before) > 30.0f) {
    GoTo(m, player, before, now);
  } else if (off > 20.0f || aside > 2.2f || along < 0) {  // not in line: once more past the front of it
    if (bot.doing != Doing::kGoing || now - bot.tasked_at > 5000) {
      const Vec line = on + ahead * (along > 14.0f || along < 0 ? 10.0f : 28.0f);
      g.Call(kTaskVehicleDriveToCoord, {bot.ped, w.vehicle, F(line.x), F(line.y), F(line.z), F(6.0f), F(1.0f), 0, 1u << 24 | 4 | 16 | 32, F(1.5f), F(2.0f)});
      bot.doing = Doing::kGoing, bot.tasked_at = now;
    }
  } else if (const uint32_t takes = along > 5.0f ? 1200u : 450u; bot.doing != Doing::kStopping || now - bot.tasked_at > takes + (along > 5.0f ? 0u : 300u)) {
    g.Call(kTaskVehicleTempAction, {bot.ped, w.vehicle, 28 /* back */, takes});  // the last metres in small steps
    bot.doing = Doing::kStopping, bot.tasked_at = now;
  }
  return false;
}

// ---- bringing it home ---------------------------------------------------------------------------

// The team for which a vehicle has to be brought somewhere now: their own first, then the player's.
int BringsFor(const Mission& m, uint32_t player, uint32_t v) {
  if (v >= 30) return -1;
  const auto wants = [&](int t) {
    if (m.TeamDone(t) || m.VehicleKind(v, t) != kDeliver || !DropOf(m, t).any) return false;
    // The last thing of another team ends the job: only together with the player's team, whose it is as well.
    return MayFinish(m, t) || AfterIt(m, v, g_match.side[0]);
  };
  const int theirs = g_match.side[player], yours = g_match.side[0];
  if (wants(theirs)) return theirs;
  if (wants(yours)) return yours;
  for (int t = 0; t < m.Teams(); t++)
    if (wants(t)) return t;
  return -1;
}

// In whose name it is told: the driver's own, or that of someone of the team whose rule it is.
int Speaker(const Mission& m, uint32_t player, uint32_t vehicle, int team) {
  if (g_match.side[player] == team) return int(player);
  for (uint32_t p = 1; p <= g_match.bots.size(); p++)
    if (g_match.side[p] == team && SitsIn(m.g, p, vehicle)) return int(p);
  return g_match.side[0] == team && SitsIn(m.g, 0, vehicle) ? 0 : -1;
}

// To the place a team has to bring it to; says so when it is there, at a job's last rule, too.
// A truck with its trailer does not get round every corner of a yard: onto the place, the way there is most room.
bool IntoYard(const Game& g, const Bot& bot, uint32_t truck, const Vec& place) {
  const uint32_t trailer = TrailerOf(g, truck);
  Vec at = place;
  if (g.Call(kGetGroundZ, {F(at.x), F(at.y), F(at.z + 3.0f), g.Scratch()})) at.z = AsFloat(rd(g.base, g.Scratch()));
  const float was = AsFloat(g.Call(kGetEntityHeading, {truck}));
  for (int i = 0; i < 24; i++) {
    const float heading = was + 15.0f * float(i % 2 ? (i + 1) / 2 : -i / 2);
    if (!RoomFor(g, truck, at, heading, trailer ? 15.0f : 5.0f)) continue;
    if (trailer) {
      Couple(g, truck, trailer, at, heading);
    } else {
      g.Call(kSetEntityCoords, {truck, F(at.x), F(at.y), F(at.z + 0.6f), 1, 0, 0, 1});
      g.Call(kSetEntityHeading, {truck, F(heading)});
    }
    REXLOG_WARN("[online] {} HELPED the last metres into the yard", bot.name);
    return true;
  }
  return false;
}

// Room for a car straight from one point to the next, on the ground.
bool Straight(const Game& g, uint32_t vehicle, const Vec& from, const Vec& to) {
  constexpr uint32_t kMapAndThings = 1 | 16;
  const Vec way = to - from, aside = Vec{way.y, -way.x, 0} * (1.05f / std::max(0.5f, Distance2D(from, to))), up{0, 0, 0.9f};
  for (const float edge : {0.0f, -1.0f, 1.0f})
    if (!LineFree(g, from + aside * edge + up, to + aside * edge + up, vehicle, 7, kMapAndThings)) return false;
  const Vec on = from + way * 0.5f;
  return g.Call(kGetGroundZ, {F(on.x), F(on.y), F(on.z + 2.5f), g.Scratch()}) && std::fabs(AsFloat(rd(g.base, g.Scratch())) - on.z) < 1.8f;
}

// The lane into a yard: the map has it among its roads, though nobody drives there, and the drivers of the game do not take
// it to its end. From its mouth to the place; empty when there is none.
std::vector<Vec> LaneTo(const Game& g, uint32_t vehicle, const Vec& at, const Vec& place) {
  constexpr uint32_t kGetNthClosestNode = 0x82CE4C78, kMost = 70;
  constexpr float kWide = 95.0f, kApart = 16.0f;
  struct Point {
    Vec at;
    float cost = 1e9f;
    int next = -1;
    bool done = false;
  };
  std::vector<Point> points{{place, 0.0f}};
  const uint32_t out = g.Scratch();
  for (uint32_t nth = 1; nth <= kMost; nth++) {
    if (!g.Call(kGetNthClosestNode, {F(place.x), F(place.y), F(place.z), nth, out, out + 12, out + 16, 1, F(3.0f), 0})) break;
    const Vec node{AsFloat(rd(g.base, out)), AsFloat(rd(g.base, out + 4)), AsFloat(rd(g.base, out + 8))};
    if (Distance2D(node, place) > kWide) break;
    if (std::fabs(node.z - place.z) < 5.0f) points.push_back({node});
  }
  int best = -1;
  float least = 1e9f;
  for (;;) {
    int now = -1;
    for (int i = 0; i < int(points.size()); i++)
      if (!points[i].done && points[i].cost < 1e8f && (now < 0 || points[i].cost < points[now].cost)) now = i;
    if (now < 0 || points[now].cost > least) break;
    points[now].done = true;
    if (const float all = points[now].cost + 1.3f * Distance2D(at, points[now].at) + (now && Straight(g, vehicle, at, points[now].at) ? 0.0f : 25.0f); now && all < least) least = all, best = now;
    for (Point& p : points) {
      const float apart = Distance2D(p.at, points[now].at);
      if (!p.done && apart < kApart && points[now].cost + apart < p.cost && Straight(g, vehicle, p.at, points[now].at)) p.cost = points[now].cost + apart, p.next = now;
    }
  }
  std::vector<Vec> lane;
  if (least < 3.0f * Distance2D(at, place) + 60.0f)
    for (int i = best; i >= 0; i = points[i].next) lane.push_back(points[i].at);
  return lane;
}

// Along a line and not just to its end: a truck that comes to a door at an angle hangs on the post. False when it is no good.
bool AlongLine(const Game& g, Bot& bot, const Vec& from, const Vec& to, uint32_t now) {
  constexpr uint32_t kStraight = 1u << 24 | 4 | 16 | 32, kBack = 28;
  struct Line {
    Vec to;
    float least = 1e9f;
    uint32_t seen_at = 0, nearer_at = 0, back_until = 0;
    int tries = 0;
    Vec aim;
  };
  static std::array<Line, kMaxPlayers> lines;
  Line& l = lines[size_t(&bot - g_match.bots.data()) % kMaxPlayers];
  if (Distance2D(l.to, to) > 1.0f || now - l.seen_at > 5000) l = {to}, l.nearer_at = now;
  l.seen_at = now;
  const Vec at = g.Coords(bot.vehicle);
  const float length = std::max(1.0f, Distance2D(from, to));
  const Vec on = Vec{to.x - from.x, to.y - from.y, 0} * (1.0f / length);
  const float along = (at.x - from.x) * on.x + (at.y - from.y) * on.y, left = length - along;
  if (left < l.least - 0.5f) l.least = left, l.nearer_at = now;
  if (l.back_until) {
    if (int32_t(now - l.back_until) < 0) return true;
    l.back_until = 0, l.least = left, l.nearer_at = now, bot.doing = Doing::kNothing;
  }
  if (now - l.nearer_at > 5000) {
    if (++l.tries > 5) return false;
    g.Call(kTaskVehicleTempAction, {bot.ped, bot.vehicle, kBack, 2600});
    l.back_until = now + 2600, bot.doing = Doing::kGoing, bot.tasked_at = now;
    return true;
  }
  // The game's driver stands as soon as his nose is there, and the job asks for the middle: that much farther.
  const uint32_t out = g.Scratch();
  g.Call(0x82C88388 /* GET_MODEL_DIMENSIONS */, {bot.vehicle_model, out, out + 16});
  const float nose = std::clamp(AsFloat(rd(g.base, out + 20)), 1.0f, 8.0f);
  Vec aim = from + on * std::clamp(along + 7.5f + nose, 0.0f, length + nose);
  aim.z = from.z + (to.z - from.z) * std::clamp((along + 7.5f) / length, 0.0f, 1.0f);
  if (bot.doing == Doing::kGoing && Distance2D(aim, l.aim) < 3.0f && now - bot.tasked_at < 3000) return true;
  l.aim = aim;
  g.Call(kTaskVehicleDriveToCoord, {bot.ped, bot.vehicle, F(aim.x), F(aim.y), F(aim.z), F(left > 14.0f ? 4.5f : 3.2f), F(1.0f), 0, kStraight, F(0.8f), F(0.8f)});
  bot.doing = Doing::kGoing, bot.tasked_at = now;
  return true;
}

// They stand before the place and a wall is in between: the roads round about are looked at for one from which the way in
// is free, and that is where they drive in, as somebody would who has seen the wall. True while they are at it.
bool OtherSide(const Game& g, Bot& bot, uint32_t player, uint32_t vehicle, const Vec& place, uint32_t now) {
  constexpr uint32_t kByRoad = 4 | 8 | 16 | 32 | 256 | 512 | 1u << 18 | 1u << 19 | 1u << 21, kMapAndThings = 1 | 16;
  struct Side {
    Vec place, was;
    float least = 1e9f;                                  // to the place, by itself
    uint32_t came_at = 0, called_at = 0, went_at = 0, moved_at = 0;
    std::vector<Vec> open;
    size_t next = 0;
    bool looked = false, in = false;
    std::vector<Vec> lane;  // first of all by the lane that leads there, from its mouth
    size_t point = 0, aim = 0;
    int feels = 0, felt = 0;  // before all that, over the ground: 1 looks for the opening and drives there, 2 in by it
    Vec opening, seen;        // seen: one that has been found and not been reached
    int rounds = 0;           // how often all of it has been tried
    uint32_t over_at = 0;     // since when there is nothing left to try
  };
  static std::array<Side, kMaxPlayers> sides;
  Side& s = sides[player];
  const Vec at = g.Coords(vehicle);
  const float left = Distance2D(at, place);
  if (Distance2D(s.place, place) > 3.0f || now - s.called_at > 5000) s = {}, s.place = place, s.was = at, s.moved_at = now;
  s.called_at = now;
  if (left < s.least - 2.0f) s.least = left, s.came_at = now;
  if (Distance2D(at, s.was) > 3.0f) s.was = at, s.moved_at = now;
  if (!s.looked) {
    if (now - s.came_at < 9000) return false;
    s.looked = true;
    for (const float far : {20.0f, 34.0f, 50.0f, 70.0f})
      for (int k = 0; k < 16; k++) {
        const Vec by = place + Vec{std::cos(0.3927f * float(k)), std::sin(0.3927f * float(k)), 0} * far;
        Vec road;
        if (!RoadNear(g, by, road) || Distance2D(road, by) > 14.0f || std::fabs(road.z - place.z) > 6.0f || Distance2D(road, at) < 14.0f || Distance2D(road, place) < 8.0f) continue;
        if (std::any_of(s.open.begin(), s.open.end(), [&](const Vec& o) { return Distance2D(o, road) < 14.0f; })) continue;
        const Vec way = place - road, aside = Vec{way.y, -way.x, 0} * (1.1f / std::max(1.0f, Distance2D(road, place))), up{0, 0, 0.9f};
        bool free = true;
        for (const float edge : {0.0f, -1.0f, 1.0f}) free = free && LineFree(g, road + aside * edge + up, place + aside * edge + up, vehicle, 7, kMapAndThings);
        for (const float part : {0.25f, 0.5f, 0.75f}) {
          const Vec on = road + way * part;
          free = free && g.Call(kGetGroundZ, {F(on.x), F(on.y), F(on.z + 2.5f), g.Scratch()}) && std::fabs(AsFloat(rd(g.base, g.Scratch())) - on.z) < 1.8f;
        }
        if (free) s.open.push_back(road);
      }
    std::sort(s.open.begin(), s.open.end(), [&](const Vec& a, const Vec& b) { return Distance2D(a, place) + 0.5f * Distance2D(a, at) < Distance2D(b, place) + 0.5f * Distance2D(b, at); });
    s.lane = LaneTo(g, vehicle, at, place);
    REXLOG_INFO("[online] {} stands {:.0f} m before the place, at {:.0f} {:.0f}: {} ways in from other sides, a lane of {} points from {:.0f} {:.0f}", bot.name, left, at.x, at.y, s.open.size(), s.lane.size(), s.lane.empty() ? 0.0f : s.lane[0].x,
                s.lane.empty() ? 0.0f : s.lane[0].y);
    s.went_at = s.moved_at = now;
    if (!s.open.empty() || !s.lane.empty()) bot.doing = Doing::kNothing;
    s.feels = 1, s.felt = 1;
    LookForWayIn(g, bot, place, now);
    return true;
  }
  if (s.feels) {
    s.went_at = s.moved_at = now;
    if (s.feels == 1) {
      if (WayOut(g, bot, place, now)) return true;
      if (CameIn(bot, s.opening)) {
        s.feels = 2;
        REXLOG_INFO("[online] {} drives in from {:.0f} {:.0f}, {:.0f} m to the place", bot.name, s.opening.x, s.opening.y, Distance2D(s.opening, place));
      } else if (SawWayIn(bot, s.seen); LostWayIn(bot) && s.felt++ < 3) {
        LookForWayIn(g, bot, place, now);
        return true;
      } else {
        s.feels = 0;
      }
    }
    if (s.feels == 2) {
      if (AlongLine(g, bot, s.opening, place, now)) return true;
      REXLOG_INFO("[online] {} does not get in there, at {:.0f} {:.0f}", bot.name, at.x, at.y);
      s.feels = s.felt++ < 3 ? 1 : 0;
      if (s.feels) return LookForWayIn(g, bot, place, now), true;
    }
    bot.doing = Doing::kNothing;
  }
  if (!s.lane.empty()) {
    if (!s.in && Distance2D(at, s.lane[0]) < 7.0f) s.in = true, s.went_at = now, s.point = 0, bot.doing = Doing::kNothing;
    if (now - s.moved_at > 14000 || now - s.went_at > (s.in ? 60000u : 40000u)) {
      REXLOG_INFO("[online] {} does not get on in the lane, at {:.0f} {:.0f}, point {} of {}", bot.name, at.x, at.y, s.in ? s.point : 0, s.lane.size());
      s.lane.clear(), s.in = false, s.went_at = s.moved_at = now, bot.doing = Doing::kNothing;
      return true;
    }
    if (s.in) {
      for (size_t i = s.point; i < s.lane.size(); i++)
        if (Distance2D(at, s.lane[i]) < 3.5f) s.point = i + 1;
      size_t aim = std::min(s.point, s.lane.size() - 1);
      for (size_t i = aim + 1; i < std::min(s.lane.size(), aim + 4); i++)
        if (Straight(g, vehicle, at, s.lane[i])) aim = i;
      if (aim != s.aim) s.aim = aim, bot.doing = Doing::kNothing;
      Creep(g, bot, s.lane[aim], now);
    } else if (bot.doing != Doing::kElsewhere || Distance2D(bot.asked, s.lane[0]) > 3.0f || now - bot.tasked_at > 15000) {
      const Vec& mouth = s.lane[0];
      g.Call(kTaskVehicleDriveToCoord, {bot.ped, bot.vehicle, F(mouth.x), F(mouth.y), F(mouth.z), F(9.0f), F(1.0f), 0, kByRoad, F(4.0f), F(8.0f)});
      bot.asked = bot.leg_end = mouth, bot.doing = Doing::kElsewhere, bot.tasked_at = now;
    }
    return true;
  }
  if (s.next >= std::min<size_t>(s.open.size(), 3)) {
    // Nothing has come of any of it, and there they stand: once more from the start, and after that from before the opening.
    if (!s.over_at) s.over_at = std::max(now, 1u);
    if (now - s.over_at < 15000 || (now - s.moved_at < 15000 && now - s.over_at < 45000)) return false;
    const int rounds = s.rounds + 1;
    const Vec seen = s.seen;
    s = {}, s.place = place, s.was = at, s.moved_at = s.called_at = s.came_at = now, s.rounds = rounds, s.seen = seen;
    bot.doing = Doing::kNothing;
    if (rounds < 2 || Distance2D(seen, place) > 60.0f || TrailerOf(g, vehicle)) return false;
    const Vec way = place - seen;
    const float far = std::max(1.0f, Distance2D(place, seen));
    const Vec before = seen - way * (3.0f / far);
    g.Call(kSetEntityCoords, {vehicle, F(before.x), F(before.y), F(seen.z + 0.8f), 1, 0, 0, 1});
    g.Call(kSetEntityHeading, {vehicle, F(std::atan2(-way.x, way.y) * 57.29578f)});
    g.Call(kSetVehicleOnGroundProperly, {vehicle});
    REXLOG_WARN("[online] {} HELPED: does not find in, and is put before the opening at {:.0f} {:.0f}", bot.name, seen.x, seen.y);
    s.looked = true, s.feels = 2, s.felt = 1, s.opening = seen, s.went_at = now;
    return true;
  }
  const Vec& from = s.open[s.next];
  if (!s.in && Distance2D(at, from) < 7.0f) {
    s.in = true, s.went_at = now, bot.doing = Doing::kNothing;
    REXLOG_INFO("[online] {} drives in from {:.0f} {:.0f}, {:.0f} m", bot.name, from.x, from.y, left);
  }
  if (now - s.moved_at > 9000 || now - s.went_at > (s.in ? 25000u : 40000u)) {
    s.next++, s.in = false, s.went_at = s.moved_at = now, bot.doing = Doing::kNothing;
    return true;
  }
  if (s.in) {
    Creep(g, bot, place, now);
  } else if (bot.doing != Doing::kElsewhere || Distance2D(bot.asked, from) > 3.0f || now - bot.tasked_at > 15000) {
    g.Call(kTaskVehicleDriveToCoord, {bot.ped, bot.vehicle, F(from.x), F(from.y), F(from.z), F(11.0f), F(1.0f), 0, kByRoad, F(4.0f), F(8.0f)});
    bot.asked = bot.leg_end = from, bot.doing = Doing::kElsewhere, bot.tasked_at = now;
  }
  return true;
}

void Bring(const Mission& m, uint32_t player, uint32_t v, int team, Wheel& w, uint32_t now) {
  const Game& g = m.g;
  Bot& bot = g_match.bots[player - 1];
  const Drop drop = DropOf(m, team);
  const bool by_the_way = drop.radius > 60;  // on to the next place without a stop
  const Vec here = g.Coords(w.vehicle);
  // On the street above the yard they are not there yet.
  const float over = by_the_way || Flies(g, w.vehicle) ? 0.0f : std::fabs(here.z - drop.at.z);
  // The job asks where the driver sits: in a barn the nose of a truck is at the back wall before its middle is at the place.
  const float left = std::max(std::min(Distance2D(here, drop.at), Distance2D(g.Coords(bot.ped), drop.at)), over > 7.0f ? 2.0f * over : 0.0f);
  m.Slot(player, Mission::kVehiclesHeld, 1), m.Slot(player, 60, v);
  if (const uint32_t cargobob = CargobobOf(m, team)) {
    if (!HookUp(m, player, w, cargobob, now)) return;
  } else if (Flies(g, w.vehicle)) {
    const bool up = by_the_way || OverGround(g, drop.at);
    bot.post = drop.at, bot.posted = true;
    if (!FlyTo(m, player, drop.at, drop.radius * 0.8f, !up, now)) return;
    if (!up && g.Call(kIsThisModelAPlane, {bot.vehicle_model}) && !ParksAt(m, player, drop.at, drop.radius, now)) return;
    if (up && drop.at.z > 100 && std::fabs(here.z - drop.at.z) > std::max(60.0f, drop.radius)) return;
  } else if (by_the_way) {
    constexpr uint32_t kGetPlayerWantedLevel = 0x82CE8C10;
    if (g.Call(kGetPlayerWantedLevel, {0})) bot.hurries_until = now + 3000;  // away from them
    if (left > drop.radius * 0.3f) Steer(m, player, drop.at, now);
    if (left > drop.radius * 0.92f) return;
  } else if (left > std::clamp(drop.radius < 8.0f ? drop.radius - 0.5f : drop.radius * 0.8f, 2.0f, 40.0f)) {
    const bool boat = g.Call(kIsThisModelABoat, {bot.vehicle_model}) != 0;
    if (left > 75.0f) w.yard_since = 0;
    else if (!w.yard_since) w.yard_since = std::max(now, 1u);
    if (left < 110.0f && !boat && !Tows(bot.vehicle_model) && OtherSide(g, bot, player, w.vehicle, drop.at, now)) return;
    if (const uint32_t slow = Tows(bot.vehicle_model) ? 0 : 35000; !boat && w.yard_since && now - w.yard_since > 25000 + slow && !OnWayOut(bot) && (now - w.yard_since > 60000 + slow || Unseen(g, bot.ped)) && IntoYard(g, bot, w.vehicle, drop.at)) return;
    if (left < 12.0f && !boat) Creep(g, bot, drop.at, now);
    else Steer(m, player, drop.at, now);
    return;
  } else if (!Halt(g, bot, now)) {
    return;
  }
  if (int(m.Get(kLists[size_t(Class::kVehicle)].respawns + v)) > 0) return;
  const uint32_t rule = m.Rule(team);
  if (w.told_rule == rule && now - w.told_at < 6000) return;
  const int who = Speaker(m, player, w.vehicle, team);
  if (who < 0 || !AllAboard(m, v, team)) {
    if (now - w.said_at > 30000) {
      REXLOG_WARN("[online] {} has brought vehicle {} but {}", bot.name, v, who < 0 ? "nobody of the team whose it is sits in it" : "not everybody is in it");
      w.said_at = now;
    }
    return;
  }
  if (!Report(m, player, uint32_t(who), kVehicleHome, v, now)) return;
  if (w.told_rule != rule) m.Add(player, Mission::kVehiclesHome, 1);
  w.told_rule = rule, w.told_at = now;
}

// What whoever sits at the wheel does with it: waits for those who come along, brings it home, or takes
// everybody to what they have to do next.
// Do they leave it here and walk?
bool ParksHere(const Mission& m, uint32_t player, Wheel& w, const Vec& here, const Goal& goal, uint32_t now) {
  const Bot& bot = g_match.bots[player - 1];
  const float left = Distance2D(here, goal.at);
  if (g_parked.vehicle == w.vehicle && Distance(g_parked.goal, goal.at) < 5.0f && Distance2D(g_parked.at, here) < 12.0f) return true;
  if (Distance(goal.at, w.goes_to) > 5.0f || now - w.nearest_at > 60000) w.goes_to = goal.at, w.nearest = left, w.nearest_at = now;
  if (left < w.nearest - 2.0f) w.nearest = left, w.nearest_at = now;
  if (now - bot.gate_at < 5000 || now - w.drives_at > 3000) w.nearest_at = now;  // it opens for them, or they did something else
  w.drives_at = now;
  const bool small = goal.entity || goal.radius < 7.0f, by_hand = goal.kind == kDeliver;
  // With a boat to a place on land: as soon as it touches the beach.
  const bool ashore = m.g.Call(kIsThisModelABoat, {bot.vehicle_model}) && !OverWater(m.g, goal.at);
  if (left > (ashore ? 230.0f : 130.0f) || !((by_hand && left < 24.0f) || (small && left < 70.0f && goal.at.z - here.z > 4.5f) || now - w.nearest_at > (ashore ? 5000u : small ? 14000u : 30000u))) return false;
  g_parked = {w.vehicle, here, goal.at};
  REXLOG_INFO("[online] {} parks, the last {:.0f} m on foot", bot.name, left);
  return true;
}

void AtTheWheel(const Mission& m, uint32_t player, uint32_t v, Wheel& w, uint32_t now) {
  const Game& g = m.g;
  Bot& bot = g_match.bots[player - 1];
  const uint32_t vehicle = w.vehicle;
  const int team = g_match.side[player], yours = g_match.side[0];
  const bool flies = Flies(g, vehicle), plane = flies && g.Call(kIsThisModelAPlane, {bot.vehicle_model}), with_you = SitsIn(g, 0, vehicle);
  const float height = flies ? AsFloat(g.Call(kGetHeightAboveGround, {vehicle})) : 0.0f;
  if (!g.Call(kIsVehicleDriveable, {vehicle, 0}) && AsFloat(g.Call(kGetEntitySpeed, {vehicle})) < 3.0f && height < 3.0f) {
    if (bot.doing != Doing::kStopping || now - bot.tasked_at > 5000) {
      REXLOG_INFO("[online] {} gets out: it does not drive any more", bot.name);
      g.Call(kTaskLeaveVehicle, {bot.ped, vehicle, 0});
      bot.doing = Doing::kStopping, bot.tasked_at = now;
    }
    return;
  }
  if (v < 30) TellTaken(m, v, now);
  if (!with_you) w.with_since = 0;
  else if (!w.with_since) w.with_since = now;
  m.Slot(player, Mission::kVehiclesHeld, 0), m.Slot(player, 60, kNone);
  if (const int who = Missing(m, player, v, w, now); who >= 0) {
    // First out of the worst of it, but not for ever: somebody stands down there.
    if (flies && height > 12.0f && FightIsOn(now) && w.waits_for == uint32_t(who) && now - w.waits_since < 25000 && AirAct(m, player, vehicle, now)) return;
    return WaitFor(m, player, uint32_t(who), w, now);
  }
  w.waits_for = kNone;
  // Those who come along with the player and stand beside it get in first.
  // Nobody comes after a boat or an aircraft on their own: that waits longer, for the whole team and for who is farther
  // off, and calls them, whatever they are at. Not for ever, not while it is shot to pieces, not when the clock runs out.
  const bool only_way = flies || g.Call(kIsThisModelABoat, {bot.vehicle_model});
  const uint32_t since = std::max(w.with_since, w.in_since), stands = now - since;
  if (w.whole_since != since) w.whole_since = since, w.whole = AsFloat(g.Call(kGetVehicleEngineHealth, {vehicle}));
  const bool hurry = only_way && stands > 20000 && (TimePresses(m, now) || AsFloat(g.Call(kGetVehicleEngineHealth, {vehicle})) < w.whole - 250.0f);
  struct Comes {
    uint32_t vehicle = 0, since = 0, nearer_at = 0;
    float least = 1e9f;
  };
  static std::array<Comes, kMaxPlayers> comes;
  const bool calls = only_way && v < 30 && g.Call(kGetVehicleMaxNumberOfPassengers, {vehicle}) > 1;
  if ((with_you || calls) && !hurry && stands < (only_way ? 75000u : 12000u) && (!flies || height < 4.0f)) {
    uint32_t seats = FreeSeats(g, vehicle);
    bool waits = false;
    for (uint32_t p = 1; p <= g_match.bots.size() && seats; p++) {
      if (p == player || !Alive(g, p) || !MayRide(m, vehicle, g_match.side[p])) continue;
      const uint32_t sits = g.Call(kGetVehiclePedIsIn, {PedOf(g, p), 0});
      const uint32_t other = VehicleOfErrand(p);  // on the way to one of their own
      const bool called = calls && g_match.side[p] == team && !AtWork(p) && (other == kNone || other == v);
      if (sits == vehicle || (sits && (!called || Flies(g, sits))) || !((with_you && g_match.with_player[p]) || called)) continue;
      const float away = Distance(g.Coords(PedOf(g, p)), g.Coords(vehicle));
      if (away > (only_way ? 320.0f : 25.0f)) continue;
      Comes& c = comes[p];
      if (c.vehicle != vehicle || c.since != since) {
        c = {vehicle, since, now, away};
        if (away > 25.0f) REXLOG_INFO("[online] {} stays down for {}, {:.0f} m away", bot.name, NameOf(p), away);
      }
      if (away < c.least - 3.0f) c.least = away, c.nearer_at = now;
      if (away > 25.0f && now - c.nearer_at > 20000) {  // finds no way to it
        if (!called || away > 150.0f || !PutAboard(m, p, vehicle)) continue;
        seats--;
        continue;
      }
      if (called) g_called[p] = {vehicle, std::max(1u, now + 1500)};
      waits = true, seats--;
    }
    if (waits) {
      if (!flies) Halt(g, bot, now);
      return;
    }
  }
  if (flies && LiftsLoad(m, player, vehicle, now)) return;
  if (flies && AirAct(m, player, vehicle, now)) return;
  // Something behind the truck, or something to put there.
  uint32_t load = v;
  if (Tows(bot.vehicle_model)) {
    uint32_t trailer = TrailerOf(g, vehicle);
    // It comes off when a driver of the game's turns in a yard: on again before they are apart.
    if (trailer) w.pulled = trailer, w.pulled_at = now;
    else if (w.pulled && now - w.pulled_at < 3000 && g.Exists(w.pulled) && Distance(g.Coords(w.pulled), g.Coords(vehicle)) < 16.0f && Askew(g, vehicle, w.pulled) < 50.0f && HitchUp(g, vehicle, w.pulled, 20.0f)) {
      trailer = w.pulled, w.pulled_at = now;
      REXLOG_WARN("[online] {} HELPED: the trailer came off and is on again", bot.name);
    }
    if (const uint32_t behind = JobVehicle(m, trailer); trailer && behind != kNone) {
      load = behind;
      if (m.VehicleKind(behind, team) == kGet && now - w.told_at > 6000 && Done(m, player, kVehicleTaken, behind, now)) w.told_at = now;
    } else if (!trailer) {
      for (const int t : {team, yours})
        if (const uint32_t wants = LoadFor(m, vehicle, t); wants != kNone) return void(Hitch(m, player, w, m.Vehicle(wants), now));
    }
  }
  if (LosesCops(m, player, vehicle, now)) return;
  if (const int whose = BringsFor(m, player, load); whose >= 0) return Bring(m, player, load, whose, w, now);
  // Things are brought to this very vehicle: it goes to where those lie that nobody has yet, and stands there.
  const bool stands_by = VehicleOfDrop(m, yours) == vehicle || VehicleOfDrop(m, team) == vehicle;
  // With the player beside them first to where the player has to be. Without: on foot, or in a car of their
  // own (see RunErrand), and this one stands here.
  Goal goal;
  const auto next = [&](int t) {
    if (goal || (t != yours && !MayFinish(m, t))) return;
    goal = GoalFor(m, t);
    const bool far = goal && Distance2D(g.Coords(vehicle), goal.at) > 900.0f;
    if (goal.entity == vehicle || (stands_by && (goal.kind == kDeliver || plane || (flies && !far)))) goal = {};
  };
  if (with_you) next(yours);
  if (with_you || flies) next(team);
  if (goal.kind == kDestroy && goal.entity && AirDestroy(m, player, goal.entity, now)) return;
  const Vec here = g.Coords(vehicle);
  // Out of somewhere, with the player beside them who waits for just that. When it does not get out they leave it there.
  Vec from;
  float radius = 0;
  if (!goal && with_you && LeavesArea(m, yours, from, radius) && FromTheMiddle(here, from) < radius + 8.0f) {
    if (Distance2D(from, w.goes_to) > 5.0f || now - w.drives_at > 3000 || Distance2D(here, w.left_from) > 8.0f) w.goes_to = from, w.left_from = here, w.nearest_at = now;
    w.drives_at = now;
    if (flies || now - w.nearest_at < 40000) return void(GetAway(m, player, from, radius, now));
    if (g_parked.vehicle != vehicle) REXLOG_INFO("[online] {} does not get out of there with the car, on foot then", bot.name);
    g_parked = {vehicle, here, from};
    if (Halt(g, bot, now)) ClimbsOut(g, player, vehicle, now);
    return;
  }
  if (flies) {
    if (goal) {
      const bool up = goal.kind == kDestroy || goal.radius > 60 || OverGround(g, goal.at);
      Vec to = goal.at;
      if (goal.kind == kDestroy) to.z += 45.0f;
      if (!up && !plane) {  // a clear patch beside it
        to = SetsDown(m, player, vehicle, to);
      }
      bot.post = to, bot.posted = true;
      // Those without the player get out when they are down: the rest is on foot.
      if (FlyTo(m, player, to, std::max(12.0f, goal.radius * 0.8f), !up, now) && !up && !with_you && !KeepsSeat(m, player)) GetOut(g, bot);
      return;
    }
    if (height < 6.0f && !plane) return StandsThere(g, player, now);
    if (plane) return PlaneWaits(m, player, vehicle, with_you || !Alive(g, 0) ? here : g.Coords(PedOf(g, 0)), now);  // it has to come down
    if (!bot.posted) bot.post = here, bot.posted = true;
    FlyTo(m, player, bot.post, 60.0f, false, now);  // stays in the air there
    return;
  }
  if (goal && goal.entity && goal.kind != kDestroy && !stands_by && ComesToThem(g, player, goal.entity, now)) return;
  if (goal && goal.entity && !stands_by && HuntsDriver(m, player, goal.entity, now)) return;
  if (goal && (goal.kind != kDeliver || InHands(m, yours)) && !stands_by && ParksHere(m, player, w, here, goal, now)) {
    if (Halt(g, bot, now)) ClimbsOut(g, player, vehicle, now);
    return;
  }
  if (goal) {
    // Beside a thing, or before a door, they get out: small places are those of people on foot. The
    // larger ones are reached with the car, the last metres straight, as long as that comes nearer.
    const bool on_foot = goal.entity ? goal.kind != kDeliver : goal.radius < 4.0f;
    const float left = Distance2D(here, goal.at), close = on_foot ? 14.0f : std::max(3.0f, goal.radius * 0.7f);
    float near = close;
    if (stands_by) {  // things are carried to it; somebody who has to get in only comes when it is close, as long as there is a way
      constexpr uint32_t kGetEntityType = 0x82C9B4E8, kPerson = 1;
      const bool comes = goal.entity && g.Call(kGetEntityType, {goal.entity}) == kPerson && !g.Dead(goal.entity);
      if (Distance(goal.at, w.goes_to) > 12.0f || now - w.drives_at > 3000) w.goes_to = goal.at, w.nearest = left, w.nearest_at = now;
      if (left < w.nearest - 2.0f) w.nearest = left, w.nearest_at = now;
      w.drives_at = now;
      near = comes && (now - w.nearest_at) % 45000 < 33000 ? 9.0f : 45.0f;  // stands for a while, then tries again
    }
    if (left <= near || left > 16.0f) w.creeps_since = 0;
    else if (!w.creeps_since) w.creeps_since = now;
    if (left > near && (left > 16.0f || now - w.creeps_since < (goal.kind == kDeliver ? 600000u : 20000u))) {
      // In a boat, and it is far up on land: ashore below the nearest road, not all round the coast.
      if (left > 230.0f && goal.at.z - here.z > 5.0f && g.Call(kIsThisModelABoat, {bot.vehicle_model}) && FromTheWater(m, player, goal.at, now)) return;
      return left > 12.0f ? Steer(m, player, goal.at, now) : Creep(g, bot, goal.at, now);
    }
  }
  Halt(g, bot, now);
}

}  // namespace

// One of the job's own people flies on with the hook to the end of his way, and is gone. A player steps on it; for a bot
// at the wheel he goes slower as long as the car is far behind.
void HookWaits(const Mission& m, uint32_t now) {
  static uint32_t s_asked = 0, s_told = 0;
  if (now - s_asked < 1000) return;
  s_asked = now;
  const Game& g = m.g;
  for (uint32_t h = 0; h < 32; h++) {
    const uint32_t cargobob = m.Vehicle(h);
    if (!cargobob || !g.Exists(cargobob) || !HasHook(g.Call(kGetEntityModel, {cargobob})) || AsFloat(g.Call(kGetEntitySpeed, {cargobob})) < 3.0f) continue;
    const uint32_t pilot = g.Call(kGetPedInVehicleSeat, {cargobob, kNone, 0});
    if (!pilot || PlayerBehind(g, pilot) >= 0 || !MustLive(m, pilot, 0)) continue;
    float away = 0;
    int behind = 0;
    for (uint32_t v = 0; v < 32; v++) {
      const uint32_t car = m.Vehicle(v);
      if (!car || car == cargobob || !g.Exists(car) || Flies(g, car) || g.Call(kIsEntityAttachedToEntity, {car, cargobob})) continue;
      const uint32_t driver = g.Call(kGetPedInVehicleSeat, {car, kNone, 0});
      if (const int who = driver ? PlayerBehind(g, driver) : -1; who > 0 && Distance2D(g.Coords(car), g.Coords(cargobob)) > away) away = Distance2D(g.Coords(car), g.Coords(cargobob)), behind = who;
    }
    if (away < 60.0f) continue;
    if (!s_told || now - s_told > 60000) {
      s_told = std::max(now, 1u);
      REXLOG_WARN("[online] {} HELPED: the pilot waits a little for the car, it is {:.0f} m behind", g_match.bots[size_t(behind) - 1].name, away);
    }
    g.Call(kSetDriveTaskCruiseSpeed, {pilot, F(away > 300.0f ? 5.0f : 9.0f)});
  }
}

// Those who sit in what a team has to take, and everybody who has to be: that is it. For the player's own
// their console says so as well.
void TellTaken(const Mission& m, uint32_t v, uint32_t now) {
  const uint32_t vehicle = m.Vehicle(v);
  if (!vehicle) return;
  for (int t = 0; t < m.Teams(); t++) {
    if (m.TeamDone(t) || m.VehicleKind(v, t) != kGet || NearIsEnough(m, v) || !MayFinish(m, t)) continue;
    uint32_t who = 0;
    for (uint32_t p = 1; p <= g_match.bots.size() && !who; p++)
      if (g_match.side[p] == t && Alive(m.g, p) && SitsIn(m.g, p, vehicle)) who = p;
    if (!who || !AllAboard(m, v, t)) continue;
    if (const Bot& bot = g_match.bots[who - 1]; bot.arrival && now - bot.arrival < 6000) continue;
    Done(m, who, kVehicleTaken, v, now);
  }
}

bool Drives(const Mission& m, uint32_t player, uint32_t now) {
  const Game& g = m.g;
  Bot& bot = g_match.bots[player - 1];
  const uint32_t sits = g.Call(kGetVehiclePedIsIn, {bot.ped, 0});
  uint32_t v = kNone;
  for (uint32_t u = 0; u < g_wheels.size(); u++)
    if (g_wheels[u].duty && g_wheels[u].who == player && (v == kNone || g_wheels[u].vehicle == sits)) v = u;
  if (Jumps(player)) return false;
  if (v == kNone && sits && AtTheControls(g, bot, sits)) {
    // Another team needs it now, and they have other things to do: out of it.
    const uint32_t mine = JobVehicle(m, sits);
    if (mine == kNone || SitsIn(g, 0, sits) || Needs(m, mine, g_match.side[player]) || (Flies(g, sits) && AsFloat(g.Call(kGetHeightAboveGround, {sits})) > 4.0f)) return false;
    // Not when each of that team has one like it, as with a motorbike for everybody, nor in the moment between their steps.
    static std::array<uint32_t, kMaxPlayers> since{}, asked{};
    bool wanted = false;
    for (uint32_t p = 0; p <= g_match.bots.size() && !wanted; p++) wanted = p != player && Alive(g, p) && Needs(m, mine, g_match.side[p]) && !InOneOfThem(m, p, mine);
    if (!wanted) return false;
    if (now - asked[player] > 2000) since[player] = now;
    asked[player] = now;
    if (now - since[player] < 5000) return false;
    if (bot.doing != Doing::kStopping || now - bot.tasked_at > 4000) g.Call(kTaskLeaveVehicle, {bot.ped, sits, 0}), bot.doing = Doing::kStopping, bot.tasked_at = now;
    return true;
  }
  if (v == kNone || !g.Exists(g_wheels[v].vehicle)) return false;
  Wheel& w = g_wheels[v];
  if (g_errands[player].on) DropErrand(m, player);
  if (Flies(g, w.vehicle) && ClearsTheWay(m, player, w.vehicle, now)) return true;
  if (!TakesSeat(m, player, w, now)) return true;
  AtTheWheel(m, player, v, w, now);
  return true;
}

// Somebody, or something, has to be brought into this very aircraft, and others are on the way with it: down where
// they get to it, and there it stands until they are in.
bool MeetsThem(const Mission& m, uint32_t player, uint32_t vehicle, uint32_t now) {
  const Game& g = m.g;
  Bot& bot = g_match.bots[player - 1];
  for (int t = 0; t < m.Teams(); t++) {
    if (m.TeamDone(t) || VehicleOfDrop(m, t) != vehicle) continue;
    for (const Thing& it : g_things[size_t(t)]) {
      if (it.kind != kDeliver || (it.what != Class::kPerson && it.what != Class::kObject) || !it.entity) continue;
      if (it.what == Class::kPerson && g.Call(kGetVehiclePedIsIn, {it.entity, 0}) == vehicle) continue;
      if (bot.vehicle != vehicle) bot.vehicle = vehicle, bot.vehicle_model = g.Call(kGetEntityModel, {vehicle}), bot.lent = true, bot.doing = Doing::kNothing;
      const Vec there = g.Coords(it.entity), at = g.Coords(vehicle);
      static std::array<uint32_t, kMaxPlayers> said{};
      if (now - said[player] > 60000) {
        said[player] = now;
        REXLOG_INFO("[online] {} comes down for {} {}, {:.0f} m away", bot.name, it.what == Class::kPerson ? "person" : "object", it.which, Distance(there, at));
      }
      if (g.Call(kIsThisModelAPlane, {bot.vehicle_model})) {
        PlaneWaits(m, player, vehicle, there, now);
        return true;
      }
      static std::array<Vec, kMaxPlayers> patches;
      Vec& patch = patches[player];
      const bool stands = AsFloat(g.Call(kGetHeightAboveGround, {vehicle})) < 5.0f && Distance2D(at, there) < 150.0f;
      if (!stands && Distance2D(patch, there) > 60.0f && !PatchNear(g, vehicle, there, at, patch)) patch = there + (at - there) * (22.0f / std::max(22.0f, Distance2D(at, there)));
      FlyTo(m, player, stands ? at : patch, 9.0f, true, now);
      return true;
    }
  }
  return false;
}

// At the controls of something that does not count just now: an aircraft, or what their team needs later.
bool KeepsDriving(const Mission& m, uint32_t player, uint32_t vehicle, uint32_t now) {
  const Game& g = m.g;
  Bot& bot = g_match.bots[player - 1];
  if (!AtTheControls(g, bot, vehicle)) return false;
  Wheel& w = g_other_wheels[player];
  if (w.vehicle != vehicle) w = {}, w.vehicle = vehicle, w.in_since = now;
  if (bot.vehicle != vehicle) bot.vehicle = vehicle, bot.vehicle_model = g.Call(kGetEntityModel, {vehicle}), bot.doing = Doing::kNothing;
  bot.lent = true;
  if (!Flies(g, vehicle) && !SitsIn(g, 0, vehicle)) return false;
  const uint32_t v = JobVehicle(m, vehicle);
  AtTheWheel(m, player, v == kNone ? kOther : v, w, now);
  return true;
}

}  // namespace gtav::online::bots
