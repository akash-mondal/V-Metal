// gtav - the mission script (fm_mission_controler) as the files that make computer players see it:
// last team standing, versus, capture, contact missions and heists; see online_bots_mission.cpp.
#pragma once

#include "online_bots_game.h"

namespace gtav::online::bots {

struct Mission : View {
  // A participant's slot: 140 words from S16317. Most of the words nobody names here must stay -1.
  static constexpr uint32_t kSlots = 16317, kSlotSize = 140;
  enum Field : uint32_t {
    kObjective = 0,  // what they are doing; 49 = finished
    kTeam = 1,
    kGame = 2,  // 2 loading, 9 playing, 10.. the end
    kVehicle = 7,  // of the job, that they sit in
    kVehiclesHeld = 42,
    kObjectsHeld = 43,
    kVehiclesHome = 44,
    kScore = 45,
    kRuleKills = 46,
    kOutReason = 59,
    kKills = 61,
    kDeaths = 65,
    kOtherKills = 67,
    kEvent = 95,
    kBits = 99,
    kMoreBits = 100,
    kIntroShot = 115,
    kIntroDone = 119
  };
  // What the host decides.
  static constexpr uint32_t kHostState = 10204, kHostFlags = 10205;  // state: 0 set-up, 9 playing, 12 the end
  static constexpr int kOver = 16;
  static constexpr uint32_t kRules = 17;  // a team at this rule has finished

  uint32_t Slot(uint32_t p, uint32_t field) const { return Get(kSlots + kSlotSize * p + field); }
  void Slot(uint32_t p, uint32_t field, uint32_t v) const { Set(kSlots + kSlotSize * p + field, v); }
  void Add(uint32_t p, uint32_t field, uint32_t n) const { Slot(p, field, Slot(p, field) + n); }

  bool Flag(int bit) const { return Get(kHostFlags) >> bit & 1; }
  bool Over() const { return Flag(kOver); }
  uint32_t Subtype() const { return g.Global(1592430); }
  bool Lost() const { return Coop() && Slot(0, kBits) >> 7 & 1; }  // the player is out of lives: so is the job
  bool Coop() const { return Subtype() < 4 || Subtype() > 6; }  // one side, against the game's own people
  bool Heist() const { return Subtype() == 1 || Subtype() == 7; }
  int Teams() const { return std::clamp(int(g.Global(1592446)), 1, 4); }
  uint32_t Options() const { return g.Global(1592437); }
  // A team's part of the job file, and the rule it is at.
  uint32_t TeamAt(int t) const { return 1592501 + 5254 * uint32_t(t); }
  uint32_t Rule(int t) const { return Get(10214 + uint32_t(t)); }
  bool TeamDone(int t) const { return Flag(9 + t) || Rule(t) >= kRules; }
  bool AtKillRule(int t) const { return int(Get(10219 + uint32_t(t))) > 0; }
  uint32_t KillRule(int t) const { return Get(10509 + uint32_t(t)); }  // 6 anyone, 7.. team 0..
  bool AtPlaceRule(int t) const { return int(Get(10224 + uint32_t(t))) > 0; }
  uint32_t PlaceRule(int t) const { return Get(10514 + uint32_t(t)); }  // 4 = go there
  bool Counts(int killer, int victim) const {  // is this death what the killer's team is after?
    return AtKillRule(killer) && (KillRule(killer) == 6 || KillRule(killer) == 7 + uint32_t(victim));
  }
  int Lives(int t) const;                 // -1 = as many as they need
  static constexpr int kEndless = 1 << 20;
  int LivesLeft(uint32_t p) const;        // in the jobs for one side; kEndless where the job has none
  static uint32_t Points(uint32_t code);  // how the job file writes numbers

  // The places of the job (kPlaces of them): one is a team's when it is active at its rule.
  static constexpr uint32_t kPlaces = 16;
  bool PlaceOpen(uint32_t place, int t) const {
    return Get(10626 + 5 * place + uint32_t(t)) == 4 && Get(15734 + 5 * place + uint32_t(t)) == Rule(t) && Rule(t) < kRules;
  }
  Vec PlaceAt(uint32_t place) const { return g.GlobalVec(1615001 + 93 * place); }
  float PlaceRadius(uint32_t place) const { return g.GlobalFloat(1615014 + 93 * place); }

  // The cars of the job and what a team has to do with them, now.
  uint32_t Vehicle(uint32_t v) const { return Thing(Get(13983 + v)); }
  uint32_t VehicleKind(uint32_t v, int t) const {
    return Get(16106 + 5 * v + uint32_t(t)) == Rule(t) && Rule(t) < kRules ? Get(11133 + 5 * v + uint32_t(t)) : 0;
  }

  // Where a team has to stay: a circle or a box.
  struct Area {
    Vec centre;
    float radius = 0;
    bool any = false;
  };
  Area AreaOf(int t) const;

  // A thing the script made, by its network id; 0 when it is not there.
  uint32_t Thing(uint32_t id) const {
    return id != kNone && g.Call(kNetworkDoesNetworkIdExist, {id}) ? g.Call(kNetToEntity, {id}) : 0;
  }
};

// To a place, on foot or in what they sit in; called all the time until they are there.
void GoTo(const Mission& m, uint32_t player, const Vec& to, uint32_t now);
// What someone has reached, for the host. True the first time.
enum Reached : uint32_t {
  kPersonHome = 0, kVehicleHome = 1, kObjectHome = 2, kPlace = 3, kVehicleTaken = 4, kObjectTaken = 5, kPersonReached = 6,
  kVehiclePhoto = 16, kObjectPhoto = 17, kPersonPhoto = 18, kWorkDone = 19
};
bool Tell(const Mission& m, uint32_t player, Reached what, uint32_t which, uint32_t rule, uint32_t now);

// Capture (online_bots_capture.cpp). False when someone has nothing of their own to do but to fight.
bool CaptureAct(const Mission& m, uint32_t player, uint32_t now);
void CaptureDied(const Mission& m, uint32_t player);
bool DriveHome(const Mission& m, uint32_t player, uint32_t now);  // what they sit in, their cargo

// Last team standing and versus (online_bots_versus.cpp). True when they have something to do.
bool VersusAct(const Mission& m, uint32_t player, uint32_t now);
void VersusDied(const Mission& m, uint32_t player);
bool NearAction(const Mission& m, uint32_t player, bool drives, Vec& at, float& heading);
bool TakesOff(const Game& g, Bot& bot, uint32_t now);  // a plane; true until it is in the air
bool Dogfight(const Game& g, Bot& bot, uint32_t target, uint32_t now);  // false for who is in no aircraft
void Trigger(const Game& g, Bot& bot, uint32_t target, uint32_t now);  // fires an aircraft's guns when they are on the target

// Contact missions, the other jobs for one side, heists (online_bots_coop.cpp).
void CoopTick(const Mission& m, uint32_t now);  // once a frame, before anyone does anything
void CoopSlot(const Mission& m, uint32_t player);  // what is different in a team mate's slot
void CoopAct(const Mission& m, uint32_t player, uint32_t now);
bool CoopPlace(const Mission& m, uint32_t player, Vec& at);
void CoopLetLie(const Game& g, Bot& bot);
void PassRule(const Mission& m, int t, uint32_t now);  // counts as done
bool MayFinish(const Mission& m, int team);  // or is the rule they are at the last, and the player's team not through?

// What team mates do for the job itself (online_bots_errands.cpp).
void ListErrands(const Mission& m);  // every few frames
bool HasErrands(const Mission& m, int team);
bool RunErrand(const Mission& m, uint32_t player, const Vec& you, uint32_t now);  // false when there is nothing for them
bool OnErrand(uint32_t player);  // away from the player
bool NothingToDo(const Mission& m, int team);
uint32_t WantedAt(const Mission& m, int team);
int StillToBoard(const Mission& m, uint32_t vehicle, const Vec& near, bool& there);
bool MayRide(const Mission& m, uint32_t vehicle, int team);
bool KeepsSeat(const Mission& m, uint32_t player);
bool HelpsDestroy(const Mission& m, uint32_t player, uint32_t now);  // what the player has to break
bool BreaksOwnCar(const Mission& m, uint32_t player, uint32_t now);  // the car they came in has to go
bool WorksByHand(const Mission& m, int team);  // is someone of a team at work with something?
bool WaitsForPlayer(const Mission& m, int team);  // what a team has to do now, it does together with the player
bool StillOnTheWay(const Mission& m, int team);
bool JumpsAfter(const Mission& m, uint32_t player, Vec& at);
void NoticeDone(const Mission& m, uint32_t player, const Vec& you, uint32_t now);
bool HoldCrowd(const Mission& m, uint32_t player, uint32_t now);
void ErrandSlot(const Mission& m, uint32_t player);
void HandOver(const Mission& m, uint32_t player, uint32_t ped);  // see SwapBack: what they carry goes to the player
void DropErrand(const Mission& m, uint32_t player);
void ForgetErrands();

// Who drives (online_bots_crew.cpp).
void ShareWheels(const Mission& m, uint32_t now);  // every few frames
bool ComesAboard(const Mission& m, uint32_t player, uint32_t now);  // called to a seat by whoever flies it
bool PutAboard(const Mission& m, uint32_t player, uint32_t vehicle);  // by us, where nobody sees it; false when it can't be
bool Drives(const Mission& m, uint32_t player, uint32_t now);  // whoever has the wheel of something that counts now
bool MeetsThem(const Mission& m, uint32_t player, uint32_t vehicle, uint32_t now);  // an aircraft that others bring somebody to
bool KeepsDriving(const Mission& m, uint32_t player, uint32_t vehicle, uint32_t now);  // at another wheel; false when it is not for them
uint32_t SeatToTake(const Mission& m, uint32_t vehicle, int team, uint32_t player = 0);  // for those who ride along
void ForgetWheels();

// The world around those who are far from the player, and a car for a long way (online_bots_world.cpp).
void KeepWorld(const Game& g, uint32_t now);
void PastOpenDoors(const Game& g);
void GoOnDuringScene(const Mission& m);
uint32_t LedBy(const Game& g, uint32_t player);  // the one of the job's people a bot has with them, or none
bool FromTheWater(const Mission& m, uint32_t player, const Vec& to, uint32_t now);  // out of the sea first, before a way over land
bool OutOfYard(const Mission& m, uint32_t player, const Vec& to, uint32_t now);   // by the only lane there is
bool LeavesBase(const Mission& m, uint32_t player, const Vec& to, uint32_t now);  // out of the army's base, by air only
bool NoWayByCar(uint32_t player, uint32_t now);  // a car has just ended before a wall, or at the water
// What has to be left is a square for the job, as wide to every side as its radius: how far out somebody is by that.
inline float FromTheMiddle(const Vec& at, const Vec& middle) { return std::max(std::fabs(at.x - middle.x), std::fabs(at.y - middle.y)); }
const Vec* CarAshore(const Game& g, uint32_t player, uint32_t now);  // the car they are walking to, or would, out of the water
bool TakesCar(const Mission& m, uint32_t player, const Vec& to, uint32_t now);  // true while they get in or out
// Called all the time. With a middle there is no road: straight there, and back to that point for who is stuck.
void RoadTo(const Game& g, Bot& bot, const Vec& to, float speed, uint32_t now, const Vec* middle = nullptr);
void ForgetWheels(const Game& g, uint32_t player);  // after a change of bodies
bool ThroughTunnel(const Mission& m, uint32_t player, const Vec& to, uint32_t now);  // true while the way leads through it
bool InOwnCar(const Game& g, uint32_t player);
uint32_t FindsKind(const Game& g, uint32_t player, uint32_t model, uint32_t now);  // a car of a certain kind in the streets round about, or none
void ForgetWorld(const Game& g);

// At the controls of an aircraft, and out of it (online_bots_pilot.cpp).
bool Flies(const Game& g, uint32_t vehicle);
bool FlyTo(const Mission& m, uint32_t player, const Vec& to, float radius, bool stops, uint32_t now);  // true when they are there
bool HasGuns(uint32_t model);       // an aircraft whose pilot can shoot
bool RidesOn(const Game& g, uint32_t player, uint32_t vehicle, const Vec& to, uint32_t now);  // beside a mate who goes there too
bool WaitsFarOff(uint32_t player);  // on the nearest runway to a place without one
bool Cushioned(uint32_t vehicle);  // a plane on the ground with a bot at the stick: bumps do not hurt it
void SparesAgain();                // what protects the job's vehicles has been changed by somebody else: set it again
bool ParksAt(const Mission& m, uint32_t player, const Vec& place, float radius, uint32_t now);  // on from the runway beside a place to the very place
bool NoWayUpFrom(const Game& g, uint32_t vehicle);  // a plane down where no plane takes off
void LeaveGround(uint32_t player);
bool InTheWay(const Game& g, uint32_t vehicle);  // does a car or another plane stand right before the nose?
bool ClearsTheWay(const Mission& m, uint32_t player, uint32_t plane, uint32_t now);  // before they get in; true while they are at it
void PilotFrame(const Mission& m);  // once a frame
bool OverWater(const Game& g, const Vec& at);
bool RoadNear(const Game& g, const Vec& near, Vec& out);  // the point of a road closest to it
bool LandsNear(const Game& g, uint32_t vehicle, const Vec& to);
// Is the job lost with this vehicle, for any of the teams, as it stands now?
inline bool MustLast(const Mission& m, uint32_t vehicle) {
  constexpr uint32_t kCritical = 11320;
  for (uint32_t v = 0; vehicle && v < 32; v++)
    if (m.Vehicle(v) == vehicle)
      for (int t = 0; t < m.Teams(); t++)
        if (m.Get(kCritical + uint32_t(t)) >> v & 1) return true;
  return false;
}
// Is the job lost with this one of its own people, for any of the teams, as it stands now?
inline bool MustLive(const Mission& m, uint32_t person) {
  constexpr uint32_t kCritical = 1592429 + 21250 + 1, kPeople = 1592429 + 34757 + 1, kEach = 268, kUntilRule = 252;
  if (person >= 60 || person >= m.g.Global(kPeople - 1)) return false;
  for (int t = 0; t < m.Teams(); t++) {
    if (!(m.g.Global(kCritical + 3 * uint32_t(t) + 1 + person / 32) >> (person % 32) & 1)) continue;
    const int32_t from = int32_t(m.g.Global(kPeople + kEach * person + kUntilRule + uint32_t(t)));
    if (from < 0 || int32_t(m.Rule(t)) == from) return true;
  }
  return false;
}
// The same for one of them who is known by his handle.
inline bool MustLive(const Mission& m, uint32_t ped, uint32_t first) {
  constexpr uint32_t kNets = 13923;
  for (uint32_t p = first; ped && p < 60; p++)
    if (m.Get(kNets + p) && m.Thing(m.Get(kNets + p)) == ped) return MustLive(m, p);
  return false;
}
void HookWaits(const Mission& m, uint32_t now);  // the job's own pilot, for the car that has to come under his hook
bool PatchNear(const Game& g, uint32_t vehicle, const Vec& near, const Vec& from, Vec& out);  // where a helicopter can come down
bool JumpTo(const Mission& m, uint32_t player, const Vec& to, uint32_t now);  // true when they stand
bool PersonJumps(const Game& g, uint32_t ped, const Vec& to, uint32_t now);  // the same for one of the job's people
bool FarFromRunway(const Vec& to);
float HighestOn(const Game& g, const Vec& from, const Vec& to);
void StandsThere(const Game& g, uint32_t player, uint32_t now);  // a helicopter, on the ground
bool LeavesPlane(const Mission& m, uint32_t player, uint32_t vehicle, const Vec& to, uint32_t now);  // by the door, when nobody needs it any more
const Vec& JumpGoal(uint32_t player);
bool Jumps(uint32_t player);
void ForgetJump(uint32_t player);
void ForgetPilots();
void ForgetPilot(uint32_t player);

// Heists (online_bots_heist.cpp): the way in without an apartment. Once a frame, from the beginning.
void HeistTick(const Mission& m, uint32_t own_game, uint32_t now);
bool HeistHolds();
void HeistEnd(const Game& g);
void HeistJobTick(const Mission& m, uint32_t now);  // what certain jobs lack without the add-on pack

// The player in the place of somebody else of the crew (online_bots_swap.cpp).
void SwapTick(const Mission& m, uint32_t now);  // once a frame
void SwapBack(const Game& g, const Mission* m);  // themselves again, at once; without the job when its script goes
bool InOthersBody(uint32_t player);
bool ChangesPlaces();  // the player has done so in this job
uint32_t NameOver(const Game& g, const Bot& bot);  // of the body this bot is in: the name goes with the body, as on the wheel
bool OnTheWayTo(uint32_t player);  // the camera is on its way: they stay where they are
void CoopBody(const Mission& m, Bot& bot);  // online_bots_mission.cpp
std::vector<uint32_t> GunsOf(const Mission& m, int team, const Bot& bot, bool& armour);

// The player's own hands-on work (online_bots_work.cpp).
void WorkTick(const Mission& m, uint32_t now);
void ForgetWork();
// A short text in the guest's memory, until the next command.
uint32_t TextAt(const Game& g, std::string_view text);

}  // namespace gtav::online::bots
