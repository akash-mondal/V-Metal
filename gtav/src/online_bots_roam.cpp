// gtav - computer players who are simply about in free roam: up to three of them walk or drive some
// way off, are on the map, fight back when attacked and can be challenged to a duel; see
// online_bots.cpp.
//
// To the scripts they are nobody. Free roam's own script goes through all players in some ninety
// places (blips, names above heads, lists, offers), and much of that wants a console at the other
// end. So their blip and their name are made here, and one of them is shown to that script, as
// player 1, only from the moment they have killed the player until the screen after it is gone. That
// screen is where the game itself lets two players agree on a duel.
//
// They belong to free roam's script and go with it. Whenever something else begins they leave first.

#include "online_bots_mission.h"

#include <rex/cvar.h>

REXCVAR_DEFINE_INT32(gtav_online_roamers, 0, "GTAV",
                     "With --xlive_local: computer players who are about in free roam (0 = none, up to 3)");

namespace gtav::online::bots {

namespace {

enum : uint32_t {
  kTaskWanderStandard = 0x82D2FF08,           // ped, heading (40000: any), 0
  kTaskVehicleDriveWander = 0x82D3CC68,       // ped, vehicle, speed, style
  kHasEntityBeenDamagedByEntity = 0x82C9AB38,  // entity, by, 1: or by what they drive
  kClearEntityLastDamageEntity = 0x82C9BC40,
  kIsPedBeingJacked = 0x82D0D7C8,
  kIsPlayerPlaying = 0x82CE8CD0,
  kIsPlayerControlOn = 0x82CE9818,
  kIsPlayerTargettingEntity = 0x82D13370,     // player, entity
  kIsPlayerFreeAimingAtEntity = 0x82D133B8,   // player, entity
  kIsControlPressed = 0x82CE3F60,             // 0, control
  kIsDisabledControlPressed = 0x82CE41B0,
  kIsPauseMenuActive = 0x82C835F0,
  kIsInTutorialSession = 0x82CE0C20,
  kIsPlayerSwitchInProgress = 0x82CF1220,
  kIsCutsceneActive = 0x82C78A68,
  kIsScreenFadedIn = 0x82C766B0,
  kIsHelpShown = 0x82C81660,
  kBeginHelp = 0x82C80798,
  kEndHelp = 0x82C807A8,
  kClearHelp = 0x82C815A0,
  kBeginBlipName = 0x82C80830,
  kEndBlipName = 0x82C80840,
};

// What free roam's script keeps of a duel (G1573166); see online_bots_impromptu.cpp.
constexpr uint32_t kFlags = 1573166, kInVehicles = 1573167, kStart = 1573168, kInstance = 1573169;
constexpr uint32_t kIdle = kNone;
enum Flag { kInvited = 0, kAccepted = 1, kDeclined = 2, kAsked = 3 };

constexpr uint32_t kPassive = 1312370;       // the player can neither hurt nor be hurt
constexpr uint32_t kShops = 81894;           // how many shops the player is in
constexpr uint32_t kInScene = 2398856, kInCutscene = 2398858, kNotPlain = 1312433;
constexpr uint32_t kPlayerOk = 2394222;      // one word a player: may be looked at
constexpr uint32_t kStrip = 2395768;         // the screen after the player's death: 0 for none
constexpr uint32_t kTimesByThem = 2428921, kTimesByPlayer = 2428940;  // who killed whom how often, a word a player
constexpr uint32_t kOwnCharacter = 1312622, kSeen = 1330706;          // a word a character: bit 4, see OpenWindow
constexpr uint32_t kDuelUnlocked = 22;       // PlayerInfo +114
constexpr uint32_t kContext = 51;            // right on the directional pad

constexpr size_t kMost = 3;

struct Roamer : Bot {
  size_t who = 0;           // in the crew; the first is player 1
  bool drives = false;
  uint32_t due = 0;         // not before
  uint32_t angry_until = 0;
  Vec stood;                // to see who is stuck
  uint32_t stood_since = 0;
  bool handed = false;      // the duel has put someone in their place
};

struct Roam {
  uint32_t thread_id = 0;   // of free roam's script
  std::array<Roamer, kMost> people;
  const char* busy = nullptr;
  uint32_t free_at = 0, free_since = 0;  // when last, and since when, nothing was in the way
  uint32_t next_at = 0;     // they come one at a time
  uint32_t died_at = 0;     // the player
  uint32_t aim = 0, aimed_at = 0, held_since = 0, told_at = 0;
} g_roam;

// While one of them is shown to free roam's script.
struct Window {
  std::vector<Bot> people;  // that one, or nobody
  uint32_t opened_at = 0, asked_at = 0, weapon = 0;
  bool strip = false;       // the screen has been there
  bool asked = false, answered = false;
} g_window;

// The player, once a frame.
struct You {
  uint32_t ped = 0, vehicle = 0, now = 0;
  Vec at;
  bool dead = false, passive = false, shooting = false;
};

constexpr const char* kDuel = "a duel";

// Why nobody can be about just now, or null. What the scripts themselves look at before they let a
// duel begin, and a little more.
const char* Busy(const Game& g, const You& you) {
  for (uint32_t at : {kShops, kPassive, kStart, kPlayerOk})
    if (!g.HasGlobal(at)) return "not loaded yet";
  if (g_match.mode == Mode::kImpromptu || (!g_match.thread && g.Global(kStart) != kIdle)) return kDuel;
  if (g_match.thread) return "a job";
  const uint32_t mine = PlayerInfo(0), state = PlayerState(0);
  if (!you.dead && g.Global(state) != 4) return "not in play";
  if (g.Global(mine) != kNone) return "an activity";
  if ((g.Global(mine + 14) & 1) || (g.Global(mine + 49) & 1)) return "an activity begins";
  if (const uint32_t lobby = g.Global(mine + 163); lobby >= 1 && lobby <= 37) return "a lobby";
  if (!(g.Global(mine + 114) >> kDuelUnlocked & 1)) return "duels are not unlocked";
  if (g.Global(state + 176)) return "a lesson or a task of free roam";
  if (int32_t(g.Global(mine + 239)) > 0 || (g.Global(mine + 237) & 3)) return "an apartment";
  if (int32_t(g.Global(kShops)) > 0) return "a shop";
  if (g.Global(kInScene) || g.Global(kInCutscene) || g.Call(kIsCutsceneActive, {})) return "a cutscene";
  if (g.Global(kNotPlain)) return "not plain free roam";
  if (g.Call(kIsInTutorialSession, {})) return "a tutorial";
  if (g.Call(kIsPlayerSwitchInProgress, {})) return "a change of place";
  return nullptr;
}

// Would the player notice if someone came or went there?
bool Noticed(const Game& g, const You& you, const Vec& at, float radius) {
  const float away = Distance(at, you.at);
  return away < 35.0f || (away < 220.0f && g.OnScreen(at, radius));
}

// Left to the game, which clears it away once nobody looks.
void Unneeded(const Game& g, uint32_t& entity) {
  if (g.Exists(entity)) {
    wr(g.base, g.Scratch(), entity);
    g.Call(kSetEntityAsNoLongerNeeded, {g.Scratch()});
  }
  entity = 0;
}

void GoAway(const Game& g, Roamer& r, const You& you) {
  r.due = you.now + uint32_t(12000 + Random(18000));
  if (r.vehicle_model) g.Call(kSetModelAsNoLongerNeeded, {r.vehicle_model}), r.vehicle_model = 0;
  if (!r.ped) return;
  const bool there = g.Exists(r.ped);
  if (r.handed || (r.vehicle && r.vehicle == you.vehicle)) Unneeded(g, r.vehicle);  // never from under the player
  if (there && !r.handed && Noticed(g, you, g.Coords(r.ped), 2.0f)) {
    Release(g, r, r.vehicle != 0);
  } else {
    ShowTag(g, r, false);
    RemoveBlip(g, r);
    g.Delete(r.ped), g.Delete(r.vehicle);
  }
  r.handed = false, r.died_at = 0, r.down_at = 0, r.angry_until = 0, r.doing = Doing::kNothing;
}

// Someone some way off whom nobody saw coming. False when there is no such place just now.
bool Appear(const Game& g, Roamer& r, const You& you) {
  const float nearest = r.drives ? 120.0f : 75.0f, farthest = r.drives ? 220.0f : 130.0f;
  Vec at;
  float heading = 0;
  bool found = false;
  for (int tries = 0; tries < 6 && !found; tries++) {
    const float angle = Random(0.0f, 6.2832f), away = Random(nearest, farthest);
    const Vec near = you.at + Vec{std::cos(angle) * away, std::sin(angle) * away, 0};
    if (r.drives) {
      const uint32_t out = g.Scratch();
      if (!g.Call(kGetClosestVehicleNodeWithHeading, {F(near.x), F(near.y), F(near.z), out, out + 12, 1, F(3.0f), 0})) continue;
      at = {AsFloat(rd(g.base, out)), AsFloat(rd(g.base, out + 4)), AsFloat(rd(g.base, out + 8))};
      heading = AsFloat(rd(g.base, out + 12));
    } else if (SafePlace(g, near, at)) {
      heading = Random(0.0f, 360.0f);
    } else {
      continue;
    }
    const float off = Distance2D(at, you.at);
    found = off > 0.7f * nearest && off < 1.4f * farthest && std::fabs(at.z - you.at.z) < 30.0f && !g.OnScreen(at, 3.0f);
  }
  if (!found) return false;

  // The same person as in the jobs; someone else if that one has left.
  Bot& self = Crew(g, kMost)[r.who];
  if (r.name != self.name) {
    const Roamer was = r;
    r = {};
    static_cast<Bot&>(r) = self;
    r.who = was.who, r.drives = was.drives, r.vehicle_model = was.vehicle_model;
  }
  r.name_at = self.name_at;
  uint32_t vehicle = 0, ped = 0;
  const uint32_t model = r.woman ? kWoman : kMan;
  if (r.drives) {
    vehicle = g.Call(kCreateVehicle, {r.vehicle_model, F(at.x), F(at.y), F(at.z + 0.4f), F(heading), 0, 0});
    if (!vehicle) return false;
    ped = g.Call(kCreatePedInsideVehicle, {vehicle, 26, model, kNone, 0, 0});
    if (!ped) {
      g.Delete(vehicle);
      return false;
    }
    Customise(g, vehicle, r.vehicle_model);
    g.Call(kSetVehicleOnGroundProperly, {vehicle});
    g.Call(kSetVehicleEngineOn, {vehicle, 1, 1});
    g.Call(kSetModelAsNoLongerNeeded, {r.vehicle_model});
    r.vehicle_model = 0;
  } else {
    ped = g.Call(kCreatePed, {26, model, F(at.x), F(at.y), F(at.z), F(heading), 0, 0});
    if (!ped) return false;
  }
  r.ped = ped, r.vehicle = vehicle;
  r.weapon = 0, r.died_at = 0, r.down_at = 0, r.prey = 0, r.angry_until = 0, r.boarding_at = 0, r.detour = 0;
  r.backing_until = 0, r.doing = Doing::kNothing, r.handed = false;
  r.stood = at, r.stood_since = you.now;
  DressUp(g, r);
  self.look = r.look;
  // Like anyone in the street, but nothing that happens around them makes them run or fight.
  MakeFighter(g, r, Joaat("CIVMALE"));
  g.Call(kSetPedAccuracy, {ped, uint32_t(18.0f + 26.0f * r.skill)});
  g.Call(kSetBlockingOfNonTemporaryEvents, {ped, 1});
  if (vehicle) g.Call(kSetDriverAbility, {ped, F(1.0f)});
  AddBlip(g, r, ped, 0, 0.7f);  // of the person: the car may be taken from them
  if (r.blip) {
    g.Call(kSetBlipAsShortRange, {r.blip, 0});
    g.Call(kBeginBlipName, {TextAt(g, "STRING")});
    g.Call(kAddTextPlayerName, {r.name_at});
    g.Call(kEndBlipName, {r.blip});
  }
  REXLOG_INFO("[online] roam: {} comes {}, {:.0f} m away", r.name, vehicle ? "by car" : "on foot", Distance(at, you.at));
  return true;
}

bool AimedAt(const Game& g, const Roamer& r) {
  for (uint32_t entity : {r.ped, r.vehicle})
    if (entity && (g.Call(kIsPlayerFreeAimingAtEntity, {0, entity}) || g.Call(kIsPlayerTargettingEntity, {0, entity}))) return true;
  return false;
}

void CalmDown(const Game& g, Roamer& r) {
  if (!r.angry_until) return;
  r.angry_until = 0, r.prey = 0, r.doing = Doing::kNothing;
  g.Call(kClearPedTasks, {r.ped});
  g.Call(kSetCurrentPedWeapon, {r.ped, Joaat("weapon_unarmed"), 1});
  r.weapon = 0;
  REXLOG_INFO("[online] roam: {} calms down", r.name);
}

void StrollOn(const Game& g, Roamer& r, uint32_t now) {
  if (r.vehicle && !g.Call(kIsPedInVehicle, {r.ped, r.vehicle, 0})) {
    if (BackIn(g, r, now)) return;
    Unneeded(g, r.vehicle), r.doing = Doing::kNothing;
  }
  r.boarding_at = 0;
  if (r.doing == Doing::kElsewhere && now - r.tasked_at < 60000) return;
  constexpr uint32_t kNormally = 786603;  // stops at lights, goes round things
  if (r.vehicle) g.Call(kTaskVehicleDriveWander, {r.ped, r.vehicle, F(16.0f), kNormally});
  else g.Call(kTaskWanderStandard, {r.ped, F(40000.0f), 0});
  r.doing = Doing::kElsewhere, r.tasked_at = now;
}

void Live(const Game& g, Roamer& r, const You& you, uint32_t slot) {
  if (!g.Exists(r.ped)) {
    GoAway(g, r, you);
    return;
  }
  if (g.Dead(r.ped)) {
    if (r.died_at) {
      if (you.now - r.died_at > 15000) GoAway(g, r, you);
      return;
    }
    int killer = -1;
    if (!KilledBy(g, r, you.now, killer)) return;
    r.died_at = you.now, r.angry_until = 0;
    ShowTag(g, r, false);
    RemoveBlip(g, r);
    if (!killer) r.deaths++, Feed(g, "DM_TICK2", {r.name_at});  // "you killed"
    REXLOG_INFO("[online] roam: {} is dead, {}", r.name, killer ? "not by the player" : "by the player");
    return;
  }
  const bool shot_at = you.shooting && AimedAt(g, r);
  if (!shot_at && (g.Frame() + slot) % 8) return;  // the rest is not for every frame

  const Vec at = r.seen_at = g.Coords(r.ped);
  const float away = Distance(at, you.at);
  const bool robbed = r.vehicle && r.vehicle == you.vehicle;
  const bool hurt = g.Call(kHasEntityBeenDamagedByEntity, {r.ped, you.ped, 1}) != 0;
  if (hurt) g.Call(kClearEntityLastDamageEntity, {r.ped});
  if (robbed) Unneeded(g, r.vehicle);
  if (you.dead && you.now - g_roam.died_at < 1000) return;  // WhoWasIt still asks who was at it
  if (you.dead || you.passive || away > 200.0f) {
    CalmDown(g, r);
  } else if (shot_at || hurt || robbed || g.Call(kIsPedBeingJacked, {r.ped})) {
    if (!r.angry_until) REXLOG_INFO("[online] roam: {} fights back", r.name);
    r.angry_until = you.now + 25000;
  } else if (r.angry_until && r.doing == Doing::kFighting && !r.vehicle && you.now - r.saw_at < 1000) {
    r.angry_until = you.now + 25000;  // still at it
  }
  if (r.angry_until && int32_t(you.now - r.angry_until) >= 0) CalmDown(g, r);

  Recover(g, r, you.now);
  if (r.angry_until) {
    if (!r.weapon) Arm(g, r, DuelWeapon(g));
    GoFor(g, r, you.ped, you.now);
  } else {
    StrollOn(g, r, you.now);
  }

  // Left behind, stuck or fallen: they turn up somewhere else.
  if (Distance(at, r.stood) > 3.0f) r.stood = at, r.stood_since = you.now;
  const bool lost = away > (r.vehicle ? 420.0f : 260.0f) || at.z < you.at.z - 150.0f || (!r.angry_until && you.now - r.stood_since > 40000);
  if (lost && !Noticed(g, you, at, 2.0f)) {
    REXLOG_INFO("[online] roam: {} is lost, {:.0f} m away", r.name, away);
    GoAway(g, r, you);
    return;
  }
  ShowTag(g, r, Distance(at, g_match.viewer) < 70.0f && g.OnScreen(at, 0.6f) && g.Call(kHasEntityClearLosToEntity, {you.ped, r.ped, 17}));
}

// A duel is always with the first of the crew: player 1.
void ToFront(const Game& g, Roamer& r) {
  const size_t was = r.who;
  if (!was) return;
  FirstInCrew(g, was);
  const std::vector<Bot>& crew = Crew(g, kMost);
  for (Roamer& other : g_roam.people)
    if (!other.who) other.who = was, other.name_at = crew[was].name_at;
  r.who = 0, r.name_at = crew[0].name_at;
}

Roamer* First() {
  for (Roamer& r : g_roam.people)
    if (!r.who && r.ped && !r.handed) return &r;
  return nullptr;
}

// ---- killed by one of them ----------------------------------------------------------------------

void OpenWindow(const Game& g, Roamer& r, uint32_t weapon, uint32_t now) {
  ToFront(g, r);
  g_window = {};
  g_window.people.assign(1, r);
  g_window.opened_at = now, g_window.weapon = weapon ? weapon : Joaat("weapon_unarmed");
  r.kills++;
  const uint32_t info = PlayerInfo(1), state = PlayerState(1);
  g.SetGlobal(info, kNone);  // in no job
  for (uint32_t w : {162u, 163u}) g.SetGlobal(info + w, 0);  // no price on their head, no lobby
  if (g.Global(info + 178) == 8) g.SetGlobal(info + 178, 0);  // not a spectator
  g.SetGlobal(info + 184, r.level);
  g.SetGlobalBit(info + 285, 0, true), g.SetGlobalBit(info + 285, 1, false);  // in no duel
  g.SetGlobalBit(info + 114, kDuelUnlocked, true), g.SetGlobalBit(info + 114, 2, false);
  g.SetGlobalBit(state + 71, 4, true);  // free roam's script makes no blip for them
  g.SetGlobalBit(state + 165, 2, false);
  g.SetGlobal(state, 4);
  g.SetGlobal(kPlayerOk + 1, 1);
  // The first time another player kills them the game shows a scene of a minute, in a session of its
  // own, and offers a duel only from then on. That is untested here, so it counts as seen.
  const int own = std::clamp(int(g.Global(kOwnCharacter)), 0, 1);
  g.SetGlobalBit(kSeen + uint32_t(own), 4, true);
  REXLOG_INFO("[online] roam: killed by {}, who is player 1 now", r.name);
}

void CloseWindow(const Game& g, const char* why) {
  if (g_window.people.empty()) return;
  g_window = {};
  REXLOG_INFO("[online] roam: nobody is player 1 any more, {}", why);
  if (g_match.thread) return;  // these are the job's now
  const uint32_t info = PlayerInfo(1), state = PlayerState(1);
  for (uint32_t w : {5u, 6u, 7u, 8u, 163u, 165u}) g.SetGlobal(info + w, 0);
  g.SetGlobalBit(info + 114, kDuelUnlocked, false);
  for (uint32_t w : {0u, 165u, 208u}) g.SetGlobal(state + w, 0);
  g.SetGlobalBit(state + 71, 4, false);
  g.SetGlobal(kPlayerOk + 1, 0);
}

// Free roam's script asks for the killer once, soon after the player's death.
void WhoWasIt(const Game& g, const You& you) {
  if (!g_window.people.empty() || you.passive || g.Global(kStrip) || you.now - g_roam.died_at > 1000) return;
  const uint32_t by = g.Call(kGetPedSourceOfDeath, {you.ped});
  for (Roamer& r : g_roam.people) {
    if (!r.ped || r.handed || !g.Exists(r.ped)) continue;
    const bool ran_over = by && by == r.vehicle;
    // An explosion only says so a moment later: whoever was at it, then.
    const bool did = by ? by == r.ped || ran_over : r.angry_until && g.Call(kHasEntityBeenDamagedByEntity, {you.ped, r.ped, 1});
    if (!did) continue;
    OpenWindow(g, r, ran_over ? Joaat("weapon_run_over_by_car") : r.weapon, you.now);
    return;
  }
}

void KeepWindow(const Game& g, const You& you) {
  if (g_window.people.empty()) return;
  Roamer* r = First();
  if (!r || !g.Exists(r->ped)) return CloseWindow(g, "they are gone");
  g_window.people.assign(1, *r);
  g.SetGlobal(kTimesByThem + 1, uint32_t(r->kills)), g.SetGlobal(kTimesByPlayer + 1, uint32_t(r->deaths));
  const uint32_t strip = g.Global(kStrip);
  if (strip) g_window.strip = true;
  if (g_window.asked && !g_window.asked_at) g_window.asked_at = you.now;
  const auto flag = [&](Flag f) { return (g.Global(kFlags) >> f & 1) != 0; };
  if (g_window.asked && !g_window.answered && you.now - g_window.asked_at > 1500) {
    // What the other console's yes would have done. Free roam's script goes on from there by itself.
    g_window.answered = true;
    g.SetGlobal(kInVehicles, 0), g.SetGlobal(kInstance, 0);
    g.SetGlobalBit(kFlags, kInvited, false), g.SetGlobalBit(kFlags, kDeclined, false), g.SetGlobalBit(kFlags, kAccepted, true);
    REXLOG_INFO("[online] roam: {} accepts", r->name);
    return;
  }
  if (g_window.answered && !flag(kAccepted)) {  // it was read, and no duel begins: that would make Busy say so
    g.SetGlobal(kFlags, 0), g.SetGlobal(kInstance, kNone);
    return CloseWindow(g, "the duel was refused");
  }
  if (g_window.asked && you.now - g_window.asked_at < 45000) return;
  if (g_window.strip && !strip) return CloseWindow(g, "the player goes on");
  if (you.now - g_window.opened_at > 45000 || (!g_window.strip && !you.dead)) CloseWindow(g, "time is up");
}

// ---- the player's own way -----------------------------------------------------------------------

// Aims at one of them and holds the button for a moment.
void Challenge(const Game& g, const You& you) {
  Roamer* one = nullptr;
  if (!you.dead && !you.passive && g.Call(kIsPlayerControlOn, {0}) && !g.Call(kIsPauseMenuActive, {})) {
    for (Roamer& r : g_roam.people) {
      if (!r.ped || r.died_at || !g.Exists(r.ped) || Distance(g.Coords(r.ped), you.at) > 40.0f) continue;
      const bool just_now = r.ped == g_roam.aim && you.now - g_roam.aimed_at < 400;
      if (AimedAt(g, r)) g_roam.aim = r.ped, g_roam.aimed_at = you.now;
      else if (!just_now) continue;
      one = &r;
      break;
    }
  }
  const bool held = one && (g.Call(kIsControlPressed, {0, kContext}) || g.Call(kIsDisabledControlPressed, {0, kContext}));
  if (!held) {
    g_roam.held_since = 0;
    if (!one || (g_roam.told_at && you.now - g_roam.told_at < 15000) || g.Call(kIsHelpShown, {})) return;
    g_roam.told_at = you.now;
    g.Call(kBeginHelp, {TextAt(g, "STRING")});
    g.Call(kAddTextPlayerName, {TextAt(g, "Hold ~INPUT_CONTEXT~ to challenge " + one->name + " to a duel.")});
    g.Call(kEndHelp, {0, 0, 0, kNone});
    return;
  }
  if (!g_roam.held_since) g_roam.held_since = you.now;
  if (you.now - g_roam.held_since < 800) return;
  g_roam.held_since = 0;
  ToFront(g, *one);
  if (!StartImpromptu(g, false)) return;
  g.Call(kClearHelp, {1});
  REXLOG_INFO("[online] roam: {} is challenged", one->name);
}

}  // namespace

// ---- for the others -----------------------------------------------------------------------------

std::vector<Bot>* RoamShown() { return g_window.people.empty() ? nullptr : &g_window.people; }

uint32_t RoamWeapon() { return g_window.weapon; }

void RoamAsked() { g_window.asked = true; }

std::string RoamDescribe() {
  std::string text;
  for (const Roamer& r : g_roam.people)
    if (r.ped)
      text += fmt::format(" | roam {} {:X} {:X} at {:.1f} {:.1f} {:.1f} angry {} dead {} kills {} deaths {} {}", r.who + 1, r.ped, r.vehicle, r.seen_at.x, r.seen_at.y,
                          r.seen_at.z, r.angry_until ? 1 : 0, r.died_at ? 1 : 0, r.kills, r.deaths, r.name);
  return text;
}

// The duel begins with whoever stands there already. False when that is nobody, or too far away.
bool RoamPlace(const Game& g, Vec& at, float& heading) {
  Roamer* r = First();
  if (!r || !g.Exists(r->ped) || g.Dead(r->ped)) return false;
  const Vec there = g.Coords(r->ped);
  if (Distance(there, g.Coords(g.Call(kPlayerPedId, {}))) > 110.0f) return false;
  heading = AsFloat(g.Call(kGetEntityHeading, {r->ped}));
  at = there + Vec{0, 0, -1.0f};  // the ground
  if (r->vehicle) at = at + Vec{-2.4f, 0, 0}.Turned(heading / 57.29578f);  // beside the car
  // The body belongs to free roam's script, which deletes it in RoamTick.
  g.Call(kSetEntityVisible, {r->ped, 0});
  g.Call(kSetEntityCollision, {r->ped, 0, 0});
  r->handed = true;
  REXLOG_INFO("[online] roam: {} goes into the duel", r->name);
  return true;
}

// Those of the lobby stay for less than a duel needs: only what has the player to itself sends them away.
bool LobbyAway(const Game& g) {
  for (uint32_t at : {kShops, kStart, kPlayerOk})
    if (!g.HasGlobal(at)) return true;
  if (g_match.thread || g_match.mode == Mode::kImpromptu || g.Global(kStart) != kIdle) return true;
  const uint32_t mine = PlayerInfo(0), state = PlayerState(0), lobby = g.Global(mine + 163);
  if (!g.Dead(g.Call(kPlayerPedId, {})) && g.Global(state) != 4) return true;  // not kPlayerOk: free roam clears and sets it anew every frame, and this may come in between
  return g.Global(mine) != kNone || (g.Global(mine + 14) & 1) || (g.Global(mine + 49) & 1) || (lobby >= 1 && lobby <= 37) || g.Global(kInCutscene) || g.Call(kIsCutsceneActive, {}) || g.Global(kNotPlain) ||
         g.Call(kIsInTutorialSession, {}) || g.Call(kIsPlayerSwitchInProgress, {});
}

bool Indoors(const Game& g) {
  const uint32_t mine = PlayerInfo(0);
  return g.HasGlobal(kShops) && (int32_t(g.Global(mine + 239)) > 0 || (g.Global(mine + 237) & 3) || int32_t(g.Global(kShops)) > 0);
}

// Once a frame, from free roam's own script and before it looks at anyone.
void RoamTick(const Game& g) {
  if (const uint32_t id = rd(g.base, g.Thread() + 4); id != g_roam.thread_id) {
    for (Roamer& r : g_roam.people) ShowTag(g, r, false);  // the rest went with the script
    if (g.HasGlobal(kPlayerOk) && g.HasGlobal(PlayerInfo(1))) CloseWindow(g, "free roam began anew");
    g_window = {}, g_roam = {};
    g_roam.thread_id = id;
    for (size_t i = 0; i < kMost; i++) g_roam.people[i].who = i;
  }
  const size_t wanted = size_t(std::clamp(int(REXCVAR_GET(gtav_online_roamers)), 0, int(kMost)));
  if (!wanted && g_window.people.empty() &&
      std::none_of(g_roam.people.begin(), g_roam.people.end(), [](const Roamer& r) { return r.ped != 0; }))
    return;

  You you;
  you.ped = g.Call(kPlayerPedId, {}), you.now = g.Call(kGetNetworkTime, {});
  you.dead = g.Dead(you.ped) || !g.Call(kIsPlayerPlaying, {0});
  you.at = g.Coords(you.ped);
  you.vehicle = g.Call(kGetVehiclePedIsIn, {you.ped, 0});
  const char* busy = Busy(g, you);
  if (busy != g_roam.busy) REXLOG_INFO("[online] roam: {}", busy ? busy : "nothing in the way");
  if (busy) {
    g_roam.busy = busy, g_roam.free_since = 0;
    for (Roamer& r : g_roam.people)  // the one of the duel stays until it has them
      if (busy != kDuel || r.who || r.handed || you.now - g_roam.free_at > 10000) GoAway(g, r, you);
    if (g.HasGlobal(kPlayerOk)) CloseWindow(g, busy);
    return;
  }
  g_roam.busy = nullptr, g_roam.free_at = you.now;
  if (!g_roam.free_since) g_roam.free_since = you.now;
  if (!you.dead) g_roam.died_at = 0;
  else if (!g_roam.died_at) g_roam.died_at = you.now;
  you.passive = g.Global(kPassive) != 0;
  you.shooting = !you.dead && g.Call(kIsPedShooting, {you.ped});
  g.Call(kGetFinalRenderedCamCoord, {}, &g_match.viewer);  // what WalkTo and DriveTo go by

  if (you.dead) WhoWasIt(g, you);
  KeepWindow(g, you);

  const bool may_come = !you.dead && you.now - g_roam.free_since > 8000 && int32_t(you.now - g_roam.next_at) >= 0 &&
                        g.Call(kIsScreenFadedIn, {}) && !g.Call(kGetInteriorFromEntity, {you.ped});
  bool came = false;
  for (size_t i = 0; i < kMost; i++) {
    Roamer& r = g_roam.people[i];
    if (i >= wanted) {
      GoAway(g, r, you);
    } else if (r.ped) {
      Live(g, r, you, uint32_t(i));
    } else if (may_come && !came && int32_t(you.now - r.due) >= 0) {
      came = true;
      if (!r.vehicle_model) {
        static constexpr uint32_t kCars[] = {Joaat("asterope"), Joaat("fugitive"), Joaat("buffalo"), Joaat("sultan"),
                                             Joaat("baller"),   Joaat("dominator"), Joaat("felon"),  Joaat("oracle")};
        const uint32_t car = kCars[Random(int(std::size(kCars)))];
        r.drives = Random(2) && g.Call(kIsModelInCdimage, {car});
        if (r.drives) r.vehicle_model = car;
      }
      if (r.drives ? !ModelsReady(g, {r.vehicle_model}) : !ModelsReady(g)) continue;
      const bool here = Appear(g, r, you);
      g_roam.next_at = you.now + (here ? 6000u : 2000u);
    }
  }
  Challenge(g, you);
}

}  // namespace gtav::online::bots
