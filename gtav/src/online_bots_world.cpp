// gtav - computer team mates far from the player: the world around them, and a car for a long way;
// see online_bots_errands.cpp.
//
// The game keeps ground, roads and ways to walk where the player is. The rest is asked for here, so
// that they walk, drive, fly and fight elsewhere just as they do beside the player.

#include "online_bots_errands.h"

namespace gtav::online::bots {
namespace {

constexpr uint32_t kLoadAllPathNodes = 0x82CE4F28;

// Where the game keeps ways to walk: circles of x, y, radius, one more number, the script they belong
// to and whether they count. The first is the player's own, the second is for scenes and the third
// for scripts; neither of these is in use while a job goes on. Ten seconds after a scene the game turns
// off the second again and again: see the hook at the end.
constexpr uint32_t kCircles = 0x83A842C8, kCircleSize = 24;
struct Circle {
  Vec at;
  float radius = 0;
};
std::array<Circle, 2> g_circles;

struct {
  bool roads = false;
  uint32_t looked_at = 0, renewed_at = 0;
  std::vector<uint32_t> kept;  // whose surroundings are being loaded
  std::vector<uint32_t> kinds;  // cars of a kind a job asks for, see FindsKind
} g_world;

void Write(const Game& g, size_t i, const Circle& c) {
  const uint32_t at = kCircles + kCircleSize * uint32_t(i + 1);
  wr(g.base, at, F(c.at.x)), wr(g.base, at + 4, F(c.at.y)), wr(g.base, at + 8, F(c.radius)), wr(g.base, at + 12, 0), wr(g.base, at + 16, 0);
  g.base[at + 20] = c.radius > 0;
}

void KeepAround(const Game& g, uint32_t entity) {
  if (std::find(g_world.kept.begin(), g_world.kept.end(), entity) != g_world.kept.end()) return;
  g.Call(kSetEntityLoadCollisionFlag, {entity, 1});
  if (g_world.kept.size() > 40) g_world.kept.erase(g_world.kept.begin(), g_world.kept.begin() + 20);
  g_world.kept.push_back(entity);
}

struct Wheels {
  uint32_t vehicle = 0, asked_at = 0, boarding_at = 0, left_at = 0, leaves = 0;
  uint32_t used_at = 0, told_at = 0, said_at = 0;  // last on the way; last told to get in; in the log
  uint32_t walks_since = 0;                        // to it, when it stands further off
  float left = 0;                                  // of that way, the least so far, and since when
  uint32_t left_since = 0;
  uint32_t waits_since = 0, got_at = 0;            // for a road nobody looks at; at got_to
  bool gives_up = false;                           // it does not get on
  uint32_t walks_until = 0;                        // a wall across the road, and not far any more: on foot, and no other car
  bool found = false;                              // one the job has parked there, not one of their own
  Vec got_to;
  std::array<Vec, 4> bad{};                        // where the last ones stood that they did not get to
  uint32_t bads = 0;
  Vec to;
  uint32_t with = 0, with_since = 0, alone_until = 0;  // the mate in whose car they get
  Vec shut_in;  // where one car after the other did not get away
  uint32_t shut_many = 0;
  void NotThere(const Vec& at) { bad[bads++ % bad.size()] = at; }
};
std::array<Wheels, kMaxPlayers> g_wheels;
constexpr uint32_t kBoards = 40000;  // how long a mate waits for them

void LetGo(const Game& g, Wheels& w, bool away = false) {
  if (w.vehicle && g.Exists(w.vehicle) && !w.found) {
    if (away) g.Delete(w.vehicle);
    else wr(g.base, g.Scratch(), w.vehicle), g.Call(kSetEntityAsNoLongerNeeded, {g.Scratch()});
  }
  w.vehicle = 0, w.found = false;
}

// High above the streets, on the roof of a garage: whoever drives off from there ends at its edge, or in a corner.
bool NoRoadAt(const Game& g, const Vec& at) {
  const uint32_t out = g.Scratch();
  if (!g.Call(kGetClosestVehicleNodeWithHeading, {F(at.x), F(at.y), F(at.z), out, out + 12, 1, F(3.0f), 0})) return false;
  const Vec node{AsFloat(rd(g.base, out)), AsFloat(rd(g.base, out + 4)), AsFloat(rd(g.base, out + 8))};
  return at.z - node.z > 5.0f && Distance2D(node, at) < 120.0f;
}

// A car, or a motorbike, the job has parked close by, for whoever needs one: nobody has to bring it anywhere, and nobody is
// after it.
uint32_t JobsCar(const Mission& m, uint32_t player, const Vec& at, bool bikes) {
  constexpr uint32_t kIsThisModelACar = 0x82D31EB0, kDoorLockStatus = 0x82D50118, kDriverSeat = kNone;
  const Game& g = m.g;
  const Lists& cars = kLists[size_t(Class::kVehicle)];
  uint32_t best = 0;
  float least = bikes ? 45.0f : 70.0f;
  int many = 0;
  // Down to the street on foot, unless they have already found that there is no way to a car down there.
  const auto& bad = g_wheels[player].bad;
  if (std::none_of(bad.begin(), bad.end(), [&](const Vec& b) { return (b.x || b.y) && at.z - b.z > 5.0f && Distance2D(b, at) < 350.0f; }) && NoRoadAt(g, at)) return 0;
  for (uint32_t v = 0; v < 30; v++) {
    const uint32_t car = m.Vehicle(v);
    if (!car || !g.Call(bikes ? uint32_t(kIsThisModelABike) : kIsThisModelACar, {g.Call(kGetEntityModel, {car})}) || IsTrailer(g, car) || !g.Call(kIsVehicleDriveable, {car, 0})) continue;
    bool wanted = false;
    for (uint32_t t = 0; t < uint32_t(m.Teams()); t++)
      if (const uint32_t rule = m.Get(cars.rule + 5 * v + t); rule < Mission::kRules) wanted |= !bikes || (rule >= m.Rule(int(t)) && !m.TeamDone(int(t)));
    for (uint32_t p = 1; p < g_wheels.size(); p++) wanted |= p != player && g_wheels[p].vehicle == car;
    const Vec there = g.Coords(car);
    const float away = Distance(there, at);
    if (wanted || away > (bikes ? 90.0f : least) || std::fabs(there.z - at.z) > 5.0f || !g.Call(kIsVehicleSeatFree, {car, kDriverSeat}) || g.Call(kDoorLockStatus, {car}) > 1) continue;
    many++;
    if (away > least) continue;
    const Wheels& w = g_wheels[player];
    if (std::any_of(w.bad.begin(), w.bad.end(), [&](const Vec& b) { return (b.x || b.y) && Distance(there, b) < 3.0f; })) continue;
    least = away, best = car;
  }
  // The last one is the player's, when they are there and have none.
  if (const uint32_t you = PedOf(g, 0); bikes && many == 1 && you && !g.Call(kGetVehiclePedIsIn, {you, 0}) && Distance(g.Coords(you), at) < 90.0f) return 0;
  return best;
}

}  // namespace

// They are in another body now, and it is somewhere else: the car there is theirs, or none.
void ForgetWheels(const Game& g, uint32_t player) {
  Wheels& w = g_wheels[player];
  for (Wheels& o : g_wheels)  // those on the way to a seat beside them find another way, or sit in it already
    if (o.with == player) o.with = 0;
  const uint32_t ped = g_match.bots[player - 1].ped, in = g.Call(kGetVehiclePedIsIn, {ped, 0});
  const uint32_t car = w.vehicle;
  const bool found = w.found;
  const bool near = car && g.Exists(car) && !g.Call(kGetPedInVehicleSeat, {car, kNone, 0}) && Distance(g.Coords(car), g.Coords(ped)) < 40.0f;
  if (in && g.Call(kGetPedInVehicleSeat, {in, kNone}) == ped) {
    if (in != car) LetGo(g, w);
    w = {}, w.vehicle = in, w.found = in != car || found;
  } else if (near && !in) {
    w = {}, w.vehicle = car, w.found = found;
  } else {
    LetGo(g, w), w = {};
  }
}

// While the player watches a scene of the job, the game hides and stops whatever is not in it. Online that is only so
// on the consoles of those who watch: whoever has something to do elsewhere goes on with it, and so do those they
// have to do with. Up in the air a stop ends in a collision.
void GoOnDuringScene(const Mission& m) {
  constexpr uint32_t kIsInScene = 0x82CE0738, kVisibleInScene = 0x82CF4C00;
  constexpr float kElsewhere = 260.0f;
  const Game& g = m.g;
  if (!g.Call(kIsInScene, {})) return;
  const Vec you = g.Coords(g.Call(kPlayerPedId, {}));
  const auto go_on = [&](uint32_t entity) {
    if (entity && Distance(g.Coords(entity), you) > kElsewhere) g.Call(kVisibleInScene, {entity, 1, 0});
  };
  for (const Bot& bot : g_match.bots) {
    if (!g.Exists(bot.ped)) continue;
    go_on(bot.ped), go_on(g.Call(kGetVehiclePedIsIn, {bot.ped, 0}));
  }
  for (uint32_t v = 0; v < std::min(30u, m.Get(kLists[2].count)); v++) go_on(m.Vehicle(v));
  for (uint32_t p = 0; p < std::min(60u, m.Get(kLists[1].count)); p++) go_on(m.Thing(m.Get(kLists[1].net + p)));
}

// A door the job holds open stands in the room like a wall that the ways to walk do not know of, and behind its leaf
// they get stuck. A person squeezes past; they pass it as if it were not there.
void PastOpenDoors(const Game& g) {
  constexpr uint32_t kDoors = 1592429 + 28321 + 1, kDoorWords = 19, kModel = 4, kBefore = 3, kAfter = 13, kDoorsMost = 20;
  constexpr uint32_t kGetClosestObjectOfType = 0x82CF9418;
  for (uint32_t i = 0; i < kDoorsMost; i++) {
    const uint32_t door = kDoors + kDoorWords * i, model = g.Global(door + kModel);
    if (!model || model == kNone || (std::fabs(g.GlobalFloat(door + kBefore)) < 0.2f && std::fabs(g.GlobalFloat(door + kAfter)) < 0.2f)) continue;
    const Vec at = g.GlobalVec(door);
    uint32_t leaf = 0;
    for (const Bot& bot : g_match.bots) {
      if (!g.Exists(bot.ped) || Distance(g.Coords(bot.ped), at) > 3.0f || g.Call(kGetVehiclePedIsIn, {bot.ped, 0})) continue;
      if (!leaf) leaf = g.Call(kGetClosestObjectOfType, {F(at.x), F(at.y), F(at.z), F(1.0f), model, 0, 0, 0});  // doors of the building too
      if (leaf) g.Call(kSetEntityNoCollisionEntity, {bot.ped, leaf, 1}), g.Call(kSetEntityNoCollisionEntity, {leaf, bot.ped, 1});
    }
  }
}

void KeepWorld(const Game& g, uint32_t now) {
  if (!g_world.roads) g.Call(kLoadAllPathNodes, {1}), g_world.roads = true;
  if (now - g_world.looked_at < 500) return;
  g_world.looked_at = now;
  if (now - g_world.renewed_at > 3000) g_world.renewed_at = now, g_world.kept.clear();  // the game forgets it once the player has sat in it
  std::vector<Circle> wanted;
  for (const Bot& bot : g_match.bots) {
    if (!g.Exists(bot.ped) || g.Dead(bot.ped)) continue;
    KeepAround(g, bot.ped);
    if (const uint32_t led = LedBy(g, uint32_t(&bot - g_match.bots.data()) + 1)) {  // and whom they have with them
      KeepAround(g, led);
      if (const uint32_t in = g.Call(kGetVehiclePedIsIn, {led, 0})) KeepAround(g, in);
    }
    const Vec at = g.Coords(bot.ped);
    if (const uint32_t in = g.Call(kGetVehiclePedIsIn, {bot.ped, 0})) {
      KeepAround(g, in);
      if (AsFloat(g.Call(kGetEntitySpeed, {in})) > 12.0f) continue;  // nobody gets out now
    }
    if (Distance2D(at, g_match.viewer) < 110.0f) continue;
    Circle c{at, 110.0f};
    for (size_t i = 0; i < wanted.size();) {  // one for those who are close together
      const float apart = Distance2D(wanted[i].at, c.at);
      if (apart > 220.0f || std::max(wanted[i].radius, c.radius) + 0.5f * apart > 330.0f) {  // nor without end
        i++;
        continue;
      }
      c = {(wanted[i].at + c.at) * 0.5f, std::max(wanted[i].radius, c.radius) + 0.5f * apart};
      wanted.erase(wanted.begin() + long(i));
      i = 0;
    }
    wanted.push_back(c);
  }
  // The circles stay where they are as long as somebody is well inside.
  std::array<bool, 2> used{};
  for (const Circle& c : wanted)
    for (size_t i = 0; i < g_circles.size(); i++)
      if (!used[i] && g_circles[i].radius > 0 && Distance2D(g_circles[i].at, c.at) + c.radius < g_circles[i].radius + 45.0f) {
        used[i] = true;
        break;
      }
  for (const Circle& c : wanted) {
    if (std::any_of(g_circles.begin(), g_circles.end(), [&](const Circle& o) { return o.radius > 0 && Distance2D(o.at, c.at) + c.radius < o.radius + 45.0f; })) continue;
    const size_t i = !used[0] ? 0 : !used[1] ? 1 : 2;
    if (i == 2) break;  // three groups in three places on foot: the third keeps to the roads
    used[i] = true, g_circles[i] = c;
  }
  for (size_t i = 0; i < g_circles.size(); i++) {
    if (!used[i]) g_circles[i].radius = 0;
    Write(g, i, g_circles[i]);
  }
}

namespace {

// To turn round where the road is narrow: on and back in short strokes at a walk, and never over an edge. The game's own
// drivers go to and fro at such a place for half a minute, and down the slope beside it in the end.
struct Turn {
  uint32_t vehicle = 0, called_at = 0, round_since = 0, asked_at = 0, begun = 0, stroke_at = 0, over_at = 0;
  Vec round, from, over;  // round: where they stand about; over: where they have turned last
  float want = 0, turned_to = 0, front = 4, back = 4, half = 1;
  int on = 1, side = 1, strokes = 0, in_vain = 0;
};

// Whether there is ground that can be driven on, and nothing on it, where the next step of the stroke goes.
bool RoomFor(const Game& g, const Turn& t, uint32_t vehicle, const Vec& at, float heading, int on, int side) {
  constexpr uint32_t kMapCarsAndThings = 1 | 2 | 16;
  const float turn = (heading + float(side * on) * 12.0f) * 0.0174533f, reach = on > 0 ? t.front : t.back;
  const Vec ahead{-std::sin(turn) * float(on), std::cos(turn) * float(on), 0}, beside{-ahead.y, ahead.x, 0}, up{0, 0, 0.4f};
  const uint32_t out = g.Scratch();
  if (!g.Call(kGetGroundZ, {F(at.x), F(at.y), F(at.z + 1.0f), out})) return false;
  const float ground = AsFloat(rd(g.base, out));
  for (const float edge : {-t.half, 0.0f, t.half})
    if (!LineFree(g, at + beside * edge + up, at + beside * edge + ahead * (reach + 2.0f) + up, vehicle, 7, kMapCarsAndThings)) return false;
  for (const float far : {1.2f, 2.6f})
    for (const float edge : {-t.half, t.half}) {
      const Vec there = at + beside * edge + ahead * (reach + far);
      if (!g.Call(kGetGroundZ, {F(there.x), F(there.y), F(at.z + 4.0f), out}) || std::fabs(AsFloat(rd(g.base, out)) - ground) > 0.35f * (reach + far) + 0.5f) return false;
    }
  return true;
}

// A slope or a drop beside the road, near enough to get to in one turn.
bool EdgeBeside(const Game& g, const Vec& at, float heading) {
  const float turn = heading * 0.0174533f;
  const Vec beside{std::cos(turn), std::sin(turn), 0};
  const uint32_t out = g.Scratch();
  for (const float side : {-1.0f, 1.0f}) {
    float before = at.z;
    for (const float far : {5.0f, 9.0f, 13.0f}) {
      const Vec there = at + beside * (side * far);
      if (!g.Call(kGetGroundZ, {F(there.x), F(there.y), F(before + 2.0f), out})) break;  // a wall or a bank
      const float ground = AsFloat(rd(g.base, out));
      if (before - ground > (far < 6.0f ? 3.6f : 2.6f)) return true;
      before = ground;
    }
  }
  return false;
}

// True while they are at it.
bool TurnsRound(const Game& g, Bot& bot, const Vec& at, const Vec& to, uint32_t now) {
  constexpr uint32_t kGetModelDimensions = 0x82C88388, kOnLeft = 7, kOnRight = 8, kBackWheelsLeft = 13, kBackWheelsRight = 14;
  static std::array<Turn, kMaxPlayers> turns;
  Turn& t = turns[size_t(&bot - g_match.bots.data()) % kMaxPlayers];
  if (t.vehicle != bot.vehicle || now - t.called_at > 3000) t = {bot.vehicle};
  t.called_at = now;
  const float heading = AsFloat(g.Call(kGetEntityHeading, {bot.vehicle}));
  const auto off = [&](float want) { return std::remainder(want - heading, 360.0f); };  // to the left above 0
  if (!t.begun) {
    if (!t.round_since || Distance2D(at, t.round) > 8.0f) t.round = at, t.round_since = std::max(now, 1u);
    if (now - t.asked_at < 1000 || Distance2D(at, to) < 60.0f || AsFloat(g.Call(kGetEntitySpeed, {bot.vehicle})) > 3.0f) return false;
    t.asked_at = now;
    if (Flies(g, bot.vehicle) || g.Call(kIsThisModelABoat, {bot.vehicle_model}) || g.Call(kIsThisModelABike, {bot.vehicle_model}) || TrailerOf(g, bot.vehicle)) return false;
    const uint32_t out = g.Scratch();
    if (!g.Call(kGetClosestVehicleNodeWithHeading, {F(at.x), F(at.y), F(at.z), out, out + 12, 1, F(3.0f), 0})) return false;
    const Vec node{AsFloat(rd(g.base, out)), AsFloat(rd(g.base, out + 4)), AsFloat(rd(g.base, out + 8))};
    if (Distance2D(node, at) > 8.0f || std::fabs(node.z - at.z) > 3.5f) return false;
    // Along the road, the way that leads there rather. Turned that way and the driver turns back: the road leads there the other way.
    const float along = AsFloat(rd(g.base, out + 12)), there = std::remainder(HeadingOf(to - at) - along, 360.0f);
    const bool stands = now - t.round_since > 5000;
    float want = std::fabs(there) < 90.0f ? along : along + 180.0f;
    const bool again = t.over_at && Distance2D(at, t.over) < 40.0f;
    if (!again) t.strokes = 0;
    if (again) {
      want = t.turned_to;
      if (t.strokes < 0 || std::fabs(off(want)) < 100.0f || !stands) return false;
      want += 180.0f, t.strokes = -1;  // once
    } else if (std::fabs(std::fabs(there) - 90.0f) < 15.0f) {
      return false;  // no telling
    }
    if (std::fabs(off(want)) < 100.0f || !(stands || EdgeBeside(g, at, heading))) return false;
    g.Call(kGetModelDimensions, {bot.vehicle_model, out, out + 16});
    t.half = std::clamp(0.5f * (AsFloat(rd(g.base, out + 16)) - AsFloat(rd(g.base, out))), 0.7f, 1.6f);
    t.back = std::clamp(-AsFloat(rd(g.base, out + 4)), 1.5f, 8.0f), t.front = std::clamp(AsFloat(rd(g.base, out + 20)), 1.5f, 8.0f);
    t.want = want, t.side = off(want) > 0 ? 1 : -1, t.begun = std::max(now, 1u), t.in_vain = 0;
    if (t.strokes >= 0) t.strokes = 0;
    t.on = RoomFor(g, t, bot.vehicle, at, heading, 1, t.side) ? 1 : -1, t.stroke_at = 0;
    REXLOG_INFO("[online] {} turns round at {:.0f} {:.0f} {:.0f}, from {:.0f} to {:.0f} degrees", bot.name, at.x, at.y, at.z, heading, std::fmod(want + 360.0f, 360.0f));
  }
  const auto end = [&](bool done) {
    if (!done) REXLOG_INFO("[online] {} does not get round at {:.0f} {:.0f}, {:.0f} degrees are left", bot.name, at.x, at.y, std::fabs(off(t.want)));
    if (done) REXLOG_INFO("[online] {} has turned round after {} ms", bot.name, now - t.begun);
    t.over = at, t.over_at = std::max(now, 1u), t.turned_to = t.want, t.begun = 0, t.round = at, t.round_since = std::max(now, 1u);
    bot.doing = Doing::kNothing, bot.detour = 0, bot.looked_at = now, bot.was_at = at, bot.nearer_at = now;
    return false;
  };
  if (std::fabs(off(t.want)) < 28.0f) return end(true);
  if (now - t.begun > 45000 || t.in_vain > 3) return end(false);
  const float moved = Distance2D(at, t.from);
  const bool room = RoomFor(g, t, bot.vehicle, at, heading, t.on, t.side);
  if (!t.stroke_at || moved > 5.0f || now - t.stroke_at > 4000 || (!room && now - t.stroke_at > 400)) {
    if (t.stroke_at) t.on = -t.on, t.in_vain = moved < 0.5f ? t.in_vain + 1 : 0, t.strokes += t.strokes >= 0;
    t.stroke_at = std::max(now, 1u), t.from = at;
    g.Call(kTaskVehicleTempAction, {bot.ped, bot.vehicle, t.on > 0 ? (t.side > 0 ? kOnLeft : kOnRight) : (t.side > 0 ? kBackWheelsRight : kBackWheelsLeft), 5000});
  }
  if (RoomFor(g, t, bot.vehicle, at, heading, t.on, t.side)) g.Call(kSetVehicleForwardSpeed, {bot.vehicle, F(t.on > 0 ? 2.4f : -2.4f)});
  bot.doing = Doing::kNothing, bot.looked_at = now, bot.was_at = at, bot.nearer_at = now;
  return true;
}

// How fast they may come to what is ahead: where the road does not go on straight they have to be slow by the time they are
// there. A crossing is no bend as long as one of its roads goes on.
float SpeedForBend(const Game& g, const Vec& at, float heading, float speed, float in_it) {
  constexpr uint32_t kGetNthClosestNode = 0x82CE4C78;  // with its heading
  constexpr float kBrakes = 3.5f;
  const uint32_t out = g.Scratch();
  const float turn = heading * 0.0174533f, farthest = 15.0f + 2.0f * speed;
  float may = 100.0f;
  for (float far = 20.0f; far <= farthest; far += 15.0f) {
    const Vec there = at + Vec{-std::sin(turn), std::cos(turn), 0} * far;
    bool on = false;
    for (uint32_t nth = 1; nth <= 5 && !on; nth++) {
      if (!g.Call(kGetNthClosestNode, {F(there.x), F(there.y), F(there.z), nth, out, out + 12, out + 16, 1, F(3.0f), 0})) return may;  // not loaded that far
      const Vec off = there - Vec{AsFloat(rd(g.base, out)), AsFloat(rd(g.base, out + 4)), AsFloat(rd(g.base, out + 8))};
      const float along = AsFloat(rd(g.base, out + 12)), way = along * 0.0174533f;
      if (Distance2D(off, {}) > 60.0f) break;
      on = std::fabs(std::remainder(along - heading, 180.0f)) < 22.0f && std::fabs(off.x * std::cos(way) + off.y * std::sin(way)) < 9.0f;
    }
    if (on) continue;
    may = std::sqrt(in_it * in_it + 2.0f * kBrakes * std::max(0.0f, far - 10.0f));
    break;
  }
  return may;
}

}  // namespace

// A long way by road, driven as the game's own drivers do it when they are in a hurry: past the others,
// through the lights, and on after a bump. Called all the time.
void RoadTo(const Game& g, Bot& bot, const Vec& to, float speed, uint32_t now, const Vec* middle) {
  // Round cars, standing or not, people and things, beside the road or in the other lane; the short way; roads that are switched off.
  constexpr uint32_t kHurry = 4 | 8 | 16 | 32 | 256 | 512 | 1u << 18 | 1u << 19 | 1u << 21;
  constexpr uint32_t kBackLeft = 13, kBackRight = 14, kBack = 28, kSetDriveTaskCruiseSpeed = 0x82D3D9E0;
  const Vec at = g.Coords(bot.vehicle);
  ForGates(g, bot, to, now);
  // A truck or a bus does not get round the bends of a mountain road at a sports car's pace.
  bool heavy = false;
  if (const uint32_t out = g.Scratch(); !middle && speed > 23.0f) {
    g.Call(0x82C88388 /* GET_MODEL_DIMENSIONS */, {bot.vehicle_model, out, out + 16});
    if (AsFloat(rd(g.base, out + 20)) - AsFloat(rd(g.base, out + 4)) > 7.5f) speed = 23.0f, heavy = true;
  }
  if (bot.backing_until) {
    if (int32_t(now - bot.backing_until) < 0) return;
    bot.backing_until = 0, bot.looked_at = now, bot.was_at = at, bot.doing = Doing::kNothing;
  }
  // Near it, and the roads do not get them there: over the ground. So they get out of a yard, too, to the first road outside.
  if (!middle && (bot.detour >= 3 || LooksForWayOut(bot) || OnWayOut(bot)) && WayOut(g, bot, to, now)) {
    bot.looked_at = now, bot.was_at = at;
    return;
  }
  if (!middle && TurnsRound(g, bot, at, to, now)) return;
  // Backed off once and up against the next thing a little further on: that is not getting on either.
  struct Still {
    Vec at, round;  // round: where it began to go to and fro
    uint32_t since = 0, seen_at = 0, round_since = 0;
    Vec put;  // where they have been set down last
    uint32_t put_at = 0;
    int again = 0;
  };
  static std::array<Still, kMaxPlayers> stills;
  Still& still = stills[size_t(&bot - g_match.bots.data()) % kMaxPlayers];
  if (!still.since || Distance(at, still.at) > 2.5f || now - still.seen_at > 1500) still.at = at, still.since = std::max(now, 1u);
  if (!still.round_since || Distance(at, still.round) > 15.0f || now - still.seen_at > 1500) still.round = at, still.round_since = std::max(now, 1u);
  still.seen_at = now;
  const bool to_and_fro = now - still.round_since > 22000;
  const bool wedged = to_and_fro || (bot.detour > 0 && now - still.since > 9000);
  if (to_and_fro) still.round_since += 8000, bot.detour = std::max<decltype(bot.detour)>(bot.detour, 3);
  if (wedged) still.since = now;
  if (!wedged && (Distance(at, bot.was_at) > 5.0f || bot.doing != Doing::kElsewhere)) {
    if (Distance(at, bot.was_at) > 60.0f) bot.detour = 0;
    if (Distance(at, bot.was_at) > 5.0f && bot.detour == 0) bot.was_at = at;
    bot.looked_at = now;
  }
  if (wedged || now - bot.looked_at > 6500) {
    bot.was_at = at, bot.looked_at = now;
    // Rolled over: back onto its wheels where it lies, as the player does it with the stick.
    if (bot.detour < 6 && g.Call(kIsEntityUpsidedown, {bot.vehicle})) {
      g.Call(kSetVehicleOnGroundProperly, {bot.vehicle});
      REXLOG_INFO("[online] {} rolls the car back over at {:.0f} {:.0f}", bot.name, at.x, at.y);
      bot.detour += 2, bot.doing = Doing::kNothing;
      return;
    }
    const uint32_t trailer = TrailerOf(g, bot.vehicle);  // comes off when the truck goes back round a corner
    // From where nobody looks at first; when nothing else gets it on, before their eyes too: they may be sitting in it.
    const bool anyway = bot.detour >= 10;
    const auto seen = [&](float past) { return !anyway && g.OnScreen(at, 5.0f) && Distance(at, g_match.viewer) <= past; };
    if (++bot.detour > (trailer ? 3 : 6) && !seen(middle ? 150.0f : 300.0f)) {  // on the road
      const uint32_t out = g.Scratch();
      if (middle) {  // the next road is the street above
        g.Call(kSetEntityCoords, {bot.vehicle, F(middle->x), F(middle->y), F(middle->z + 0.7f), 1, 0, 0, 1});
        g.Call(kSetEntityHeading, {bot.vehicle, F(HeadingOf(to - *middle))});
        REXLOG_WARN("[online] {} HELPED back to the middle of the tunnel, {:.0f} m", bot.name, Distance(*middle, at));
      } else if (g.Call(kGetClosestVehicleNodeWithHeading, {F(at.x), F(at.y), F(at.z), out, out + 12, 1, F(3.0f), 0})) {
        Vec node{AsFloat(rd(g.base, out)), AsFloat(rd(g.base, out + 4)), AsFloat(rd(g.base, out + 8))};
        float along = AsFloat(rd(g.base, out + 12));
        bool there = Distance(node, at) < 60.0f;
        // Stuck again right where they have been put: a point of the road farther on, and farther each time.
        still.again = still.put_at && now - still.put_at < 120000 && Distance(at, still.put) < 45.0f ? std::min(still.again + 1, 5) : 0;
        // Nor onto a path through the woods, which the map has as a road that nobody drives on: only when there is no other.
        constexpr uint32_t kGetNthClosestNode = 0x82CE4C78, kGetNodeProperties = 0x82CE4D40;  // the first with its heading
        const float least = 45.0f * float(still.again);
        const bool below = std::fabs(node.z - at.z) > 9.0f;  // down in the canal
        for (uint32_t nth = 1, others = 0; nth < 90; nth++) {
          if (!g.Call(kGetNthClosestNode, {F(at.x), F(at.y), F(at.z), nth, out, out + 12, out + 16, 1, F(3.0f), 0})) break;
          const Vec next{AsFloat(rd(g.base, out)), AsFloat(rd(g.base, out + 4)), AsFloat(rd(g.base, out + 8))};
          const float far = Distance(next, at), way = AsFloat(rd(g.base, out + 12));
          if (far > least + 110.0f) break;
          if (far < least || std::fabs(next.z - at.z) > (still.again ? 30.0f : below ? 9.0f : 14.0f)) continue;
          const bool driven = !g.Call(kGetNodeProperties, {F(next.x), F(next.y), F(next.z), out, out + 4}) || rd(g.base, out) != 1 || rd(g.base, out + 4) != 8;  // the paths of the hikers
          if (!driven && others++) continue;
          node = next, along = way, there = true;
          if (driven) break;
        }
        bool on_road = true;
        if (!still.again && std::fabs(node.z - at.z) > 9.0f) {
          on_road = false;  // the street above, and they are down in the canal: a little further on in there
          node = at + (to - at) * std::min(0.5f, 35.0f / std::max(1.0f, Distance2D(at, to)));
          there = g.Call(kGetGroundZ, {F(node.x), F(node.y), F(at.z + 4.0f), out});
          node.z = AsFloat(rd(g.base, out)), there = there && std::fabs(node.z - at.z) < 7.0f;
        }
        if (there) {
          // Along the road, the way that leads there rather: a truck across a track in the woods stands with its nose in the bank.
          float heading = HeadingOf(to - node);
          if (on_road) heading = std::fabs(std::remainder(along - heading, 360.0f)) < 90.0f ? along : along + 180.0f;
          const float turn = heading / 57.29578f;
          const Vec way{-std::sin(turn), std::cos(turn), 0};
          g.Call(kSetEntityCoords, {bot.vehicle, F(node.x), F(node.y), F(node.z + 0.5f), 1, 0, 0, 1});
          g.Call(kSetEntityHeading, {bot.vehicle, F(heading)});
          if (trailer && (!TrailerOf(g, bot.vehicle) || Distance(g.Coords(trailer), node) > 14.0f)) {
            g.Call(kSetEntityCoords, {trailer, F(node.x - way.x * kHitched), F(node.y - way.y * kHitched), F(node.z + 0.8f), 1, 0, 0, 1});
            g.Call(kSetEntityHeading, {trailer, F(heading)});
            HitchUp(g, bot.vehicle, trailer, 20.0f);
          }
          still.put = node, still.put_at = std::max(now, 1u);
          REXLOG_WARN("[online] {} HELPED back on the road, {:.0f} m{}", bot.name, Distance(node, at), trailer ? ", with the trailer" : "");
        }
      }
      g.Call(kSetVehicleOnGroundProperly, {bot.vehicle});
      bot.detour = 0, bot.doing = Doing::kNothing;
      return;
    }
    const uint32_t ways[] = {kBack, kBackLeft, kBackRight};
    g.Call(kTaskVehicleTempAction, {bot.ped, bot.vehicle, trailer ? kBack : ways[uint32_t(bot.detour) % 3], 1600});
    bot.backing_until = now + 1600;
    return;
  }
  // A winding road is driven slower: the game's drivers take the bends of a mountain as they come, and one in ten ends below it.
  // How much it has wound over the last hundred metres tells best what comes.
  struct Bends {
    Vec at;
    float heading = 0, turned = 0, set = 0, may = 100.0f;
    uint32_t looked_at = 0;
  };
  static std::array<Bends, kMaxPlayers> bends;
  Bends& bend = bends[size_t(&bot - g_match.bots.data()) % kMaxPlayers];
  if (const float went = Distance2D(at, bend.at); went > 10.0f) {
    const float heading = AsFloat(g.Call(kGetEntityHeading, {bot.vehicle}));
    bend.turned = went > 60.0f ? 0.0f : 0.9f * bend.turned + std::fabs(std::remainder(heading - bend.heading, 360.0f));
    bend.at = at, bend.heading = heading;
  }
  if (!middle && now - bend.looked_at > 250) {
    bend.looked_at = now;
    const float going = AsFloat(g.Call(kGetEntitySpeed, {bot.vehicle}));
    bend.may = going > 9.0f ? SpeedForBend(g, at, AsFloat(g.Call(kGetEntityHeading, {bot.vehicle})), going, heavy ? 10.0f : 14.0f) : 100.0f;
  }
  if (!middle) speed = std::min({speed, std::max(16.0f, 40.0f - 0.27f * bend.turned), bend.may});
  const float away = std::max(Distance2D(at, to), !middle && std::fabs(at.z - to.z) > 8.0f ? 150.0f : 0.0f), arrives = std::min(speed, 5.0f + 0.22f * away);  // and does not end in the wall behind the place
  // A long way is driven on the roads everybody takes: the shortest one may be a hikers' path over a mountain. That is
  // settled where they set off, on whatever road that is, and kept: to change one's mind on the way is to turn round. The
  // roads the job has closed to the traffic are opened for them, as the map has them: with all of them closed a track up the
  // mountain is as good as the road. Only when they get no farther they take whatever there is for a while.
  struct Open {
    uint32_t looked_at = 0, any_until = 0, goal_at = 0;
    bool road = false, asked = false;
    Vec any_from;  // where they were held up; again thereabouts, and it is for a longer way
    int held = 0;
  };
  static std::array<Open, kMaxPlayers> opens;
  Open& open = opens[size_t(&bot - g_match.bots.data()) % kMaxPlayers];
  if (now - open.looked_at > 2000) {
    if (now - open.looked_at > 20000) open.road = false, open.goal_at = 0;  // another drive
    open.looked_at = now;
    const bool was = open.road, far = !middle && away > (was ? 300.0f : 900.0f);
    if (far && was && bot.detour >= 5) open.held = open.any_until && Distance2D(at, open.any_from) < 250.0f ? std::min(open.held + 1, 5) : 1, open.any_until = now + 90000, open.any_from = at;
    // Past it they are back on the road: over a mountain the short way ends in a ditch.
    if (int32_t(open.any_until - now) > 0 && Distance2D(at, open.any_from) > 60.0f * float(open.held)) open.any_until = std::max(now, 1u);
    if (!far || int32_t(open.any_until - now) > 0) {
      open.road = false;
    } else if (!open.road) {
      const uint32_t out = g.Scratch();
      if (g.Call(kGetClosestVehicleNodeWithHeading, {F(at.x), F(at.y), F(at.z), out, out + 12, 1, F(3.0f), 0})) {
        const Vec node{AsFloat(rd(g.base, out)), AsFloat(rd(g.base, out + 4)), AsFloat(rd(g.base, out + 8))};
        open.road = Distance2D(node, at) < 20.0f && std::fabs(node.z - at.z) < 6.0f;
        constexpr uint32_t kGetNodeProperties = 0x82CE4D40, kSetRoadsBackToOriginal = 0x82CFA4C8, kIsOff = 8;
        const auto closed = [&] { return g.Call(kGetNodeProperties, {F(node.x), F(node.y), F(node.z), out, out + 4}) && rd(g.base, out + 4) & kIsOff; };
        if (open.road && g_match.mode == Mode::kMission && closed()) {
          constexpr float kWide = 1800.0f;
          g.Call(kSetRoadsBackToOriginal, {F(at.x - kWide), F(at.y - kWide), F(-200.0f), F(at.x + kWide), F(at.y + kWide), F(1000.0f)});
          REXLOG_INFO("[online] {} is on a road the job has closed, at {:.0f} {:.0f}: {}", bot.name, at.x, at.y, closed() ? "the map has it closed, too" : "it is open again");
        }
      }
    }
    // The job closes roads to the traffic, and with the only one into the port among them no road leads there: the game's
    // drivers make straight for it then, through gardens and walls. So all of them between here and there are opened; now
    // and then again, for the next step of the job may close others.
    if (open.road && g_match.mode == Mode::kMission && (!open.goal_at || now - open.goal_at > 30000)) {
      constexpr uint32_t kSetRoadsBackToOriginal = 0x82CFA4C8;
      constexpr float kWide = 900.0f;
      if (!open.goal_at) bot.doing = Doing::kNothing;  // a way they have been told before was found without them
      open.goal_at = std::max(now, 1u);
      g.Call(kSetRoadsBackToOriginal, {F(std::min(at.x, to.x) - kWide), F(std::min(at.y, to.y) - kWide), F(-200.0f), F(std::max(at.x, to.x) + kWide), F(std::max(at.y, to.y) + kWide), F(1000.0f)});
    }
    if (far && was != open.road) REXLOG_INFO("[online] {} {} from {:.0f} {:.0f} on, {:.0f} m", bot.name, open.road ? "keeps to the public roads" : "takes any road", at.x, at.y, away);
  }
  if (bot.doing == Doing::kElsewhere && (open.asked || !open.road) && Distance2D(bot.asked, to) < (middle ? 8.0f : 15.0f + 0.12f * away) && now - bot.tasked_at < (middle ? 5000u : 30000u)) {
    if (away < 4.6f * speed || std::fabs(arrives - bend.set) > 2.0f) g.Call(kSetDriveTaskCruiseSpeed, {bot.ped, F(arrives)}), bend.set = arrives;
    return;
  }
  g.Call(kSetDriverAbility, {bot.ped, F(1.0f)});
  constexpr uint32_t kShortCuts = 1u << 18, kSwitchedOff = 1u << 21;
  constexpr uint32_t kStraight = 1u << 24 | 4 | 16;  // the small things that lie about down there slow them to a walk otherwise
  // The middle of a wide zone may lie high in the air, and the way to a place up there goes over the mountain: down to its road.
  float height = to.z;
  if (const uint32_t out = g.Scratch(); !middle && away > 300.0f && g.Call(kGetClosestVehicleNodeWithHeading, {F(to.x), F(to.y), F(to.z), out, out + 12, 0, F(3.0f), 0})) {
    const Vec node{AsFloat(rd(g.base, out)), AsFloat(rd(g.base, out + 4)), AsFloat(rd(g.base, out + 8))};
    if (Distance2D(node, to) < 80.0f && std::fabs(node.z - to.z) > 12.0f) height = node.z;
  }
  g.Call(kTaskVehicleDriveToCoord, {bot.ped, bot.vehicle, F(to.x), F(to.y), F(height), F(arrives), F(1.0f), 0, middle ? kStraight : open.road ? kHurry & ~(kShortCuts | kSwitchedOff) : kHurry, F(middle ? 3.0f : 5.0f), F(middle ? 6.0f : 25.0f)});
  bot.asked = bot.leg_end = to, bot.doing = Doing::kElsewhere, bot.tasked_at = now, open.asked = open.road, bend.set = arrives;
}

namespace {

// The middle of the underground's tunnel, from the works under the city to its mouth in the east, where a street is: from
// the checkpoints of a race that is driven through it, with their directions.
struct Spot {
  int16_t x, y, z;
  Vec At() const { return {float(x), float(y), float(z)}; }
};
constexpr Spot kTunnel[] = {
    {83, -636, 17}, {97, -627, 17}, {137, -612, 17}, {151, -604, 17}, {161, -597, 17}, {165, -589, 17}, {166, -582, 18}, {166, -572, 21}, {168, -566, 21}, {170, -557, 21}, {170, -549, 21}, {170, -542, 21}, {173, -537, 21},
    {178, -534, 21}, {184, -533, 21}, {191, -532, 21}, {204, -527, 21}, {215, -517, 21}, {229, -504, 22}, {245, -490, 22}, {251, -484, 22}, {256, -480, 22}, {261, -476, 22}, {264, -471, 22}, {268, -466, 23}, {272, -463, 23}, {296, -456, 23},
    {312, -454, 23}, {336, -454, 23}, {369, -455, 19}, {387, -459, 17}, {412, -475, 12}, {417, -480, 10}, {420, -487, 9}, {421, -496, 9},
    {421, -531, 8}, {426, -546, 8}, {450, -566, 5}, {463, -574, 3}, {477, -577, 2}, {500, -577, -2}, {507, -575, -3}, {513, -572, -4}, {524, -561, -4},
    {544, -537, -4}, {555, -517, -4}, {577, -466, -4}, {599, -431, -3}, {644, -381, -2}, {666, -361, -1}, {685, -346, 0}, {701, -337, 0},
    {726, -329, 1}, {765, -322, 2}, {787, -316, 2}, {809, -307, 3}, {839, -294, 7}, {852, -286, 9}, {861, -273, 11}, {867, -260, 13}, {889, -191, 20},
    {898, -178, 22}, {904, -170, 22}, {926, -148, 25}, {940, -139, 26}, {962, -136, 29}, {977, -138, 32}, {996, -153, 36}, {1008, -164, 38},
    {1015, -179, 40}, {1025, -233, 43}, {1036, -266, 47}, {1037, -274, 48}, {1036, -282, 49}};

// How far along it a place lies; below 0 when it is not in there. The hall of the works is its beginning.
float InTunnel(const Vec& at) {
  if (at.x < -20 || at.x > 1060 || at.y < -740 || at.y > -115 || at.z > 53) return -1;
  // The halls of the works on both sides of its lower end belong to it: the streets are twenty metres over them.
  float least = at.x > 60 && at.x < 330 && at.z < 27 ? 45.0f : 14.0f, before = 0, found = -1;
  for (size_t i = 1; i < std::size(kTunnel); i++) {
    const Vec a = kTunnel[i - 1].At(), d = kTunnel[i].At() - a;
    const float length = Distance2D(d, {}), part = std::clamp(((at.x - a.x) * d.x + (at.y - a.y) * d.y) / (length * length), 0.0f, 1.0f);
    if (const float away = Distance2D(at, a + d * part); away < least && std::fabs(a.z + d.z * part - at.z) < 7) least = away, found = before + part * length;
    before += length;
  }
  return found < 0 && at.z > 13 && at.z < 19 && Distance2D(at, kTunnel[0].At()) < 100 ? 0 : found;
}

Vec TunnelAt(float along) {
  for (size_t i = 1; i < std::size(kTunnel); i++) {
    const Vec a = kTunnel[i - 1].At(), b = kTunnel[i].At();
    const float length = Distance2D(a, b);
    if (along <= length) return a + (b - a) * (std::max(0.0f, along) / length);
    along -= length;
  }
  return kTunnel[std::size(kTunnel) - 1].At();
}

}  // namespace

// Along the tunnel's middle as far as one can see: straight at a point behind a bend the walls are in the way. Things
// stand about down there, left by the works or put there by a job: to the side of the middle where nothing is.
Vec PastThings(const Game& g, uint32_t player, const std::function<Vec(float)>& ahead, float& speed, uint32_t now) {
  constexpr uint32_t kMapCarsAndThings = 1 | 2 | 16;
  struct Past {
    uint32_t at = 0;
    float side = 0, far = 0;
  };
  static std::array<Past, kMaxPlayers> all;
  const Bot& bot = g_match.bots[player - 1];
  Past& past = all[player];
  const Vec at = g.Coords(bot.vehicle), up{0, 0, 0.8f};
  const auto beside = [&](float far) {
    const Vec way = ahead(far) - ahead(std::max(0.0f, far - 6.0f));
    return Vec{way.y, -way.x, 0} * (1.0f / std::max(1.0f, Distance2D(way, {})));
  };
  const auto open = [&](float far, float side) {
    const Vec there = ahead(far) + beside(far) * side, way = there - at;
    const Vec wide = Vec{way.y, -way.x, 0} * (1.3f / std::max(1.0f, Distance2D(way, {})));
    for (const float edge : {0.0f, 1.0f, -1.0f})
      if (!LineFree(g, at + wide * edge + up, there + wide * edge + up, bot.vehicle, 7, kMapCarsAndThings)) return false;
    return true;
  };
  if (now - past.at > 300) {
    const float last = now - past.at < 3000 ? past.side : 0.0f;
    past = {now, 0, 0};
    for (const float far : {36.0f, 26.0f, 18.0f})
      if (!past.far && open(far, 0)) past.far = far;
    for (const float side : {last, 2.2f, -2.2f, 4.0f, -4.0f})
      if (!past.far && side && open(18, side)) past.far = 18, past.side = side;
    if (past.side && past.side != last) REXLOG_INFO("[online] {} drives {:.1f} m beside the middle of the tunnel at {:.0f} {:.0f}", bot.name, past.side, at.x, at.y);
  }
  speed = std::min(speed, past.side || !past.far ? 8.0f : past.far > 30 ? 19.0f : past.far > 20 ? 14.0f : 10.0f);
  const float far = past.far ? past.far : 14.0f;
  return ahead(far) + beside(far) * past.side;
}

// Mates who want to get in before they set out.
bool WaitsForMates(const Game& g, uint32_t player, uint32_t now) {
  Bot& bot = g_match.bots[player - 1];
  for (uint32_t p = 1; p <= g_match.bots.size(); p++) {
    const Wheels& w = g_wheels[p];
    if (p == player || w.with != player || now - w.with_since > kBoards || !g.Exists(bot.vehicle)) continue;
    const uint32_t ped = g_match.bots[p - 1].ped;
    if (!ped || g.Dead(ped) || g.Call(kIsPedInVehicle, {ped, bot.vehicle, 0}) || Distance(g.Coords(ped), g.Coords(bot.vehicle)) > 45.0f) continue;
    Halt(g, bot, now);
    return true;
  }
  // The player at one of its doors as well.
  constexpr uint32_t kIsPedGettingIntoAVehicle = 0x82D0E490;
  const uint32_t you = PedOf(g, 0);
  if (you && !g.Dead(you) && !g.Call(kGetVehiclePedIsIn, {you, 0}) && g.Call(kIsPedGettingIntoAVehicle, {you}) && Distance(g.Coords(you), g.Coords(bot.vehicle)) < 12.0f) return Halt(g, bot, now), true;
  return false;
}

// Beside a mate who drives to the same place, or near enough to it: they stay in their seat while the car waits for others.
bool RidesOn(const Game& g, uint32_t player, uint32_t vehicle, const Vec& to, uint32_t now) {
  struct Sits {
    uint32_t vehicle = 0, stands_since = 0, asked_at = 0;
  };
  static std::array<Sits, kMaxPlayers> all;
  const uint32_t driver = g.Call(kGetPedInVehicleSeat, {vehicle, kNone, 0});
  const int who = driver && !g.Dead(driver) ? PlayerBehind(g, driver) : -1;
  const float left = Distance2D(g.Coords(vehicle), to);
  if (who <= 0 || who == int(player) || left < 60.0f) return false;
  const Wheels& o = g_wheels[size_t(who)];
  if (o.vehicle != vehicle || o.gives_up || Distance2D(o.to, to) > std::max(160.0f, 0.35f * left)) return false;
  Sits& s = all[player];
  if (s.vehicle != vehicle || now - s.asked_at > 3000 || AsFloat(g.Call(kGetEntitySpeed, {vehicle})) > 2.0f) s.vehicle = vehicle, s.stands_since = now;
  s.asked_at = now;
  return now - s.stands_since < 60000;
}

// Somebody close by has a car, or is getting into one, and goes the same way: with them. True while they are at that.
bool RidesWithMate(const Mission& m, uint32_t player, const Vec& to, const Vec& at, uint32_t now) {
  const Game& g = m.g;
  Bot& bot = g_match.bots[player - 1];
  Wheels& w = g_wheels[player];
  const auto fits = [&](uint32_t q) {
    const Wheels& o = g_wheels[q];
    // To the same place, or near enough to it that the way there is shared.
    if (!o.vehicle || !g.Exists(o.vehicle) || o.with || o.gives_up || Distance2D(o.to, to) > std::max(160.0f, 0.35f * Distance2D(at, to)) || (q != w.with && now - o.used_at > 1500)) return false;
    const Vec car = g.Coords(o.vehicle);
    const float off = Distance(car, at), his = Distance(car, g.Coords(g_match.bots[q - 1].ped));
    const float most = q == w.with ? 60.0f : 35.0f;
    if (off > most || his > most || std::fabs(car.z - at.z) > 5.0f || AsFloat(g.Call(kGetEntitySpeed, {o.vehicle})) > 3.0f) return false;
    if (w.vehicle && g.Exists(w.vehicle) && Distance(g.Coords(w.vehicle), at) < off + 15.0f) return false;
    uint32_t others = 0;
    for (uint32_t p = 1; p <= g_match.bots.size(); p++)
      others += p != player && g_wheels[p].with == q && !g.Call(kIsPedInVehicle, {g_match.bots[p - 1].ped, o.vehicle, 0});
    return FreeSeats(g, o.vehicle) > others;
  };
  if (w.with && (now - w.with_since > kBoards || !fits(w.with))) {  // no way in
    const Wheels& o = g_wheels[w.with];
    const uint32_t car = o.vehicle && g.Exists(o.vehicle) ? o.vehicle : 0;
    REXLOG_INFO("[online] {} does not get in with {} after {} s, {:.0f} m from the car; their ways end {:.0f} m apart, speed {:.0f}, free seats {}, rides {}, gives up {}, driver in it {}", bot.name, g_match.bots[w.with - 1].name,
                (now - w.with_since) / 1000, car ? Distance(g.Coords(car), at) : -1.0f, Distance2D(o.to, to), car ? AsFloat(g.Call(kGetEntitySpeed, {car})) : 0.0f, car ? FreeSeats(g, car) : 0, o.with, o.gives_up,
                car ? g.Call(kIsPedInVehicle, {g_match.bots[w.with - 1].ped, car, 0}) : 0);
    w.with = 0, w.alone_until = now + 60000;
  }
  if (!w.with) {
    if (int32_t(w.alone_until - now) > 0) return false;
    for (uint32_t q = 1; q <= g_match.bots.size() && !w.with; q++)
      if (q != player && fits(q)) w.with = q;
    if (!w.with) return false;
    LetGo(g, w), w.boarding_at = 0, w.with_since = now, w.told_at = 0;
    REXLOG_INFO("[online] {} rides with {}", bot.name, g_match.bots[w.with - 1].name);
  }
  if (!w.told_at || now - w.told_at > 8000 || bot.doing != Doing::kElsewhere) {
    // A seat of their own, the one behind the driver last: for just any of them they go in by the driver's door, and stay at the wheel.
    const uint32_t car = g_wheels[w.with].vehicle;
    uint32_t before = 0, seat = uint32_t(-2);
    for (uint32_t p = 1; p < player; p++) before += g_wheels[p].with == w.with && !g.Call(kIsPedInVehicle, {g_match.bots[p - 1].ped, car, 0});
    for (const uint32_t one : {0u, 2u, 1u})
      if (g.Call(kIsVehicleSeatFree, {car, one}) && !before--) {
        seat = one;
        break;
      }
    g.Call(kTaskEnterVehicle, {bot.ped, car, kNeverWarp, seat, F(3.0f), 1, 0});
    w.told_at = now, bot.doing = Doing::kElsewhere, bot.tasked_at = now;
  }
  return true;
}

// Out of the tunnel, into it, or along it: from one point of its middle to the next, and by road to its mouth.
bool ThroughTunnel(const Mission& m, uint32_t player, const Vec& to, uint32_t now) {
  constexpr float kMouth = 1440;  // its length
  const Game& g = m.g;
  Bot& bot = g_match.bots[player - 1];
  const Vec at = g.Coords(bot.ped);
  const float here = InTunnel(at), there = InTunnel(to);
  const bool into = there >= 0 && there < kMouth - 15;
  if (!into && (here < 0 || here > kMouth - 15)) return false;
  const uint32_t in = g.Call(kGetVehiclePedIsIn, {bot.ped, 0});
  if (in && (Flies(g, in) || in != bot.vehicle)) return false;
  if (here < 0) {
    GoTo(m, player, TunnelAt(kMouth), now);
    return true;
  }
  const float goal = into ? there : kMouth, way = goal > here ? 1.0f : -1.0f;
  if (std::fabs(goal - here) < 22) return false;
  // A car for it, when there is one to be had out here; after half a minute without they run.
  static std::array<uint32_t, kMaxPlayers> tried{};
  if (in || here < kMouth - 90 || (tried[player] && now - tried[player] > 200000)) tried[player] = 0;
  else if (!tried[player]) tried[player] = std::max(now, 1u);
  if (tried[player] && now - tried[player] < 30000 && TakesCar(m, player, to, now)) return true;
  static std::array<uint32_t, kMaxPlayers> seen{};
  if (now - seen[player] > 6000) REXLOG_INFO("[online] {} goes through the tunnel, {:.0f} m, {}", bot.name, std::fabs(goal - here), in ? "in a car" : "on foot");
  seen[player] = now;
  const auto ahead = [&](float far) { return TunnelAt(way > 0 ? std::min(here + far, goal) : std::max(here - far, goal)); };
  if (!in) {
    if (bot.doing == Doing::kElsewhere && now - bot.tasked_at < 3500) return true;
    bot.doing = Doing::kElsewhere, bot.tasked_at = now;
    WalkTo(g, bot, ahead(45), now);
    return true;
  }
  // Wrecks may fill it from wall to wall: the rest on foot, when it is not far.
  Wheels& w = g_wheels[player];
  if (bot.detour > 4 && std::fabs(goal - here) < 700.0f && !w.gives_up && !KeepsSeat(m, player)) {
    w.vehicle = in, w.gives_up = true, w.left_at = w.leaves = 0, w.got_to = at, w.walks_until = std::max(now + 240000u, 1u);
    REXLOG_INFO("[online] {} leaves the car in the tunnel, {:.0f} m before the end of the way", bot.name, std::fabs(goal - here));
  }
  if (w.gives_up && w.vehicle == in) return TakesCar(m, player, to, now);
  if (WaitsForMates(g, player, now)) return true;
  const Vec next = ahead(20), after = ahead(42) - next;
  const float bend = Distance2D(after, {}) < 3 ? 0.0f : std::fabs(std::remainder(HeadingOf(after) - HeadingOf(next - at), 360.0f));
  const Vec middle = TunnelAt(here);
  // Between two flights of stairs a ramp leads out of the works, six metres wide: slowly, and along its middle.
  static const float ramp = InTunnel({157.0f, -600.0f, 17.0f}), top = InTunnel({170.0f, -555.0f, 21.0f});
  if (here > ramp - 4 && here < top + 4) {
    RoadTo(g, bot, ahead(18), 10.0f, now, &middle);  // a nearer point, and they brake before it all the time
    return true;
  }
  // Round a corner no wider than two cars: slowly, and to a point close by, or they cut it and hang on it.
  const Vec first = ahead(4) - ahead(0), later = ahead(18) - ahead(14);
  if (Distance2D(first, {}) > 1 && Distance2D(later, {}) > 1 && std::fabs(std::remainder(HeadingOf(later) - HeadingOf(first), 360.0f)) > 38.0f) {
    RoadTo(g, bot, ahead(9), 6.0f, now, &middle);
    return true;
  }
  float speed = bend > 32 ? 9.0f : bend > 14 ? 13.0f : 19.0f;
  const Vec free = PastThings(g, player, ahead, speed, now);
  RoadTo(g, bot, free, speed, now, &middle);
  return true;
}

// Three cars in a row did not get away from here: walls all round, with no way out on wheels. From where nobody looks they
// are set down on a road outside of it. That is not real, and the log says so.
bool OutOfWalls(const Game& g, uint32_t player, const Vec& to) {
  Bot& bot = g_match.bots[player - 1];
  Wheels& w = g_wheels[player];
  const Vec at = g.Coords(bot.ped);
  if (w.shut_many < 3 || (g.OnScreen(at, 2.0f) && Distance(at, g_match.viewer) < 200.0f)) return false;
  const float whole = std::max(Distance2D(at, to), 1.0f);
  for (const float far : {250.0f, 450.0f, 800.0f, 1300.0f}) {
    const Vec there = at + (to - at) * (std::min(far, whole) / whole);
    const uint32_t out = g.Scratch();
    if (!g.Call(kGetClosestVehicleNodeWithHeading, {F(there.x), F(there.y), F(there.z), out, out + 12, 0, F(3.0f), 0})) continue;
    const Vec node{AsFloat(rd(g.base, out)), AsFloat(rd(g.base, out + 4)), AsFloat(rd(g.base, out + 8))};
    if (Distance2D(node, at) < 150.0f || InBase(node) || (g.OnScreen(node, 2.0f) && Distance(node, g_match.viewer) < 200.0f)) continue;
    g.Call(kClearPedTasksImmediately, {bot.ped});
    g.Call(kSetEntityCoords, {bot.ped, F(node.x), F(node.y), F(node.z + 0.5f), 1, 0, 0, 1});
    REXLOG_WARN("[online] {} HELPED out of a place no car leaves, {:.0f} m on", bot.name, Distance2D(node, at));
    LetGo(g, w), w = {};
    bot.vehicle = 0, bot.doing = Doing::kNothing, bot.detour = 0, bot.nearer_at = 0;
    return true;
  }
  return false;
}

bool NoWayByCar(uint32_t player, uint32_t now) { return g_wheels[player].walks_until && int32_t(g_wheels[player].walks_until - now) > 0; }

const Vec* CarAshore(const Game& g, uint32_t player, uint32_t now) {
  static Vec at;
  const Wheels& w = g_wheels[player];
  if (!w.vehicle || !w.walks_since || now - w.told_at > 8000 || !g.Exists(w.vehicle)) return nullptr;
  return &(at = g.Coords(w.vehicle));
}

// On the way to a far place without a car: one from the next road, as anyone would do. True while
// that is what they are busy with; the way itself is GoTo's.
bool TakesCar(const Mission& m, uint32_t player, const Vec& to, uint32_t now) {
  const Game& g = m.g;
  Bot& bot = g_match.bots[player - 1];
  Wheels& w = g_wheels[player];
  const Vec at = g.Coords(bot.ped);
  const uint32_t in = g.Call(kGetVehiclePedIsIn, {bot.ped, 0});
  const float left = Distance2D(at, to);
  const bool fresh = now - w.used_at > 3000;
  if (fresh) w.boarding_at = w.waits_since = 0;  // a fight or a fall came between: from the beginning, with the same car
  w.used_at = now, w.to = to;
  if (in) w.with = 0;
  if (in && in == w.vehicle) {
    w.boarding_at = 0;
    if (fresh) w.gives_up = false;  // somebody has asked them back to its wheel
    w.bads = 0;
    if (bot.vehicle != in) bot.vehicle = in, bot.vehicle_model = g.Call(kGetEntityModel, {in}), bot.lent = false, bot.doing = Doing::kNothing;
    // Between walls or against a gate for a minute, and back and forth does not help: out of it, and on with another one.
    if (const Vec car = g.Coords(in); !w.got_at || fresh || Distance(car, w.got_to) > 12.0f) w.got_to = car, w.got_at = std::max(now, 1u);
    // A floor below the road or above it, with the car at the edge: from there it is a ladder or stairs.
    const bool other_floor = left < 80.0f && std::fabs(to.z - at.z) > 8.0f;
    if (left > 24.0f && !w.gives_up && now - w.got_at > (other_floor ? 6000u : left < 600.0f ? 24000u : 55000u)) {
      w.gives_up = true, w.left_at = 0, w.leaves = 0;
      if (left < 600.0f) w.walks_until = std::max(now + 240000u, 1u);
      REXLOG_INFO("[online] {} leaves the car at {:.0f} {:.0f}, there is no way on", bot.name, w.got_to.x, w.got_to.y);
    }
    if (left > 24.0f && !w.gives_up && WaitsForMates(g, player, now)) return w.got_at = std::max(now, 1u), true;
    if (left > 24.0f && !w.gives_up) return false;
    if (now - w.left_at > 5000) {  // with a wall at every door the game's own way out is to stand beside it
      constexpr uint32_t kOutAtOnce = 16;
      if (++w.leaves == 3) REXLOG_INFO("[online] {} cannot open a door of the car", bot.name);
      g.Call(kTaskLeaveVehicle, {bot.ped, in, w.leaves >= 3 ? kOutAtOnce : 0}), w.left_at = now;
    }
    return true;
  }
  if (in) return false;
  if (w.gives_up) {
    if (left > 600.0f) w.shut_many = Distance2D(w.got_to, w.shut_in) < 90.0f ? w.shut_many + 1 : 1, w.shut_in = w.got_to;
    if (bot.vehicle == w.vehicle) bot.vehicle = 0, bot.doing = Doing::kNothing;
    LetGo(g, w), w.NotThere(w.got_to), w.got_at = 0, w.gives_up = false;
  }
  if (bot.vehicle && bot.vehicle == w.vehicle) bot.vehicle = 0, bot.doing = Doing::kNothing;
  if (left < 300.0f || (left < 380.0f && w.left_at) || (w.walks_until && left < 700.0f && int32_t(w.walks_until - now) > 0)) return w.with = 0, false;
  if (OutOfWalls(g, player, to)) return true;
  if (!w.found && OffTheDeck(g, bot, at, to, now)) return true;  // out of the boat they have come with
  // Motorbikes the job has put there: one for each of them.
  const bool has_bike = g.Exists(w.vehicle) && g.Call(kIsThisModelABike, {g.Call(kGetEntityModel, {w.vehicle})}) && g.Call(kIsVehicleDriveable, {w.vehicle, 0}) && Distance(g.Coords(w.vehicle), at) < 60.0f;
  if (const uint32_t bike = has_bike || w.with ? 0 : JobsCar(m, player, at, true)) {
    LetGo(g, w), w.vehicle = bike, w.found = true, w.boarding_at = w.walks_since = 0;
    REXLOG_INFO("[online] {} takes a motorbike of the job's for {:.0f} m, {:.0f} m away", bot.name, left, Distance(g.Coords(bike), at));
  } else if (!has_bike && RidesWithMate(m, player, to, at, now)) {
    return true;
  }
  if (const float off = g.Exists(w.vehicle) && g.Call(kIsVehicleDriveable, {w.vehicle, 0}) ? Distance(g.Coords(w.vehicle), at) : 9999.0f; off < 420.0f) {
    if (off > 24.0f && !w.boarding_at) {
      if (!w.walks_since || now - w.told_at > 20000) w.walks_since = std::max(now, 1u), w.left = 0;  // a fight came between
      if (!w.left || off < w.left - 6.0f) w.left = off, w.left_since = now;
      w.told_at = now;
      if (const Vec car = g.Coords(w.vehicle); (now - w.left_since > 45000 || (bot.no_way_at >= w.walks_since && bot.no_way_at && Distance(bot.no_way_to, car) < 4.0f))) {
        REXLOG_INFO("[online] {} finds no way to that car, {:.0f} m away, and looks for another", bot.name, off);
        w.NotThere(car), w.asked_at = 0;
        LetGo(g, w, !g.OnScreen(car, 4.0f));
        return false;
      }
      if (now - w.walks_since < 120000) {
        if (bot.doing != Doing::kElsewhere || now - bot.tasked_at > 3500) WalkTo(g, bot, g.Coords(w.vehicle), now), bot.doing = Doing::kElsewhere, bot.tasked_at = now;
        return true;
      }
      w.boarding_at = 1;  // no way there on foot
    }
    // Beside it and still not in: the door is blocked. But the driver lets mates get in first who are at the door behind.
    bool aboard = false, mates = false;
    for (uint32_t p = 1; p <= g_match.bots.size(); p++) {
      if (p == player) continue;
      const bool sits = g.Call(kIsPedInVehicle, {g_match.bots[p - 1].ped, w.vehicle, 0});
      aboard |= sits, mates |= sits || g_wheels[p].with == player;
    }
    const uint32_t patience = Distance(g.Coords(w.vehicle), at) < 4.0f && !mates ? 14000 : 30000;
    if (!w.boarding_at || now - w.boarding_at > patience) {
      if (w.boarding_at && aboard && Distance(g.Coords(w.vehicle), at) < 5.0f && !g.Call(kGetPedInVehicleSeat, {w.vehicle, kNone, 0})) {
        REXLOG_WARN("[online] {} HELPED to the wheel, mates sit in the car and its door is blocked", bot.name);
        g.Call(kSetPedIntoVehicle, {bot.ped, w.vehicle, kNone});
        w.boarding_at = w.told_at = now;
        return true;
      }
      if (w.boarding_at) {  // no way to its door
        REXLOG_INFO("[online] {} does not get to the car, {:.0f} m away", bot.name, Distance(g.Coords(w.vehicle), at));
        w.NotThere(g.Coords(w.vehicle));
        LetGo(g, w, true), w.boarding_at = 0;
        return false;
      }
      g.Call(kSetVehicleDoorsLocked, {w.vehicle, 1});
      g.Call(kTaskEnterVehicle, {bot.ped, w.vehicle, kNeverWarp, kNone, F(3.0f), 1, 0});
      w.boarding_at = w.told_at = now, bot.doing = Doing::kElsewhere, bot.tasked_at = now;
    } else if (bot.doing != Doing::kElsewhere && now - w.told_at > 2000) {  // something else has stopped them
      g.Call(kTaskEnterVehicle, {bot.ped, w.vehicle, kNeverWarp, kNone, F(3.0f), 1, 0});
      w.told_at = now, bot.doing = Doing::kElsewhere, bot.tasked_at = now;
    }
    return true;
  }
  if (now - w.asked_at < 1500) return false;
  w.asked_at = now, w.boarding_at = w.walks_since = 0;
  static constexpr uint32_t kCars[] = {Joaat("sultan"), Joaat("granger"), Joaat("buffalo"), Joaat("baller"), Joaat("fusilade")};
  const uint32_t model = kCars[(player + bot.name.size()) % std::size(kCars)];
  const auto without = [&](const char* why) {
    if (now - w.said_at > 15000) {
      w.said_at = now;
      REXLOG_WARN("[online] {} has no car for {:.0f} m at {:.0f} {:.0f} {:.0f}: {}", bot.name, left, at.x, at.y, at.z, why);
    }
    return false;
  };
  if (const uint32_t car = JobsCar(m, player, at, false)) {
    LetGo(g, w), w.vehicle = car, w.found = true;
    REXLOG_INFO("[online] {} takes a car of the job's for {:.0f} m, {:.0f} m away", bot.name, left, Distance(g.Coords(car), at));
    return true;
  }
  if (!ModelsReady(g, {model})) return without("it is still being loaded");
  LetGo(g, w);
  // The nearest place on a public road; one behind fences and gates only when there is no other. Not in front
  // of the player: for some seconds they wait for them to look away, then it is enough not to be near them.
  if (!w.waits_since) w.waits_since = std::max(now, 1u);
  const bool waited = now - w.waits_since > 8000;
  int roads = 0, seen = 0;
  float least = 1e9f, heading = 0;
  Vec spot;
  bool taken_closed = false, looked_at = false, own_level = false;
  const auto occupied = [&](const Vec& at) {  // a car made inside another one cannot be got into
    constexpr uint32_t kIsAnyVehicleNearPoint = 0x82D5F260;
    return g.Call(kIsAnyVehicleNearPoint, {F(at.x), F(at.y), F(at.z), F(6.0f)}) != 0;
  };
  // Along the road, the way that leads there rather; and is there room for it, not on a rock, nor half in the bank?
  const auto along = [&](float road, const Vec& from) {
    const float there = HeadingOf(to - from);
    return std::fabs(std::remainder(road - there, 360.0f)) < 90.0f ? road : road + 180.0f;
  };
  const auto fits = [&](const Vec& at, float turned) {
    const float turn = turned / 57.29578f;
    const Vec ahead{-std::sin(turn), std::cos(turn), 0}, aside{ahead.y, -ahead.x, 0}, up{0, 0, 0.9f};
    const auto ground = [&](const Vec& p) { return g.Call(kGetGroundZ, {F(p.x), F(p.y), F(p.z + 2.0f), g.Scratch()}) ? AsFloat(rd(g.base, g.Scratch())) : at.z; };
    for (const float side : {-1.0f, 0.0f, 1.0f})
      if (!LineFree(g, at + aside * side - ahead * 2.6f + up, at + aside * side + ahead * 9.0f + up, 0, 7, 1 | 16)) return false;
    return std::fabs(ground(at + ahead * 2.0f) - ground(at - ahead * 2.0f)) < 1.6f && std::fabs(ground(at + aside) - ground(at - aside)) < 0.7f;
  };
  for (const uint32_t closed : {0u, 1u}) {
    if (closed && roads && own_level) break;
    const float reach = closed ? 120.0f : 350.0f;
    for (const float turn : {0.0f, 0.8f, -0.8f, 1.6f, -1.6f, 2.4f, -2.4f, 3.14f})
      for (const float away : {25.0f, 60.0f, 110.0f, 180.0f, 270.0f}) {
        if (away > reach) continue;
        const Vec near = at + ((to - at) * (away / std::max(1.0f, left))).Turned(turn);
        const uint32_t out = g.Scratch();
        if (!g.Call(kGetClosestVehicleNodeWithHeading, {F(near.x), F(near.y), F(near.z), out, out + 12, closed, F(3.0f), 0})) continue;
        const Vec node{AsFloat(rd(g.base, out)), AsFloat(rd(g.base, out + 4)), AsFloat(rd(g.base, out + 8))};
        const float off = Distance(node, at), way = along(AsFloat(rd(g.base, out + 12)), node);
        if (off > reach || std::fabs(node.z - at.z) > (off > 120 ? 40.0f : 25.0f)) continue;
        roads++;
        if (std::any_of(w.bad.begin(), w.bad.end(), [&](const Vec& b) { return (b.x || b.y) && Distance(node, b) < 15.0f; })) continue;
        if (occupied(node)) continue;
        const bool in_sight = g.OnScreen(node, 4.0f) && (!waited || Distance(node, g_match.viewer) < 70.0f);
        if (in_sight) seen++;
        // Of two, one ahead is worth a few steps more, and one on their own level, not on the bridge above, a good many.
        const float higher = std::fabs(node.z - at.z);
        const bool level = higher <= 4.0f || higher <= 0.15f * off;
        float cost = off + (std::fabs(turn) > 1.0f ? 15.0f : 0.0f) + (level ? 0.0f : 60.0f + 4.0f * higher);
        if (cost < least && !fits(node, way)) cost += 45.0f;
        if (cost < least) own_level = level;
        if (cost < least) least = cost, spot = node, heading = way, taken_closed = closed != 0, looked_at = in_sight;
      }
  }
  // In a yard or on a site no road on their own level leads to, or on a railway behind fences: where there is room for one
  // beside them.
  if (((least == 1e9f || !own_level) && w.bads > 1) || w.bads > 2)
    for (int tries = 0; tries < 12; tries++) {
      const float turn = Random(0.0f, 6.283f), away = Random(12.0f, 45.0f);
      Vec by;
      if (!SafePlace(g, at + Vec{away * std::cos(turn), away * std::sin(turn), 0}, by) || std::fabs(by.z - at.z) > 3.0f || Distance2D(by, at) > 55.0f || Distance2D(by, at) < 7.0f || occupied(by) || (g.OnScreen(by, 4.0f) && !waited)) continue;
      least = Distance2D(by, at), spot = by, heading = HeadingOf(to - by), taken_closed = true, looked_at = false;
      break;
    }
  if (least < 1e9f && !looked_at) {
    w.vehicle = g.Call(kCreateVehicle, {model, F(spot.x), F(spot.y), F(spot.z + 0.5f), F(heading), 0, 0});
    if (!w.vehicle) return without("the game makes none");
    KeepAround(g, w.vehicle);
    g.Call(kSetVehicleOnGroundProperly, {w.vehicle});
    Customise(g, w.vehicle, model);
    w.waits_since = 0;
    REXLOG_INFO("[online] {} takes a car for {:.0f} m at {:.0f} {:.0f}, {:.0f} m away{}", bot.name, left, spot.x, spot.y, Distance(spot, at), taken_closed ? ", from a closed road" : "");
    return true;
  }
  if (looked_at && !waited) return true;  // that one, as soon as they look elsewhere
  w.bad.fill({});  // the same road again is better than none
  return without(!roads ? "no road near" : seen == roads ? "the player looks at every road" : "only where the last one stood");
}

// The streets only have traffic round the player. Whoever needs a certain kind of car far from there finds one on a road
// nobody looks at, a few streets on; it stands there for the whole crew.
uint32_t FindsKind(const Game& g, uint32_t player, uint32_t model, uint32_t now) {
  constexpr uint32_t kIsThisModelACar = 0x82D31EB0, kIsAnyVehicleNearPoint = 0x82D5F260;
  static uint32_t looked_at = 0;
  const Bot& bot = g_match.bots[player - 1];
  const Vec at = g.Coords(bot.ped);
  std::erase_if(g_world.kinds, [&](uint32_t car) { return !g.Exists(car); });
  for (const uint32_t car : g_world.kinds)
    if (g.Exists(car) && g.Call(kGetEntityModel, {car}) == model && g.Call(kIsVehicleDriveable, {car, 0}) && Distance(g.Coords(car), at) < 400.0f) return car;
  if (g_world.kinds.size() > 5 || (looked_at && now - looked_at < 1500) || !g.Call(kIsThisModelACar, {model}) || !ModelsReady(g, {model})) return 0;
  looked_at = std::max(now, 1u);
  for (const float away : {90.0f, 130.0f, 60.0f, 180.0f, 240.0f})
    for (int i = 0; i < 8; i++) {
      const float turn = 0.785f * float(i) + 0.3f * float(player);
      const uint32_t out = g.Scratch();
      if (!g.Call(kGetClosestVehicleNodeWithHeading, {F(at.x + away * std::cos(turn)), F(at.y + away * std::sin(turn)), F(at.z), out, out + 12, 0, F(3.0f), 0})) continue;
      const Vec node{AsFloat(rd(g.base, out)), AsFloat(rd(g.base, out + 4)), AsFloat(rd(g.base, out + 8))};
      const float heading = AsFloat(rd(g.base, out + 12)), off = Distance(node, at);
      if (off < 30.0f || off > 300.0f || std::fabs(node.z - at.z) > 4.0f + 0.15f * off || g.OnScreen(node, 4.0f) || g.Call(kIsAnyVehicleNearPoint, {F(node.x), F(node.y), F(node.z), F(6.0f)})) continue;
      const uint32_t car = g.Call(kCreateVehicle, {model, F(node.x), F(node.y), F(node.z + 0.5f), F(heading), 0, 0});
      if (!car) return 0;
      KeepAround(g, car);
      g.Call(kSetVehicleOnGroundProperly, {car});
      g_world.kinds.push_back(car);
      REXLOG_INFO("[online] {} finds a car of the kind they need at {:.0f} {:.0f}, {:.0f} m away", bot.name, node.x, node.y, off);
      return car;
    }
  return 0;
}

bool InOwnCar(const Game& g, uint32_t player) {
  const uint32_t car = g_wheels[player].vehicle;
  return car && g.Call(kIsPedInVehicle, {g_match.bots[player - 1].ped, car, 0});
}

void ForgetWorld(const Game& g) {
  if (g_world.roads) g.Call(kLoadAllPathNodes, {0});
  g_circles = {};
  for (size_t i = 0; i < g_circles.size(); i++) Write(g, i, g_circles[i]);
  for (Wheels& w : g_wheels) LetGo(g, w);
  for (const uint32_t car : g_world.kinds)
    if (g.Exists(car)) wr(g.base, g.Scratch(), car), g.Call(kSetEntityAsNoLongerNeeded, {g.Scratch()});
  g_wheels = {}, g_world = {};
}

// Just before the game looks which ways to load.
void CirclesCount(uint8_t* base) {
  for (size_t i = 0; i < g_circles.size(); i++)
    if (g_circles[i].radius > 0) base[kCircles + kCircleSize * uint32_t(i + 1) + 20] = 1;
}

}  // namespace gtav::online::bots

REX_EXTERN(__imp__sub_825D19C8);
REX_HOOK_RAW(sub_825D19C8) {
  gtav::online::bots::CirclesCount(base);
  __imp__sub_825D19C8(ctx, base);
}
