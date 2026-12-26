// gtav - what a job wants from each team right now, and the steps a computer team mate does it in:
// for the files that share it; see online_bots_errands.cpp.
#pragma once

#include "online_bots_mission.h"

namespace gtav::online::bots {

enum class Class : uint8_t { kPlace, kPerson, kVehicle, kObject };
enum : uint32_t {  // what is to be done, in the script's numbers
  kDeliver = 1, kDestroy = 2, kProtect = 3, kGet = 4, kHold = 5, kPhotograph = 12, kWork = 13, kCrowd = 15, kLeave = 24
};

// Where the script has them: the rule and the kind for each team, how many, the network ids, how
// many more will come; and the job file's part.
struct Lists {
  uint32_t rule, kind, count, net, respawns, file, stride;
};
inline constexpr Lists kLists[] = {{15734, 10626, 10417, 0, 0, 1614999, 93},
                                   {15810, 10734, 10418, 13923, 14861, 1627187, 268},
                                   {16106, 11133, 10419, 13983, 14921, 1623809, 104},
                                   {16257, 11338, 10420, 14014, 14952, 1618985, 84}};

struct Thing {
  Class what = Class::kPlace;
  uint32_t which = 0, kind = 0;
  Vec at;
  float radius = 0;
  uint32_t entity = 0;
  bool Is(const Thing& b) const { return what == b.what && which == b.which; }
};
extern std::array<std::vector<Thing>, 4> g_things;  // of the rule each team is at
inline uint32_t InFile(const Thing& t) { return kLists[size_t(t.what)].file + kLists[size_t(t.what)].stride * t.which; }

struct Errand {
  bool on = false;
  Thing thing;
  uint32_t rule = 0, since = 0, work_since = 0, most = 240000;
  bool carries = false, told = false, by_hand = false;  // by_hand: at work with an object
  float closest = 1e9f;                                  // to a place, and since when they have come no closer
  uint32_t closer_at = 0;
};
extern std::array<Errand, kMaxPlayers> g_errands;

// Where a team has to bring what it brings, at the rule it is at.
struct Drop {
  Vec at;
  float radius = 5;
  bool any = false;
};
Drop DropOf(const Mission& m, int team);
bool GoalOf(const Mission& m, int team, Vec& at, float& radius);  // where a team has to be next

// Where a team has to go next: to a place, to something they have to take, to where they bring what they have.
struct Goal {
  Vec at;
  float radius = 0;
  uint32_t kind = 0, entity = 0;
  explicit operator bool() const { return kind != 0; }
};
Goal GoalFor(const Mission& m, int team);
bool InHands(const Mission& m, int team);     // does one of the players carry what this team has to bring?
uint32_t VehicleOfDrop(const Mission& m, int team);  // when a team brings its things to a vehicle

// The event for the host that something is done, with the points; false when it cannot be sent yet.
bool Done(const Mission& m, uint32_t player, Reached what, uint32_t which, uint32_t now);
bool AllOfThem(const Mission& m, int team, const Thing& t);  // a place that wants the whole team, or everybody
// The same in the name of someone who sits beside them (0 is the player): whoever drives speaks for those they bring.
bool Report(const Mission& m, uint32_t teller, uint32_t who, Reached what, uint32_t which, uint32_t now);
bool WantsAll(const Mission& m, uint32_t v);            // a vehicle several have to sit in at once
bool InMask(const Mission& m, uint32_t v, int team);    // and is this team among them?
bool Shared(const Thing& t);                            // is it the player's to do as well?
bool YoursToDo(const Mission& m, const Thing& t);       // and the one thing of its kind they will do?
bool PlayersPart(const Mission& m, const Thing& t);     // of several of a kind: what they have, or what is nearest to them
bool EnoughForAll(const Mission& m, int team, const Thing& t);  // are there several of its kind, to go round?
bool IsClock(const Mission& m, const Thing& t);         // only there to keep a rule open for a time
bool After(uint32_t player, uint32_t ped);              // to take him out
bool AtWork(uint32_t player);                           // with their hands, on an object
uint32_t VehicleOfErrand(uint32_t player);              // the vehicle of the job's they are to take or to bring, or kNone

// Who sits where in the vehicles of the job, and who drives (online_bots_crew.cpp).
uint32_t Aboard(const Mission& m, uint32_t v, int team);  // which teams have to sit in it at this team's rule, a bit each
uint32_t WantedAboard(const Mission& m, uint32_t v);      // the same for all teams that are after it now
uint32_t JobVehicle(const Mission& m, uint32_t vehicle);  // its number in the job, kNone when it has none
uint32_t JobVehicleWith(const Mission& m, uint32_t ped);  // the one somebody sits in, or that their truck pulls
bool NearIsEnough(const Mission& m, uint32_t v);          // to be near it, not in it
bool HuntsDriver(const Mission& m, uint32_t player, uint32_t vehicle, uint32_t now);  // true while they are at it
bool AfterIt(const Mission& m, uint32_t v, int team);     // does a team have to take it or to bring it now?
bool AllAboard(const Mission& m, uint32_t v, int team);
uint32_t FreeSeats(const Game& g, uint32_t vehicle);      // beside the driver's
// Planes that have to be brought, and an armed helicopter nobody wants stands beside them: one of the crew comes along with it.
void ShareWings(const Mission& m, uint32_t now);
bool FliesWing(const Mission& m, uint32_t player, uint32_t now);      // true while they do that
uint32_t WingLead(const Mission& m, uint32_t player);                 // the aircraft of the crew they look after, 0 for none
bool HasWing(const Mission& m, uint32_t player);                      // does somebody look after this one?
bool IsWing(uint32_t player);                                         // on their way to such a helicopter, or in it
void FliesBeside(const Mission& m, uint32_t player, uint32_t lead, uint32_t now);
uint32_t DriverOf(uint32_t v);                            // the team mate who drives it or is on the way to the wheel; 0 for none
void TellTaken(const Mission& m, uint32_t v, uint32_t now);
bool WheelWaits(const Mission& m, int team);              // does a driver of this team wait for the player?

// Steps. Called all the time, true when done.
bool Reach(const Mission& m, uint32_t player, const Vec& to, float within, uint32_t now);
bool LiftBetween(const Mission& m, const Vec& a, const Vec& b);                     // one is upstairs, the other downstairs
bool TakesLift(const Mission& m, uint32_t player, const Vec& to, uint32_t now);  // true while they are at it
void OpenDoors(const Mission& m, uint32_t now);  // those one of them has locked, as soon as nobody is left who could drive off
bool Board(const Mission& m, uint32_t player, uint32_t vehicle, uint32_t seat, uint32_t now);
bool Halt(const Game& g, Bot& bot, uint32_t now);
void GetOut(const Game& g, Bot& bot);
void Pose(const Game& g, Bot& bot, std::string_view scenario, const Vec& towards);
bool AtTheControls(const Game& g, const Bot& bot, uint32_t vehicle);
bool OverGround(const Game& g, const Vec& at);  // is a place up in the air?

// The work with an object (online_bots_hands.cpp): cards at two readers, drill, thermite, hacks, locks to shoot, trolleys of
// money, gates. Called all the time once someone stands within 2.5 m (or within shooting distance of a lock: HandsReach says
// how near). True when it is done and has been told; walks the last steps, plays the clips, takes as long as a person.
float HandsReach(const Mission& m, uint32_t object_index);
bool LockInSight(const Mission& m, uint32_t player, uint32_t object_index);  // one to shoot at, from where they stand
bool HandsOn(const Mission& m, uint32_t player, uint32_t object_index, uint32_t object, uint32_t now);
bool PlayersReader(const Mission& m, uint32_t player, uint32_t object_index);  // one of two card readers, and the player of their team stands at it
void DropHands(const Mission& m, uint32_t player);  // given up, or fell
void ForgetHands();

// What is done in and from aircraft, and at mounted guns (online_bots_air.cpp).
// At the controls: covers the ground team, keeps away from the ground while it is dangerous, fights or evades aircraft,
// protects. False when there is nothing of that kind to do and they may simply fly on.
bool AirAct(const Mission& m, uint32_t player, uint32_t vehicle, uint32_t now);
Vec SetsDown(const Mission& m, uint32_t player, uint32_t vehicle, const Vec& to);  // where a helicopter comes down for a place
bool FightsOnFoot(const Mission& m, uint32_t player);  // has left the helicopter for that
// In another seat: shoots with the gun of the seat, or their own. False when there is nobody to shoot at.
bool GunnerAct(const Mission& m, uint32_t player, uint32_t vehicle, uint32_t now);
uint32_t GunSeat(const Game& g, uint32_t vehicle);  // a free seat with a gun, kNone when there is none
// Somebody or something the job wants destroyed that is best reached from the air or a vehicle; true while they are at it.
bool AirDestroy(const Mission& m, uint32_t player, uint32_t target, uint32_t now);
bool ClearsSky(const Mission& m, uint32_t player, uint32_t now);  // a gunship that circles over them
void ForgetAir();
void ForgetAir(uint32_t player);  // in another body from now on

// People (online_bots_escort.cpp): somebody to bring, places to leave, posts to hold, crowds, following the player where cars
// cannot go.
bool Escorts(const Mission& m, uint32_t player, uint32_t person_index, uint32_t person, const Drop& drop, uint32_t now);  // true when brought and told
bool GetAway(const Mission& m, uint32_t player, const Vec& from, float radius, uint32_t now);  // true when out
bool LeavesArea(const Mission& m, int team, Vec& from, float& radius);  // what they have to get away from now
bool RightCarFor(const Mission& m, uint32_t player, const Thing& place, uint32_t now, bool& may_go);  // places that count only in a certain car
bool HouseDrop(const Mission& m, int team, Drop& drop);  // planning room or garage as the place to bring things to
bool HoldCrowd(const Mission& m, uint32_t player, uint32_t now);  // also in a fight; true while they do that
uint32_t UnderFire(const Mission& m, uint32_t player, float reach);  // somebody after them whom they can see
bool HoldPost(const Mission& m, uint32_t player, uint32_t now);  // lookouts, bodyguards, those who only wait
bool Sails(const Mission& m, uint32_t player, const Vec& to, uint32_t now);  // there with the boat they steer; false when they steer none
bool BoatHunt(const Mission& m, uint32_t player, uint32_t ped, uint32_t now);  // after somebody who gets away over the water, with a boat of the job's
Vec Landing(const Game& g, const Vec& shore, const Vec& boat);  // where a boat comes nearest to someone on the shore
std::vector<Vec> ByWater(const Game& g, const Vec& from, const Vec& to);  // legs over the sea, round the land
std::vector<Vec> OutOfBay(const Game& g, const Vec& from, const Vec& aim);  // the first of them, close to a shore
bool GetsDownTo(const Mission& m, uint32_t player, uint32_t boat, uint32_t now);  // from a pier into the water beside a boat
bool DivesThere(const Mission& m, uint32_t player, uint32_t now);  // over an edge and through the water, to a place of the rule
bool SwimsOver(uint32_t player, uint32_t now);  // on the way to an island no boat is left for
bool CrossesWater(const Mission& m, uint32_t player, const Vec& to, uint32_t now);  // with water before them: over it by boat, or swimming
const Vec* UpFromTheWater(const Mission& m, uint32_t player, uint32_t now);  // for a swimmer: the nearest thing they are after, or none
bool LeavesTunnel(const Mission& m, uint32_t player, uint32_t now);  // a flooded one, when the job has gone on without them
bool FollowsBySea(const Mission& m, uint32_t player, uint32_t now);  // swims, own jet ski or boat, off a cliff after the player
void WearMasks(const Mission& m);  // as the player does, once in a while
void ForgetPeople();

// Contact missions and other jobs for one side (online_bots_jobs.cpp).
bool HiddenPlace(const Mission& m, const Thing& t);       // counts, but has no mark
bool IsTrailer(const Game& g, uint32_t vehicle);
bool HasHook(uint32_t model);
uint32_t TrailerOf(const Game& g, uint32_t truck);        // what hangs behind it, or 0
constexpr float kHitched = 8.4f;                          // from the middle of a trailer to that of the truck before it
bool HitchUp(const Game& g, uint32_t truck, uint32_t trailer, float within);
bool UnderHook(const Mission& m, const Thing& t);         // a container: only a helicopter takes it
bool LiftsLoad(const Mission& m, uint32_t player, uint32_t vehicle, uint32_t now);  // true while they are at it
bool FetchesHook(const Mission& m, uint32_t player, uint32_t now);                  // to the helicopter for that
bool LastIsTheirs(const Mission& m, int team);            // yours only looks after what they bring home
bool CopsFirst(const Mission& m, int team, uint32_t who);  // the police have to be lost before this rule counts
bool LosesCops(const Mission& m, uint32_t player, uint32_t vehicle, uint32_t now);  // at the wheel, with the player
void ClimbsOut(const Game& g, uint32_t player, uint32_t in, uint32_t now);  // out of what stands, also when a door is blocked
bool HelpsKill(const Mission& m, uint32_t player, uint32_t now);  // somebody who is no enemy
bool FarTarget(const Mission& m, uint32_t player, const Vec& you, uint32_t now, Thing& out);  // while the player has another
bool LandsBy(const Mission& m, uint32_t player, Vec& at);  // beside the player who has jumped
void ForgetJobs();

// Guarded places (online_bots_assault.cpp).
bool Leads(const Mission& m, uint32_t player, uint32_t person);
void KeepTogether(const Mission& m, uint32_t now);  // whom they have rescued stays with them when it gets loud
void LastsUnderFire(const Mission& m, uint32_t now);  // those they have to bring
bool GoesAlong(const Mission& m, uint32_t player, uint32_t now);  // with a mate who has something to do; true while they do
bool ShieldsPlayer(const Mission& m, uint32_t player, uint32_t now);  // while the player works with their hands
bool SeesToGuards(const Mission& m, uint32_t player, uint32_t now);  // before they take what is there; true while they are at it
bool Minds(const Mission& m, int team, uint32_t i);  // is it over for them when this one of the job's people notices them?
bool HasNoticed(const Mission& m, int team, uint32_t i);  // and this one has
bool AlarmRuns(const Mission& m, int team);           // somebody has, and the job counts down
bool AfterWitness(uint32_t player);                   // on the way to one who has
bool StopsAlarm(const Mission& m, uint32_t player, uint32_t now);  // true while they are at that
bool AtGuards(uint32_t player);  // on their way to guards, or along with a mate to a place
void MakeFoes(const Mission& m);                                      // of everybody who fights with the crew
void CountGuards(const Mission& m, uint32_t now);                     // whom they have killed
void ForgetAssaults();
void ForgetAssaults(uint32_t player);
bool FightNear(uint32_t player, uint32_t now);  // online_bots_coop.cpp
bool JobIsTimed(const Mission& m);  // the clock of the player's team runs
bool TimePresses(const Mission& m, uint32_t now);  // half the time of the player's team is gone
bool PlayerIdles(uint32_t now, uint32_t since = 60000);
void ForgetWay(uint32_t player);
bool PlayerStays(uint32_t now, uint32_t since);  // about where they are
bool FightWithThem(const Game& g, Bot& bot, uint32_t now, float reach);
bool ComesToThem(const Game& g, uint32_t player, uint32_t vehicle, uint32_t now);  // what they want is driven their way by somebody else: they wait for it
bool AwaitsThem(const Game& g, uint32_t player, uint32_t now);                     // on foot, until it is there
bool SomebodyHas(const Mission& m, const Thing& t, uint32_t but = 0);  // or is after it

}  // namespace gtav::online::bots
