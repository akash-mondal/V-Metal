// gtav - heists without an apartment and without the add-on pack; see online_bots_coop.cpp.
//
// A heist normally begins in an apartment: its script moves the crew in front of the house and gives
// the word to begin. Here the job is started like any other, so both are done for it: the crew
// stands in the street before Eclipse Towers, where these jobs also leave their first cars, with a
// car of their own.

#include "online_bots_mission.h"

#include <cstring>
#include <map>

namespace gtav::online::bots {

namespace {

constexpr uint32_t kGo = 2401220;  // the word to begin
constexpr uint32_t kCrewCar = Joaat("granger");
constexpr Vec kStreet{-774.0f, 306.5f, 85.7f};
constexpr Vec kKerb{-783.0f, 293.5f, 85.0f};
constexpr float kKerbHeading = 270.0f;

enum : uint32_t {
  kLoadSceneAt = 0x82CF1110,
  kIsSceneLoaded = 0x82CF1170,
  kStopLoadScene = 0x82CD7520,
  kTogglePausedRenderphases = 0x82C7D8F0,
  kResetPausedRenderphases = 0x82C6AD50,
  kStopScreenEffects = 0x82C6AE98,
  kFadeIn = 0x82C76758,
  kCamHeading = 0x82C76970,
  kCamPitch = 0x82C76A08,
  kSetPlayerControl = 0x82CE8BE8
};

// A job may end in the garage or the planning room of the crew's apartment: at the doors of the
// same house instead.
constexpr Vec kGarage{-795.9f, 307.8f, 84.7f}, kDoor{-777.0f, 312.5f, 84.7f};
void MoveDeliveries(const Mission& m) {
  constexpr uint32_t kTo = 2225, kRadius = 2329, kKind = 2347;
  enum : uint32_t { kAround = 0, kPlanningRoom = 2, kInGarage = 4 };
  for (int t = 0; t < m.Teams(); t++)
    for (uint32_t r = 0; r < Mission::kRules; r++) {
      const uint32_t team = m.TeamAt(t), kind = m.g.Global(team + kKind + r);
      if (kind != kPlanningRoom && kind != kInGarage) continue;
      const Vec& to = kind == kInGarage ? kGarage : kDoor;
      for (uint32_t i = 0; i < 3; i++) m.g.SetGlobal(team + kTo + 3 * r + i, F(i == 0 ? to.x : i == 1 ? to.y : to.z));
      m.g.SetGlobal(team + kRadius + r, F(6.0f)), m.g.SetGlobal(team + kKind + r, kAround);
      REXLOG_INFO("[online] team {} rule {}: delivered at the {} of the house", t, r, kind == kInGarage ? "garage" : "door");
    }
}

// The name of the job that follows this one as its second part, as a place in the globals; 0 when there is none.
constexpr uint32_t kLastScene = 1592429 + 52930;  // its number in the job file
uint32_t NextPart(const Mission& m) {
  constexpr uint32_t kPart = 11790, kNext = 1592429 + 52625 + 1, kWords = 6, kStrandFlags = 2398320;
  const uint32_t part = m.Get(kPart), next = kNext + kWords * (part < 2 ? part : 0);
  // An empty name is a zero at its beginning; behind that the name of the job before may still stand.
  return m.g.Global(kStrandFlags) & 1 || !(m.g.Global(next) >> 24) ? 0 : next;
}
bool g_pack = false;    // the add-on pack is there, with its scenes
bool g_parted = false;  // this one is the first of two parts

// The scene at the end of the job, one of the pack's.
void NoLastScene(const Mission& m) {
  constexpr uint32_t kChosen = 13268, kThenHome = 2398881, kParty = 2400890;
  if (NextPart(m)) g_parted = true;  // with a scene between them or, as in the bank, without one
  const bool shown = g_parted && g_pack;  // the scene between two parts brings the second one
  if (!shown) m.g.SetGlobal(kLastScene, 0);
  // The crew's party after a finale is a scene too: the result alone, as after a set-up.
  constexpr uint32_t kSteps = 10029, kResultStarted = 1u << 7, kPartyReady = 2400892;
  m.g.SetGlobal(kParty, 0);
  if (m.Get(kSteps) & kResultStarted) m.g.SetGlobal(kPartyReady, 1);
  m.g.SetGlobal(kThenHome, 0);  // and nobody wakes up in the apartment after it
  // Nor is anybody taken to the leader's apartment, which nobody began the job from: they stay where they are.
  constexpr uint32_t kAfterwards = 1592429 + 65557 + 1, kApartment = 22, kApartmentToo = 23;
  for (int t = 0; t < m.Teams(); t++)
    if (const uint32_t to = m.g.Global(kAfterwards + t); to == kApartment || to == kApartmentToo) m.g.SetGlobal(kAfterwards + t, ~0u);
  if (!shown) m.Set(kChosen, 0);
}

bool g_from_home = false;

// Between the parts the game shows a scene, and the launcher has the second ready when it is over. The script tells it so
// only in a heist from the apartment, or when the crew stands where that scene is; it is told here in any case.
void SecondPartFollows(const Mission& m) {
  constexpr uint32_t kEnd = 9148, kNoScene = 1u << 21, kStrand = 2398317, kFlags = kStrand + 3, kNextId = kStrand + 5;
  constexpr uint32_t kActive = 1u << 0, kShown = 1u << 1, kNamed = 1u << 8, kWords = 6;
  const Game& g = m.g;
  const uint32_t next = NextPart(m);
  const int own = g_match.side[0];
  if (!g_parted || !next || m.Rule(own) + 1 < std::min(Mission::kRules, g.Global(m.TeamAt(own) + 38)) || m.Flag(20 + uint32_t(own))) return;
  if (!(g.Global(kFlags) & kNamed)) {
    if (int(g.Global(kStrand)) < 0) g.SetGlobal(kStrand, 0);
    for (uint32_t i = 0; i < kWords; i++) g.SetGlobal(kNextId + i, g.Global(next + i));
    g.SetGlobal(kFlags, g.Global(kFlags) | kNamed);
    REXLOG_INFO("[online] this job has a second part");
  }
  if (!(m.Get(kEnd) & kNoScene) || g.Global(kFlags) & kActive) return;
  g.SetGlobal(kFlags, g.Global(kFlags) | kActive | kShown);
  // Where the player goes after the job: straight to that one.
  constexpr uint32_t kGoTo = 1660692, kNextJob = 8, kShared = 2390202 + 180;
  for (const uint32_t i : {0u, 3u, 4u, 7u, 22u, 23u, 24u}) g.SetGlobal(kGoTo + i, 0);
  g.SetGlobal(kGoTo + 10, ~0u), g.SetGlobal(kGoTo + 9, kNextJob);
  g.SetGlobal(2400549, 1), g.SetGlobal(2399521, kNextJob), g.SetGlobal(kShared, kNextJob);
  for (uint32_t i = 0; i < 3; i++) g.SetGlobal(kShared + 1 + i, 0);
  for (uint32_t i = 0; i < kWords; i++) g.SetGlobal(kGoTo + 16 + i, g.Global(next + i)), g.SetGlobal(kShared + 4 + i, g.Global(next + i));
  const uint32_t info = PlayerInfo(0);
  g.SetGlobal(info + 5, 0), g.SetGlobal(info + 12, 0);
  g.SetGlobal(info + 49, g.Global(info + 49) & ~(1u << 12 | 1u << 23));
  REXLOG_INFO("[online] the second part follows without the scene between them");
}

// Into the log: every change of what decides on the second part, from the last rule on.
void LogParts(const Mission& m) {
  static std::array<uint32_t, 14> s_last;
  const Game& g = m.g;
  const int own = g_match.side[0];
  if (m.Rule(own) + 1 < std::min(Mission::kRules, g.Global(m.TeamAt(own) + 38))) return;
  const std::array<uint32_t, 14> is{m.Get(9148), m.Get(9149), m.Get(9151), m.Get(11790), m.Get(13268), g.Global(kLastScene), g.Global(2398317), g.Global(2398319),
                                    g.Global(2398320), g.Global(1660692 + 9), g.Global(1660692 + 16), NextPart(m), uint32_t(m.Flag(20 + uint32_t(own))), uint32_t(g_parted)};
  if (is == s_last) return;
  s_last = is;
  REXLOG_INFO("[online] parts: end {:X} {:X} {:X} part {} chosen {} scene {} | strand {} step {} flags {:X} | go-to {} {:X} | next {} flag20 {} parted {}", is[0], is[1], is[2],
              int(is[3]), is[4], is[5], int(is[6]), is[7], is[8], is[9], is[10], is[11], is[12], is[13]);
}

enum class Entry { kWaiting, kLoading, kIn };
Entry g_entry = Entry::kWaiting;
uint32_t g_entry_at = 0;

uint32_t g_second_from = 0;  // the first part ended then, the second goes on from where it left everybody

// The first part of a job from its beginning, not a later attempt from half way.
bool FromTheBeginning(const Mission& m) {
  constexpr uint32_t kSceneTakes = 240000;
  const Game& g = m.g;
  const bool second_part = (g.Global(2398320) & 1) || (g_second_from && g.Call(kGetNetworkTime, {}) - g_second_from < kSceneTakes), again = g.Global(1660714) || g.Global(1660715);
  return !second_part && !again && m.Rule(g_match.side[0]) == 0;
}

void Place(const Game& g, uint32_t ped, const Vec& at, float heading) {
  g.Call(kSetEntityCoords, {ped, F(at.x), F(at.y), F(at.z - 1.0f), 1, 0, 0, 1});
  g.Call(kSetEntityHeading, {ped, F(heading)});
}

// The player is held, and with nothing that carries them, until the apartment's script lets them go.
void LetGo(const Game& g, uint32_t own) {
  g.Call(kSetEntityCollision, {own, 1, 0});
  g.Call(kSetEntityVisible, {own, 1, 0});
  g.Call(kFreezeEntityPosition, {own, 0});
  g.Call(kSetPlayerControl, {0, 1, 0});
  g.Call(kCamHeading, {F(0.0f)});
  g.Call(kCamPitch, {F(0.0f), F(1.0f)});
}

// The script leaves the picture frozen for the apartment's to go on from.
void Unfreeze(const Game& g) {
  for (int i = 0; i < 2; i++) g.Call(kTogglePausedRenderphases, {1});
  g.Call(kResetPausedRenderphases, {});
  g.Call(kStopScreenEffects, {});
}
void ShowPicture(const Game& g) {
  Unfreeze(g);
  g.SetGlobal(1312435, 0);
  g.Call(kFadeIn, {800});
}

}  // namespace

namespace {
bool IsJob(const Game& g, std::string_view id) {
  return std::string_view(reinterpret_cast<const char*>(g.base + g.GlobalAt(1581893)), id.size()) == id;
}
}  // namespace

// Begun at the planning board of the player's own apartment, with the add-on pack: the game's scripts
// do all of it themselves.
bool InOwnFlat(const Game& g) {
  constexpr uint32_t kInside = 1660211;
  return g.Global(kInside) != 0 && g.Call(kIsModelInCdimage, {Joaat("hydra")}) != 0;
}
void SetHeistFromHome(bool home) {
  if (home != g_from_home) REXLOG_INFO("[online] heist {}", home ? "from the apartment" : "from anywhere");
  g_from_home = home;
}
bool HeistFromHome() { return g_from_home; }

// Some jobs are in two parts, with a scene between them. The game opens the second when the crew
// stands at its marker, which may be streets away from where the scene has left everyone: it is
// moved to the player.
bool SecondPartNext(const Game& g) {
  constexpr uint32_t kFlags = 2398320;
  return g.HasGlobal(kFlags) && (g.Global(kFlags) & 1);
}
void SecondPart(const Game& g) {
  constexpr uint32_t kStep = 2398319, kWaitsForIt = 8, kMarkers = 2359697, kMarkerSize = 26, kMarkerCount = 1311741;
  constexpr uint32_t kAt = 3, kFlags = 13, kForced = 1u << 14, kLookAgain = 1u << 16, kLookNow = 1310987 + 14;
  if (g.HasGlobal(kStep + 1)) {  // into the log
    static std::array<uint32_t, 6> s_last;
    const std::array<uint32_t, 6> is{g.Global(2398317), g.Global(kStep), g.Global(kStep + 1), g.Global(1660692 + 3), g.Global(1660692 + 9), g.Global(PlayerInfo(0))};
    if (is != s_last) REXLOG_INFO("[online] parts, outside: strand {} step {} flags {:X} | go-to {} kind {} | in {}", int(is[0]), is[1], is[2], is[3], is[4], is[5]);
    s_last = is;
  }
  if (!SecondPartNext(g) || g.Global(kStep) > kWaitsForIt || g.Global(PlayerInfo(0)) == 0) return;
  // Until the scene is over it is kept away: where the first part ends at the marker, the second would begin at once,
  // before its file is there, and be called off.
  const bool begins = g.Global(kStep) == kWaitsForIt;
  constexpr float kNear = 300.0f, kAway = 2000.0f;
  const Vec here = g.Coords(g.Call(kPlayerPedId, {}));
  for (uint32_t i = 0; i < std::min(1000u, g.Global(kMarkerCount)); i++) {
    const uint32_t marker = kMarkers + kMarkerSize * i;
    if (!(g.Global(marker + kFlags) & kForced)) continue;
    const Vec at{AsFloat(g.Global(marker + kAt)), AsFloat(g.Global(marker + kAt + 1)), AsFloat(g.Global(marker + kAt + 2))};
    if (begins ? Distance(at, here) < 1.0f : Distance(at, here) > kNear) continue;
    const float up = begins ? 0.0f : kAway;
    g.SetGlobal(marker + kAt, F(here.x)), g.SetGlobal(marker + kAt + 1, F(here.y)), g.SetGlobal(marker + kAt + 2, F(here.z + up));
    g.SetGlobal(marker + kFlags, g.Global(marker + kFlags) | kLookAgain), g.SetGlobal(kLookNow, 1);
    if (begins) REXLOG_INFO("[online] the second part begins here, not {:.0f} m away", Distance(at, here));
    else REXLOG_INFO("[online] the second part waits for the scene, its marker was {:.0f} m away", Distance(at, here));
  }
}

// Whoever leads a heist pays for the set-up and shares the take. Here the player pays nobody: nothing
// for the set-up, and all of the take is theirs.
void HeistMoney(const Game& g) {
  constexpr uint32_t kSetupCost = 2384008, kMostForOne = 262145 + 6760, kLeastForOne = 262145 + 6844;
  if (!g.HasGlobal(kSetupCost) || !g.HasGlobal(kLeastForOne)) return;
  if (g.Global(kSetupCost)) g.SetGlobal(kSetupCost, 0);
  if (g.Global(kMostForOne) != 100) g.SetGlobal(kMostForOne, 100), g.SetGlobal(kLeastForOne, 0);
}

// The leader may take any part at the board. When a part has more people than it may have, the last
// computer player on it who was not just given it takes the one that lacks somebody.
void ShareParts(const Game& g) {
  // The parts as they are drawn and as they are sent, who stands in which row, the row being changed.
  constexpr uint32_t kPart = 1670997, kSent = 1666042, kWho = 1671006, kCursor = 1668175, kEdits = 4, kRow = 1670976;
  constexpr uint32_t kDrawAgain = 1670806, kTeams = 1592446, kLeast = 1592449, kMost = 1592454;
  if (g.Global(kCursor) == kEdits) return;  // still turning it
  const uint32_t edited = g.Global(kRow);
  const int teams = std::clamp(int(g.Global(kTeams)), 1, 4);
  std::array<int, 4> size{};
  for (uint32_t i = 0; i < 4; i++) {
    if (int(g.Global(kWho + i)) < 0) continue;
    const int part = int(g.Global(kPart + i));
    if (part < 0 || part >= teams || part != int(g.Global(kSent + i))) return;  // none yet, or on its way
    size[size_t(part)]++;
  }
  for (int t = 0; t < teams; t++) {
    const int most = int(g.Global(kMost + uint32_t(t)));
    if (most <= 0 || size[size_t(t)] <= most) continue;
    int lacks = -1;
    for (int o = 0; o < teams && lacks < 0; o++)
      if (size[size_t(o)] < std::max(1, int(g.Global(kLeast + uint32_t(o))))) lacks = o;
    if (lacks < 0) return;
    for (uint32_t i = 4; i-- > 0;) {
      if (int(g.Global(kWho + i)) <= 0 || i == edited || int(g.Global(kPart + i)) != t) continue;
      g.SetGlobal(kPart + i, uint32_t(lacks)), g.SetGlobal(kSent + i, uint32_t(lacks));
      g.SetGlobal(kDrawAgain, 1);
      REXLOG_INFO("[online] board: row {} takes part {}, for {} was full", i, lacks, t);
      return;
    }
  }
}

// The board where the crew of a finale gets its parts and its shares. Everybody has to say that they
// are ready; the computer players do so when they have had a look at it.
void CrewBoard(const Game& g, uint32_t bots, uint32_t now) {
  constexpr uint32_t kShare = 1670991, kNobodys = 4, kWho = 1671006, kConfirmed = 1670983;
  constexpr uint32_t kReady = 218, kIsReady = 6, kInScene = 1674424;
  static uint32_t since = 0, last = 0;
  if (now - last > 3000) since = 0;
  last = now;
  if (g.Global(kInScene) || !g.Global(kConfirmed)) return void(since = 0);
  if (!since) since = now;
  for (uint32_t i = 0; i < 4; i++)
    if (const uint32_t share = g.Global(kWho + i) == 0 ? 100 : 0; g.Global(kShare + i) != share) g.SetGlobal(kShare + i, share);
  g.SetGlobal(kShare + kNobodys, 0);
  ShareParts(g);
  for (uint32_t p = 1; p <= bots; p++)
    if (now - since > 4000 + 2500 * p && g.Global(PlayerState(p) + kReady) != kIsReady) g.SetGlobal(PlayerState(p) + kReady, kIsReady);
}

// The part someone has on that board; -1 when they have none.
int PartOnBoard(const Game& g, uint32_t player) {
  constexpr uint32_t kWho = 1671006, kPart = 1670997;
  for (uint32_t i = 0; i < 4; i++)
    if (g.Global(kWho + i) == player) return int(g.Global(kPart + i));
  return -1;
}

// The part somebody has played a job in is theirs again in the next try, by job. It is written down in the
// job itself: until then it can be changed.
namespace {
std::map<std::string, int> g_chosen;
std::string JobId(const Game& g) {
  const char* id = reinterpret_cast<const char*>(g.base + g.GlobalAt(1581893));
  return std::string(id, strnlen(id, 23));
}
void PartChosen(const Game& g) {
  const int part = int(g.Global(PlayerInfo(0) + 103)), teams = int(g.Global(1592446));
  if (part < 0 || part >= teams || teams < 2) return;
  const std::string job = JobId(g);
  if (job.empty()) return;
  const auto [kept, first] = g_chosen.try_emplace(job, part);
  if (!first && kept->second == part) return;
  kept->second = part;
  REXLOG_INFO("[online] heist: the player is in part {}", part);
}
}  // namespace

// The part of a heist the player gets unless they choose another: the one with the most to do that
// team mates cannot. The first one, but for these; or the one they had before.
int HeistPart(const Game& g) {
  if (const auto it = g_chosen.find(JobId(g)); it != g_chosen.end() && it->second < int(g.Global(1592446))) return it->second;
  struct Part {
    std::string_view job;
    int side;
  };
  constexpr Part kParts[] = {{"_T5Vz_ZV", 1}, {"hAxpqxAb", 1}, {"OUiCb822", 1}, {"ISSREsbr", 2}, {"QG2qSGgw", 1}};
  for (const Part& part : kParts)
    if (IsJob(g, part.job)) return part.side;
  return 0;
}

// ---- what certain jobs lack ---------------------------------------------------------------------

namespace {

struct Steps {
  bool jumped = false, plane_gone = false, ride_there = false, prisoner_down = false;
  int deck = 0;
  uint32_t at = 0, prisoner_told = 0;
} g_steps;

void Put(const Game& g, uint32_t vehicle, const Vec& at, float heading, bool on_ground) {
  g.Call(kSetEntityCoords, {vehicle, F(at.x), F(at.y), F(at.z), 0, 0, 0, 1});
  g.Call(kSetEntityHeading, {vehicle, F(heading)});
  if (!on_ground) return;
  g.Call(kSetVehicleOnGroundProperly, {vehicle});
  g.Call(kSetVehicleForwardSpeed, {vehicle, F(0.0f)});
}

// The jet stands on a ship that is not there: from the coast on it is in the air at once.
void TakeTheJet(const Mission& m, uint32_t now) {
  const Game& g = m.g;
  constexpr uint32_t kJet = 3, kDeckBegins = 2, kInTheJet = 6;
  constexpr uint32_t kFadeOut = 0x82C76768;
  const int own = g_match.side[0];
  const uint32_t rule = m.Rule(own), jet = m.Vehicle(kJet);
  if (rule < kDeckBegins || rule > kInTheJet || !jet) return;
  if (g_steps.deck == 0) g.Call(kFreezeEntityPosition, {jet, 1}), g_steps.deck = 1;
  if (rule < kInTheJet) return PassRule(m, own, now);
  const uint32_t player = g.Call(kPlayerPedId, {});
  if (g_steps.deck == 1) {
    g.Call(kFadeOut, {500});
    g_steps.deck = 2, g_steps.at = now;
  } else if (g_steps.deck == 2 && now - g_steps.at > 900) {
    const Vec at = g.Coords(jet);
    g.Call(kSetPedIntoVehicle, {player, jet, kNone});
    g.Call(kFreezeEntityPosition, {jet, 0});
    g.Call(kSetEntityCoordsNoOffset, {jet, F(at.x), F(at.y), F(350.0f), 0, 0, 0});
    g.Call(kSetEntityHeading, {jet, F(HeadingOf(Vec{1731.8f, 3309.3f, 0} - at))});
    g.Call(kSetVehicleEngineOn, {jet, 1, 1});
    g.Call(kControlLandingGear, {jet, 1});
    g.Call(kSetVehicleForwardSpeed, {jet, F(85.0f)});
    g.Call(kFadeIn, {500});
    g_steps.deck = 3;
    REXLOG_INFO("[online] no ship to start from: in the jet, in the air");
  }
}

// A jump out of a plane, and a helicopter on the beach when nobody has brought one.
void PrisonBreak(const Mission& m, uint32_t now) {
  const Game& g = m.g;
  constexpr uint32_t kPlane = 3, kHelicopter = 5, kRashkovsky = 4, kCritical = 11320, kScene = 6522, kShots = 6521;
  constexpr Vec kLanding{2676.0f, -917.0f, 2.0f};
  const uint32_t rule = m.Rule(g_match.side[0]), plane = m.Vehicle(kPlane), player = g.Call(kPlayerPedId, {});
  const Vec you = g.Coords(player);
  constexpr uint32_t kOnTheBeach[] = {15, 12, 15, 11};  // the rule at which each team is out of it
  if (rule < kOnTheBeach[size_t(g_match.side[0])]) return;
  if (!g_steps.jumped) {
    // With the add-on pack the job's own scene does it, but some frames after the rule has begun: not before
    // it is over, or has not come after all.
    if (m.Get(kScene) || m.Get(kShots)) return void(g_steps.at = now);
    if (!g_steps.at) g_steps.at = now;
    const bool pack = g.Call(kIsModelInCdimage, {Joaat("hydra")}) != 0, aboard = plane && g.Call(kIsPedInVehicle, {player, plane, 0});
    if (pack && aboard && now - g_steps.at < 6000) return;
    g_steps.jumped = true, g_steps.at = now;
    for (int t = 0; t < m.Teams(); t++) m.Set(kCritical + uint32_t(t), m.Get(kCritical + uint32_t(t)) & ~(1u << kPlane));
    if (!plane || !g.Call(kIsPedInVehicle, {player, plane, 0})) return;
    constexpr uint32_t kParachute = 0xFBAB5776;
    const Vec out = g.Coords(plane) + Vec{0, 0, -6.0f};
    g.Call(kGiveWeaponToPed, {player, kParachute, 1, 0, 0});
    g.Call(kClearPedTasksImmediately, {player});
    g.Call(kSetEntityCoordsNoOffset, {player, F(out.x), F(out.y), F(out.z), 0, 0, 0});
    REXLOG_INFO("[online] out of the plane, with a parachute");
    return;
  }
  const uint32_t prisoner = m.Thing(m.Get(13923 + kRashkovsky));
  const bool prisoner_in = plane && prisoner && !g.Dead(prisoner) && g.Call(kIsPedInVehicle, {prisoner, plane, 0});
  if (prisoner && !g_steps.prisoner_down && !g.Dead(prisoner) && (prisoner_in || AsFloat(g.Call(kGetHeightAboveGround, {prisoner})) > 5.0f))
    g_steps.prisoner_down = PersonJumps(g, prisoner, kLanding + Vec{-9.0f, 11.0f, 0}, now);
  // Nobody has to bring them any further. On their own they would go back to where they were met, and be put there
  // after 20 seconds: they stay with the crew on the beach.
  if (g_steps.prisoner_down && prisoner && !g.Dead(prisoner) && now - g_steps.prisoner_told > 5000 && Distance2D(g.Coords(prisoner), kLanding) < 200) {
    constexpr uint32_t kTaskTurnPedToFaceEntity = 0x82D3D3D8;
    g_steps.prisoner_told = now;
    g.Call(kTaskTurnPedToFaceEntity, {prisoner, player, uint32_t(-1)});
  }
  if (!g_steps.plane_gone && now - g_steps.at > 9000) {
    // Not with somebody still in it: they jump by themselves.
    const bool taken = prisoner_in || (plane && std::any_of(g_match.bots.begin(), g_match.bots.end(), [&](const Bot& bot) { return bot.ped && g.Call(kIsPedInVehicle, {bot.ped, plane, 0}); }));
    if (!taken || now - g_steps.at > 90000) {
      g_steps.plane_gone = true;
      uint32_t empty = plane;
      if (taken) REXLOG_WARN("[online] HELPED: the plane goes with somebody of the crew still in it");
      if (plane && !g.Call(kIsPedInVehicle, {player, plane, 0})) g.Delete(empty);
    }
  }
  if (const uint32_t ride = m.Vehicle(kHelicopter); ride && !g_steps.ride_there && Distance2D(you, kLanding) < 300 && PlayerBehind(g, g.Call(kGetPedInVehicleSeat, {ride, kNone})) < 0) {
    g_steps.ride_there = true;
    if (Distance(g.Coords(ride), kLanding) < 60) return;
    Vec at = kLanding;
    if (g.Call(kGetGroundZ, {F(at.x), F(at.y), F(at.z + 40.0f), g.Scratch()})) at.z = AsFloat(rd(g.base, g.Scratch())) + 0.8f;
    for (uint32_t p = 1; p <= g_match.bots.size(); p++)
      if (Bot& bot = g_match.bots[p - 1]; bot.ped && g.Call(kIsPedInVehicle, {bot.ped, ride, 0})) {
        DropErrand(m, p);
        g.Call(kClearPedTasksImmediately, {bot.ped});
        Place(g, bot.ped, at + Vec{-6.0f, float(p), 1.0f}, 90.0f);
      }
    g.Call(kSetVehicleFixed, {ride});
    Put(g, ride, at, 60.0f, true);
    REXLOG_WARN("[online] HELPED: nobody has brought the helicopter, it is put on the beach");
  }
}

// The prison guards shout "stop" with a line of a text block that only the job's conversations load. When a
// guard sees somebody before the first of those, the line is missing and the job's script ends on it.
void GuardsWords(const Game& g, uint32_t now) {
  constexpr uint32_t kHasText = 0x82C80B10, kRequestText = 0x82C80AF0, kSlot = 13;
  static uint32_t asked = 0;
  if (now - asked < 1000) return;
  asked = now;
  if (!g.Call(kHasText, {kSlot})) g.Call(kRequestText, {TextAt(g, "PBFAU"), kSlot});
}

// The player's own apartment lets them out at its door. The crew was up there with them and comes out of the same door,
// with a car at the next kerb for those who have none.
void ComeOutTogether(const Mission& m, uint32_t own_game, uint32_t now) {
  const Game& g = m.g;
  if (g_entry == Entry::kIn || own_game < 9) return;
  if (g_entry == Entry::kWaiting) {
    g_entry = FromTheBeginning(m) ? Entry::kLoading : Entry::kIn, g_entry_at = now;
    return;
  }
  const uint32_t own = g.Call(kPlayerPedId, {});
  const bool ready = ModelsReady(g, {kCrewCar});
  if (now - g_entry_at < 60000 && (g.Call(kGetInteriorFromEntity, {own}) || (!ready && now - g_entry_at < 9000))) return;
  g_entry = Entry::kIn;
  if (g.Call(kGetInteriorFromEntity, {own})) return;
  const Vec you = g.Coords(own);
  const float heading = AsFloat(g.Call(kGetEntityHeading, {own}));
  int i = 0;
  for (Bot& bot : g_match.bots) {
    if (!bot.ped || Distance2D(g.Coords(bot.ped), you) < 60.0f || g.Call(kGetVehiclePedIsIn, {bot.ped, 0})) continue;
    i++;
    Place(g, bot.ped, you + Vec{(i & 1 ? 1.6f : -1.6f) * float((i + 1) / 2), -0.8f, 0}.Turned(heading * 0.01745329f), heading);
    g.Call(kFreezeEntityPosition, {bot.ped, 0});
  }
  if (!i) return;
  const uint32_t answer = g.Scratch();
  if (ready && g.Call(kGetClosestVehicleNodeWithHeading, {F(you.x), F(you.y), F(you.z), answer, answer + 12, 1, F(3.0f), 0})) {
    Vec at{AsFloat(rd(g.base, answer)), AsFloat(rd(g.base, answer + 4)), AsFloat(rd(g.base, answer + 8))};
    float way = AsFloat(rd(g.base, answer + 12));
    if (Distance2D(you, kStreet) < 60.0f) at = kKerb, way = kKerbHeading;
    else at = at + Vec{4.2f, 0, 0}.Turned(way * 0.01745329f);  // at the side of the road
    if (const uint32_t car = g.Call(kCreateVehicle, {kCrewCar, F(at.x), F(at.y), F(at.z), F(way), 0, 0})) g.Call(kSetVehicleOnGroundProperly, {car});
  }
  REXLOG_INFO("[online] {} of the crew come out with the player at {:.0f} {:.0f} {:.0f}", i, you.x, you.y, you.z);
}

}  // namespace

void HeistJobTick(const Mission& m, uint32_t now) {
  const bool pack = m.g.Call(kIsModelInCdimage, {Joaat("hydra")}) != 0;  // the add-on pack is there
  if (!pack && (IsJob(m.g, "Htoso5jO") || IsJob(m.g, "0psDCyma"))) TakeTheJet(m, now);
  if (IsJob(m.g, "ISSREsbr")) PrisonBreak(m, now), GuardsWords(m.g, now);
}

void HeistTick(const Mission& m, uint32_t own_game, uint32_t now) {
  const Game& g = m.g;
  if (own_game == 9 && (g_match.frame & 63) == 0) PartChosen(g);
  if (g_from_home) return ComeOutTogether(m, own_game, now);
  g_pack = g.Call(kIsModelInCdimage, {Joaat("hydra")}) != 0;
  NoLastScene(m);
  SecondPartFollows(m);
  LogParts(m);
  if (g_entry == Entry::kIn) return;
  const uint32_t own = g.Call(kPlayerPedId, {});
  if (g_entry == Entry::kWaiting) {
    if (own_game == 0) g.SetGlobal(kGo, 1);
    if (own_game < 9) return;
    MoveDeliveries(m);
    g_entry_at = now;
    if (!FromTheBeginning(m)) {
      LetGo(g, own);
      ShowPicture(g);
      g_entry = Entry::kIn;
      return;
    }
    Place(g, own, kStreet, 180.0f);
    g.Call(kFreezeEntityPosition, {own, 1});
    g.Call(kLoadSceneAt, {F(kStreet.x), F(kStreet.y), F(kStreet.z), F(120.0f), 0});
    g_entry = Entry::kLoading;
    return;
  }
  const bool ready = g.Call(kIsSceneLoaded, {}) && ModelsReady(g, {kCrewCar}) && !g.Call(kIsEntityWaitingForWorldCollision, {own});
  if (now - g_entry_at < 1000 || (!ready && now - g_entry_at < 9000)) return;
  g.Call(kStopLoadScene, {});
  Place(g, own, kStreet, 180.0f);
  LetGo(g, own);
  int i = 0;
  for (Bot& bot : g_match.bots) {
    if (!bot.ped) continue;
    i++;
    Place(g, bot.ped, kStreet + Vec{(i & 1 ? 1.6f : -1.6f) * float((i + 1) / 2), 0.8f, 0}, 180.0f);
    g.Call(kFreezeEntityPosition, {bot.ped, 0});
  }
  if (const uint32_t car = g.Call(kCreateVehicle, {kCrewCar, F(kKerb.x), F(kKerb.y), F(kKerb.z), F(kKerbHeading), 0, 0})) g.Call(kSetVehicleOnGroundProperly, {car});
  ShowPicture(g);
  g_entry = Entry::kIn;
  REXLOG_INFO("[online] the crew is in the street after {} ms, scene {}", now - g_entry_at, ready ? "ready" : "not ready");
}

// Nobody sets out before the crew stands in the street.
bool HeistHolds() { return g_entry == Entry::kLoading; }

void HeistEnd(const Game& g) {
  g_entry = Entry::kWaiting, g_steps = {}, g_parted = false;
  g_second_from = SecondPartNext(g) ? std::max(1u, g.Call(kGetNetworkTime, {})) : 0;
}

// The result of a heist is shown by a script of its own, which is ended with all the others when
// free roam starts again. It is then still down as running, and free roam leaves everything to it:
// the player stays where they are, unseen, without controls, behind a black screen or a still
// picture.
void AfterHeist(const Game& g) {
  constexpr uint32_t kResult = 2400857, kShown = kResult + 32, kWaits = 1665642;
  constexpr uint32_t kCelebrations = Joaat("celebrations"), kMission = 0x6C2CE225, kFreemode = 0xC875557D;
  constexpr uint32_t kThreadsRunning = 0x82D1FEC8, kStopRenderingCams = 0x82C758E0, kDestroyAllCams = 0x82C75AD8,
                     kIsFadedOut = 0x82C76678;
  static uint32_t back_since = 0;
  if (!g.HasGlobal(kShown)) return;
  const auto runs = [&](uint32_t script) { return g.Call(kThreadsRunning, {script}) != 0; };
  if (g.Global(kShown)) {
    if (runs(kCelebrations) || runs(kMission)) return;
    for (uint32_t word : {0u, 32u, 33u, 34u, 35u, 36u, 37u, 38u, 253u, 304u, 305u}) g.SetGlobal(kResult + word, 0);
    g.SetGlobal(kWaits, 0);
    back_since = 1;
    REXLOG_INFO("[online] the heist's result is put away");
  }
  if (!back_since || g.Frame() % 8) return;
  if (!runs(kFreemode)) return void(back_since = 1);
  const uint32_t now = g.Call(kGetNetworkTime, {});
  if (back_since == 1) back_since = std::max(now, 2u);
  if (now - back_since < 6000) return;
  // Free roam has had its time to let them go.
  back_since = 0;
  g.Call(kStopRenderingCams, {0, 0, 3000, 1, 0});
  g.Call(kDestroyAllCams, {0});
  LetGo(g, g.Call(kPlayerPedId, {}));
  Unfreeze(g);
  const bool dark = g.Call(kIsFadedOut, {}) != 0;
  if (dark) g.Call(kFadeIn, {500});
  REXLOG_INFO("[online] back in free roam after a heist{}", dark ? ", out of the dark" : "");
}

}  // namespace gtav::online::bots
