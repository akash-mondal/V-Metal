// gtav - computer team mates and people: somebody to bring along, a crowd to keep quiet, a post to
// hold, an area to get out of, and the way after the player where no car goes: through the water,
// over a cliff, on a ride of their own; see online_bots_errands.cpp for who does what.
//
// All of it is done with the game's own means. Whoever is led somewhere is in the group of the team
// mate who leads them, just as the script puts them into the player's.

#include <functional>
#include <queue>
#include <unordered_set>

#include "online_bots_errands.h"

namespace gtav::online::bots {
namespace {

enum : uint32_t {
  kDoesGroupExist = 0x82CE65E8,
  kLeaderOfGroup = 0x82CE66B8,
  kSetGroupFormationSpacing = 0x82CE6650,
  kSetPedAsGroupLeader = 0x82D0D570,
  kIsPedInGroup = 0x82D0DEA8,
  kRemovePedDefensiveArea = 0x82D0F628,
  kIsPedFacingPed = 0x82D0C120,
  kSetEnableScuba = 0x82D0E550,
  kSetEntityVelocity = 0x82C9C2A0,
  kSetPedMaxTimeUnderwater = 0x82D0E128,
  kSetPedDiesInWater = 0x82D0C960,
  kGetPedParachuteState = 0x82D0CD48,
  kTaskGoStraightToCoord = 0x82D2FE40,
  kTaskFollowToOffsetOfEntity = 0x82D3CC80,
  kGetScriptTaskStatus = 0x82D3D380,
  kTaskJump = 0x82D2FDA0,
  kTaskAimGunAtEntity = 0x82D5A3C8,
  kTaskShootAtEntity = 0x82D5A4A0,
  kRelationshipBetweenPeds = 0x82D0DCB0,
  kParachute = 0xFBAB5776,
  kSniper = 0x05FC3C11,
  kComesAlong = 0x3EF867F4,  // SCRIPT_TASK_FOLLOW_TO_OFFSET_OF_ENTITY
  kEnters = 0x950B6492,      // SCRIPT_TASK_ENTER_VEHICLE
  kInBursts = 0xC6EE6B4C,
  kAnySeat = uint32_t(-2),
};

uint32_t SitsIn(const Game& g, uint32_t ped) { return g.Call(kGetVehiclePedIsIn, {ped, 0}); }
bool In(const Game& g, uint32_t ped, uint32_t vehicle) { return g.Call(kIsPedInVehicle, {ped, vehicle, 0}) != 0; }
float Height(const Game& g, uint32_t entity) { return AsFloat(g.Call(kGetHeightAboveGround, {entity})); }
float Speed(const Game& g, uint32_t entity) { return AsFloat(g.Call(kGetEntitySpeed, {entity})); }

// The surface of the water at a place; false where there is none, or it lies below the ground.
bool WaterAt(const Game& g, const Vec& at, float& surface) {
  if (!g.Call(kGetWaterHeight, {F(at.x), F(at.y), F(std::max(at.z, 0.0f) + 20.0f), g.Scratch()})) return false;
  surface = AsFloat(rd(g.base, g.Scratch()));
  return !g.Call(kGetGroundZ, {F(at.x), F(at.y), F(surface + 30.0f), g.Scratch()}) || AsFloat(rd(g.base, g.Scratch())) < surface - 0.8f;
}

}  // namespace

bool RoadNear(const Game& g, const Vec& near, Vec& out) {
  const uint32_t node = g.Scratch();
  if (!g.Call(kGetClosestVehicleNodeWithHeading, {F(near.x), F(near.y), F(near.z), node, node + 12, 1, F(3.0f), 0})) return false;
  out = {AsFloat(rd(g.base, node)), AsFloat(rd(g.base, node + 4)), AsFloat(rd(g.base, node + 8))};
  return true;
}

namespace {

void Stand(const Game& g, Bot& bot, uint32_t now) {
  if (bot.doing != Doing::kStopping) g.Call(kClearPedTasks, {bot.ped}), bot.doing = Doing::kStopping, bot.tasked_at = now;
}

void GoStraight(const Game& g, Bot& bot, const Vec& to, float pace, uint32_t now) {
  g.Call(kTaskGoStraightToCoord, {bot.ped, F(to.x), F(to.y), F(to.z), F(pace), kNone, F(HeadingOf(to - g.Coords(bot.ped))), F(0.4f)});
  bot.doing = Doing::kElsewhere, bot.tasked_at = now;
}

// Nobody of theirs drowns, as nobody would who has the gear on.
void ForTheWater(const Game& g, const Bot& bot) {
  g.Call(kRemovePedFromGroup, {bot.ped});
  g.Call(kSetEnableScuba, {bot.ped, 1});
  g.Call(kSetPedDiesInWater, {bot.ped, 0});
  g.Call(kSetPedMaxTimeUnderwater, {bot.ped, F(1000.0f)});
}

void Climb(const Game& g, Bot& bot, uint32_t now) {  // out of what they sit in
  if (bot.doing == Doing::kStopping && now - bot.tasked_at < 4000) return;
  g.Call(kTaskLeaveVehicle, {bot.ped, SitsIn(g, bot.ped), 0});
  bot.doing = Doing::kStopping, bot.tasked_at = now;
}

// What they sit in is theirs to drive.
void AtTheWheelOf(const Game& g, Bot& bot, uint32_t vehicle) {
  if (bot.vehicle != vehicle) bot.vehicle = vehicle, bot.vehicle_model = g.Call(kGetEntityModel, {vehicle}), bot.lent = true, bot.doing = Doing::kNothing;
}

// ---- where the player goes ----------------------------------------------------------------------

struct {
  uint32_t frame = kNone, ped = 0, vehicle = 0;
  Vec at, stood;  // now, and the last time with ground under their feet
  bool dead = false, swims = false, moves = false, by_road = false, boat = false;
} g_you;

// Where the player has swum: ways to walk end at the water, and a tunnel has bends.
struct {
  std::vector<Vec> way;
  std::array<size_t, kMaxPlayers> next{};
  std::array<bool, kMaxPlayers> joined{};
  std::array<uint32_t, kMaxPlayers> on_at{};  // when they last got on
  std::array<uint32_t, kMaxPlayers> left_at{};  // when they came to its end
  bool wet = false;
} g_trail;

// Where the player went over an edge with a parachute, which way, and who has followed.
struct {
  Vec from, way;
  uint32_t at = 0;
  std::array<bool, kMaxPlayers> followed{};
  std::array<uint32_t, kMaxPlayers> runs_at{}, goes_at{};
  std::array<bool, kMaxPlayers> vain{};  // found no way to that edge: any other one will do
} g_leap;

void LeaveTrail(const Game& g) {
  const bool swims = !g_you.dead && g_you.swims;
  if (swims && !g_trail.wet) {
    // Into the water again: a new way, unless it is where the last one ended.
    if (g_trail.way.empty() || Distance(g_trail.way.back(), g_you.at) > 12.0f) g_trail.way.clear(), g_trail.next = {}, g_trail.joined = {};
    if (g_trail.way.empty()) g_trail.way.push_back(g_you.stood);
  }
  g_trail.wet = swims;
  if (g_trail.way.empty()) return;
  const float away = Distance(g_trail.way.back(), g_you.at);
  // Long out of it and gone on: whoever comes by the old place later does not swim there and back.
  if (!swims && away > 150.0f && std::none_of(g_trail.joined.begin(), g_trail.joined.end(), [](bool j) { return j; })) {
    g_trail.way.clear(), g_trail.next = {};
    return;
  }
  // A few steps on dry land at the end, so that the others come out as well.
  if (away < 2.5f || (!swims && (away > 12.0f || g_you.vehicle)) || g_trail.way.size() > 700) return;
  g_trail.way.push_back(g_you.at);
}

void WatchLeap(const Game& g, uint32_t now) {
  if (g_you.vehicle || g_you.dead) return;
  const float height = Height(g, g_you.ped), away = Distance2D(g_you.stood, g_you.at);
  if (height < 12.0f || int(g.Call(kGetPedParachuteState, {g_you.ped})) < 0 || away > 120.0f || away < 1.0f || g_you.stood.z - g_you.at.z > 90.0f) return;
  if (g_leap.at && now - g_leap.at < 60000) return;
  // Not from below the ground, where someone ends for a moment whom the world has not been loaded for yet.
  if (g_you.stood.z < 0.0f || (g.Call(kGetGroundZ, {F(g_you.stood.x), F(g_you.stood.y), F(g_you.stood.z + 3.0f), g.Scratch()}) == 0)) return;
  const Vec d = g_you.at - g_you.stood;
  g_leap = {};
  g_leap.from = g_you.stood, g_leap.way = Vec{d.x / away, d.y / away, 0}, g_leap.at = now;
  REXLOG_INFO("[online] the player went over the edge at {:.0f} {:.0f} {:.0f}", g_you.stood.x, g_you.stood.y, g_you.stood.z);
}

// ---- somebody to bring --------------------------------------------------------------------------

struct Lead {
  uint32_t group = 0;  // its number and one
  uint32_t which = kNone, person = 0;
  uint32_t boarding_at = 0, apart_at = 0, told_at = 0, tried_at = 0;
  uint32_t losses = 0;
  Vec stood;               // where they have stood still, and since when
  uint32_t stood_at = 0;
  uint32_t sits_since = 0, out_at = 0;  // still in what the one they follow has got out of; last told to get out
  bool taken = false, waits = false, brought = false;
};
std::array<Lead, kMaxPlayers> g_leads;

// The game keeps a group for each player of an online session, 18 of them, and clears away any other. Theirs
// is the one of their own number: found for the running script as the game does it for a real player.
constexpr uint32_t kGroups = 0x83AAD6C0, kGroupSize = 108, kSeatsOfGroup = 8, kOnlineGroups = 18;
uint32_t OwnGroup(const Game& g, uint32_t player) {
  constexpr uint32_t kScripts = 0x82918C78, kFindResource = 0x8352CB60, kGroupResource = 0x82925420, kAddResource = 0x8291CF58, kEndResource = 0x8291DFD8, kIsGroup = 3;
  const uint32_t scripts = player < kOnlineGroups ? g.Engine(kScripts, {}) : 0;
  if (!scripts) return 0;
  if (const uint32_t has = g.Engine(kFindResource, {scripts, kIsGroup, player})) return rd(g.base, has + 8);
  const uint32_t resource = g.Scratch() + 64;
  g.Engine(kGroupResource, {resource, player});
  const uint32_t id = g.Engine(kAddResource, {scripts, resource});
  g.Engine(kEndResource, {resource});
  return id;
}

void EmptyGroup(const Game& g, uint32_t player) {
  constexpr uint32_t kRemoveFromGroup = 0x82676970;
  if (!player || player >= kOnlineGroups) return;
  const uint32_t people = kGroups + kGroupSize * player + 8;
  for (uint32_t i = 0; i < kSeatsOfGroup; i++)
    if (rd(g.base, people + 8 * i + 8)) g.Engine(kRemoveFromGroup, {people, i, 1});
}

// Who leads somebody says so in his slot, as the player's script does: then nobody else takes them.
void Says(const Mission& m, uint32_t player, uint32_t person_index, bool leads) {
  if (person_index >= 64) return;
  const uint32_t field = 97 + person_index / 32, bit = 1u << (person_index % 32), was = m.Slot(player, field);
  if (((was & bit) != 0) != leads) m.Slot(player, field, was ^ bit);
}

void LetGo(const Mission& m, uint32_t player, Lead& lead) {
  const Game& g = m.g;
  if (lead.taken) Says(m, player, lead.which, false);
  if (lead.group) EmptyGroup(g, player);
  lead = {};
}

// Once a frame, from whatever is called first.
void Watch(const Mission& m, uint32_t now) {
  const Game& g = m.g;
  if (g_you.frame == g_match.frame) return;
  g_you.frame = g_match.frame;
  g_you.ped = PedOf(g, 0);
  if (!g_you.ped) return;
  g_you.vehicle = SitsIn(g, g_you.ped), g_you.at = g.Coords(g_you.ped), g_you.dead = g.Dead(g_you.ped);
  g_you.swims = !g_you.vehicle && Swims(g, g_you.ped);
  g_you.moves = Speed(g, g_you.vehicle ? g_you.vehicle : g_you.ped) > 3.0f;
  const uint32_t model = g_you.vehicle ? g.Call(kGetEntityModel, {g_you.vehicle}) : 0;
  g_you.boat = model && g.Call(kIsThisModelABoat, {model});
  g_you.by_road = model && !g_you.boat && !Flies(g, g_you.vehicle);
  LeaveTrail(g);
  WatchLeap(g, now);
  if (!g_you.dead && !g_you.vehicle && !g_you.swims && Height(g, g_you.ped) < 3.0f) g_you.stood = g_you.at;
  for (uint32_t p = 1; p <= g_match.bots.size(); p++) {
    const uint32_t ped = g_match.bots[p - 1].ped;
    Lead& lead = g_leads[p];
    if ((lead.group || lead.taken) && (!g.Exists(lead.person) || g.Dead(lead.person))) LetGo(m, p, lead);
    // Brought is not left alone: on their own they are afraid and get out again. Until the one who brought
    // them has been elsewhere for a while.
    if (lead.brought) {
      const uint32_t in = SitsIn(g, lead.person);
      if (in && ped && SitsIn(g, ped) == in) lead.apart_at = 0;
      else if (!lead.apart_at) lead.apart_at = std::max(now, 1u);
      if (!ped || g.Dead(ped) || (lead.apart_at && now - lead.apart_at > 30000)) LetGo(m, p, lead);
    }
    // Back again up there after a fall: the same way down once more.
    if (!ped || g.Dead(ped)) g_leap.followed[p] = false, g_leap.runs_at[p] = 0, g_trail.joined[p] = false;
  }
}

// Into the group, as the script does it for the player.
void Take(const Game& g, uint32_t player, Bot& bot, Lead& lead) {
  EmptyGroup(g, player);
  const uint32_t group = OwnGroup(g, player);
  lead.group = group + 1;
  g.Call(kRemovePedFromGroup, {bot.ped});
  g.Call(kSetPedAsGroupLeader, {bot.ped, group});
  g.Call(kRemovePedDefensiveArea, {lead.person, 1});
  g.Call(kSetBlockingOfNonTemporaryEvents, {lead.person, 1});
  if (!SitsIn(g, lead.person)) g.Call(kClearPedTasks, {lead.person});
  g.Call(kSetPedCombatAttributes, {lead.person, 8, 0});
  g.Call(kSetPedCombatAttributes, {lead.person, 3, 0});
  g.Call(kSetPedConfigFlag, {lead.person, 268, 1});
  g.Call(kSetPedAsGroupMember, {lead.person, group});
  g.Call(kSetPedNeverLeavesGroup, {lead.person, 1});
  g.Call(kSetGroupFormationSpacing, {group, F(2.5f), 0xBF800000, 0xBF800000});
  g.Call(kSetGroupSeparationRange, {group, F(500.0f)});
}

bool Holds(const Game& g, const Bot& bot, const Lead& lead) {
  return lead.group && g.Call(kIsPedGroupMember, {lead.person, lead.group - 1}) && g.Call(kLeaderOfGroup, {lead.group - 1}) == bot.ped;
}

// The group does not hold them: then they are told to come along, one thing at a time.
void Told(const Game& g, const Bot& bot, Lead& lead, uint32_t now) {
  if (now - lead.told_at < 2500) return;
  const uint32_t in = SitsIn(g, bot.ped), sits = SitsIn(g, lead.person);
  if (in && sits != in) {
    if (sits) g.Call(kTaskLeaveVehicle, {lead.person, sits, 0});
    else if (Distance(g.Coords(lead.person), g.Coords(in)) < 60.0f && g.Call(kGetScriptTaskStatus, {lead.person, kEnters}) != 1)
      g.Call(kTaskEnterVehicle, {lead.person, in, kNeverWarp, kAnySeat, F(2.0f), 1, 0});
  } else if (!in && sits) {
    g.Call(kTaskLeaveVehicle, {lead.person, sits, 0});
  } else if (!in && Distance(g.Coords(lead.person), g.Coords(bot.ped)) > 3.5f && g.Call(kGetScriptTaskStatus, {lead.person, kComesAlong}) != 1) {
    g.Call(kTaskFollowToOffsetOfEntity, {lead.person, bot.ped, F(0), F(-1.5f), F(0), F(3.0f), uint32_t(-1), F(2.0f), 1});
  } else {
    return;
  }
  lead.told_at = now;
}

// They sit in it and somebody has to get in as well: by themselves, or told to. True when they are in.
bool WaitsInside(const Game& g, Bot& bot, Lead& lead, uint32_t vehicle, uint32_t now) {
  if (In(g, lead.person, vehicle)) {
    lead.boarding_at = 0;
    return true;
  }
  if (!lead.boarding_at) lead.boarding_at = now, lead.apart_at = now;
  if (AtTheControls(g, bot, vehicle) && !Flies(g, vehicle)) AtTheWheelOf(g, bot, vehicle), Halt(g, bot, now);
  if (now - lead.boarding_at > 60000) {
    g.Call(kSetPedIntoVehicle, {lead.person, vehicle, kAnySeat});
    REXLOG_WARN("[online] person {} HELPED into the vehicle of {}", lead.which, bot.name);
    lead.boarding_at = 0;
  } else if (now - lead.boarding_at > 5000 && now - lead.apart_at > 5000 && Distance(g.Coords(lead.person), g.Coords(vehicle)) < 60.0f) {
    if (now - lead.boarding_at < 11000 || (now - lead.boarding_at) % 20000 < 5000) g.Call(kTaskEnterVehicle, {lead.person, vehicle, kNeverWarp, kAnySeat, F(2.0f), 1, 0});
    lead.apart_at = now;
  }
  return false;
}

// The bot is out of it and they are still in there: in a boat aground they would sit until it is shot to pieces. The bot
// stays with them until they are out as well.
bool ComesOut(const Game& g, Bot& bot, Lead& lead, uint32_t now) {
  constexpr uint32_t kSetsOut = 16;  // without the door, or whatever is before it
  const uint32_t sits = SitsIn(g, lead.person);
  const uint32_t driver = sits ? g.Call(kGetPedInVehicleSeat, {sits, kNone, 0}) : 0;
  if (!sits || Speed(g, sits) > 3.0f || (driver && PlayerBehind(g, driver) >= 0) || Distance(g.Coords(sits), g.Coords(bot.ped)) > 40.0f) {
    lead.sits_since = 0;
    return false;
  }
  if (!lead.sits_since) lead.sits_since = std::max(now, 1u);
  const uint32_t since = now - lead.sits_since;
  if (since > 1500 && now - lead.out_at > 3500) {
    lead.out_at = now;
    if (since > 6000) REXLOG_INFO("[online] {} waits: person {} still sits in {:X} after {} s", bot.name, lead.which, sits, since / 1000);
    g.Call(kTaskLeaveVehicle, {lead.person, sits, since > 6000 ? kSetsOut : 0});
  }
  Stand(g, bot, now);
  return since < 20000;
}

}  // namespace

uint32_t LedBy(const Game& g, uint32_t player) {
  const Lead& lead = g_leads[player];
  return lead.taken && lead.person && g.Exists(lead.person) && !g.Dead(lead.person) ? lead.person : 0;
}

// Goes for somebody, takes them along, on foot, by car or into an aircraft, and does not leave them
// behind. Called all the time; true when they are there and the host has been told.
bool Escorts(const Mission& m, uint32_t player, uint32_t person_index, uint32_t person, const Drop& drop, uint32_t now) {
  const Game& g = m.g;
  Watch(m, now);
  Bot& bot = g_match.bots[player - 1];
  Lead& lead = g_leads[player];
  const int team = g_match.side[player];
  if (lead.which != person_index || lead.person != person) LetGo(m, player, lead), lead.which = person_index, lead.person = person;
  if (g.Dead(person)) return false;
  const Vec at = g.Coords(person), here = g.Coords(bot.ped);
  const uint32_t in = SitsIn(g, bot.ped), into = VehicleOfDrop(m, team);
  const auto home = [&] {
    if (!Done(m, player, kPersonHome, 1u << (person_index % 32), now)) return false;
    REXLOG_INFO("[online] {} has brought person {}{}", bot.name, person_index, into ? " into the vehicle" : "");
    lead.brought = true, lead.apart_at = 0;
    return true;
  };
  if (into && In(g, person, into)) return home();
  lead.brought = false;  // brought somewhere, and now further
  // Somebody else has taken them since, the player for one.
  if (lead.taken && !Holds(g, bot, lead) && g.Call(kIsPedInGroup, {person}) && !(lead.group && g.Call(kIsPedGroupMember, {person, lead.group - 1}))) LetGo(m, player, lead), lead.which = person_index, lead.person = person;
  if (!lead.taken) {
    // With somebody else already: then only along with them.
    const bool theirs = !lead.group && g.Call(kIsPedInGroup, {person});
    if (!Reach(m, player, at, theirs ? 7.0f : 3.5f, now) || theirs) return false;
    Take(g, player, bot, lead);
    lead.taken = true, lead.waits = false, lead.boarding_at = 0, lead.losses = 0, lead.tried_at = now;
    REXLOG_INFO("[online] {} brings person {}, {:.0f} m", bot.name, person_index, Distance(at, into ? g.Coords(into) : drop.at));
    return false;
  }
  Says(m, player, person_index, true);
  if (!Holds(g, bot, lead)) {
    if (lead.losses < 3 && now - lead.tried_at > (lead.losses ? 1500u : 0u)) {
      const uint32_t group = lead.group ? lead.group - 1 : 0;
      REXLOG_INFO("[online] {}'s group does not hold person {}: group {} there {} leader {:X} of {:X}, member {}, in a group {}, he in one {}, they sit in {:X} {:X}", bot.name, person_index, lead.group,
                  g.Call(kDoesGroupExist, {group}), g.Call(kLeaderOfGroup, {group}), bot.ped, g.Call(kIsPedGroupMember, {person, group}), g.Call(kIsPedInGroup, {person}), g.Call(kIsPedInGroup, {bot.ped}),
                  SitsIn(g, person), in);
      Take(g, player, bot, lead);
      lead.tried_at = now, lead.losses++;
    }
    Told(g, bot, lead, now);
  }
  if (in) {
    lead.sits_since = 0;
    if (!WaitsInside(g, bot, lead, in, now)) return false;
    if (in == into) return home();
  } else if (ComesOut(g, bot, lead, now)) {
    return false;
  } else {
    // Not without them; and back to them when they do not come.
    const float apart = Distance(at, here);
    if (Distance(at, lead.stood) > 1.5f || !lead.stood_at) lead.stood = at, lead.stood_at = std::max(now, 1u);
    if (apart > 18.0f && !lead.waits) {
      lead.waits = true, lead.apart_at = now, lead.stood_at = std::max(now, 1u);
      if (Testing()) REXLOG_INFO("[online] {} waits for person {}, {:.0f} m behind at {:.0f} {:.0f} {:.0f}", bot.name, person_index, apart, at.x, at.y, at.z);
    }
    if (apart < 8.0f) lead.waits = false;
    if (lead.waits) {
      // They stand somewhere without a way on, on a deck or between rocks, and the group does not notice.
      const uint32_t stands = now - lead.stood_at;
      if (stands > 3000 && now - lead.told_at > 4500) {
        g.Call(kTaskFollowToOffsetOfEntity, {person, bot.ped, F(0), F(-1.5f), F(0), F(3.0f), uint32_t(-1), F(2.0f), 1});
        lead.told_at = now;
      }
      if (stands > 9000) {
        const float turn = AsFloat(g.Call(kGetEntityHeading, {bot.ped})) / 57.29578f;
        Vec by = here - Vec{-std::sin(turn), std::cos(turn), 0} * 1.5f;
        if (!LineFree(g, here, by, bot.ped)) by = here;
        g.Call(kClearPedTasksImmediately, {person});
        g.Call(kSetEntityCoords, {person, F(by.x), F(by.y), F(here.z - 0.9f), 1, 0, 0, 1});
        REXLOG_WARN("[online] person {} HELPED to {}, {:.0f} m, found no way after them", person_index, bot.name, apart);
        lead.waits = false, lead.stood_at = 0, lead.told_at = 0;
        return false;
      }
      if (now - lead.apart_at > 10000 && stands < 3000) Reach(m, player, at, 5.0f, now);
      else Stand(g, bot, now);
      return false;
    }
  }
  if (into) {
    // An aircraft has to stand on the ground first, and near.
    const Vec there = g.Coords(into);
    if ((Flies(g, into) && Height(g, into) > 4.0f) || Speed(g, into) > 3.0f || Distance(there, at) > 3000.0f) {
      if (!in) Stand(g, bot, now);
      return false;
    }
    Board(m, player, into, kAnySeat, now);
    return false;
  }
  if (!drop.any || !Reach(m, player, drop.at, drop.radius * 0.7f, now)) return false;
  return Distance2D(at, drop.at) < drop.radius && home();
}

// ---- out of an area -----------------------------------------------------------------------------

namespace {

struct Leaving {
  Vec from;
  uint32_t since = 0, stands = 0;
  Vec to;            // where they go for that, how near they have come to it, and when
  float least = 0;
  uint32_t nearer_at = 0;
  int tries = 0;
  bool walks = false;  // no car gets out of there
};
std::array<Leaving, kMaxPlayers> g_leaving;

// Where a team has to be at its next rule: that is the way out for those who drive.
bool NextGoal(const Mission& m, int team, Vec& at) {
  const uint32_t rule = m.Rule(team) + 1, b = m.TeamAt(team);
  if (rule >= std::min(Mission::kRules, m.g.Global(b + 38))) return false;
  at = m.g.GlobalVec(b + 2225 + 3 * rule);
  if (at.x || at.y) return true;
  for (uint32_t i = 0; i < 15; i++) {
    const uint32_t file = kLists[0].file + kLists[0].stride * i;
    if (m.g.Global(file + 63 + uint32_t(team)) != rule) continue;
    at = m.g.GlobalVec(file + 2 + 3 * uint32_t(team));
    if (!at.x && !at.y) at = m.g.GlobalVec(file + 2);
    return at.x || at.y;
  }
  return false;
}

// The ways out of a circle, the nearest first: to where somebody of theirs has got already, and to the roads all round it.
std::vector<Vec> WaysOut(const Mission& m, uint32_t player, const Vec& from, float radius, bool drives) {
  constexpr int kRound = 16;
  const Game& g = m.g;
  const int team = g_match.side[player];
  const Vec at = g.Coords(g_match.bots[player - 1].ped);
  Vec next;
  const bool goes_on = drives && NextGoal(m, team, next) && Distance2D(next, from) > radius;
  std::vector<std::pair<float, Vec>> all;
  const auto add = [&](const Vec& to, float less) {
    if (std::none_of(all.begin(), all.end(), [&](const auto& o) { return Distance2D(o.second, to) < 35.0f; }))
      all.push_back({Distance2D(to, at) - less + (goes_on ? 0.4f * Distance2D(to, next) : 0.0f), to});
  };
  for (uint32_t p = 0; p <= g_match.bots.size(); p++) {
    const uint32_t mate = PedOf(g, p);
    if (p == player || !mate || g.Dead(mate) || g_match.side[p] != team) continue;
    const Vec there = g.Coords(mate);
    if (const float far = FromTheMiddle(there, from); far > radius + 6.0f && far < radius + 200.0f) add(there, 90.0f);
  }
  for (int k = 0; k < kRound; k++) {
    const float turn = 6.2832f * float(k) / float(kRound);
    const Vec way{std::cos(turn), std::sin(turn), 0};
    const Vec edge = from + way * ((radius + 40.0f) / std::max(std::fabs(way.x), std::fabs(way.y)));
    if (Vec road; RoadNear(g, {edge.x, edge.y, at.z}, road) && FromTheMiddle(road, from) > radius + 30.0f && Distance2D(road, edge) < 120.0f) add(road, 0.0f);
  }
  std::sort(all.begin(), all.end(), [](const auto& x, const auto& y) { return x.first < y.first; });
  std::vector<Vec> ways;
  for (const auto& way : all) ways.push_back(way.second);
  return ways;
}

// A car of the team's that is about to leave, with room in it.
uint32_t LiftFrom(const Game& g, uint32_t player, const Vec& at) {
  for (uint32_t p = 1; p <= g_match.bots.size(); p++) {
    if (p == player || g_match.side[p] != g_match.side[player] || !g_match.bots[p - 1].ped) continue;
    const uint32_t car = SitsIn(g, g_match.bots[p - 1].ped);
    if (!car || Flies(g, car) || !AtTheControls(g, g_match.bots[p - 1], car) || Distance(g.Coords(car), at) > 40.0f || Speed(g, car) > 4.0f) continue;
    for (uint32_t seat = 0; seat < std::min(15u, g.Call(kGetVehicleMaxNumberOfPassengers, {car})); seat++)
      if (g.Call(kIsVehicleSeatFree, {car, seat})) return car;
  }
  return 0;
}

}  // namespace

// Out of a circle, by the way they are nearest to its edge or, at the wheel, towards what comes next.
// True once they are out. Whoever sits beside a driver is taken along.
bool GetAway(const Mission& m, uint32_t player, const Vec& from, float radius, uint32_t now) {
  const Game& g = m.g;
  Watch(m, now);
  Bot& bot = g_match.bots[player - 1];
  Leaving& leaving = g_leaving[player];
  const int team = g_match.side[player];
  const Vec at = g.Coords(bot.ped);
  const uint32_t in = SitsIn(g, bot.ped);
  const float away = FromTheMiddle(at, from);
  if (away > radius + 8.0f) {
    if (leaving.since) REXLOG_INFO("[online] {} is out of the area after {} s", bot.name, (now - leaving.since) / 1000);
    leaving = {};
    if (in && AtTheControls(g, bot, in) && !Flies(g, in)) AtTheWheelOf(g, bot, in), Halt(g, bot, now);
    else if (!in) Stand(g, bot, now);
    return true;
  }
  if (!leaving.since || Distance2D(leaving.from, from) > 1.0f) {
    leaving = {from, now};
    REXLOG_INFO("[online] {} leaves the area, {:.0f} m to go", bot.name, radius - away);
  }
  // Walls all round, and the car finds no gate: an edge that is not far they reach on foot.
  if (!leaving.nearer_at || Distance2D(at, leaving.to) < leaving.least - 6.0f) leaving.least = Distance2D(at, leaving.to), leaving.nearer_at = std::max(now, 1u);
  if (in && (LooksForWayOut(bot) || OnWayOut(bot)) && now - leaving.since < 240000) leaving.nearer_at = std::max(now, 1u);  // that one goes round, and is no nearer at first
  if (in && !leaving.walks && !Flies(g, in) && AtTheControls(g, bot, in) && !g.Call(kIsThisModelABoat, {g.Call(kGetEntityModel, {in})}) && radius - away < 450.0f && now - leaving.nearer_at > (in == g_you.vehicle ? 60000u : 40000u)) {
    REXLOG_INFO("[online] {} leaves the car, it finds no way out, {:.0f} m to go", bot.name, radius - away);
    leaving.walks = true, leaving.since = leaving.nearer_at = now, leaving.tries = 0, leaving.to = {};
  }
  if (in && leaving.walks && AtTheControls(g, bot, in) && !Flies(g, in)) {
    AtTheWheelOf(g, bot, in);
    if (Speed(g, in) > 2.0f && bot.doing != Doing::kStopping) Halt(g, bot, now);
    else Climb(g, bot, now);
    return false;
  }
  const uint32_t since = now - leaving.since;
  if (in && !AtTheControls(g, bot, in)) {  // is taken along; on foot when nobody drives, or the driver stays
    const uint32_t driver = g.Call(kGetPedInVehicleSeat, {in, kNone});
    if (!leaving.stands || Speed(g, in) > 2.0f || (Flies(g, in) && Height(g, in) > 4.0f)) leaving.stands = now;
    if (now - leaving.stands > (!driver || g.Dead(driver) ? 3000u : PlayerBehind(g, driver) == 0 ? 60000u : 30000u)) Climb(g, bot, now);
    return false;
  }
  if (!in && !leaving.walks && since < 20000)
    if (const uint32_t car = LiftFrom(g, player, at)) {
      Board(m, player, car, kAnySeat, now);
      return false;
    }
  if (in) {
    AtTheWheelOf(g, bot, in);
    for (uint32_t p = 1; p <= g_match.bots.size() && since < 20000; p++)  // the rest of the team first, if they are near
      if (const uint32_t ped = g_match.bots[p - 1].ped; p != player && g_match.side[p] == team && ped && !g.Dead(ped) && !SitsIn(g, ped) && Distance(g.Coords(ped), at) < 40.0f &&
                                                        LiftFrom(g, p, g.Coords(ped)) == in) {
        Halt(g, bot, now);
        return false;
      }
  }
  // The edge just before them, when it is only a few steps; else by the nearest of the roads that lead out, or after a mate
  // who has got out. When they get no nearer to it, by the next one, and in the end straight on, to one side and the other.
  if (now - leaving.nearer_at > 45000) leaving.tries++, leaving.to = {}, leaving.nearer_at = now;
  if (!leaving.to.x && !leaving.to.y) {
    const std::vector<Vec> ways = Flies(g, in) || (!in && radius - away < 45.0f && !leaving.tries) ? std::vector<Vec>{} : WaysOut(m, player, from, radius, in != 0);
    if (const size_t which = size_t(leaving.tries); which < ways.size() && which < 5) {
      leaving.to = ways[which];
      REXLOG_INFO("[online] {} leaves by {:.0f} {:.0f}, {:.0f} m, way {} of {}", bot.name, leaving.to.x, leaving.to.y, Distance2D(at, leaving.to), which + 1, ways.size());
    } else {
      Vec way = away > 5.0f ? at - from : Vec{1, 0, 0};
      if (Vec next; in && NextGoal(m, team, next) && Distance2D(next, from) > radius) way = next - from;
      const int tries = leaving.tries - int(std::min<size_t>(ways.size(), 5));
      way = way.Turned(0.8f * float((tries + 1) / 2) * (tries % 2 ? 1.0f : -1.0f));
      const float length = std::max({0.1f, std::fabs(way.x), std::fabs(way.y)});
      Vec to = from + Vec{way.x / length, way.y / length, 0} * (radius + (in ? 60.0f : 25.0f));
      to.z = at.z;
      if (g.Call(kGetGroundZ, {F(to.x), F(to.y), F(at.z + 80.0f), g.Scratch()})) to.z = AsFloat(rd(g.base, g.Scratch())) + 1.0f;
      leaving.to = to;
    }
    leaving.least = Distance2D(at, leaving.to), leaving.nearer_at = std::max(now, 1u);
  }
  const Vec to = leaving.to;
  if (in && Flies(g, in)) FlyTo(m, player, {to.x, to.y, std::max(at.z, to.z + 40.0f)}, 40.0f, false, now);
  else GoTo(m, player, to, now);
  return false;
}

// ---- places that count only in a certain car ----------------------------------------------------

// True when a place asks for a certain kind of car. They get into one, one of the job's or another
// of the same kind that stands near; may_go says when they are at its wheel. Beside a driver they
// have nothing to do: the driver takes them there.
bool RightCarFor(const Mission& m, uint32_t player, const Thing& place, uint32_t now, bool& may_go) {
  constexpr uint32_t kGetClosestVehicle = 0x82D5F218;
  static std::array<uint32_t, kMaxPlayers> said{};
  const Game& g = m.g;
  Bot& bot = g_match.bots[player - 1];
  may_go = true;
  if (place.what != Class::kPlace) return false;
  const uint32_t model = g.Global(InFile(place) + 53 + uint32_t(g_match.side[player]));
  if (!model || !g.Call(kIsModelInCdimage, {model})) return false;
  may_go = false;
  const Vec at = g.Coords(bot.ped);
  uint32_t car = SitsIn(g, bot.ped);
  if (!car || g.Call(kGetEntityModel, {car}) != model) {
    car = 0;
    float least = 1e9f;
    const auto look = [&](uint32_t c) {
      if (!c || g.Call(kGetEntityModel, {c}) != model || !g.Call(kIsVehicleDriveable, {c, 0})) return;
      const uint32_t driver = g.Call(kGetPedInVehicleSeat, {c, kNone});
      const int who = PlayerBehind(g, driver);
      if (driver && !g.Dead(driver) && who > 0 && g_match.side[size_t(who)] != g_match.side[player]) return;
      if (const float away = Distance(g.Coords(c), at); away < least) least = away, car = c;
    };
    for (uint32_t v = 0; v < std::min(30u, m.Get(kLists[2].count)); v++) look(m.Vehicle(v));
    if (!car) look(g.Call(kGetClosestVehicle, {F(at.x), F(at.y), F(at.z), F(120.0f), model, 70}));
    if (!car) look(FindsKind(g, player, model, now));
  }
  if (!car) {
    if (now - said[player] > 30000) {
      said[player] = now;
      REXLOG_WARN("[online] SKIPPED: {} finds no car of the kind that place {} wants", bot.name, place.which);
    }
    return true;
  }
  const uint32_t driver = g.Call(kGetPedInVehicleSeat, {car, kNone});
  const bool taken = driver && driver != bot.ped && !g.Dead(driver) && PlayerBehind(g, driver) >= 0;
  if (!Board(m, player, car, taken ? kAnySeat : kNone, now)) return true;
  may_go = AtTheControls(g, bot, car);
  return true;
}

// The door of the house the planning room is in, or its garage: where a team has to bring what it
// brings at some rules. False when the rule it is at asks for neither.
bool HouseDrop(const Mission& m, int team, Drop& drop) {
  constexpr uint32_t kPlanningRoom = 2, kInGarage = 4;
  constexpr Vec kDoors[] = {{-777.0f, 312.5f, 84.7f}, {-260.8f, -970.9f, 30.2f}, {-1442.0f, -545.1f, 33.7f}, {-914.2f, -455.6f, 38.6f},
                            {-48.3f, -588.0f, 37.0f}, {-933.3f, -384.0f, 38.0f},  {-617.1f, 37.4f, 42.6f}};
  const uint32_t rule = m.Rule(team);
  if (rule >= Mission::kRules) return false;
  const uint32_t kind = m.g.Global(m.TeamAt(team) + 2347 + rule);
  if (kind != kPlanningRoom && kind != kInGarage) return false;
  const uint32_t which = m.Get(13273), file = 1048926 + 1425 * which + 39;
  if (which >= 73 || !m.g.HasGlobal(file)) return false;  // no house: then the place in the job file counts
  if (kind == kInGarage) {
    const Vec a = m.g.GlobalVec(file + 27), b = m.g.GlobalVec(file + 30);
    drop.at = {0.5f * (a.x + b.x), 0.5f * (a.y + b.y), a.z};
  } else {
    drop.at = m.g.GlobalVec(file);
    for (const Vec& door : kDoors)
      if (Distance2D(door, drop.at) < 90.0f) {  // the big houses
        drop.at = door;
        break;
      }
  }
  drop.radius = kind == kInGarage ? 7.0f : 4.0f;
  drop.any = drop.at.x || drop.at.y;
  return drop.any;
}

// ---- a crowd to keep quiet ----------------------------------------------------------------------

namespace {

struct Guard {
  Vec post;
  uint32_t post_at = 0, near_at = 0, aims_at = 0, said_at = 0;
  uint32_t whom = kNone;                 // by their number in the crowd
  std::array<uint32_t, 10> held_at{};    // when a gun was last on each of them
  bool any = false;
};
std::array<Guard, kMaxPlayers> g_guards;

struct Hostage {
  uint32_t ped = 0, number = 0;  // in the crowd, not in the job
  Vec at;
  float heading = 0;
};

// The people a team has to keep quiet, in the order the script counts them in.
std::vector<Hostage> CrowdOf(const Mission& m, int team) {
  constexpr uint32_t kCrowdList = 15183, kCrowdCount = 15203;
  std::vector<Hostage> all;
  if (m.TeamDone(team)) return all;
  const uint32_t many = std::min(10u, m.Get(kCrowdCount));
  for (const Thing& t : g_things[size_t(team)]) {
    if (t.what != Class::kPerson || t.kind != kCrowd || !t.entity || m.g.Dead(t.entity)) continue;
    for (uint32_t i = 0; i < many; i++)
      if (m.Get(kCrowdList + i) == t.which) all.push_back({t.entity, i, t.at, AsFloat(m.g.Call(kGetEntityHeading, {t.entity}))});
  }
  return all;
}

bool Faces(const Hostage& h, const Vec& at) { return std::fabs(std::remainder(HeadingOf(at - h.at) - h.heading, 360.0f)) < 80.0f; }

// Where most of them can be held from: near enough, and before their eyes, as the script wants it.
// Each guard has their own side.
Vec GuardPost(const Game& g, const std::vector<Hostage>& crowd, uint32_t place, uint32_t guards) {
  Vec low{1e9f, 1e9f, 1e9f}, high{-1e9f, -1e9f, -1e9f};
  for (const Hostage& h : crowd) {
    low = {std::min(low.x, h.at.x), std::min(low.y, h.at.y), std::min(low.z, h.at.z)};
    high = {std::max(high.x, h.at.x), std::max(high.y, h.at.y), std::max(high.z, h.at.z)};
  }
  const Vec middle = (low + high) * 0.5f, across = high - low;
  const float along = guards > 1 ? (float(place) + 0.5f) / float(guards) - 0.5f : 0.0f;
  const Vec own = middle + (across.x > across.y ? Vec{across.x * along, 0, 0} : Vec{0, across.y * along, 0});
  Vec best = own;
  float most = -1e9f;
  for (const float away : {0.0f, 2.5f, 4.0f, 5.5f})
    for (int i = 0; i < (away > 0 ? 12 : 1); i++) {
      const float turn = 0.5236f * float(i);
      Vec at = own + Vec{std::cos(turn) * away, std::sin(turn) * away, 0};
      if (Vec safe; SafePlace(g, at, safe) && std::fabs(safe.z - middle.z) < 2.0f && Distance2D(safe, at) < 2.0f) at = safe;
      else if (away > 0) continue;
      float worth = -0.15f * Distance2D(at, own);
      for (const Hostage& h : crowd) {
        const float far = Distance(h.at, at);
        worth += far < 1.0f ? -2.0f : far < 7.0f ? (Faces(h, at) ? 1.0f : 0.2f) : 0.0f;
      }
      if (worth > most) most = worth, best = at;
    }
  best.z = middle.z;
  return best;
}

// Of the job's people, whom someone can shoot at from where they stand: those who are after them
// first, then those after the player.
uint32_t ThreatTo(const Mission& m, uint32_t player, float reach) {
  const Game& g = m.g;
  const Bot& bot = g_match.bots[player - 1];
  const Vec at = g.Coords(bot.ped);
  std::vector<std::pair<float, uint32_t>> all;
  // Never one of a crowd: a dead hostage ends the job.
  const auto hostage = [&](uint32_t i) {
    for (uint32_t c = 0; c < std::min(10u, m.Get(15203)); c++)
      if (m.Get(15183 + c) == i) return true;
    return false;
  };
  for (uint32_t i = 0; i < std::min(60u, m.Get(kLists[1].count)); i++) {
    const uint32_t ped = m.Thing(m.Get(kLists[1].net + i));
    if (!ped || g.Dead(ped) || hostage(i)) continue;
    const Vec there = g.Coords(ped);
    if (Distance(there, at) > reach || !g.Call(kIsPedInCombat, {ped, 0}) || g.Call(kRelationshipBetweenPeds, {ped, bot.ped}) < 3) continue;
    float worth = Distance(there, at);
    if (g.Call(kIsPedInCombat, {ped, bot.ped})) worth -= 120.0f;
    else if (g.Call(kIsPedInCombat, {ped, g_you.ped})) worth -= 60.0f;
    all.push_back({worth, ped});
  }
  std::sort(all.begin(), all.end());
  for (size_t i = 0; i < std::min<size_t>(all.size(), 6); i++)
    if (g.Call(kHasEntityClearLosToEntity, {bot.ped, all[i].second, 17})) return all[i].second;
  return 0;
}

}  // namespace

uint32_t UnderFire(const Mission& m, uint32_t player, float reach) { return ThreatTo(m, player, reach); }

// People who have to be kept quiet: a gun on one after the other, whatever else goes on. How
// frightened each of them is made stands in the slot of everyone who threatens them, four bits
// each: 5 for a gun on them, 1 for someone right before them. True while they do that.
bool HoldCrowd(const Mission& m, uint32_t player, uint32_t now) {
  constexpr uint32_t kLevels = 13, kFear = 5017, kAimedAt = 5, kBeside = 1;
  const Game& g = m.g;
  Watch(m, now);
  Bot& bot = g_match.bots[player - 1];
  Guard& guard = g_guards[player];
  const int team = g_match.side[player];
  const std::vector<Hostage> crowd = CrowdOf(m, team);
  if (crowd.empty()) {
    if (guard.any) m.Slot(player, kLevels, 0), m.Slot(player, kLevels + 1, 0), guard = {}, bot.doing = Doing::kNothing;
    return false;
  }
  const Vec at = g.Coords(bot.ped);
  if (!guard.any) {
    guard = {}, guard.any = true;
    g.Call(kRemovePedFromGroup, {bot.ped});
    REXLOG_INFO("[online] {} looks after a crowd of {}, {:.0f} m away", bot.name, crowd.size(), Distance(at, crowd[0].at));
  }
  if (!guard.post_at || now - guard.post_at > 25000) {
    uint32_t place = g_match.side[0] == team, guards = place;
    for (uint32_t p = 1; p <= g_match.bots.size(); p++) guards += g_match.side[p] == team, place += p < player && g_match.side[p] == team;
    const Vec post = GuardPost(g, crowd, place, guards);
    if (!guard.post_at || Distance2D(post, guard.post) > 2.5f) guard.post = post, guard.near_at = 0;
    guard.post_at = now;
  }
  const uint32_t own = bot.ped;
  const auto levels = [&] {
    uint32_t words[2] = {};
    for (const Hostage& h : crowd) {
      const float away = Distance(h.at, at);
      const bool held = guard.held_at[h.number] && now - guard.held_at[h.number] < 1000 && away < 8.0f;
      const uint32_t level = held ? kAimedAt : away < 2.0f || (away < 3.5f && g.Call(kIsPedFacingPed, {own, h.ped, F(60.0f)}) && Faces(h, at)) ? kBeside : 0;
      words[h.number / 8] |= level << (4 * (h.number % 8));
    }
    m.Slot(player, kLevels, words[0]), m.Slot(player, kLevels + 1, words[1]);
  };
  const float away = Distance2D(at, guard.post);
  const bool there = away < 14.0f && std::fabs(at.z - guard.post.z) < 3.0f;
  if (const uint32_t in = SitsIn(g, bot.ped)) {
    const bool own = InOwnCar(g, player);
    if (there || away < (own ? 25.0f : 40.0f)) {
      levels();
      Climb(g, bot, now);
      return true;
    }
    if (!own) return false;  // is taken there
  }
  if (!there) {
    levels();
    if (away > 25.0f) GoTo(m, player, guard.post, now);
    else if (bot.doing != Doing::kGoing || now - bot.tasked_at > 3500) WalkTo(g, bot, guard.post, now), bot.doing = Doing::kGoing, bot.tasked_at = now;
    return true;
  }
  const float fear = m.GetFloat(kFear);
  // Somebody shoots at them: a few seconds for that, as long as the crowd is frightened enough.
  const bool fights = g.Call(kCountPedsInCombatWithTarget, {bot.ped}) && now % 7000 < 2800 && fear > 45.0f;
  if (fights) {
    levels();
    if (bot.doing == Doing::kFighting && now - bot.tasked_at < 2800) return true;
    if (const uint32_t threat = ThreatTo(m, player, 60.0f)) LoadLive(g, bot, threat), g.Call(kTaskShootAtEntity, {bot.ped, threat, 2600, kInBursts});
    else if (g.Call(kRelationshipBetweenPeds, {bot.ped, crowd[0].ped}) < 4) g.Call(kTaskCombatHatedTargets, {bot.ped, F(25.0f), 0});  // the police, not the crowd
    else return true;
    bot.doing = Doing::kFighting, bot.tasked_at = now;
    return true;
  }
  if (away > 1.6f && !(guard.whom != kNone && away < 3.0f)) {
    levels();
    if (bot.doing != Doing::kGoing || now - bot.tasked_at > 3500) {
      g.Call(kTaskFollowNavMeshToCoord, {bot.ped, F(guard.post.x), F(guard.post.y), F(guard.post.z), F(2.0f), 8000, F(0.6f), 0, F(40000.0f)});
      bot.doing = Doing::kGoing, bot.tasked_at = now;
    }
    // No way to stand there: from as near as they came, if that is near enough for a gun to count.
    if (!guard.near_at) guard.near_at = now;
    if (now - guard.near_at > 12000 && std::any_of(crowd.begin(), crowd.end(), [&](const Hostage& h) { return Distance(h.at, at) < 7.5f && Faces(h, at); }))
      guard.post = at, guard.post_at = now, guard.near_at = 0;
    return true;
  }
  // The next one: whoever has not had a gun on them for the longest time, and can see it.
  const uint32_t dwell = fear < 45.0f ? 1300 : 1900;
  const auto now_held = std::find_if(crowd.begin(), crowd.end(), [&](const Hostage& h) { return h.number == guard.whom; });
  if (now_held == crowd.end() || now - guard.aims_at > dwell || bot.doing != Doing::kStopping) {
    const Hostage* next = nullptr;
    float most = -1e9f;
    for (const Hostage& h : crowd) {
      if (crowd.size() > 1 && h.number == guard.whom) continue;
      const float far = Distance(h.at, at), waited = guard.held_at[h.number] ? std::min(60.0f, 0.001f * float(now - guard.held_at[h.number])) : 60.0f;
      const float worth = waited - (far > 7.8f ? 200.0f : 0.0f) - (Faces(h, at) ? 0.0f : 100.0f) - far;
      if (worth > most) most = worth, next = &h;
    }
    if (next) {
      if (bot.weapon) g.Call(kSetCurrentPedWeapon, {bot.ped, bot.weapon, 1});
      g.Call(kTaskAimGunAtEntity, {bot.ped, next->ped, 6000, 0});
      guard.whom = next->number, guard.aims_at = now, bot.doing = Doing::kStopping, bot.tasked_at = now;
    }
  } else if (now - guard.aims_at > 350 && Faces(*now_held, at) && g.Call(kHasEntityClearLosToEntity, {bot.ped, now_held->ped, 17}) &&
             std::fabs(std::remainder(HeadingOf(now_held->at - at) - AsFloat(g.Call(kGetEntityHeading, {bot.ped})), 360.0f)) < 35.0f) {
    guard.held_at[guard.whom] = now;
  }
  levels();
  if (now - guard.said_at > 20000) {
    guard.said_at = now;
    int held = 0, can = 0;
    for (const Hostage& h : crowd) held += guard.held_at[h.number] && now - guard.held_at[h.number] < 25000, can += Distance(h.at, at) < 7.8f && Faces(h, at);
    REXLOG_INFO("[online] {} holds {} of {} people, can hold {}, fear {:.0f}", bot.name, held, crowd.size(), can, fear);
    if (!can) REXLOG_WARN("[online] SKIPPED: {} stands where nobody of the crowd sees the gun", bot.name);
  }
  return true;
}

// ---- posts --------------------------------------------------------------------------------------

namespace {

struct Post {
  uint32_t rule = kNone, posed_at = 0, shot_at = 0, looked_at = 0;
  Vec at;
  bool high = false, long_gun = false, covers = false;
};
std::array<Post, kMaxPlayers> g_posts;

// Has a team nothing to do but to wait and to look after where they are?
bool OnlyWaits(const Mission& m, int team, const Vec& here) {
  if (m.TeamDone(team) || m.Rule(team) == 0) return false;
  const auto& all = g_things[size_t(team)];
  // Their last step is left until the player's team is through: they do not come back over half the town for that.
  if (!m.Heist() && !MayFinish(m, team) && HasErrands(m, team) && Distance(here, g_you.at) > 100.0f) return true;
  if (all.empty()) return !DropOf(m, team).any;
  // Somebody or a vehicle to look after that is elsewhere: then with them, not here.
  if (std::any_of(all.begin(), all.end(), [&](const Thing& t) { return t.kind == kProtect && (t.what == Class::kPerson || t.what == Class::kVehicle) && Distance(t.at, here) > 60.0f; })) return false;
  return std::all_of(all.begin(), all.end(), [&](const Thing& t) { return IsClock(m, t) || t.kind == kProtect; });
}

// The last place the team was sent to, not longer than three rules ago, if this one is still near it.
bool LastPlace(const Mission& m, int team, const Vec& here, Vec& out) {
  const uint32_t rule = m.Rule(team);
  for (uint32_t back = 1; back <= 3 && back <= rule; back++) {
    float least = 60.0f;
    bool any = false;
    for (uint32_t i = 0; i < 15; i++) {
      const uint32_t file = kLists[0].file + kLists[0].stride * i, kind = m.g.Global(file + 58 + uint32_t(team));
      if (m.g.Global(file + 63 + uint32_t(team)) != rule - back || (kind != kGet && kind != kHold)) continue;
      Vec at = m.g.GlobalVec(file + 2 + 3 * uint32_t(team));
      if (!at.x && !at.y) at = m.g.GlobalVec(file + 2);
      if (const Vec a = m.g.GlobalVec(file + 20), b = m.g.GlobalVec(file + 23); (a.x || a.y) && (b.x || b.y)) at = (a + b) * 0.5f;
      any = true;
      if (const float away = Distance(at, here); away < least) least = away, out = at;
    }
    if (any) return least < 60.0f;
  }
  return false;
}

void EndPost(const Game& g, Bot& bot, Post& post) {
  if (post.rule == kNone) return;
  g.Call(kSetPedSeeingRange, {bot.ped, F(150.0f)});
  if (post.long_gun) g.Call(kSetCurrentPedWeapon, {bot.ped, bot.weapon, 1});
  if (post.posed_at) g.Call(kClearPedTasks, {bot.ped});
  if (post.covers) g.Call(kRemovePedDefensiveArea, {bot.ped, 0});
  post = {}, bot.doing = Doing::kNothing;
}

}  // namespace

// Lookouts, bodyguards and all who have to wait for another team stay at the last place they were
// sent to, watch, and shoot from there when there is a fight. Not those on the player's own team:
// they stay with the player. True while they do that.
bool HoldPost(const Mission& m, uint32_t player, uint32_t now) {
  const Game& g = m.g;
  Watch(m, now);
  Bot& bot = g_match.bots[player - 1];
  Post& post = g_posts[player];
  const int team = g_match.side[player];
  const Vec at = g.Coords(bot.ped);
  if (team == g_match.side[0] || !OnlyWaits(m, team, at) || (SitsIn(g, bot.ped) && !InOwnCar(g, player))) {
    EndPost(g, bot, post);
    return false;
  }
  if (post.rule != m.Rule(team)) {
    Vec there;
    if (!LastPlace(m, team, at, there)) {
      EndPost(g, bot, post);
      return false;
    }
    if (post.rule == kNone || Distance(there, post.at) > 1.0f) {
      EndPost(g, bot, post);
      post.at = there;
      // Above the ground round about?
      float under = 0;
      for (int i = 0; i < 4; i++) {
        const Vec by = there + Vec{i == 0 ? 25.0f : i == 1 ? -25.0f : 0, i == 2 ? 25.0f : i == 3 ? -25.0f : 0, 0};
        if (g.Call(kGetGroundZ, {F(by.x), F(by.y), F(there.z + 2.0f), g.Scratch()})) under = std::max(under, there.z - AsFloat(rd(g.base, g.Scratch())));
      }
      post.high = under > 4.0f;
      REXLOG_INFO("[online] {} holds the post at {:.0f} {:.0f} {:.0f}{}", bot.name, there.x, there.y, there.z, post.high ? ", high up" : "");
    }
    post.rule = m.Rule(team);
    g.Call(kRemovePedFromGroup, {bot.ped});
    g.Call(kSetPedSeeingRange, {bot.ped, F(250.0f)});
  }
  // Somebody shoots at them down there: from cover round about, not from the middle of the yard.
  if (!post.high && Distance(at, post.at) < 24.0f && g.Call(kCountPedsInCombatWithTarget, {bot.ped})) {
    if (!post.covers) {
      g.Call(kSetPedSphereDefensiveArea, {bot.ped, F(post.at.x), F(post.at.y), F(post.at.z), F(16.0f), 0, 0});
      post.covers = true, post.posed_at = 0, bot.doing = Doing::kNothing;
      REXLOG_INFO("[online] {} fights from cover near the post", bot.name);
    }
    if (bot.doing != Doing::kFighting || (now - bot.tasked_at > 5000 && !g.Call(kIsPedInCombat, {bot.ped, 0}))) {
      g.Call(kTaskCombatHatedTargets, {bot.ped, F(90.0f), 0});
      bot.doing = Doing::kFighting, bot.tasked_at = now;
    }
    return true;
  }
  if (post.covers) g.Call(kRemovePedDefensiveArea, {bot.ped, 0}), post.covers = false, bot.doing = Doing::kNothing;
  if (Distance2D(at, post.at) > 3.0f || std::fabs(at.z - post.at.z) > 3.0f) {
    if (post.posed_at) g.Call(kClearPedTasks, {bot.ped}), post.posed_at = 0, bot.doing = Doing::kNothing;
    Reach(m, player, post.at, 2.0f, now);
    return true;
  }
  const bool fight = g_match.fight_until && int32_t(g_match.fight_until - now) > 0;
  if (fight && now - post.shot_at > 3200) {
    if (now - post.looked_at < 1200) return true;
    post.looked_at = now;
    if (const uint32_t threat = ThreatTo(m, player, post.high ? 260.0f : 120.0f)) {
      const bool far = post.high && Distance(g.Coords(threat), at) > 45.0f;
      if (far && !post.long_gun) g.Call(kGiveWeaponToPed, {bot.ped, kSniper, 200, 0, 1});
      if (far != post.long_gun || !post.shot_at) g.Call(kSetCurrentPedWeapon, {bot.ped, far ? uint32_t(kSniper) : bot.weapon, 1}), post.long_gun = far;
      if (!post.shot_at) REXLOG_INFO("[online] {} shoots from the post, {:.0f} m", bot.name, Distance(g.Coords(threat), at));
      LoadLive(g, bot, threat);
      g.Call(kTaskShootAtEntity, {bot.ped, threat, 3000, kInBursts});
      post.shot_at = now, post.posed_at = 0, bot.doing = Doing::kFighting, bot.tasked_at = now;
      return true;
    }
  }
  if (now - post.shot_at < 3200 || (post.posed_at && bot.doing == Doing::kStopping && now - post.posed_at < 60000)) return true;
  if (post.long_gun) g.Call(kSetCurrentPedWeapon, {bot.ped, bot.weapon, 1}), post.long_gun = false;
  Pose(g, bot, "WORLD_HUMAN_GUARD_STAND", g_you.at);
  post.posed_at = now, bot.tasked_at = now;
  return true;
}

// ---- after the player where no car goes ---------------------------------------------------------

namespace {

// Something their team has to get to that lies far below, or else the player.
bool Below(const Mission& m, uint32_t player, const Vec& at, bool along, Vec& to) {
  for (const int team : {g_match.side[player], g_match.side[0]}) {
    for (const Thing& t : g_things[size_t(team)])
      if ((t.kind == kGet || t.kind == kHold) && at.z - t.at.z > 60.0f && !OverGround(m.g, t.at)) {
        to = t.at;
        return true;
      }
    if (!along) return false;  // they have their own things to do, and none of them is down there
  }
  to = g_you.at;
  return true;
}

// The player stays behind, or does not go first, and what they have to get to is a boat at the foot of a cliff, near enough
// for a parachute: the first of them looks for the edge, and all go over it as they would after the player.
void LeadsLeap(const Mission& m, uint32_t player, uint32_t now) {
  constexpr float kStep = 3.0f, kFar = 100.0f, kDrop = 30.0f, kGlide = 3.0f;
  static std::array<uint32_t, kMaxPlayers> looked{}, there_since{}, asked{};
  const Game& g = m.g;
  Bot& bot = g_match.bots[player - 1];
  if ((g_leap.at && now - g_leap.at < 600000 && !g_leap.vain[player]) || (looked[player] && now - looked[player] < 5000)) return;
  if (const uint32_t in = SitsIn(g, bot.ped); in && Flies(g, in)) return;
  Vec to;
  const Vec at = g.Coords(bot.ped);
  if (Height(g, bot.ped) > 5.0f || !Below(m, player, at, false, to)) return;
  // A player who is with them has some time to go first; one who is far behind is not waited for.
  if (now - asked[player] > 5000) there_since[player] = now;
  asked[player] = now;
  if (!PlayerIdles(now) && Distance(g_you.at, at) < 150.0f && now - there_since[player] < 25000) return;
  float surface = 0;
  if (Distance2D(at, to) > kGlide * (at.z - to.z) || !WaterAt(g, to, surface) || std::fabs(to.z - surface) > 5.0f) return;
  looked[player] = std::max(now, 1u);
  const auto ground = [&](const Vec& by, float from, float& z) {
    if (!g.Call(kGetGroundZ, {F(by.x), F(by.y), F(from + 4.0f), g.Scratch()})) return false;
    z = AsFloat(rd(g.base, g.Scratch()));
    return true;
  };
  const float first = std::atan2(to.y - at.y, to.x - at.x);
  float best = 1e9f;
  for (int turn = 0; turn < 13; turn++) {  // up to 90 degrees to either side of the straight way
    const float angle = first + float((turn + 1) / 2) * (turn % 2 ? 0.2618f : -0.2618f);
    const Vec way{std::cos(angle), std::sin(angle), 0};
    float level = at.z - 1.0f;
    for (float d = kStep; d < kFar; d += kStep) {
      const Vec here = at + way * d;
      float z = 0;
      if (!ground(here, level, z)) break;
      if (level - z > 4.0f) {  // it falls away: far enough, and still so a little further out?
        const Vec out = at + way * (d + 9.0f), further = at + way * (d + 18.0f);
        float low = 0, lower = 0;
        if (ground(out, level, low) && ground(further, level, lower) && level - low > kDrop * 0.5f && level - lower > kDrop && d + 25.0f * std::fabs(angle - first) < best) {
          const Vec stand = at + way * (d - kStep);
          best = d + 25.0f * std::fabs(angle - first);
          g_leap = {}, g_leap.from = {stand.x, stand.y, level + 1.0f}, g_leap.way = way, g_leap.at = std::max(now, 1u);
        }
        break;
      }
      if (z - level > 3.0f) break;  // a wall
      level = z;
    }
  }
  if (best < 1e8f) REXLOG_INFO("[online] {} leads them over the edge at {:.0f} {:.0f} {:.0f}, {:.0f} m over what they came for and {:.0f} m from it", bot.name, g_leap.from.x, g_leap.from.y, g_leap.from.z, at.z - to.z, Distance2D(at, to));
}

// The player took the short way down: the same for them. True while they are at it.
bool LeapsAfter(const Mission& m, uint32_t player, bool along, uint32_t now) {
  const Game& g = m.g;
  Bot& bot = g_match.bots[player - 1];
  if (!g_leap.at || g_leap.followed[player]) return false;
  const Vec at = g.Coords(bot.ped);
  Vec to = g_you.at;
  const bool low = Below(m, player, at, along, to);
  const uint32_t in = SitsIn(g, bot.ped);
  const float over = Height(g, bot.ped);
  if (Jumps(player) || (g_leap.runs_at[player] && !in && over > 6.0f && at.z < g_leap.from.z + 2.0f)) {
    const bool wet = Swims(g, bot.ped);
    if (wet || JumpTo(m, player, to, now)) {
      ForgetJump(player);
      g_leap.followed[player] = true, bot.doing = Doing::kNothing;
      REXLOG_INFO("[online] {} is down after the leap{}, {:.0f} m from there", bot.name, wet ? ", in the water" : "", Distance2D(at, to));
    }
    return true;
  }
  if (!low || (in && Flies(g, in)) || at.z - to.z < 60.0f || g_leap.from.z - at.z > 80.0f || Distance2D(at, g_leap.from) > 3000.0f || now - g_leap.at > 600000) return false;
  if (Distance2D(at, g_leap.from) > 12.0f) {
    if (in && !AtTheControls(g, bot, in)) return false;  // is taken along
    if (in) AtTheWheelOf(g, bot, in);
    if (!g_leap.goes_at[player]) g_leap.goes_at[player] = std::max(now, 1u);
    if (!in && now - g_leap.goes_at[player] > 24000 && bot.no_way_at && now - bot.no_way_at < 20000 && Distance(bot.no_way_to, g_leap.from) < 4.0f) {
      g_leap.followed[player] = g_leap.vain[player] = true;
      REXLOG_INFO("[online] {} finds no way to that edge, {:.0f} m from it, and looks for another", bot.name, Distance(at, g_leap.from));
      return false;
    }
    g.Call(kRemovePedFromGroup, {bot.ped});
    GoTo(m, player, g_leap.from, now);
    return true;
  }
  if (in) {
    Climb(g, bot, now);
    return true;
  }
  const uint32_t since = g_leap.runs_at[player] ? now - g_leap.runs_at[player] : 0;
  if (since > 14000) {
    const Vec out = g_leap.from + g_leap.way * 9.0f;
    g.Call(kClearPedTasksImmediately, {bot.ped});
    g.Call(kSetEntityCoordsNoOffset, {bot.ped, F(out.x), F(out.y), F(g_leap.from.z + 0.5f), 0, 0, 0});
    g_leap.runs_at[player] = now;
    REXLOG_WARN("[online] {} HELPED over the edge", bot.name);
    return true;
  }
  if (!since || (since > 5000 && now - bot.tasked_at > 4000)) {  // a run, one after the other
    if (!since && now % (2000 * uint32_t(g_match.bots.size())) / 2000 != player - 1) {
      Stand(g, bot, now);
      return true;
    }
    if (!since) g_leap.runs_at[player] = now;
    g.Call(kGiveWeaponToPed, {bot.ped, kParachute, 1, 0, 0});
    g.Call(kRemovePedFromGroup, {bot.ped});
    if (Distance2D(at, g_leap.from) < 4.0f && since) g.Call(kSetEntityHeading, {bot.ped, F(HeadingOf(g_leap.way))}), g.Call(kTaskJump, {bot.ped, 0}), bot.tasked_at = now;
    else GoStraight(g, bot, g_leap.from + g_leap.way * 22.0f, 3.0f, now);
  }
  return true;
}

// The player leads through the water only while they are nearer to where the job goes on. Someone who swims after a bot
// is not followed in turn: the two would go round each other for ever.
bool PlayerSwimsAhead(const Mission& m, uint32_t player) {
  constexpr float kAhead = 8.0f;
  const Vec at = m.g.Coords(g_match.bots[player - 1].ped);
  const Thing* goal = nullptr;
  for (const Thing& t : g_things[size_t(g_match.side[player])])
    if (t.what == Class::kPlace && (t.kind == kGet || t.kind == kHold) && (!goal || Distance(t.at, at) < Distance(goal->at, at))) goal = &t;
  return !goal || Distance(g_you.at, goal->at) + kAhead < Distance(at, goal->at);
}

// Along the way the player has swum, each a little behind the other.
bool SwimsAfter(const Mission& m, uint32_t player, uint32_t now) {
  const Game& g = m.g;
  Bot& bot = g_match.bots[player - 1];
  size_t& next = g_trail.next[player];
  if (g_trail.way.size() < 3 || SitsIn(g, bot.ped)) return false;
  const Vec at = g.Coords(bot.ped);
  const size_t behind = g_trail.wet ? 1 + player : 0, last = g_trail.way.size() > 1 + behind ? g_trail.way.size() - 1 - behind : 0;
  if (!g_trail.joined[player]) {
    if (!g_trail.wet && g_trail.left_at[player] && now - g_trail.left_at[player] < 40000) return false;
    // Where they are nearest to it, if that is not at the end already.
    size_t nearest = 0;
    for (size_t i = 0; i < g_trail.way.size(); i++)
      if (Distance(g_trail.way[i], at) < Distance(g_trail.way[nearest], at)) nearest = i;
    if (!g_trail.wet && (nearest + 2 >= g_trail.way.size() || Distance(at, g_you.at) < 12.0f)) return false;
    if (Distance(g_trail.way[nearest], at) > 6.0f) {
      nearest = 0;
      if (Distance(g_trail.way[0], at) > 250.0f) return false;
      if (Distance(g_trail.way[0], at) > 5.0f) {  // to the edge on foot
        if (Swims(g, bot.ped)) {
          if (now - bot.tasked_at > 4000 || bot.doing != Doing::kElsewhere) GoStraight(g, bot, g_trail.way[0], 2.0f, now);
        } else {
          GoTo(m, player, g_trail.way[0], now);
        }
        return true;
      }
    }
    next = nearest, g_trail.joined[player] = true, g_trail.on_at[player] = now, bot.doing = Doing::kNothing;
    ForTheWater(g, bot);
    REXLOG_INFO("[online] {} swims after the player, from {} of {}", bot.name, nearest, g_trail.way.size());
  }
  bool on = false;
  while (next < last && Distance(at, g_trail.way[next]) < 2.8f) next++, on = true;
  if (on) g_trail.on_at[player] = now;
  if (next >= last && (on || Distance(at, g_trail.way[last]) < 3.5f)) {
    if (!g_trail.wet) {  // out of it with the player
      g_trail.joined[player] = false, g_trail.left_at[player] = std::max(now, 1u);
      if (g_trail.way.size() - 1 == last) g_trail.next[player] = 0;
      return false;
    }
    if (now - bot.tasked_at > 4000) GoStraight(g, bot, g_trail.way[last], 1.0f, now);
    return true;
  }
  const Vec& to = g_trail.way[std::min(next, last)];
  if (next < last && now - g_trail.on_at[player] > 30000) {
    g.Call(kSetEntityCoordsNoOffset, {bot.ped, F(to.x), F(to.y), F(to.z), 0, 0, 0});
    g_trail.on_at[player] = now, bot.doing = Doing::kNothing;
    REXLOG_WARN("[online] {} HELPED along the way through the water, {} of {}", bot.name, next, last);
  }
  if (on || bot.doing != Doing::kElsewhere || now - bot.tasked_at > 5000) GoStraight(g, bot, to, 2.0f, now);
  return true;
}

// Nobody swims ahead of them. What is open under water is felt out with probes, some forty metres at
// a time, always on towards where they have to be, and rather not where they have been already.
struct Cell {
  Vec at;
  float cost = 0;
  int from = -1;
};
struct Search {
  Vec goal, start;
  bool on = false;
  std::vector<Cell> cells;
  std::vector<std::pair<float, int>> open;  // a heap, the least first
  std::unordered_set<uint64_t> seen;
  std::vector<Vec> way, been;
  std::vector<std::pair<Vec, Vec>> shut;  // from here to there a body does not get through, whatever the lines say
  Vec stood{};
  size_t next = 0;
  float step = 3.0f;  // smaller ones where these find no way: doors, narrow tunnels
  bool known = false;  // the game knows of water around the start: the way keeps to that
  uint32_t since = 0, on_at = 0, said_at = 0, moved_at = 0;
};
std::array<Search, kMaxPlayers> g_searches;

constexpr Vec kOffTheGround{0, 0, 1.0f};  // places lie on the bottom, where a probe would end in it

bool OpenWater(const Game& g, const Vec& from, const Vec& to, uint32_t ignore) {
  // As wide and as high as a body: a single line slips between bars.
  const float flat = Distance2D(from, to);
  const Vec side = flat > 0.1f ? Vec{(from.y - to.y) / flat * 0.35f, (to.x - from.x) / flat * 0.35f, 0} : Vec{0.35f, 0, 0};
  for (const Vec& off : {Vec{0, 0, -0.4f}, Vec{0, 0, 0.5f}, side, side * -1.0f}) {
    const uint32_t test = g.Call(0x82D14B88 /* START_EXPENSIVE_SYNCHRONOUS_SHAPE_TEST_LOS_PROBE */,
                                 {F(from.x + off.x), F(from.y + off.y), F(from.z + off.z), F(to.x + off.x), F(to.y + off.y), F(to.z + off.z), 1 | 16 /* the map, objects */, ignore, 7});
    const uint32_t answer = g.Scratch();
    wr(g.base, answer, 0);
    g.Call(0x82D14D50 /* GET_SHAPE_TEST_RESULT */, {test, answer, answer + 16, answer + 32, answer + 48});
    if (rd(g.base, answer)) return false;
  }
  return true;
}

// Does the game itself have water there? Under land, too: a flooded tunnel is on its map, the dry foot of a shaft is not.
bool KnownWater(const Game& g, const Vec& at) {
  return g.Call(kGetWaterHeight, {F(at.x), F(at.y), F(std::max(at.z, 0.0f) + 20.0f), g.Scratch()}) && AsFloat(rd(g.base, g.Scratch())) > at.z;
}

bool KnownWaterNear(const Game& g, const Vec& at) {
  bool known = KnownWater(g, at);
  for (int i = 0; i < 16 && !known; i++) known = KnownWater(g, at + Vec{0, i < 8 ? 9.0f : 18.0f, 0}.Turned(0.7854f * float(i)));
  return known;
}

void SearchFrom(const Game& g, Search& s, const Vec& at) {
  s.start = at, s.cells = {Cell{at}}, s.open = {{0.0f, 0}}, s.seen = {0}, s.way.clear(), s.next = 0;
  s.known = KnownWaterNear(g, at);
}

void WayTo(Search& s, int cell, uint32_t now) {
  for (int c = cell; c >= 0; c = s.cells[size_t(c)].from) s.way.push_back(s.cells[size_t(c)].at);
  std::reverse(s.way.begin(), s.way.end());
  s.next = 0, s.on_at = s.moved_at = now;
  if (Testing())
    for (size_t i = 0; i < std::min<size_t>(s.way.size(), 40); i += 4) REXLOG_INFO("[online]   way {}: {:.1f} {:.1f} {:.1f}", i, s.way[i].x, s.way[i].y, s.way[i].z);
}

// A few steps of the search each frame. True when there is a way.
bool FeelsOut(const Game& g, const Bot& bot, Search& s, float surface, float radius, uint32_t now) {
  constexpr float kPiece = 42.0f;
  const float step = s.step;
  const auto later = std::greater<std::pair<float, int>>();
  for (int steps = 0; steps < 3 && !s.open.empty(); steps++) {
    std::pop_heap(s.open.begin(), s.open.end(), later);
    const int number = s.open.back().second;
    s.open.pop_back();
    const Cell cell = s.cells[size_t(number)];
    const float left = Distance(cell.at, s.goal);
    if (left < std::max(2.0f, radius * 0.5f) || Distance(cell.at, s.start) > kPiece || s.cells.size() > (step > 2.0f ? 5000 : 12000)) {
      WayTo(s, number, now);
      return true;
    }
    if (left < 30.0f && s.goal.z < surface && OpenWater(g, cell.at, s.goal + kOffTheGround, bot.ped)) {
      WayTo(s, number, now);
      s.way.push_back(s.goal);
      return true;
    }
    // It lies on land: as far as the surface below it, with a free view of it.
    if (s.goal.z > surface + 1.0f && cell.at.z > surface - 1.5f && Distance2D(cell.at, s.goal) < 38.0f && LineFree(g, Vec{cell.at.x, cell.at.y, surface + 1.0f}, s.goal + kOffTheGround, bot.ped)) {
      WayTo(s, number, now);
      return true;
    }
    for (int x = -1; x <= 1; x++)
      for (int y = -1; y <= 1; y++)
        for (int z = -1; z <= 1; z++) {
          const int turns = std::abs(x) + std::abs(y) + std::abs(z);
          if (turns < 1 || turns > 2) continue;
          Vec to = cell.at + Vec{step * float(x), step * float(y), step * float(z)};
          if (to.z > surface - 0.7f) to.z = surface - 0.7f;
          const auto part = [step](float d) { return uint64_t(uint16_t(int16_t(std::lround(d / step)))); };
          const uint64_t key = part(to.x - s.start.x) << 32 | part(to.y - s.start.y) << 16 | part(to.z - s.start.z);
          if (s.seen.count(key) || !OpenWater(g, cell.at, to, bot.ped)) continue;
          s.seen.insert(key);
          float cost = cell.cost + Distance(cell.at, to) * (s.known && !KnownWater(g, to) ? 4.0f : 1.0f);
          // Once, however often they came by: or a way they were called back from twice looks worse than none.
          if (std::any_of(s.been.begin(), s.been.end(), [&](const Vec& b) { return Distance(b, to) < 4.0f; })) cost += 6.0f;
          for (const auto& [here, there] : s.shut)
            if (Distance(here, cell.at) < 1.6f && Distance(there, to) < step * 0.6f) cost += 18.0f;
          s.cells.push_back({to, cost, number});
          s.open.push_back({cost + 1.3f * Distance(to, s.goal), int(s.cells.size()) - 1});
          std::push_heap(s.open.begin(), s.open.end(), later);
        }
  }
  return false;
}

// Water at the bottom of a shaft beside the floor they stand on, with the way on down there: over its edge.
struct Shaft {
  Vec goal, deck, beyond;
  bool found = false;
  uint32_t looked_at = 0, near_since = 0, tried_at = 0, walks_since = 0;
};
std::array<Shaft, kMaxPlayers> g_shafts;

bool FindShaft(const Game& g, const Vec& at, uint32_t ped, Shaft& s) {
  const Vec eyes{0, 0, 0.4f};
  float best = 1e9f;
  for (int i = 0; i < 24; i++) {
    const Vec way = Vec{0, 1, 0}.Turned(float(i) * 0.2618f);
    Vec last = at;
    for (float d = 1.0f; d < std::min(best, 18.0f); d += 1.0f) {
      const Vec here = at + way * d;
      if (!LineFree(g, last + eyes, here + eyes, ped)) break;
      if (!g.Call(kGetGroundZ, {F(here.x), F(here.y), F(at.z + 0.3f), g.Scratch()}) || AsFloat(rd(g.base, g.Scratch())) < at.z - 5.0f) {
        const Vec beyond = here + way * 0.8f;
        if (OpenWater(g, beyond, s.goal + kOffTheGround, ped)) best = d, s.deck = last, s.beyond = beyond;
        break;
      }
      last = here;
    }
  }
  return best < 1e8f;
}

// True while they are on the way to such an edge, or going over it.
bool IntoShaft(const Mission& m, uint32_t player, const Vec& goal, uint32_t now) {
  constexpr uint32_t kTaskClimb = 0x82D30118, kIsPedFalling = 0x82D0CBC8, kIsPedClimbing = 0x82D0CC48;
  const Game& g = m.g;
  Bot& bot = g_match.bots[player - 1];
  Shaft& s = g_shafts[player];
  const Vec at = g.Coords(bot.ped);
  if (Distance(s.goal, goal) > 1.0f) s = {}, s.goal = goal;
  if (g.Call(kIsPedFalling, {bot.ped}) || g.Call(kIsPedClimbing, {bot.ped})) return true;
  if (s.found && Distance2D(at, s.deck) > 25.0f) s.found = false, s.near_since = s.walks_since = 0;  // something has come between
  if (!s.found) {
    if (LiftBetween(m, at, goal)) return Reach(m, player, goal, 2.0f, now), true;
    if (!s.looked_at || now - s.looked_at > 2500) {
      s.looked_at = std::max(now, 1u);
      if (FindShaft(g, at, bot.ped, s)) {
        s.found = true, s.near_since = s.tried_at = 0, s.walks_since = now, bot.doing = Doing::kNothing;
        REXLOG_INFO("[online] {} goes to the edge at {:.0f} {:.0f} {:.0f}, the water below leads on", bot.name, s.deck.x, s.deck.y, s.deck.z);
      }
    }
    if (!s.found) {  // nearer to it on this floor
      Vec near;
      if (!SafePlace(g, {goal.x, goal.y, at.z}, near) || std::fabs(near.z - at.z) > 3.0f || Distance2D(near, goal) > 30.0f || Distance2D(near, at) < 2.0f) return false;
      Reach(m, player, near, 1.5f, now);
      return true;
    }
  }
  if (!s.near_since && Distance2D(at, s.deck) > 1.3f && now - s.walks_since < 9000) return WalkTo(g, bot, s.deck, now), true;
  if (!s.near_since) s.near_since = std::max(now, 1u), bot.doing = Doing::kNothing;
  if (now - s.near_since > 14000) {
    g.Call(kClearPedTasksImmediately, {bot.ped});
    g.Call(kSetEntityCoordsNoOffset, {bot.ped, F(s.beyond.x), F(s.beyond.y), F(at.z + 0.3f), 0, 0, 0});
    s.near_since = now;
    REXLOG_WARN("[online] {} HELPED over the edge above the water", bot.name);
  } else if (!s.tried_at || now - s.tried_at > 3000) {  // on over it, and when there is a rail, over that
    s.tried_at = std::max(now, 1u);
    g.Call(kSetEntityHeading, {bot.ped, F(HeadingOf(s.beyond - at))});
    if ((now - s.near_since) / 3000 % 2) g.Call(kTaskClimb, {bot.ped, 1}), bot.doing = Doing::kElsewhere, bot.tasked_at = now;
    else GoStraight(g, bot, s.beyond + (s.beyond - at), 2.0f, now);
  }
  return true;
}

bool UnderLand(const Game& g, const Vec& at) {
  return at.z < 0.0f && g.Call(kGetGroundZ, {F(at.x), F(at.y), F(300.0f), g.Scratch()}) && AsFloat(rd(g.base, g.Scratch())) > 3.0f;
}

// Where the last of them who swam under land was going: the way out for whoever is still down there when the job has gone on.
Thing g_way_out{};

bool Dives(const Mission& m, uint32_t player, uint32_t now, const Thing* instead = nullptr) {
  const Game& g = m.g;
  Bot& bot = g_match.bots[player - 1];
  Search& s = g_searches[player];
  const Vec at = g.Coords(bot.ped);
  const Thing* goal = nullptr;
  // A place under water may only show the way: where they have been, they do not wait while there is another.
  static std::array<std::pair<uint32_t, uint32_t>, kMaxPlayers> s_been{};  // the rule, and a bit for each place
  auto& [rule, been] = s_been[player];
  if (const uint32_t is = m.Rule(g_match.side[player]) + 1; rule != is) rule = is, been = 0;
  for (const bool again : {false, true}) {
    for (const Thing& t : g_things[size_t(g_match.side[player])])
      if (t.what == Class::kPlace && (t.kind == kGet || t.kind == kHold) && (again || !(been >> (t.which % 32) & 1)) && (!goal || Distance(t.at, at) < Distance(goal->at, at))) goal = &t;
    if (goal) break;
  }
  if (!goal) goal = instead;
  // The job looks at one place after the other: they stay until it has seen them there.
  constexpr uint32_t kStays = 6000;
  static std::array<uint32_t, kMaxPlayers> s_there{};
  // Water carries them about: only who has really gone away begins to count again.
  const float off = goal ? Distance(at, goal->at) : 0.0f, close = goal ? std::max(2.5f, goal->radius * 0.7f) : 0.0f;
  if (!goal || goal->at.z > -1.0f || off > close + 4.0f) s_there[player] = 0;
  else if (!s_there[player]) s_there[player] = off > close ? 0 : std::max(now, 1u);
  else if (now - s_there[player] > kStays) been |= 1u << (goal->which % 32);
  const bool wet = Swims(g, bot.ped);
  if (wet && s_there[player] && off < close && !(been >> (goal->which % 32) & 1)) {  // no other errand calls them away meanwhile
    if (bot.doing != Doing::kNothing) g.Call(kClearPedTasks, {bot.ped}), bot.doing = Doing::kNothing;
    s = {};
    // It counts as the player's part while they are the nearest to it; but whoever is there first has done it.
    const int team = g_match.side[player];
    if (now - s_there[player] > 1500 && off < goal->radius && goal->kind == kGet && !AllOfThem(m, team, *goal) && Done(m, player, kPlace, goal->which, now)) been |= 1u << (goal->which % 32);
    return true;
  }
  // Not WaterAt: a tunnel has ground above it. Where the game knows of no water, the sea counts.
  float surface = 0;
  const bool known = goal && g.Call(kGetWaterHeight, {F(goal->at.x), F(goal->at.y), F(std::max(goal->at.z, 0.0f) + 20.0f), g.Scratch()});
  if (known) surface = AsFloat(rd(g.base, g.Scratch()));
  const bool sunk = goal && goal->at.z < surface - 1.0f;
  // On dry land it is a way to walk, as far as the edge; and once they are there, whoever sent them sees it.
  const bool edge = sunk && Distance2D(at, goal->at) < 45.0f && ((known && std::fabs(at.z - goal->at.z) < 10.0f) || OpenWater(g, at, goal->at + kOffTheGround, bot.ped));
  // On land or a deck, and they are up at the surface beside it: no water leads any farther.
  float above = 0;
  if (!wet || !g.Call(kGetWaterHeight, {F(at.x), F(at.y), F(std::max(at.z, 0.0f) + 20.0f), g.Scratch()})) above = 0;
  else above = AsFloat(rd(g.base, g.Scratch()));
  above = std::max(above, at.z + 0.7f);  // a basin inside a building lies higher than the sea
  const bool on_deck = goal && wet && goal->at.z > above + 1.0f && at.z > above - 2.5f && Distance2D(at, goal->at) < 40.0f;
  if (sunk && !wet && !edge && at.z > goal->at.z + 8.0f && Distance2D(at, goal->at) < 170.0f && !(been >> (goal->which % 32) & 1)) {
    ForTheWater(g, bot);
    if (IntoShaft(m, player, goal->at, now)) return true;
  }
  // At the foot of a flooded shaft, below the sea and not in it: on foot to where the water begins.
  const bool foot = goal && !wet && !edge && at.z < -3.0f && !SitsIn(g, bot.ped) && Distance(at, goal->at) > 25.0f && (s.on || KnownWaterNear(g, at));
  if (!goal || (!wet && !edge && !foot) || on_deck || Distance(at, goal->at) < std::max(1.5f, goal->radius * 0.5f)) {
    s = {};
    return false;
  }
  // A long way over the sea nobody swims: in a boat that lies near, and without one by land.
  if (wet && goal->at.z > -2.0f && Distance2D(at, goal->at) > 150.0f) {
    if (CrossesWater(m, player, goal->at, now)) return true;
    if (Distance2D(at, goal->at) > 900.0f) return s = {}, false;
  }
  if (!s.on || Distance(s.goal, goal->at) > 1.0f) {
    s = {}, s.on = true, s.goal = goal->at, s.since = s.said_at = now;
    ForTheWater(g, bot);
    bot.doing = Doing::kNothing;
    if (goal->at.z > -3.0f && UnderLand(g, at)) g_way_out = *goal;
    REXLOG_INFO("[online] {} looks for a way through the water to place {}, {:.0f} m", bot.name, goal->which, Distance(at, goal->at));
  }
  if (now - s.said_at > 60000) {
    s.said_at = now;
    REXLOG_WARN("[online] {} has been in the water for {} s, at {:.0f} {:.0f} {:.0f}, {:.0f} m from place {}", bot.name, (now - s.since) / 1000, at.x, at.y, at.z, Distance(at, goal->at), goal->which);
  }
  if (!wet && !foot) {  // in from the edge
    if (bot.doing != Doing::kElsewhere || now - bot.tasked_at > 4000) GoStraight(g, bot, goal->at, 2.0f, now);
    return true;
  }
  surface = above;
  if (s.way.empty()) {
    if (s.cells.empty()) SearchFrom(g, s, at);
    if (FeelsOut(g, bot, s, surface, goal->radius, now)) {
      REXLOG_INFO("[online] {} has a way through the water, {} steps after {} looks", bot.name, s.way.size(), s.cells.size());
    } else if (s.open.empty() && s.step > 1.1f) {
      s.step = s.step > 2.0f ? 1.5f : 1.0f;
      s.cells.clear();
    } else if (s.open.empty()) {
      // Shut in, or a wall that was not there before: from the beginning, with what is known by then.
      if (now - bot.tasked_at > 5000) {
        REXLOG_WARN("[online] SKIPPED: {} finds no way on in the water at {:.0f} {:.0f} {:.0f}", bot.name, at.x, at.y, at.z);
        s.cells.clear(), s.been.clear(), s.shut.clear(), s.step = 3.0f;
        bot.tasked_at = now;
      }
    }
    return true;
  }
  bool on = false;
  const auto passed = [&](const Vec& to) { return (foot ? std::fabs(at.z - to.z) < 5.0f ? Distance2D(at, to) : 1e9f : Distance(at, to)) < std::clamp(s.step * 0.9f, 1.2f, 2.3f); };
  // They cut corners: whichever of the next few they come by, those before it are done.
  for (size_t i = s.next; i < std::min(s.next + (wet ? 5 : 1), s.way.size()); i++) {
    if (!passed(s.way[i])) continue;
    for (; s.next <= i; s.next++)
      if (s.next % 3 == 0) s.been.push_back(s.way[s.next]);
    on = true;
  }
  if (on) s.on_at = now;
  if (on || Distance(at, s.stood) > 0.8f) s.stood = at, s.moved_at = now;
  if (s.next >= s.way.size() || now - s.on_at > 12000 || now - s.moved_at > 4000) {
    if (s.next < s.way.size()) {  // does not get through there
      s.shut.push_back({at, s.way[s.next]});
      REXLOG_INFO("[online] {} does not get from {:.1f} {:.1f} {:.1f} to {:.1f} {:.1f} {:.1f}", bot.name, at.x, at.y, at.z, s.way[s.next].x, s.way[s.next].y, s.way[s.next].z);
    }
    s.way.clear(), s.cells.clear(), s.step = 3.0f, bot.doing = Doing::kNothing;
    return true;
  }
  if (on || bot.doing != Doing::kElsewhere || now - bot.tasked_at > 5000) {
    // Towards the farthest of them in a clear line: right below or right beside them they would only tread water.
    size_t aim = s.next;
    if (wet)
      for (size_t i = std::min(s.next + 4, s.way.size() - 1); i > s.next && aim == s.next; i--)
        if (OpenWater(g, at, s.way[i], bot.ped)) aim = i;
    GoStraight(g, bot, s.way[aim], 2.0f, now);
  }
  if (wet && now - s.moved_at > 1200) {  // a few strokes straight up or down, which that order does not make
    const Vec to = s.way[s.next] - at;
    const Vec stroke = to * (1.4f / std::max(0.5f, Distance(s.way[s.next], at)));
    g.Call(kSetEntityVelocity, {bot.ped, F(stroke.x), F(stroke.y), F(stroke.z)});
  }
  return true;
}

}  // namespace

// The place on the water that is nearest to someone on the shore, on the line to the boat.
Vec Landing(const Game& g, const Vec& shore, const Vec& boat) {
  const float away = Distance2D(shore, boat);
  for (float d = 0; d < away; d += 4.0f) {
    Vec at = shore + (boat - shore) * (d / std::max(1.0f, away));
    if (float surface; WaterAt(g, at, surface)) return {at.x, at.y, surface};
  }
  return boat;
}

namespace {

// At the wheel of a bike, a jet ski or a boat of their own: along with the player.
bool RidesAlong(const Mission& m, uint32_t player, uint32_t vehicle, uint32_t now) {
  const Game& g = m.g;
  Bot& bot = g_match.bots[player - 1];
  const uint32_t model = g.Call(kGetEntityModel, {vehicle});
  const bool boat = g.Call(kIsThisModelABoat, {model}) != 0;
  if (vehicle == g_you.vehicle || InOwnCar(g, player) || (!boat && !g.Call(kIsThisModelABike, {model}))) return false;
  const Vec at = g.Coords(vehicle);
  const float away = Distance(at, g_you.at);
  if (!boat && !g_you.vehicle && away < 35.0f) return false;  // on foot from here, as the player
  AtTheWheelOf(g, bot, vehicle);
  if (!boat) {
    if (away > 170.0f || !g_you.by_road) {
      GoTo(m, player, g_you.at, now);
    } else if (!g_you.moves && away < 14.0f + 4.0f * float(player)) {
      Halt(g, bot, now);
    } else if (bot.doing != Doing::kGoing || now - bot.tasked_at > 5000) {
      g.Call(kSetDriverAbility, {bot.ped, F(1.0f)});
      g.Call(kTaskVehicleEscort, {bot.ped, vehicle, g_you.vehicle, kNone, F(50.0f), 786468, F(8.0f + 5.0f * float(player)), 20, F(40.0f)});
      bot.doing = Doing::kGoing, bot.tasked_at = now;
    }
    return true;
  }
  const bool ashore = !g_you.boat && !g_you.swims && !g_you.vehicle;
  Vec to = g_you.at;
  if (ashore) {
    if (PlayerIdles(now, 15000) && GoesAlong(m, player, now)) return true;
    to = Landing(g, g_you.at, at);
    if (Distance2D(at, to) < 14.0f || (Distance2D(at, to) < 30.0f && Speed(g, vehicle) < 1.0f && bot.doing == Doing::kElsewhere && now - bot.tasked_at > 4000) || bot.doing == Doing::kStopping) {
      if (Speed(g, vehicle) > 5.0f && bot.doing != Doing::kStopping) Halt(g, bot, now);
      else Climb(g, bot, now);
      return true;
    }
  } else {
    // The player stays where they are, and a mate has something to do out there: with that one.
    if (PlayerIdles(now, 15000) && GoesAlong(m, player, now)) return true;
    if (!g_you.moves && away < 28.0f) {
      Halt(g, bot, now);
      return true;
    }
    // Each at a place of their own beside the wake.
    const Vec way = (g_you.at - at) * (1.0f / std::max(1.0f, away));
    const float side = player % 2 ? 14.0f : -14.0f, back = 8.0f + 8.0f * float(player / 2);
    const Vec beside = g_you.at - way * back + Vec{-way.y * side, way.x * side, 0};
    if (float surface; WaterAt(g, beside, surface)) to = {beside.x, beside.y, surface};
  }
  // Aground, or against something: back a little.
  if (int32_t(now - bot.backing_until) < 0) return true;
  if (bot.doing == Doing::kElsewhere && now - bot.looked_at > 6000) {
    const bool stuck = Distance2D(at, bot.was_at) < 3.0f && now - bot.looked_at < 12000 && away > 40.0f;
    bot.looked_at = now, bot.was_at = at;
    if (stuck) {
      g.Call(kTaskVehicleTempAction, {bot.ped, vehicle, 28 /* back */, 2500});
      bot.backing_until = now + 2500, bot.doing = Doing::kNothing;
      return true;
    }
  }
  if (bot.doing == Doing::kElsewhere && now - bot.tasked_at < 2500) return true;
  const float speed = away > 60.0f ? 38.0f : ashore ? 14.0f : 24.0f;
  constexpr uint32_t kSetBoatAnchor = 0x82D4EA48;
  g.Call(kSetBoatAnchor, {vehicle, 0});
  g.Call(kTaskBoatMission, {bot.ped, vehicle, 0, 0, F(to.x), F(to.y), F(to.z), 4, F(speed), 786469, F(8.0f), 1071});
  bot.doing = Doing::kElsewhere, bot.tasked_at = now;
  return true;
}

// In the water beside a shore the player stands on.
bool ComesAshore(const Mission& m, uint32_t player, uint32_t now) {
  const Game& g = m.g;
  Bot& bot = g_match.bots[player - 1];
  if (g_you.vehicle || g_you.swims || g_you.dead || !Swims(g, bot.ped)) return false;
  const float away = Distance(g.Coords(bot.ped), g_you.at);
  if (away < 6.0f || away > 300.0f || std::fabs(g_you.at.z - g.Coords(bot.ped).z) > 25.0f) return false;
  if (bot.doing != Doing::kElsewhere || now - bot.tasked_at > 4000) {
    g.Call(kRemovePedFromGroup, {bot.ped});
    GoStraight(g, bot, g_you.stood, 2.0f, now);
  }
  return true;
}

// Down from a pier to a boat beside it: the deck next to the water, and the water before it.
struct Edge {
  uint32_t boat = 0, since = 0, near_since = 0, tried_at = 0, looked_at = 0, seen_at = 0;
  Vec deck, water;
  bool found = false;
};
std::array<Edge, kMaxPlayers> g_edges;

bool FindEdge(const Game& g, const Vec& at, const Vec& boat, Edge& e) {
  constexpr float kStep = 1.5f;
  float best = 1e9f;
  for (int i = 0; i < 16; i++) {
    const Vec way = Vec{0, 1, 0}.Turned(float(i) * 0.3927f);
    bool before = false, known = false;
    for (float d = 0; d < 42.0f; d += kStep) {
      const Vec here = boat + way * d;
      const bool deck = g.Call(kGetGroundZ, {F(here.x), F(here.y), F(at.z + 1.2f), g.Scratch()}) && std::fabs(AsFloat(rd(g.base, g.Scratch())) - at.z + 1.0f) < 2.0f;
      if (known && deck != before) {
        const Vec stand = here + way * (deck ? 0.4f : -kStep - 0.4f), wet = here + way * (deck ? -2.6f : 1.1f);  // the deck is further out, or further in
        const float cost = Distance2D(stand, at) + 0.8f * Distance2D(wet, boat);
        if (float surface; cost < best && WaterAt(g, wet, surface) && surface < at.z - 2.5f) best = cost, e.deck = {stand.x, stand.y, at.z}, e.water = {wet.x, wet.y, surface};
      }
      before = deck, known = true;
    }
  }
  return best < 1e8f;
}

}  // namespace

// The way over the water from one place to another, round the land that lies between: legs over the
// cells of the height map, which knows the whole coast and has 0 for the open sea.
std::vector<Vec> ByWater(const Game& g, const Vec& from, const Vec& to) {
  constexpr uint32_t kGetApproxHeightForPoint = 0x82CE5630;
  constexpr float kMargin = 700.0f;
  constexpr int kMost = 96;
  const float west = std::min(from.x, to.x) - kMargin, south = std::min(from.y, to.y) - kMargin;
  const float wide = std::fabs(from.x - to.x) + 2 * kMargin, deep = std::fabs(from.y - to.y) + 2 * kMargin;
  const float cell = std::max(50.0f, std::max(wide, deep) / float(kMost));
  const int nx = std::min(kMost, int(wide / cell) + 1), ny = std::min(kMost, int(deep / cell) + 1);
  const auto At = [&](int i) { return Vec{west + (float(i % nx) + 0.5f) * cell, south + (float(i / nx) + 0.5f) * cell, 0}; };
  const auto CellOf = [&](const Vec& v) { return std::clamp(int((v.y - south) / cell), 0, ny - 1) * nx + std::clamp(int((v.x - west) / cell), 0, nx - 1); };
  const float level = g.Call(kGetWaterHeight, {F(from.x), F(from.y), F(std::max(from.z, 0.0f) + 20.0f), g.Scratch()}) ? AsFloat(rd(g.base, g.Scratch())) : 0.0f;
  const bool lake = level > 4.0f;
  std::vector<uint8_t> land(size_t(nx * ny));
  for (int i = 0; i < nx * ny; ++i) {
    const Vec at = At(i);
    const float high = AsFloat(g.Call(kGetApproxHeightForPoint, {F(at.x), F(at.y)}));
    // A lake up in the country stands in that map with its own surface, and dry land may lie lower than it.
    land[size_t(i)] = lake ? high > level + 3.0f || !g.Call(kGetWaterHeight, {F(at.x), F(at.y), F(level + 20.0f), g.Scratch()}) : high > 1.0f;
  }
  // A line that touches no land but beside its two ends, which may well be a pier and a beach.
  const auto Clear = [&](const Vec& a, const Vec& b) {
    const float far = Distance2D(a, b);
    for (float d = 0; d < far; d += cell * 0.4f) {
      const Vec at = a + (b - a) * (d / far);
      if (land[size_t(CellOf(at))] && Distance2D(at, from) > cell * 1.5f && Distance2D(at, to) > cell * 1.5f) return false;
    }
    return true;
  };
  if (Clear(from, to)) return {to};
  std::vector<float> cost(land.size(), 1e9f);
  std::vector<int> before(land.size(), -1);
  using Next = std::pair<float, int>;
  std::priority_queue<Next, std::vector<Next>, std::greater<Next>> open;
  const int start = CellOf(from), goal = CellOf(to);
  cost[size_t(start)] = 0, open.push({0.0f, start});
  while (!open.empty()) {
    const auto [so_far, i] = open.top();
    open.pop();
    if (i == goal) break;
    if (so_far > cost[size_t(i)]) continue;
    for (int dy = -1; dy <= 1; ++dy) {
      for (int dx = -1; dx <= 1; ++dx) {
        const int x = i % nx + dx, y = i / nx + dy;
        if ((!dx && !dy) || x < 0 || y < 0 || x >= nx || y >= ny) continue;
        const int n = y * nx + x;
        bool beside = false;
        for (int k = 0; k < 9; ++k) {
          const int bx = x + k % 3 - 1, by = y + k / 3 - 1;
          if (bx >= 0 && by >= 0 && bx < nx && by < ny) beside |= land[size_t(by * nx + bx)] != 0;
        }
        const float c = so_far + (dx && dy ? 1.414f : 1.0f) * (land[size_t(n)] ? 25.0f : beside ? 2.0f : 1.0f);
        if (c < cost[size_t(n)]) cost[size_t(n)] = c, before[size_t(n)] = i, open.push({c, n});
      }
    }
  }
  std::vector<Vec> all{to}, way;
  for (int i = before[size_t(goal)]; i >= 0 && i != start; i = before[size_t(i)]) all.push_back(At(i));
  std::reverse(all.begin(), all.end());
  Vec at = from;
  for (size_t next = 0; next < all.size(); ++next) {
    while (next + 1 < all.size() && Clear(at, all[next + 1])) ++next;
    at = all[next], way.push_back(at);
  }
  return way;
}

// Out of a bay, a harbour or from a beach, where the cells above are far too coarse: over small ones that are looked at one
// by one, to the edge of what is near, towards `aim`. Nothing when the straight way is free, or when there is none.
std::vector<Vec> OutOfBay(const Game& g, const Vec& from, const Vec& aim) {
  constexpr float kCell = 6.0f;
  constexpr int kHalf = 22, kSide = 2 * kHalf + 1, kAll = kSide * kSide;
  const auto At = [&](int i) { return from + Vec{float(i % kSide - kHalf) * kCell, float(i / kSide - kHalf) * kCell, 0}; };
  std::vector<uint8_t> known(size_t(kAll), 0);  // 1 water, 2 none
  const int start = kHalf * kSide + kHalf;
  const auto Wet = [&](int i) {
    uint8_t& k = known[size_t(i)];
    float surface;
    if (!k) k = i == start || WaterAt(g, At(i), surface) ? 1 : 2;
    return k == 1;
  };
  const auto CellOf = [&](const Vec& v) {
    const int x = int(std::lround((v.x - from.x) / kCell)) + kHalf, y = int(std::lround((v.y - from.y) / kCell)) + kHalf;
    return x < 0 || y < 0 || x >= kSide || y >= kSide ? -1 : y * kSide + x;
  };
  const auto Free = [&](const Vec& a, const Vec& b) {
    const float far = Distance2D(a, b);
    for (float d = 0; d < far; d += kCell * 0.5f) {
      const int i = CellOf(a + (b - a) * (d / far));
      if (i < 0) return true;
      if (!Wet(i)) return false;
    }
    return true;
  };
  if (Free(from, aim)) return {};
  std::vector<float> cost(size_t(kAll), 1e9f);
  std::vector<int> before(size_t(kAll), -1);
  using Next = std::pair<float, int>;
  std::priority_queue<Next, std::vector<Next>, std::greater<Next>> open;
  const int goal = CellOf(aim);
  cost[size_t(start)] = 0, open.push({Distance2D(from, aim), start});
  int end = -1, nearest = start;
  while (!open.empty()) {
    const auto [guess, i] = open.top();
    open.pop();
    const float so_far = cost[size_t(i)];
    if (guess > so_far + Distance2D(At(i), aim) + 0.5f) continue;
    const int x = i % kSide, y = i / kSide;
    if (Distance2D(At(i), aim) < Distance2D(At(nearest), aim)) nearest = i;
    if (i == goal || (goal < 0 && (!x || !y || x == kSide - 1 || y == kSide - 1))) { end = i; break; }
    for (int dy = -1; dy <= 1; ++dy)
      for (int dx = -1; dx <= 1; ++dx) {
        const int nx = x + dx, ny = y + dy;
        if ((!dx && !dy) || nx < 0 || ny < 0 || nx >= kSide || ny >= kSide) continue;
        const int n = ny * kSide + nx;
        if (!Wet(n) || (dx && dy && (!Wet(y * kSide + nx) || !Wet(ny * kSide + x)))) continue;
        bool beside = false;
        for (int k = 0; k < 9 && !beside; ++k)
          if (const int bx = nx + k % 3 - 1, by = ny + k / 3 - 1; bx >= 0 && by >= 0 && bx < kSide && by < kSide) beside = !Wet(by * kSide + bx);
        const float c = so_far + kCell * (dx && dy ? 1.414f : 1.0f) * (beside ? 3.0f : 1.0f);
        if (c < cost[size_t(n)]) cost[size_t(n)] = c, before[size_t(n)] = i, open.push({c + Distance2D(At(n), aim), n});
      }
  }
  if (end < 0) end = nearest;  // it lies on the shore itself
  std::vector<Vec> all, way;
  for (int i = end; i >= 0 && i != start; i = before[size_t(i)]) all.push_back(At(i));
  std::reverse(all.begin(), all.end());
  Vec at = from;
  for (size_t next = 0; next < all.size(); ++next) {
    while (next + 1 < all.size() && next < 40 && Free(at, all[next + 1]) && Distance2D(at, all[next + 1]) < 60.0f) ++next;
    at = all[next], way.push_back(at);
  }
  return way;
}

// Is that on an island, or on a beach no road leads to? And where a boat from here comes nearest to it.
bool NoRoadTo(const Game& g, const Vec& to, const Vec& from, Vec& shore) {
  constexpr float kFromTheShore = 130.0f, kFromTheRoad = 110.0f;
  shore = Landing(g, to, from);
  if (Distance2D(shore, to) > kFromTheShore) return false;
  Vec road;
  return !RoadNear(g, to, road) || Distance2D(road, to) > kFromTheRoad;
}

struct Crossing {
  Vec to, swims_to, was;
  uint32_t looked_at = 0, boat = 0, seen_at = 0, swam_at = 0, moved_at = 0, climbs_at = 0;
  bool swims = false;
};
std::array<Crossing, kMaxPlayers> g_crossings;

// On foot, with water between them and a place no road leads to, or on an island themselves with everything else beyond the
// water: over it in a boat of the job that lies near, and when there is none, swimming. True while they are at it.
bool CrossesWater(const Mission& m, uint32_t player, const Vec& to, uint32_t now) {
  constexpr float kNear = 90.0f, kBoatAway = 160.0f, kFarthestSwim = 900.0f, kToTheEdge = 80.0f;
  constexpr uint32_t kDriver = kNone;
  static bool asked = false;  // the way to the boat is asked for here as well
  if (asked) return false;
  const Game& g = m.g;
  Bot& bot = g_match.bots[player - 1];
  Crossing& c = g_crossings[player];
  const Vec at = g.Coords(bot.ped);
  const float away = Distance2D(at, to);
  if (away < kNear) return false;
  const auto free_boat = [&](uint32_t vehicle) {
    if (!vehicle || !g.Exists(vehicle) || !g.Call(kIsThisModelABoat, {g.Call(kGetEntityModel, {vehicle})}) || !g.Call(kIsVehicleDriveable, {vehicle, 0}) || !g.Call(kIsVehicleSeatFree, {vehicle, kDriver})) return false;
    for (uint32_t p = 1; p <= g_match.bots.size(); p++)
      if (p != player && g_crossings[p].boat == vehicle && now - g_crossings[p].seen_at < 4000) return false;
    return Distance(g.Coords(vehicle), at) < kBoatAway;
  };
  if (!c.looked_at || now - c.looked_at > 5000 || Distance2D(c.to, to) > 60.0f) {
    const bool swam = c.swims && now - c.swam_at < 15000;
    c.looked_at = std::max(now, 1u), c.to = to, c.swims = false;
    const uint32_t had = c.boat;
    c.boat = 0;
    const auto mostly_wet = [&](const Vec& end) {
      const float whole = Distance2D(at, end), step = std::max(12.0f, whole / 80.0f);
      int wet = 0, all = 0;
      for (float d = step; d < whole; d += step, all++)
        if (float surface; WaterAt(g, at + (end - at) * (d / whole), surface)) wet++;
      return all && wet * 2 >= all;
    };
    Vec shore, road;
    const bool there = NoRoadTo(g, to, at, shore) && mostly_wet(to);
    const bool here = !there && away > 250.0f && NoRoadTo(g, at, to, shore) && RoadNear(g, at, road) && (Swims(g, bot.ped) || mostly_wet(road));
    if (!there && !here) return false;
    c.swims_to = here ? road : to;
    // With somebody to bring, one that has a place for them.
    const bool brings = g_errands[player].on && g_errands[player].carries && g_errands[player].thing.what == Class::kPerson;
    float least = 1e9f;
    for (uint32_t v = 0; v < 30; v++)
      if (const uint32_t vehicle = m.Vehicle(v); free_boat(vehicle))
        if (const float d = Distance(g.Coords(vehicle), at) - (vehicle == had ? 40.0f : 0.0f) + (brings && FreeSeats(g, vehicle) < 3 ? 100.0f : 0.0f); d < least) least = d, c.boat = vehicle;
    const float over = Distance2D(at, c.swims_to);
    c.swims = !c.boat && over < kFarthestSwim && (here || swam || Swims(g, bot.ped) || NoWayByCar(player, now) || (bot.no_way_at && now - bot.no_way_at < 60000 && Distance2D(bot.no_way_to, to) < 60.0f));
    const char* const why = here ? "no road leads away from here," : "no road leads there,";
    if (c.boat && c.boat != had) REXLOG_INFO("[online] {} takes a boat, {} {:.0f} m to {:.0f} {:.0f}", bot.name, why, away, to.x, to.y);
    if (c.swims && !swam) REXLOG_INFO("[online] {} swims, {} {:.0f} m to {:.0f} {:.0f}", bot.name, why, over, c.swims_to.x, c.swims_to.y);
  }
  if (c.boat) {
    c.seen_at = now;
    asked = true;
    Board(m, player, c.boat, kDriver, now);
    asked = false;
    return true;
  }
  if (!c.swims) return false;
  Vec into = c.swims_to;
  float surface = 0;
  if (!Swims(g, bot.ped)) {
    const Vec way = (into - at) * (1.0f / std::max(1.0f, Distance2D(at, into)));
    float d = 4.0f;
    while (d < kToTheEdge && !WaterAt(g, at + way * d, surface)) d += 4.0f;
    if (d >= kToTheEdge) return false;
    into = at + way * (d + 8.0f);
  } else if (!WaterAt(g, at, surface)) {
    surface = at.z;
  }
  // On a pier or behind a wall: over the rail, and when there is nothing to climb, a jump.
  if (Distance2D(at, c.was) > 1.5f || now - c.swam_at > 5000) c.was = at, c.moved_at = now;
  c.swam_at = std::max(now, 1u);
  if (int32_t(now - c.climbs_at) < 2600) return true;
  if (now - c.moved_at > 5000 && !Swims(g, bot.ped)) {
    constexpr uint32_t kTaskClimb = 0x82D30118;
    const bool climbs = (now / 3000) % 2 == 0;
    g.Call(kSetEntityHeading, {bot.ped, F(HeadingOf(into - at))});
    g.Call(climbs ? kTaskClimb : kTaskJump, {bot.ped, 1});
    if (now - c.moved_at < 8000) REXLOG_INFO("[online] {} climbs over what stands between them and the water, at {:.0f} {:.0f} {:.0f}", bot.name, at.x, at.y, at.z);
    c.climbs_at = now, bot.doing = Doing::kNothing;
    return true;
  }
  ForTheWater(g, bot);
  if (bot.doing != Doing::kElsewhere || now - bot.tasked_at > 4000) GoStraight(g, bot, {into.x, into.y, surface}, 3.0f, now);
  return true;
}

// Out on the water, swimming or in a boat, with somewhere to go: a few strokes when it is near, into the boat they came in
// when it is far, with that to the bank below the next road, and out. True while they are at it.
bool FromTheWater(const Mission& m, uint32_t player, const Vec& to, uint32_t now) {
  constexpr float kStrokes = 90.0f, kAtTheBank = 32.0f;
  constexpr uint32_t kStaysAshore = 120000, kDriver = kNone;
  struct Voyage {
    uint32_t boat = 0, planned_at = 0, moved_at = 0, ashore_at = 0, seen_at = 0;
    Vec bank, was, to;
    bool lands = false, close = false;  // at the shore of an island, not below a road; and that has been looked at from near
    float left = 0;       // how far that was when it was planned
    uint32_t under_at = 0, under_seen = 0;  // below a deck: since when no nearer to it
    Vec under;
    float under_least = 0;
  };
  static std::array<Voyage, kMaxPlayers> voyages;
  const Game& g = m.g;
  Bot& bot = g_match.bots[player - 1];
  Voyage& v = voyages[player];
  const Vec at = g.Coords(bot.ped);
  const uint32_t in = g.Call(kGetVehiclePedIsIn, {bot.ped, 0});
  const bool steers = in && g.Call(kIsThisModelABoat, {g.Call(kGetEntityModel, {in})}) && AtTheControls(g, bot, in);
  if (!in && CrossesWater(m, player, to, now)) return true;
  if (!steers && (in || !Swims(g, bot.ped))) return false;
  const float away = Distance2D(at, to);
  if (now - v.seen_at > 15000) v.planned_at = 0;
  v.seen_at = now;
  float surface = 0;
  const bool wet = WaterAt(g, to, surface) && std::fabs(to.z - surface) < 5.0f;
  if (!steers) {
    if (GetsUpFromWater(g, bot, to, false, now)) return true;
    if (away < kStrokes) {
      ForTheWater(g, bot);
      // Up on a ship: strokes against its side lead nowhere. By a ladder then, for which the ways on foot are asked in turn.
      if (float over; to.z - at.z > 5.0f && (!WaterAt(g, at, over) || over - at.z < 3.0f)) {
        if (!v.under_at || now - v.under_seen > 8000 || Distance2D(v.under, to) > 5.0f) v.under = to, v.under_least = away, v.under_at = std::max(now, 1u);
        v.under_seen = now;
        if (away < v.under_least - 2.0f) v.under_least = away, v.under_at = std::max(now, 1u);
        const uint32_t held = now - v.under_at;
        if (held > 9000 && GetsUpFromWater(g, bot, to, true, now)) return true;
        if (held > 9000 && held % 24000 > 9000) return false;
      }
      if (bot.doing != Doing::kElsewhere || now - bot.tasked_at > 4000) GoStraight(g, bot, {to.x, to.y, wet ? surface : to.z}, 2.0f, now);
      return true;
    }
    if (!v.boat || !g.Exists(v.boat) || (v.ashore_at && now - v.ashore_at < kStaysAshore) || Distance(g.Coords(v.boat), at) > 90.0f || !g.Call(kIsVehicleDriveable, {v.boat, 0}) || !g.Call(kIsVehicleSeatFree, {v.boat, kDriver})) return false;
    Board(m, player, v.boat, kDriver, now);
    return true;
  }
  v.boat = in;
  if (wet) return Sails(m, player, to, now);
  const bool sees_it = v.lands && !v.close && Distance2D(at, v.bank) < 200.0f;  // from afar nobody knows where its land begins
  if (!v.planned_at || now - v.planned_at > 60000 || (v.lands && Distance2D(v.to, to) > std::max(150.0f, 0.2f * away)) || sees_it) {
    v.close = sees_it;
    // An island, or a beach without a road: to the shore below it, unless that has led nowhere for a minute.
    const bool in_vain = v.planned_at && v.lands && now - v.planned_at > 60000 && Distance2D(at, v.bank) > v.left - 80.0f;
    Vec shore, ground = to;
    // Somebody in an aircraft over the sea: nobody gets out there. To the player's shore, and from there they shoot.
    if (float level; to.z - at.z > 8.0f && !g_you.vehicle && !g_you.swims && Distance2D(g_you.at, to) < 600.0f && WaterAt(g, to, level)) ground = g_you.at;
    v.lands = NoRoadTo(g, ground, at, shore) && !in_vain;
    if (v.lands) {
      v.bank = shore, v.to = to, v.left = Distance2D(at, shore);
      v.planned_at = v.moved_at = std::max(now, 1u), v.was = at;
      REXLOG_INFO("[online] {} brings the boat to the shore at {:.0f} {:.0f}, {:.0f} m, {:.0f} m from what they are after", bot.name, v.bank.x, v.bank.y, v.left, Distance2D(shore, to));
    } else {
      v.planned_at = 0;
    }
  }
  if (!v.planned_at || (!v.lands && now - v.planned_at > 60000)) {
    const uint32_t out = g.Scratch();
    if (!g.Call(kGetClosestVehicleNodeWithHeading, {F(at.x), F(at.y), F(at.z), out, out + 12, 0, F(3.0f), 0})) return Sails(m, player, to, now);
    v.bank = {AsFloat(rd(g.base, out)), AsFloat(rd(g.base, out + 4)), AsFloat(rd(g.base, out + 8))};
    v.planned_at = v.moved_at = std::max(now, 1u), v.was = at;
    REXLOG_INFO("[online] {} brings the boat to the bank below the road at {:.0f} {:.0f}, {:.0f} m", bot.name, v.bank.x, v.bank.y, Distance2D(at, v.bank));
  }
  if (Distance2D(at, v.was) > 5.0f) v.was = at, v.moved_at = now;
  if (const float left = Distance2D(at, v.bank); left < kAtTheBank || (left < 250.0f && now - v.moved_at > 7000)) {
    if (bot.doing != Doing::kStopping || now - bot.tasked_at > 4000) g.Call(kTaskLeaveVehicle, {bot.ped, in, 0}), bot.doing = Doing::kStopping, bot.tasked_at = now;
    v.ashore_at = std::max(now, 1u);
    return true;
  }
  return Sails(m, player, v.bank, now);
}

// A boat lies in the water, and they stand high over it on a pier, where every way on foot ends: to the edge, over the
// rail and in. In the water they swim to it. True while they are at it.
bool GetsDownTo(const Mission& m, uint32_t player, uint32_t boat, uint32_t now) {
  constexpr uint32_t kTaskClimb = 0x82D30118, kIsPedFalling = 0x82D0CBC8, kIsPedClimbing = 0x82D0CC48;
  const Game& g = m.g;
  Bot& bot = g_match.bots[player - 1];
  Edge& e = g_edges[player];
  if (!g.Call(kIsThisModelABoat, {g.Call(kGetEntityModel, {boat})}) || SitsIn(g, bot.ped)) return false;
  const Vec at = g.Coords(bot.ped), there = g.Coords(boat);
  const float away = Distance2D(at, there);
  float surface = 0;
  if (away > 90.0f || !WaterAt(g, there, surface)) return false;
  if (e.boat != boat || now - e.seen_at > 20000) e = {boat, now};
  e.seen_at = now;
  if (Swims(g, bot.ped)) {
    if (e.found) REXLOG_INFO("[online] {} is in the water, {:.0f} m from the boat", bot.name, away);
    e.found = false, e.near_since = 0;
    if (away < 9.0f) return false;  // the way in is the game's
    ForTheWater(g, bot);
    if (bot.doing != Doing::kElsewhere || now - bot.tasked_at > 4000) GoStraight(g, bot, {there.x, there.y, surface}, 2.0f, now);
    return true;
  }
  if (at.z - surface < 3.0f) return false;
  if (g.Call(kIsPedFalling, {bot.ped}) || g.Call(kIsPedClimbing, {bot.ped})) return true;
  if (!e.found) {
    if (e.looked_at && now - e.looked_at < 4000) return false;
    e.looked_at = std::max(now, 1u);
    if (!FindEdge(g, at, there, e)) return false;
    e.found = true;
    REXLOG_INFO("[online] {} goes to the edge at {:.0f} {:.0f}, the boat lies {:.0f} m from there", bot.name, e.deck.x, e.deck.y, Distance2D(e.deck, there));
  }
  g.Call(kRemovePedFromGroup, {bot.ped});
  if (const float left = Distance2D(at, e.deck); left > 2.2f && !e.near_since) {
    WalkTo(g, bot, e.deck, now);
    if (left < 6.0f && !e.tried_at) e.tried_at = std::max(now, 1u);
    if (!e.tried_at || now - e.tried_at < 6000) return true;
  }
  if (!e.near_since) e.near_since = std::max(now, 1u), e.tried_at = 0, bot.doing = Doing::kNothing;
  if (now - e.near_since > 12000) {
    g.Call(kClearPedTasksImmediately, {bot.ped});
    g.Call(kSetEntityCoordsNoOffset, {bot.ped, F(e.water.x), F(e.water.y), F(at.z + 0.6f), 0, 0, 0});
    e.near_since = now;
    REXLOG_WARN("[online] {} HELPED over the rail of a pier", bot.name);
    return true;
  }
  if (!e.tried_at || now - e.tried_at > 3000) {
    // Over the rail, and when there is none, on into the water.
    const bool climbs = (now - e.near_since) / 3000 % 2 == 0;
    e.tried_at = std::max(now, 1u);
    g.Call(kSetEntityHeading, {bot.ped, F(HeadingOf(e.water - at))});
    if (climbs) g.Call(kTaskClimb, {bot.ped, 1}), bot.doing = Doing::kElsewhere, bot.tasked_at = now;
    else GoStraight(g, bot, e.water + (e.water - e.deck), 2.0f, now);
  }
  return true;
}

// The rule has a place under water: whoever goes for one of its places does it that way.
bool DivesThere(const Mission& m, uint32_t player, uint32_t now) {
  const auto& all = g_things[size_t(g_match.side[player])];
  if (m.g.Call(kGetVehiclePedIsIn, {g_match.bots[player - 1].ped, 0}) || std::none_of(all.begin(), all.end(), [](const Thing& t) { return t.what == Class::kPlace && (t.kind == kGet || t.kind == kHold) && t.at.z < -3.0f; })) return false;
  return Dives(m, player, now);
}

bool SwimsOver(uint32_t player, uint32_t now) { return g_crossings[player].swims && now - g_crossings[player].swam_at < 3000; }

const Vec* UpFromTheWater(const Mission& m, uint32_t player, uint32_t now) {
  const Game& g = m.g;
  const Bot& bot = g_match.bots[player - 1];
  if (!bot.ped || !Swims(g, bot.ped)) return nullptr;
  if (const Vec* const car = CarAshore(g, player, now)) return car;
  if (OnErrand(player)) return &g_errands[player].thing.at;
  const Vec at = g.Coords(bot.ped);
  const Thing* goal = nullptr;
  for (const Thing& t : g_things[size_t(g_match.side[player])])
    if (t.what == Class::kPlace && (t.kind == kGet || t.kind == kHold) && (!goal || Distance(t.at, at) < Distance(goal->at, at))) goal = &t;
  return goal ? &goal->at : nullptr;
}

// The job is somewhere else by now, and they are still in a flooded tunnel: on to its end first. No other way leads out.
bool LeavesTunnel(const Mission& m, uint32_t player, uint32_t now) {
  const Game& g = m.g;
  const uint32_t ped = g_match.bots[player - 1].ped;
  if (!g_way_out.radius || !ped || SitsIn(g, ped)) return false;
  const Vec at = g.Coords(ped);
  if (at.z > -1.5f || (at.z > -3.0f && !Swims(g, ped)) || !UnderLand(g, at) || !KnownWaterNear(g, at)) return false;
  const auto& all = g_things[size_t(g_match.side[player])];
  if (std::any_of(all.begin(), all.end(), [](const Thing& t) { return t.what == Class::kPlace && (t.kind == kGet || t.kind == kHold); })) return false;
  const Thing out = g_way_out;
  return Dives(m, player, now, &out);
}

// The player is in the water below or has been, and what the team has to do lies up where the bot stands, on a ship or a
// quay: nobody goes down again for that.
bool WorkIsUp(const Mission& m, uint32_t player) {
  const Game& g = m.g;
  const uint32_t ped = g_match.bots[player - 1].ped;
  if (Swims(g, ped) || (!g_you.swims && g_trail.way.size() < 3)) return false;
  float low = g_you.at.z;
  for (const Vec& w : g_trail.way) low = std::min(low, w.z);
  const Vec at = g.Coords(ped);
  if (at.z < low + 1.2f) return false;
  const auto& all = g_things[size_t(g_match.side[player])];
  return std::any_of(all.begin(), all.end(), [&](const Thing& t) { return (t.kind == kGet || t.kind == kHold) && t.at.z > low + 3.0f && Distance2D(t.at, at) < 330.0f; });
}

// After the player over a cliff, through the water, or on a ride of their own. To be asked before
// anything else that brings them along, and before errands that lie at the foot of a cliff. True
// while they are at it.
bool FollowsBySea(const Mission& m, uint32_t player, uint32_t now) {
  const Game& g = m.g;
  Watch(m, now);
  Bot& bot = g_match.bots[player - 1];
  if (!g_you.ped || !bot.ped) return false;
  // Those of another team with something of their own to do find their own way to it.
  const int team = g_match.side[player];
  const bool along = !OnErrand(player) && (team == g_match.side[0] || NothingToDo(m, team));
  LeadsLeap(m, player, now);
  if (LeapsAfter(m, player, along, now)) return true;
  if (Jumps(player)) return false;
  if (const uint32_t in = SitsIn(g, bot.ped)) return along && AtTheControls(g, bot, in) && RidesAlong(m, player, in, now);
  // Those who go ahead of an idle player find the way themselves, too, unless the player swims before them.
  // Where the game knows the water, theirs is the way: nobody turns round in a tunnel to where the player got in.
  const bool both_swim = g_you.swims && Swims(g, bot.ped), knows = g_searches[player].on && g_searches[player].known, ahead = both_swim && !knows && PlayerSwimsAhead(m, player);
  if (team == g_match.side[0] && (PlayerIdles(now) || (both_swim && !ahead))) {
    if (ahead && !WorkIsUp(m, player) && SwimsAfter(m, player, now)) return true;
    if (Dives(m, player, now)) return true;
  }
  if (!along) return team != g_match.side[0] && Dives(m, player, now);
  // The player sits in a boat that lies there, and there is room: in with them.
  constexpr uint32_t kAnySeat = uint32_t(-2);
  if (g_you.vehicle && g_you.boat && AsFloat(g.Call(kGetEntitySpeed, {g_you.vehicle})) < 4.0f && Distance(g.Coords(bot.ped), g.Coords(g_you.vehicle)) < 90.0f && FreeSeats(g, g_you.vehicle) > 0) {
    Board(m, player, g_you.vehicle, kAnySeat, now);
    return true;
  }
  if (WorkIsUp(m, player)) return false;
  return SwimsAfter(m, player, now) || ComesAshore(m, player, now);
}

void ForgetPeople() {
  g_leads = {}, g_leaving = {}, g_guards = {}, g_posts = {};
  g_you = {}, g_trail = {}, g_leap = {}, g_searches = {}, g_edges = {}, g_way_out = {}, g_crossings = {};
}

}  // namespace gtav::online::bots
