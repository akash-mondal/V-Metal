// gtav - the life of free roam: a lobby full of computer players who do as they please. Each has a name, a rank, looks, a
// garage, guns that go with the rank and sometimes a helicopter or a plane, and likes some things better than others. What
// there is to do is in online_bots_life_table.h: whoever has had enough of one thing picks another, alone or with others who
// are free, goes there and does it for a while. What has been done least in this lobby comes first, so everything gets its turn.
//
// Far away somebody is a dot that moves on the map and nothing else; when the player comes near they and their vehicle are
// made, out of sight, and taken away again behind them. So the whole map is busy and only what is around the player costs
// anything. How many can be near is not limited; the town's own traffic makes room for them.
//
// They have nothing against the player, and greet whoever walks up to them. Whoever is attacked by the player comes after
// them, again and again, until they have killed the player once or are a kilometre apart. Up to three can be taken along as
// bodyguards: they walk, ride, drive and fly with the player, fight for them, come back when they have died, and stay until
// they are let go. Among themselves, and with the town's own people, they are less peaceful, and the police comes for that:
// patrol cars of our own, which are after them and not after the player.

#include "online_bots.h"
#include "online_bots_life_table.h"
#include "online_bots_mission.h"

#include <span>
#include <cstring>
#include <memory>

#include <rex/cvar.h>

#if defined(__APPLE__)
#include <TargetConditionals.h>
#endif

REXCVAR_DEFINE_INT32(gtav_online_life_company, 7, "GTAV", "How many of the lobby should be about the player at least, wherever that is; more of them may be");
REXCVAR_DEFINE_INT32(gtav_online_life_minutes, 5, "GTAV", "After how many minutes everybody in the lobby moves on to something else");
REXCVAR_DECLARE(int32_t, gtav_online_bot_skill);
REXCVAR_DEFINE_INT32(gtav_online_life, 15, "GTAV", "With --xlive_local: how many computer players are in the lobby of free roam (0 = none, up to 30)");

namespace gtav::online::bots {

namespace {

enum : uint32_t {
  kAddBlipForCoord = 0x82C81950,
  kSetBlipCoords = 0x82C81A10,
  kSetVehicleSiren = 0x82D4EB18,
  kGetRandomVehicleInSphere = 0x82D5F0B0,      // x, y, z, radius, model, flags
  kGetRandomPedAtCoord = 0x82D0F198,           // x, y, z, rx, ry, rz, type
  kIsModelValid = 0x82CF0BC0,
  kTaskVehicleDriveToCoordLongrange = 0x82D5E2A8,  // ped, vehicle, x, y, z, speed, style, radius
  kTaskVehicleDriveWander = 0x82D3CC68,
  kTaskVehicleShootAtPed = 0x82D3DD08,         // ped, target, tolerance
  kTaskWanderInArea = 0x82D2FEE8,              // ped, x, y, z, radius, ,
  kTaskWanderStandard = 0x82D2FF08,
  kTaskParachute = 0x82D2FDF0,
  kSetParachuteTarget = 0x82D3CBC8,
  kSetParachuteTint = 0x82D0CDC8,
  kGetInteriorAtCoords = 0x82C85260,
  kHasCollisionLoadedAroundEntity = 0x82C9C110,
  kIsPedActiveInScenario = 0x82D3DB30,
  kHasEntityBeenDamagedByEntity = 0x82C9AB38,
  kClearEntityLastDamageEntity = 0x82C9BC40,
  kIsPedBeingJacked = 0x82D0D7C8,
  kIsPlayerPlaying = 0x82CE8CD0,
  kIsPlayerTargettingEntity = 0x82D13370,
  kIsPlayerFreeAimingAtEntity = 0x82D133B8,
  kSetPedDiesInWater = 0x82D0C960,
  kGetClockHours = 0x82C77DE0,
  kIsThisModelAHeli = 0x82D31E28,
  kIsThisModelABicycle = 0x82D32000,
  kIsWeaponValid = 0x82D32E88,
  kGetPlayerWantedLevel = 0x82CE8C10,
  kGetPedType = 0x82D0E068,
  kSetPedShootRate = 0x82D0DE00,
  kSetPedSuffersCriticalHits = 0x82D0C698,
  kGetPedNearbyPeds = 0x82D11650,  // ped, {room, peds...}, type to leave out
  kDoesWeaponTakeComponent = 0x82D57ED0,
  kGiveWeaponComponentToPed = 0x82D57B90,
  kSetPedWeaponTintIndex = 0x82D57F58,
  kSetPedDensityThisFrame = 0x82CE6270,
  kSetScenarioPedDensityThisFrame = 0x82CE6280,
  kSetVehicleDensityThisFrame = 0x82D315C0,
  kSetRandomVehicleDensityThisFrame = 0x82D315F8,
  kSetRelationshipBetweenGroups = 0x82D0DC30,  // how, who, towards whom
  kIsPlayerControlOn = 0x82CE9818,
  kIsControlPressed = 0x82CE3F60,              // 0, control
  kIsHelpShown = 0x82C81660,
  kBeginHelp = 0x82C80798,
  kEndHelp = 0x82C807A8,
  kClearHelp = 0x82C815A0,
  kIsEntityAPed = 0x82C9B568,
  kIsPedInMeleeCombat = 0x82D0C168,
  kTaskFollowToOffsetOfEntity = 0x82D3CC80,
  kTaskTurnPedToFaceEntity = 0x82D3D3D8,       // ped, whom, ms
  kRegisterHeadshot = 0x82D117C0,
  kUnregisterHeadshot = 0x82CE6F58,
  kHeadshotReady = 0x82CE6FE0,
  kHeadshotTexture = 0x82CE7028,
  kEndFeedPostVersus = 0x82C80578,             // face, face, how many kills; and of the other
  kIsVehicleStoppedAtTrafficLights = 0x82D509B0,
  kSetCanAttackFriendly = 0x82D0E570,
  kIsPauseMenuActive = 0x82C835F0,
  kAddRelationshipGroup = 0x82CE64C8,          // name, where its number goes
  kSetEntityCanBeDamagedByRelationshipGroup = 0x82C9BEE8,
  kTaskAimGunAtCoord = 0x82D5A3F0,             // ped, x, y, z, ms, ,
  kGetPlayersLastVehicle = 0x82CE99B8,
  kSetEntityAsMissionEntity = 0x82CACA20,
  kStartVehicleHorn = 0x82D50D58,              // vehicle, ms, how, for good
  kTaskLookAtEntity = 0x82D3D2C8,              // ped, at whom, ms, flags, how much it matters
  kTaskPlayAnim = 0x82D3D070,
  kRequestAnimDict = 0x82CF0DE0,
  kHasAnimDictLoaded = 0x82CF0DF0,
  kBeginBlipName = 0x82C80830,
  kEndBlipName = 0x82C80840,
};

constexpr uint32_t kByRoad = 786603;                             // stops at lights, goes round things: only for the town's own
// As the crews of the jobs drive: no light, no queue and no lane counts; round everything, over the pavement, against the traffic.
constexpr uint32_t kLikePlayers = 4 | 8 | 16 | 32 | 256 | 512 | 1u << 18 | 1u << 19 | 1u << 21;
constexpr uint32_t kFast = 786468 | 1u << 21 | 1u << 22;         // round everything, short cuts too: only towards something near
constexpr uint32_t kOverLand = 1u << 24 | 4 | 16 | 32;           // straight at it
constexpr uint32_t kCop = Joaat("s_m_y_cop_01"), kCopGroup = Joaat("COP"), kOwnGroup = Joaat("LOBBY_PEOPLE"), kGuardGroup = Joaat("LOBBY_GUARDS"), kBareHands = Joaat("weapon_unarmed");
constexpr uint32_t kGoThere = 4, kAttackIt = 6, kFleeFrom = 8;   // what a pilot or a driver is told to do
constexpr size_t kTastes = size_t(Taste::kCount);

struct Person : Bot {
  // Theirs, for as long as they are in the lobby.
  std::array<float, kTastes> likes{};
  std::vector<uint32_t> garage, hangar;  // models; not everybody has a craft
  uint32_t car = 0, craft = 0;  // what they have out now
  std::array<uint32_t, kGunSlots> guns{};  // 0 = has none of that kind
  uint32_t picked_at = 0;       // the one in their hands, against the player or for them
  bool picked_sitting = false;
  uint32_t dice = 0;            // the car looks the same each time
  uint32_t leaves_at = 0;
  std::array<const Activity*, 5> lately{};
  // Now.
  uint32_t angry_until = 0;     // at the player
  uint32_t afoot_until = 0;     // and the car does not get them there
  float nearest = 0;            // with the car
  uint32_t nearer_since = 0;
  Vec stood;                    // to see who is stuck
  uint32_t stood_since = 0, next_at = 0, target = 0;
  int leg = -1;                 // of the way
  uint32_t step = 0, step_at = 0;
  Vec spot;                     // where exactly they stand or lie
  bool gone = false;            // dead, or lost
  uint32_t back_at = 0;         // and when they are about again
  uint32_t greets_at = 0;       // the player, the next time
  uint32_t greets_until = 0;    // in the middle of it
  int greeting = 0;             // turning, waving, done with this visit
  // Between them and the player.
  int killed = 0, kills = 0;    // by the player; the player
  bool grudge = false;          // was attacked: comes back for the player, until they have killed them once or are far apart
  int bumps = 0;                // in traffic
  uint32_t bumped_at = 0;
  uint32_t pedal_at = 0;        // changes the pace, the next time
  float pedal = 1.0f;
  uint32_t cruises_since = 0;   // to the place in spot
  bool guard = false;           // was taken along by the player
  uint32_t taken_at = 0;        // when that was
  bool returns = false;         // has gone too far after one of them
  int helped = 0;               // put down so many of the player's enemies
  uint32_t rival = 0, rival_until = 0;  // the dice of whom they have a quarrel with
  uint32_t seat = kNone;        // of the player's vehicle, on the way into it
  uint32_t astray_since = 0;    // in the air while the player is on the ground
  uint32_t tag_at = 0;          // guest text: the name with the rank
};

struct Patrol {
  uint32_t vehicle = 0, driver = 0, mate = 0, tasked_at = 0;
};

// Those who do something together; most are on their own.
struct Party {
  const Activity* row = nullptr;
  std::vector<Person> people;
  uint32_t model = 0;         // what they all drive there, when it is not their own
  uint32_t animal = 0, busy_with = 0;  // busy_with: guest text
  bool on_foot = false;
  bool here = false;          // as people and vehicles, not as a dot
  bool going = false;         // on the way there, each in their own car
  Vec place;                  // where it is done
  Vec at;                     // of the dot
  uint32_t since = 0;         // when they decided on it
  uint32_t until = 0;         // when they have had enough of it
  float haste = 0;            // of a dot on its way: nobody spends half of the time on the road
  uint32_t due = 0, looked_at = 0, met_at = 0;
  uint32_t coming_until = 0, came_at = 0;  // the rest of a group, one after the other
  float along = 0;            // on their way: a point and the part of the way to the next one
  int turn = 1;
  float phase = 0;
  std::array<Patrol, 2> patrols{};
  uint32_t crime_at = 0, patrol_at = 0;  // when they last hurt somebody; when the police may come
  std::vector<uint32_t> asked;  // models loaded for them that nobody has yet
};

// The two faces and how often each has killed the other, as the game shows it.
struct Score {
  uint32_t theirs = 0, yours = 0, at = 0;  // pictures the game takes a moment for
  int kills = 0, killed = 0;
  bool posted = false;
};

constexpr int kMostGuards = 3;
constexpr float kLetGo = 1000.0f;  // so far from the player nobody is after them any more

struct Life {
  uint32_t thread_id = 0;
  std::vector<std::unique_ptr<Party>> parties;
  uint32_t came_at = 0, free_since = 0, busy_since = 0, joins_at = 0;
  int near = 0;
  bool indoors = false;       // the player
  bool walks = false;         // the player too, out in the street
  bool flying = false;        // the player too, high enough
  Vec you_at;
  std::vector<uint32_t> foes;  // whom those with the player fight
  uint32_t foes_looked_at = 0;
  size_t foes_were = 0;
  int stars = 0;              // the player's
  bool hunted = false;        // the police and those with the player are at each other
  uint32_t offered = 0, offered_at = 0;             // who was asked about last; the button
  bool button = false;
  uint32_t ours_until = 0;    // so long a help text up there can be one of these
  std::array<uint16_t, std::size(kActivities)> done{};  // how often each has been picked
  uint32_t sparked_at = 0, spark_from = 0;  // looked for a new quarrel last; none before
  uint32_t brought_at = 0;    // somebody far off was put near the player last
  std::vector<Score> scores;
  uint32_t shot_at = 0, dead_since = 0;  // the player: fired last, lies dead since
  bool full = false;          // once: from then on people come and go
  uint32_t spared = 0, spared_at = 0;  // the player, whom no shot of theirs hurts as long as nobody is angry
} g_life;

struct You {
  uint32_t ped = 0, vehicle = 0, last = 0, now = 0;
  Vec at;
  int hour = 12;
  bool dead = false, shooting = false;
};

int Company() { return REXCVAR_GET(gtav_online_life_company); }

bool InAir(Kind k) { return k == Kind::kFly || k == Kind::kDogfight || k == Kind::kJump; }
bool OnFoot(Kind k) {
  return k == Kind::kJump || k == Kind::kScene || k == Kind::kWalk || k == Kind::kClimb || k == Kind::kHunt || k == Kind::kFight || k == Kind::kGang || k == Kind::kClub || k == Kind::kRob || k == Kind::kSteal;
}
bool Names(Kind k) { return k == Kind::kScene || k == Kind::kClub; }  // with: what they are busy with
// Can somebody who stands before the player begin it? Tanks and aeroplanes do not come out of nothing.
bool FromHere(const Activity& a) { return !InAir(a.kind) && a.kind != Kind::kSail && a.kind != Kind::kClub && (OnFoot(a.kind) || !a.with[0]); }

// What somebody sits in, or 0.
uint32_t RideOf(const Party& p, const Person& who) {
  if (p.going && who.guard && g_life.flying) return Joaat(who.dice & 1 ? "frogger" : "maverick");
  if (p.going) return who.car;
  if (p.on_foot) return 0;
  if (p.model) return p.model;
  return InAir(p.row->kind) ? who.craft : who.car;
}

// ---- who they are -------------------------------------------------------------------------------

// One of the names between the commas that this copy of the game has.
uint32_t OneOf(const Game& g, const char* names, std::string* name = nullptr, bool model = true) {
  std::vector<std::string_view> all;
  std::string_view rest = names;
  while (!rest.empty()) {
    const size_t end = rest.find(',');
    const std::string_view one = rest.substr(0, end);
    if (!one.empty() && (!model || g.Call(kIsModelInCdimage, {Joaat(one)}))) all.push_back(one);
    if (end == std::string_view::npos) break;
    rest.remove_prefix(end + 1);
  }
  if (all.empty()) return 0;
  const std::string_view one = all[size_t(Random(int(all.size())))];
  if (name) *name = one;
  return Joaat(one);
}

// Names and the like in guest memory: what they are busy with stays, people's names go round.
uint32_t LongText(const Game& g, const std::string& text) {
  static std::unordered_map<std::string, uint32_t> known;
  uint32_t& at = known[text];
  if (!at) {
    at = REX_KERNEL_MEMORY()->SystemHeapAlloc(64);
    std::memset(g.base + at, 0, 64), std::memcpy(g.base + at, text.data(), std::min<size_t>(text.size(), 63));
  }
  return at;
}
uint32_t NameText(const Game& g, const std::string& name) {
  static std::array<uint32_t, 320> places{};
  static size_t next = 0;
  uint32_t& at = places[next++ % places.size()];
  return at = GuestText(g.base, name, at);
}

int Points(const Way& way) {
  int n = 0;
  while (n < 10 && (way.at[n][0] || way.at[n][1])) n++;
  return n;
}
Vec PointOf(const Way& way, int i) { return {way.at[i][0], way.at[i][1], way.at[i][2]}; }

// One of the things somebody of that rank can have, rather a better one.
uint32_t OfTheirs(const Game& g, std::span<const Owned> rows, uint32_t rank, std::string* name = nullptr) {
  int many = 0;
  while (many < int(rows.size()) && rows[size_t(many)].rank <= rank) many++;
  return many ? OneOf(g, rows[size_t(Random(2) ? std::max(Random(many), Random(many)) : Random(many))].names, name) : 0;
}

// Another of theirs, or one that stood about. shows: it is about the car itself.
void TakesOut(const Game& g, Person& who, bool shows) {
  if (!who.hangar.empty()) who.craft = who.hangar[size_t(Random(int(who.hangar.size())))];
  const uint32_t found = !shows && Random(5) == 0 ? OneOf(g, kFound[size_t(Random(int(std::size(kFound))))]) : 0;
  for (int i = 0; i < 6; i++)  // nobody races or shows a bicycle
    if (who.car = found ? found : who.garage[size_t(Random(int(who.garage.size())))]; !shows || !g.Call(kIsThisModelABicycle, {who.car})) break;
}

int FreeSlot() {
  std::array<bool, kLobbyMost> taken{};
  for (const auto& p : g_life.parties)
    for (const Person& who : p->people)
      if (who.slot >= 0) taken[size_t(who.slot)] = true;
  return int(std::find(taken.begin(), taken.end(), false) - taken.begin()) % int(kLobbyMost);
}

Person NewPerson(const Game& g, uint32_t now) {
  Person who;
  static_cast<Bot&>(who) = RandomPerson(std::max(1u, g.Global(PlayerInfo(0) + 184)));
  who.slot = FreeSlot();
  // Every lobby has beginners and those who have played for years.
  const int of = Random(100);
  who.level = uint32_t(of < 25 ? 1 + Random(15) : of < 58 ? 16 + Random(45) : of < 84 ? 61 + Random(60) : of < 97 ? 121 + Random(230) : 350 + Random(450));
  const auto tag = [&] { return fmt::format("{} ({})", who.name, who.level); };
  for (int i = 0; i < 40 && tag().size() > 15; i++) who.name = RandomName();  // as much as fits over a head
  who.name_at = NameText(g, who.name), who.tag_at = NameText(g, tag());
  const float grown = std::min(1.0f, float(who.level) / 150.0f);
  if (REXCVAR_GET(gtav_online_bot_skill) == 3) who.skill = std::clamp(0.32f + 0.5f * grown + Random(-0.12f, 0.15f), 0.2f, 0.97f);
  const bool rough = Random(10) < 3;
  for (float& like : who.likes) like = 0.15f + Random(0.0f, 1.0f) * Random(0.0f, 1.0f);
  who.likes[size_t(Random(int(kTastes)))] += 0.8f;  // most of all
  who.likes[size_t(Taste::kTrouble)] = rough ? 1.0f : 0.12f;
  std::string car, craft, guns;
  const auto buys = [&](std::vector<uint32_t>& into, std::span<const Owned> rows, int many, std::string& names) {
    for (int i = 0; i < 3 * many && int(into.size()) < many; i++) {
      std::string name;
      if (const uint32_t model = OfTheirs(g, rows, who.level, &name); model && std::find(into.begin(), into.end(), model) == into.end()) into.push_back(model), names += (names.empty() ? "" : " ") + name;
    }
  };
  buys(who.garage, kOwnCars, 2 + Random(3) + int(6.0f * grown), car);
  if (who.garage.empty()) who.garage.push_back(Joaat("sultan"));
  if (Random(100) < 8 + int(40.0f * grown)) buys(who.hangar, kOwnCraft, 1 + Random(1 + int(3.0f * grown)), craft), who.likes[size_t(Taste::kAir)] += 0.5f;
  TakesOut(g, who, true);
  for (size_t slot = 0; slot < kGunSlots; slot++) {
    if ((slot == 1 || slot == 2) && Random(100) < 12) continue;
    if (slot == 3 && Random(100) >= 30 + int(50.0f * grown)) continue;
    const Gun* best = nullptr;
    float most = 0;
    for (const Gun& gun : kGuns) {
      if (gun.slot != slot || gun.rank > who.level || !g.Call(kIsWeaponValid, {Joaat(gun.name)})) continue;
      if (const float luck = Random(0.0f, 1.0f) * (1.0f + float(gun.rank) / float(who.level)); luck > most) most = luck, best = &gun;
    }
    if (best) who.guns[slot] = Joaat(best->name), guns += fmt::format(" {}", std::string_view(best->name).substr(7));
  }
  if (!who.guns[0]) who.guns[0] = Joaat("weapon_pistol");
  REXLOG_INFO("[online] life: in the lobby: {}, rank {}, skill {:.2f}, garage [{}], hangar [{}], with{}", who.name, who.level, who.skill, car, craft, guns);
  who.dice = uint32_t(Random(1 << 30)), who.leaves_at = now + uint32_t(Random(12, 70)) * 60000u;
  return who;
}

// ---- what they pick -----------------------------------------------------------------------------

// How they drive: nobody here keeps to the rules of the road, some less than others. 0 = in a hurry, 1 = flat out.
float Wild(const Person& who) { return std::clamp(0.5f * who.likes[size_t(Taste::kSpeed)] + 0.3f * who.likes[size_t(Taste::kTrouble)] + 0.01f * float(who.dice % 45), 0.0f, 1.0f); }
float Pace(const Person& who) { return (26.0f + 14.0f * Wild(who)) * who.pedal; }  // metres a second in town

bool OnRoads(int way) { return way == 3 || way == 4 || way == 5 || way == 13 || way == 23 || way == 24 || way == 25 || way == 26; }

float Speed(const Party& p) {
  if (p.people.front().grudge) return 30.0f;
  if (p.people.front().guard) return g_life.flying || Distance2D(p.at, p.place) > 2500.0f ? 70.0f : 34.0f;
  if (p.going) return std::max(p.haste, p.people.front().craft && Distance2D(p.at, p.place) > 2500.0f ? 45.0f : 23.0f);
  switch (p.row->kind) {
    case Kind::kClimb: return 2.2f;
    case Kind::kSail: return 14.0f;
    case Kind::kFly: case Kind::kDogfight: return 45.0f;
    case Kind::kRace: return 26.0f;
    case Kind::kRoute: return OnRoads(p.row->way) ? 22.0f : 11.0f;
    case Kind::kScene: case Kind::kClub: case Kind::kMeet: case Kind::kCircles: case Kind::kRob: return 0;
    default: return OnFoot(p.row->kind) ? 1.4f : 9.0f;
  }
}

bool OpenAt(const Activity& a, int hour) { return a.from < a.to ? hour >= a.from && hour < a.to : hour >= a.from || hour < a.to; }
bool Anywhere(const Activity& a) { return !a.way && !a.x; }

Vec PlaceOf(const Activity& a, const Vec& from) {
  if (Anywhere(a)) return from;
  if (!a.way) return {a.x, a.y, a.z};
  const Way& way = kWays[a.way];
  const Vec first = PointOf(way, 0), last = PointOf(way, Points(way) - 1);
  return Distance2D(first, from) <= Distance2D(last, from) || a.kind == Kind::kRace ? first : last;
}

// One or two somewhere far off, with nothing to do that could not wait: whoever wants company asks them.
bool Loose(const Party& p) {
  if (p.here || p.people.empty() || p.people.size() > 2 || !p.row) return false;
  if (std::any_of(p.people.begin(), p.people.end(), [](const Person& who) { return who.gone || who.grudge || who.guard; })) return false;
  const Kind k = p.row->kind;
  return k == Kind::kCruise || k == Kind::kScene || k == Kind::kWalk || k == Kind::kMeet || k == Kind::kRoute || k == Kind::kClimb || k == Kind::kCircles || k == Kind::kFly;
}

// Everybody does something else after that time. The way there counts, but some of it is left once they are there.
uint32_t TurnMs() { return uint32_t(std::clamp(int(REXCVAR_GET(gtav_online_life_minutes)), 1, 120)) * 60000u; }

// Would they come along with others? Not when they have only just begun with something, but in a new lobby.
bool ComesAlong(const Party& p, uint32_t now) { return Loose(p) && (!g_life.full || int32_t(now - p.since) > int32_t(TurnMs() / 10 * 6)); }

// How many more may go into groups of more than two: about half of the lobby is by itself or in pairs.
size_t RoomForGroups(const Party& p) {
  size_t all = 0, grouped = 0;
  for (const auto& other : g_life.parties) {
    all += other->people.size();
    if (other.get() != &p && other->people.size() > 2) grouped += other->people.size();
  }
  const size_t most = std::max(all, size_t(std::clamp(int(REXCVAR_GET(gtav_online_life)), 0, 30))) / 2 + 1;
  return most > grouped ? most - grouped : 0;
}

// Can it be done within sight of the player?
bool Beside(const Activity& a, const You& you) {
  if (Anywhere(a)) return true;
  const float reach = a.kind == Kind::kFly || a.kind == Kind::kDogfight ? 600.0f : a.kind == Kind::kJump ? 400.0f : 230.0f;
  if (!a.way) return Distance2D({a.x, a.y, a.z}, you.at) < reach;
  if (a.kind == Kind::kRace) return Distance2D(PointOf(kWays[a.way], 0), you.at) < reach;
  for (int i = 0; i < Points(kWays[a.way]) - 1; i++)
    if (Distance2D(PointOf(kWays[a.way], i), you.at) < reach) return true;
  return false;
}

const Activity* Choose(const Party& p, const You& you, bool beside) {
  const Person& who = p.people.front();
  size_t loose = 0;
  for (const auto& other : g_life.parties)
    if (other.get() != &p && ComesAlong(*other, you.now)) loose += other->people.size();
  const size_t room = std::max(RoomForGroups(p), p.people.size());
  const bool thin = !p.here && g_life.near < Company() / 2;
  const bool trouble = std::any_of(g_life.parties.begin(), g_life.parties.end(), [&](const auto& other) { return other.get() != &p && other->row && other->row->taste == Taste::kTrouble && other->people.size() > 2; });
  // Everything gets its turn: what has been done less often in this lobby comes first, and what they like only adds to that.
  std::vector<std::pair<const Activity*, float>> all;
  float sum = 0;
  for (const Activity& a : kActivities) {
    if (!OpenAt(a, you.hour) || a.least > p.people.size() + loose || (a.least > 2 && a.least > room) || (p.here && !FromHere(a)) || (beside && !Beside(a, you))) continue;
    if (a.kind == Kind::kFly && !a.with[0] && !who.craft) continue;
    if (!Anywhere(a) && std::any_of(g_life.parties.begin(), g_life.parties.end(), [&](const auto& other) { return other.get() != &p && other->row == &a; })) continue;
    const Vec there = PlaceOf(a, p.at);
    const float done = 1.0f + float(g_life.done[size_t(&a - kActivities)]);
    float weight = (0.2f + 0.8f * std::exp(-Distance2D(there, p.at) / (p.here ? 1200.0f : 5000.0f))) * (0.5f + who.likes[size_t(a.taste)]) / (done * done);
    if (a.least > 2) weight *= trouble && a.taste == Taste::kTrouble ? 0.3f : 2.0f;  // it does not often happen that so many are free
    if (Anywhere(a)) weight *= beside ? 1.0f : 0.5f;
    else if (thin && Distance2D(there, you.at) < 500.0f) weight *= 5.0f;  // the player should meet somebody
    if (std::find(who.lately.begin(), who.lately.end(), &a) != who.lately.end()) weight *= 0.04f;
    all.push_back({&a, weight}), sum += weight;
  }
  if (all.empty()) return nullptr;
  float in = Random(0.0f, sum);
  for (const auto& [a, weight] : all)
    if ((in -= weight) <= 0) return a;
  return all.back().first;
}

void Unneeded(const Game& g, uint32_t& entity) {
  if (g.Exists(entity)) wr(g.base, g.Scratch(), entity), g.Call(kSetEntityAsNoLongerNeeded, {g.Scratch()});
  entity = 0;
}

void Arrive(Party& p, uint32_t now) { p.going = false, p.until = std::max(p.since + TurnMs(), now + TurnMs() * 2 / 5); }

// They begin with it: from where they are, or, when the world has just been loaded, in the middle of it.
bool Begin(const Game& g, Party& p, const Activity& a, bool amid, const You& you) {
  uint32_t model = 0, animal = 0, busy = 0;
  if (Names(a.kind)) {
    std::string name;
    OneOf(g, a.with, &name, false);
    busy = LongText(g, name);
  } else if (a.kind == Kind::kHunt) {
    if (!(animal = OneOf(g, a.with))) return false;
  } else if (a.with[0]) {
    if (!(model = OneOf(g, a.with))) return false;  // this copy has none of them
  }
  g_life.done[size_t(&a - kActivities)]++;
  p.row = &a, p.model = model, p.animal = animal, p.busy_with = busy, p.on_foot = OnFoot(a.kind);
  p.crime_at = 0, p.met_at = 0, p.phase = Random(0.0f, 6.2832f), p.turn = Random(2) ? 1 : -1;
  p.place = PlaceOf(a, p.at);
  if (Anywhere(a) && !p.here && Random(3) && g_life.near < Company() / 2) {  // round the corner from the player
    const float round = Random(0.0f, 6.2832f);
    p.place = you.at + Vec{std::cos(round), std::sin(round), 0} * Random(100.0f, 175.0f);
  }
  if (a.way) {
    const int last = Points(kWays[a.way]) - 1;
    const bool from_start = Distance2D(p.place, PointOf(kWays[a.way], 0)) < 1.0f;
    p.along = from_start ? 0.0f : float(last) - 0.01f, p.turn = from_start ? 1 : -1;
    if (amid) p.along = Random(0.0f, float(last) - 0.01f);
  }
  if (amid) p.at = p.place;
  p.going = !amid && Distance2D(p.at, p.place) > 50.0f;
  p.haste = Distance2D(p.at, p.place) / (float(TurnMs()) / 3000.0f);
  const uint32_t left = amid && !g_life.full ? uint32_t(Random(0.1f, 1.0f) * float(TurnMs())) : TurnMs();  // a new lobby: not all of them at the same moment
  p.since = you.now + left - TurnMs(), p.until = p.going ? 0 : you.now + left;
  for (Person& who : p.people) {
    if (!who.ped) TakesOut(g, who, a.kind == Kind::kMeet || a.kind == Kind::kRace || a.kind == Kind::kCircles);
    std::rotate(who.lately.begin(), who.lately.end() - 1, who.lately.end()), who.lately[0] = &a;
    if (g.Exists(who.ped)) {
      if (who.target && p.here) Unneeded(g, who.target);
      if (!who.angry_until) g.Call(kClearPedTasks, {who.ped});
      g.Call(kSetCurrentPedWeapon, {who.ped, kBareHands, 1}), who.weapon = 0;
    }
    who.doing = Doing::kNothing, who.target = 0, who.leg = -1, who.step = 0, who.step_at = 0, who.boarding_at = 0, who.spot = {}, who.next_at = 0, who.stood_since = you.now;
  }
  REXLOG_INFO("[online] life: {}{} {}{}, {:.0f} m from there", p.people.front().name, p.people.size() > 1 ? fmt::format(" and {} more", p.people.size() - 1) : "", a.what, p.here ? ", here" : "", Distance2D(p.at, p.place));
  return true;
}

// Those from the given one on go their own ways, or go on with the same thing for as long as the others.
void Part(Party& p, size_t from, const You& you, bool go_on = false) {
  while (p.people.size() > from) {
    auto own = std::make_unique<Party>();
    own->row = p.row, own->here = p.here, own->place = own->at = p.people.back().ped ? p.people.back().seen_at : p.at, own->on_foot = p.on_foot, own->model = p.model, own->busy_with = p.busy_with, own->animal = p.animal;
    own->since = p.since, own->haste = p.haste, own->until = go_on ? p.until : you.now, own->along = p.along;
    if (go_on) own->going = p.going, own->turn = p.turn, own->phase = p.phase + 0.3f, own->due = you.now + 4000;
    own->people.push_back(std::move(p.people.back()));
    p.people.pop_back();
    g_life.parties.push_back(std::move(own));
  }
}

// Something else.
void Next(const Game& g, Party& p, bool amid, const You& you, bool beside = false) {
  if (p.people.size() > 1 && Random(3)) Part(p, 1, you);
  if (!p.here && !Random(4))  // has bought another one
    for (Person& who : p.people)
      if (const uint32_t car = who.garage.size() < 14 ? OfTheirs(g, kOwnCars, who.level) : 0) who.garage.push_back(car);
  for (int tries = 0; tries < 6; tries++) {
    const Activity* a = Choose(p, you, beside);
    if (!a) break;
    if (p.people.size() > a->most) Part(p, a->most, you);
    const size_t wants = std::min(size_t(a->least + Random(a->most - a->least + 1)), std::max({size_t(a->least), size_t(2), RoomForGroups(p)}));
    std::vector<Party*> free;
    for (const auto& other : g_life.parties)
      if (other.get() != &p && ComesAlong(*other, you.now)) free.push_back(other.get());
    const auto worth = [&](const Party* o) { return Distance2D(o->at, p.at) + 8.0f * std::max(0.0f, float(int32_t(o->since + TurnMs() - you.now)) / 1000.0f); };  // near, and nearly through with what they do
    std::sort(free.begin(), free.end(), [&](const Party* x, const Party* y) { return worth(x) < worth(y); });
    size_t there_are = p.people.size();
    for (const Party* other : free) there_are += other->people.size();
    if (there_are < a->least) continue;
    // Who comes along is as far from it as the first of them, or nearer: all the same for a dot.
    if (!p.here)
      for (size_t i = 0; i < free.size() && p.people.size() < wants; i++) {
        if (p.people.size() + free[i]->people.size() > std::max(wants, size_t(a->least))) continue;
        for (Person& who : free[i]->people) {
          if (who.blip) RemoveBlip(g, who);
          p.people.push_back(std::move(who));
        }
        free[i]->people.clear();
      }
    if (p.people.size() >= a->least && Begin(g, p, *a, amid, you)) return;
  }
  Begin(g, p, kActivities[0], amid, you);
}

float NearFrom(const Party& p) {
  if (p.going) return 210.0f;
  switch (p.row->kind) {
    case Kind::kFly: case Kind::kDogfight: return 650.0f;
    case Kind::kJump: return 450.0f;
    case Kind::kSail: return 280.0f;
    case Kind::kClub: return 55.0f;
    case Kind::kScene: case Kind::kWalk: case Kind::kClimb: return 185.0f;
    default: return 210.0f;
  }
}

// Near enough to be there as people, and not in the player's face.
Vec RoundYou(const Party& p, const You& you) {
  const float round = Random(0.0f, 6.2832f), least = InAir(p.row->kind) ? 250.0f : 90.0f;
  return you.at + Vec{std::cos(round), std::sin(round), 0} * Random(least, 0.92f * NearFrom(p));
}

// The player should always meet somebody: when few are about, one or two of those far off begin something nearby.
void Bring(const Game& g, const You& you) {
  Life& l = g_life;
  if (you.now - l.brought_at < 2500 || you.dead || g.Call(kIsPauseMenuActive, {}) || g.Call(kIsPedInFlyingVehicle, {you.ped})) return;
  l.brought_at = you.now;
  int soon = l.near;
  std::vector<Party*> far, busy;
  for (const auto& p : l.parties) {
    if (p->here) continue;
    const float away = Distance2D(p->at, you.at);
    if (away < 260.0f) soon += int(p->people.size());
    else if (away > 700.0f && Loose(*p)) far.push_back(p.get());
    else if (away > 450.0f && p->people.size() < 5 && std::none_of(p->people.begin(), p->people.end(), [](const Person& who) { return who.gone || who.grudge || who.guard || who.rival; })) busy.push_back(p.get());
  }
  if (far.empty()) far = std::move(busy);  // then somebody leaves what they are doing
  if (soon >= Company() || far.empty()) return;
  Party& p = **std::min_element(far.begin(), far.end(), [](const Party* x, const Party* y) { return int32_t(x->since - y->since) < 0; });  // the longest at it
  const float round = Random(0.0f, 6.2832f);
  p.at = you.at + Vec{std::cos(round), std::sin(round), 0} * Random(150.0f, 330.0f);
  Next(g, p, true, you, true);
  if (Anywhere(*p.row)) p.at = p.place = RoundYou(p, you);
  if (!p.row->way || p.row->kind == Kind::kRace) return;
  const Way& way = kWays[p.row->way];  // somewhere along it, but the part that is nearest
  float best = 1e9f;
  for (int i = 0; i < Points(way) - 1; i++)
    if (const float away = Distance2D(PointOf(way, i), you.at); away > 130.0f && away < best) best = away, p.along = float(i), p.at = PointOf(way, i);
}

// ---- as a dot -----------------------------------------------------------------------------------

void MoveDot(Party& p, uint32_t ms, const You& you) {
  const Activity& row = *p.row;
  const float metres = Speed(p) * float(ms) / 1000.0f;
  if (p.going) {
    const float away = Distance2D(p.at, p.place);
    if (away <= metres + 5.0f) p.at = p.place, Arrive(p, you.now);
    else p.at = p.at + (p.place - p.at) * (metres / away);
  } else if (row.way) {
    const Way& way = kWays[row.way];
    const int last = Points(way) - 1;
    const int leg = std::clamp(int(p.along), 0, last - 1);
    const Vec a = PointOf(way, leg), b = PointOf(way, leg + 1);
    p.along += float(p.turn) * metres / std::max(1.0f, Distance(a, b));
    if (p.along >= float(last)) p.along = float(last) - 0.01f, p.turn = -1;
    if (p.along <= 0) p.along = 0, p.turn = 1;
    const int now = std::clamp(int(p.along), 0, last - 1);
    const Vec c = PointOf(way, now), d = PointOf(way, now + 1);
    p.at = c + (d - c) * (p.along - float(now));
  } else if (metres > 0) {
    const float round = std::max(20.0f, row.radius ? row.radius : 150.0f), r = InAir(row.kind) ? round : 0.6f * round;
    p.phase += float(p.turn) * metres / round;
    p.at = Vec{p.place.x + std::cos(p.phase) * r, p.place.y + std::sin(p.phase) * r, p.place.z};
  }
}

void ShowDots(const Game& g, Party& p) {
  for (size_t i = 0; i < p.people.size(); i++) {
    Person& who = p.people[i];
    if (who.gone) continue;
    const Vec at = p.at + Vec{float(i % 2) * 12.0f, float(i / 2) * 12.0f, 0};
    if (who.blip && !who.ped) {
      g.Call(kSetBlipCoords, {who.blip, F(at.x), F(at.y), F(at.z)});
      continue;
    }
    if (who.blip) continue;
    who.blip = g.Call(kAddBlipForCoord, {F(at.x), F(at.y), F(at.z)});
    if (!who.blip) continue;
    g.Call(kSetBlipScale, {who.blip, F(0.7f)}), g.Call(kSetBlipColour, {who.blip, who.grudge ? 1u : who.guard ? 3u : 0u}), g.Call(kSetBlipAsShortRange, {who.blip, 1});
    g.Call(kBeginBlipName, {TextAt(g, "STRING")}), g.Call(kAddTextPlayerName, {who.name_at}), g.Call(kEndBlipName, {who.blip});
  }
}

// ---- as people ----------------------------------------------------------------------------------

bool Seen(const Game& g, const You& you, const Vec& at, float radius) {
  const float away = Distance(at, you.at);
  return away < 40.0f || (away < (radius > 3.0f ? 165.0f : 120.0f) && g.OnScreen(at, radius));  // further off nobody notices
}

void PersonOnMap(const Game& g, Person& who) {
  RemoveBlip(g, who);
  AddBlip(g, who, who.ped, who.grudge ? 1 : who.guard ? 3 : 0, 0.7f);  // red: is after the player; blue: with them
  if (!who.blip) return;
  g.Call(kBeginBlipName, {TextAt(g, "STRING")}), g.Call(kAddTextPlayerName, {who.name_at}), g.Call(kEndBlipName, {who.blip});
}

// In what is theirs it looks as it always does.
void PutTogether(const Game& g, uint32_t vehicle, uint32_t model, const Person& who) {
  const SameDice dice(who.dice);
  Customise(g, vehicle, model);
}

// In their own colour and with what they have bought for it, the same each time.
void Arm(const Game& g, Person& who, uint32_t weapon) {
  if (!weapon || weapon == who.weapon) return;
  bots::Arm(g, static_cast<Bot&>(who), weapon);
  if (weapon == kBareHands || weapon == who.guns[4]) return;
  uint32_t dice = who.dice ^ weapon;
  const auto lucky = [&](uint32_t percent) { return dice = dice * 1664525u + 1013904223u, (dice >> 16) % 100 < percent; };
  if (lucky(std::min(80u, who.level))) g.Call(kSetPedWeaponTintIndex, {who.ped, weapon, 1 + (who.dice >> 5) % 7});
  for (const char* part : kGunParts)
    if (lucky(std::min(70u, 5 + who.level / 2)) && g.Call(kDoesWeaponTakeComponent, {weapon, Joaat(part)})) g.Call(kGiveWeaponComponentToPed, {who.ped, weapon, Joaat(part)});
}

// The one of that slot, or the next they have below it.
uint32_t GunOf(const Person& who, size_t slot) {
  while (slot && !who.guns[slot]) slot--;
  return who.guns[slot];
}

bool IsShotgun(uint32_t weapon) {
  return std::any_of(std::begin(kGuns), std::end(kGuns), [&](const Gun& gun) { return Joaat(gun.name) == weapon && std::string_view(gun.name).contains("shotgun"); });
}

// Something that reaches: a rifle, or else anything but a shotgun.
uint32_t FarGun(const Person& who) { return who.guns[2] ? who.guns[2] : who.guns[1] && !IsShotgun(who.guns[1]) ? who.guns[1] : who.guns[0]; }

// For those with the player: the strongest they have.
uint32_t PickForFoe(const Person& who, float away, bool sits) {
  if (sits) return who.guns[1] == Joaat("weapon_microsmg") ? who.guns[1] : who.guns[0];
  if (who.guns[3] == Joaat("weapon_minigun")) return who.guns[3];
  return away < 9.0f && who.guns[1] ? who.guns[1] : FarGun(who);
}

// What of theirs is right for it. blast: may it blow things up?
uint32_t Pick(const Person& who, float away, bool sits, bool blast) {
  if (sits) return who.guns[1] == Joaat("weapon_microsmg") && Random(2) ? who.guns[1] : who.guns[0];
  const uint32_t rare = who.guns[3];
  const bool scope = rare == Joaat("weapon_sniperrifle") || rare == Joaat("weapon_heavysniper") || rare == Joaat("weapon_marksmanrifle");
  const bool blasts = rare && !scope && rare != Joaat("weapon_minigun");
  if (scope && away > 70.0f && Random(3)) return rare;
  if (rare && !scope && Random(100) < 16 && (!blasts || (blast && away > 18.0f))) return rare;
  if (away > 45.0f) return FarGun(who);
  if (away < 12.0f && who.level < 12 && who.guns[4] && Random(4) == 0) return who.guns[4];
  return GunOf(who, size_t(Random(who.level < 20 ? 2 : 3)));
}

uint32_t GunFor(const Game& g, const Party& p, const Person& who) {
  if (p.row->weapon[0]) return OneOf(g, p.row->weapon, nullptr, false);
  return Pick(who, 25.0f, who.vehicle && !p.on_foot, Distance(who.seen_at, g_life.you_at) > 80.0f);
}

// Whoever is with the player is a match for a few policemen, the experienced ones for more of them.
void Toughen(const Game& g, Person& who) {
  const bool on = who.guard;
  who.most = 200 + int(std::min(60u, who.level / 3)) + (on ? 120 + int(std::min(80u, who.level / 2)) : 0);
  g.Call(kSetPedMaxHealth, {who.ped, uint32_t(who.most)}), g.Call(kSetEntityHealth, {who.ped, uint32_t(who.most)});
  g.Call(kSetPedArmour, {who.ped, on ? 100 : who.level < 10 ? 0 : std::min(100u, 20 + who.level * (1 + who.dice % 3) / 2)});
  g.Call(kSetPedAccuracy, {who.ped, uint32_t(on ? 45.0f + 40.0f * who.skill : 15.0f + 25.0f * who.skill)});
  g.Call(kSetPedShootRate, {who.ped, on ? 500 + uint32_t(500.0f * who.skill) : 100});
  g.Call(kSetPedSuffersCriticalHits, {who.ped, !on});
  if (on) g.Call(kSetPedCombatAbility, {who.ped, 2});
}

void SetUp(const Game& g, const Party& p, Person& who, uint32_t now) {
  who.weapon = 0, who.died_at = who.down_at = 0, who.prey = 0, who.angry_until = who.afoot_until = 0, who.nearest = 1e6f, who.boarding_at = 0, who.detour = 0, who.backing_until = 0;
  who.doing = Doing::kNothing, who.target = 0, who.leg = -1, who.next_at = 0, who.step = 0, who.step_at = 0, who.spot = {};
  who.stood = who.seen_at = g.Coords(who.ped), who.stood_since = now;
  DressUp(g, who);
  MakeFighter(g, who, who.guard ? kGuardGroup : kOwnGroup);
  Toughen(g, who);
  g.Call(kSetCanAttackFriendly, {who.ped, 1, 0});  // they are all of one group, and quarrel all the same
  g.Call(kSetBlockingOfNonTemporaryEvents, {who.ped, 1});
  g.Call(kSetPedDiesInWater, {who.ped, 0});
  if (who.vehicle) g.Call(kSetDriverAbility, {who.ped, F(0.8f + 0.2f * who.skill)}), g.Call(kSetDriverAggressiveness, {who.ped, F(0.4f + 0.6f * Wild(who))}), g.Call(kSetPedCanBeKnockedOffVehicle, {who.ped, 1});
  PersonOnMap(g, who);
}

// The ground there, or false as long as the game has not loaded it.
bool Ground(const Game& g, Vec& at) {
  if (!g.Call(kGetGroundZ, {F(at.x), F(at.y), F(at.z + 60.0f), g.Scratch()})) return false;
  at.z = AsFloat(rd(g.base, g.Scratch()));
  return true;
}

bool RoadNear(const Game& g, const Vec& near, int nth, Vec& at, float& heading) {
  const uint32_t out = g.Scratch();
  const Vec there = near + Vec{float(nth % 2) * 9.0f, float(nth / 2) * 9.0f, 0};
  if (!g.Call(kGetClosestVehicleNodeWithHeading, {F(there.x), F(there.y), F(there.z), out, out + 12, 1, F(3.0f), 0})) return false;
  at = {AsFloat(rd(g.base, out)), AsFloat(rd(g.base, out + 4)), AsFloat(rd(g.base, out + 8))};
  heading = AsFloat(rd(g.base, out + 12));
  return true;
}

// Is no vehicle of theirs there yet?
bool Free(const Game& g, const Party& p, const Vec& at) {
  return std::none_of(p.people.begin(), p.people.end(), [&](const Person& who) { return who.vehicle && Distance(g.Coords(who.vehicle), at) < 7.5f; });
}

// The next of a group: one a frame at most. False while something is missing.
bool Make(const Game& g, Party& p, size_t i, const You& you) {
  Person& who = p.people[i];
  const Activity& row = *p.row;
  const uint32_t body = who.woman ? kWoman : kMan;
  Vec at = p.at;
  float heading = Random(0.0f, 360.0f);
  const uint32_t model = RideOf(p, who);
  if (p.going) {
    heading = HeadingOf(p.place - p.at);
  } else if (row.way) {
    const Way& way = kWays[row.way];
    const int leg = std::clamp(int(p.along), 0, Points(way) - 2);
    const Vec d = (PointOf(way, leg + 1) - PointOf(way, leg)) * float(p.turn);
    heading = HeadingOf(d);
    const Vec back = d * (-1.0f / std::max(1.0f, std::hypot(d.x, d.y)));
    const float wide = row.kind == Kind::kSail ? 2.5f : 1.0f;
    at = at + back * (wide * 7.0f * float(i / 2)) + Vec{-back.y, back.x, 0} * (wide * 4.0f * float(i % 2));
  }
  if (model) {
    const bool joins = p.going && model != who.car, air = joins || (!p.going && InAir(row.kind)), water = !p.going && row.kind == Kind::kSail;
    if (air) {
      if (!joins) heading = p.phase * 57.29578f + (p.turn > 0 ? 0.0f : 180.0f), at = at + Vec{float(i) * 60.0f, 0, float(i) * 15.0f};
      else at.z = you.at.z + 20.0f;
    } else if (water) {
      if (g.Call(kGetWaterHeight, {F(at.x), F(at.y), F(at.z + 5.0f), g.Scratch()})) at.z = AsFloat(rd(g.base, g.Scratch()));
    } else if (!p.going && (row.kind == Kind::kMeet || row.kind == Kind::kCircles)) {
      const float round = 6.2832f * float(i) / float(p.people.size());
      at = at + Vec{std::cos(round), std::sin(round), 0} * (p.people.size() > 1 ? std::max(7.0f, 1.8f * float(p.people.size())) : 0.0f);
      heading = round * 57.29578f + 90.0f;
      if (!Ground(g, at)) return false;
    } else if (p.going || !row.way || OnRoads(row.way)) {
      const Vec about = at;
      bool found = false;
      for (int t = 0; t < 8 && !found; t++) {  // the next ones a little further along
        const float round = 0.8f * float(t + int(i)), off = i + size_t(t) ? 12.0f + 4.0f * float(t) : 0.0f;
        found = RoadNear(g, about + Vec{std::cos(round), std::sin(round), 0} * off, 0, at, heading) && Free(g, p, at);
      }
      if (!found) return false;
    } else if (!Ground(g, at)) {
      return false;
    }
    if (Seen(g, you, at, 4.0f)) return false;
    const uint32_t vehicle = g.Call(kCreateVehicle, {model, F(at.x), F(at.y), F(at.z + (air ? 0.0f : 0.6f)), F(heading), 0, 0});
    if (!vehicle) return false;
    uint32_t ped = g.Call(kCreatePedInsideVehicle, {vehicle, 26, body, kNone, 0, 0});
    if (!ped) {
      uint32_t none = vehicle;
      g.Delete(none);
      return false;
    }
    who.ped = ped, who.vehicle = vehicle, who.vehicle_model = model;
    if (model == who.car) PutTogether(g, vehicle, model, who);
    else if (!air && !water && row.kind != Kind::kRampage) Customise(g, vehicle, model);
    if (!air && !water) g.Call(kSetVehicleOnGroundProperly, {vehicle});
    g.Call(kSetVehicleEngineOn, {vehicle, 1, 1});
    if (air) {
      if (g.Call(kIsThisModelAPlane, {model})) g.Call(kSetVehicleForwardSpeed, {vehicle, F(60.0f)}), g.Call(kControlLandingGear, {vehicle, 3});
      else g.Call(kSetHeliBladesFullSpeed, {vehicle});
    }
    if (!p.going && (std::string_view(row.what).starts_with("hurries") || std::string_view(row.what).starts_with("drives a police car"))) g.Call(kSetVehicleSiren, {vehicle, 1});
  } else if (row.kind == Kind::kJump) {  // up there already
    at = at + Vec{float(i) * 25.0f, 0, float(i) * 20.0f};
    who.ped = g.Call(kCreatePed, {26, body, F(at.x), F(at.y), F(at.z), F(heading), 0, 0});
    if (!who.ped) return false;
    g.Call(kGiveWeaponToPed, {who.ped, Joaat("gadget_parachute"), 1, 0, 1});
    g.Call(kSetParachuteTint, {who.ped, uint32_t(Random(14))});
  } else {
    if (row.kind == Kind::kClub) {  // the places of the guests, between the bar and the stage
      static constexpr Vec kGuests[] = {{128.6f, -1283.9f, 29.27f}, {121.0f, -1297.0f, 29.27f}, {116.6f, -1294.6f, 28.30f}, {126.7f, -1281.6f, 29.27f}};
      at = kGuests[(i + size_t(p.phase * 10)) % std::size(kGuests)];
      const uint32_t inside = g.Call(kGetInteriorAtCoords, {F(at.x), F(at.y), F(at.z)});
      if (!inside || (g.Call(kGetInteriorFromEntity, {you.ped}) == inside && g.OnScreen(at, 2.0f))) return false;
    } else {
      const Vec near = at + Vec{Random(-1.0f, 1.0f), Random(-1.0f, 1.0f), 0} * std::min(0.5f * row.radius, 25.0f);
      if (row.kind == Kind::kClimb && row.taste == Taste::kWater) {  // swims
        if (!g.Call(kGetWaterHeight, {F(at.x), F(at.y), F(at.z + 5.0f), g.Scratch()})) return false;
        at.z = AsFloat(rd(g.base, g.Scratch()));
      } else if (row.kind == Kind::kScene && row.radius <= 10.0f) {
        at = near;
        if (!Ground(g, at)) return false;
      } else {
        const auto close = [&] { return Distance2D(at, near) < 70.0f; };  // it may be the next pavement, a mountain away
        bool found = SafePlace(g, near, at) && close();
        for (int t = 1; t < 5 && !found; t++) found = SafePlace(g, p.at + Vec{Random(-1.0f, 1.0f), Random(-1.0f, 1.0f), 0} * (12.0f * float(t)), at) && close();
        if (float along = 0; !found && !(RoadNear(g, near, int(i), at, along) && close())) {  // nowhere to walk near there: from the road
          at = near;
          if (!Ground(g, at)) return false;
        }
      }
      if (Seen(g, you, at, 2.0f)) return false;
    }
    who.ped = g.Call(kCreatePed, {26, body, F(at.x), F(at.y), F(at.z), F(heading), 0, 0});
    if (!who.ped) return false;
  }
  SetUp(g, p, who, you.now);
  if (row.kind == Kind::kJump && !model) {
    g.Call(kTaskParachute, {who.ped, 1, 0});
    g.Call(kSetParachuteTarget, {who.ped, F(p.place.x + Random(-30.0f, 30.0f)), F(p.place.y + Random(-30.0f, 30.0f)), F(std::max(0.0f, p.place.z - 800.0f))});
  }
  REXLOG_INFO("[online] life: {} is here,{} {}, {:.0f} m away", who.name, p.going ? " on the way:" : "", row.what, Distance(at, you.at));
  return true;
}

// The rest of a group, one after the other. For whom there is no room here, or who does not come, goes on as a dot.
void MakeMore(const Game& g, Party& p, const You& you) {
  const auto missing = [](const Person& who) { return !who.ped && !who.gone; };
  const auto next = std::find_if(p.people.begin(), p.people.end(), missing);
  if (next == p.people.end()) return void(p.coming_until = 0);
  if (int32_t(you.now - p.coming_until) >= 0) {
    p.coming_until = 0;
    for (size_t k = p.people.size(); k-- > 0 && p.people.size() > 1;)
      if (missing(p.people[k])) {
        std::swap(p.people[k], p.people.back()), Part(p, p.people.size() - 1, you, true);
        g_life.parties.back()->here = false;
      }
    return;
  }
  if (you.now - p.came_at < 300) return;
  p.came_at = you.now;
  const uint32_t model = RideOf(p, *next);
  if (!ModelsReady(g) || (model && !ModelsReady(g, {model})) || !Make(g, p, size_t(next - p.people.begin()), you)) return;
  g_life.near++;
  if (model) g.Call(kSetModelAsNoLongerNeeded, {model});
}

void SendPatrolHome(const Game& g, Patrol& c, const You& you) {
  const bool seen = g.Exists(c.vehicle) && Seen(g, you, g.Coords(c.vehicle), 4.0f);
  if (seen && g.Exists(c.driver) && !g.Dead(c.driver)) g.Call(kSetVehicleSiren, {c.vehicle, 0}), g.Call(kTaskVehicleDriveWander, {c.driver, c.vehicle, F(15.0f), kByRoad});
  for (uint32_t* it : {&c.driver, &c.mate, &c.vehicle})
    if (seen) Unneeded(g, *it);
    else g.Delete(*it);
  c = {};
}

// Back to a dot; the dead stay dead.
void Unmake(const Game& g, Party& p, const You& you, bool at_once) {
  for (Person& who : p.people) {
    ShowTag(g, who, false);
    RemoveBlip(g, who);
    const bool mine = who.vehicle && who.vehicle == you.vehicle;  // never from under the player
    if (who.ped && !at_once && g.Exists(who.ped) && Seen(g, you, g.Coords(who.ped), 2.0f)) {
      if (mine) Unneeded(g, who.vehicle);
      Release(g, who, who.vehicle != 0);
    } else {
      if (mine) Unneeded(g, who.vehicle);
      g.Delete(who.ped), g.Delete(who.vehicle);
    }
    who.ped = who.vehicle = 0;
  }
  for (Patrol& c : p.patrols) SendPatrolHome(g, c, you);
  p.here = false, p.coming_until = 0;
}

// ---- what they do -------------------------------------------------------------------------------

// Is the player so near to what somebody shoots at, or to the way of the shot, that it could hit them?
bool HitsYou(const Vec& from, const Vec& to, const You& you, float blast) {
  if (Distance(to, you.at) < blast || Distance(from, you.at) < 12.0f) return true;
  const Vec way = to - from, off = you.at - from;
  const float length = std::max(1.0f, Distance(from, to)), along = (way.x * off.x + way.y * off.y + way.z * off.z) / length;
  if (along < 0 || along > length + blast) return false;
  return Distance(from + way * (along / length), you.at) < 6.0f;
}

bool TheirsToo(uint32_t entity) {
  for (const auto& one : g_life.parties) {
    const Party& p = *one;
    for (const Person& who : p.people)
      if (entity && (entity == who.ped || entity == who.vehicle)) return true;
    for (const Patrol& c : p.patrols)
      if (entity && (entity == c.vehicle || entity == c.driver || entity == c.mate)) return true;
  }
  return false;
}

// Somebody of the town, at some distance: never the player, nor anyone beside them.
uint32_t Victim(const Game& g, const Person& who, const You& you, float reach, float blast) {
  const Vec at = g.Coords(who.ped);
  for (int tries = 0; tries < 3; tries++) {
    const float round = Random(0.0f, 6.2832f), off = Random(0.3f, 1.0f) * reach;
    const Vec near = at + Vec{std::cos(round) * off, std::sin(round) * off, 0};
    uint32_t it = 0;
    if (const uint32_t car = g.Call(kGetRandomVehicleInSphere, {F(near.x), F(near.y), F(near.z), F(0.5f * reach), 0, 70})) it = g.Call(kGetPedInVehicleSeat, {car, kNone, 0});
    if (!it) it = g.Call(kGetRandomPedAtCoord, {F(near.x), F(near.y), F(near.z), F(0.5f * reach), F(0.5f * reach), F(20.0f), kNone});
    if (!it || it == you.ped || it == who.ped || TheirsToo(it) || g.Dead(it) || PlayerBehind(g, it) >= 0) continue;
    if (you.vehicle && g.Call(kGetVehiclePedIsIn, {it, 0}) == you.vehicle) continue;
    if (Distance(at, g.Coords(it)) < (blast > 0 ? 16.0f : 4.0f) || HitsYou(at, g.Coords(it), you, blast + 25.0f)) continue;
    return it;
  }
  return 0;
}

// Sits at the wheel, and the car has not moved for a while: longer than at a red light.
bool Idles(const Person& who, uint32_t now) { return who.vehicle && now - who.stood_since > 7000; }

void Stroll(const Game& g, Person& who, float speed, uint32_t style, uint32_t now) {
  if (who.doing == Doing::kElsewhere && now - who.tasked_at < (Idles(who, now) ? 6000u : 60000u)) return;
  who.doing = Doing::kElsewhere, who.tasked_at = now;
  if (who.vehicle) g.Call(kTaskVehicleDriveWander, {who.ped, who.vehicle, F(speed), style});
  else g.Call(kTaskWanderStandard, {who.ped, F(40000.0f), 0});
}

// Nobody holds one speed for long: they let go, and floor it again, and use the horn on whoever is in the way.
void TakesTheRoad(const Game& g, Person& who, const Vec& to, uint32_t now, float most = 100.0f) {
  if (int32_t(now - who.pedal_at) >= 0) {
    who.pedal = who.pedal_at ? Random(0.7f, 1.2f) : 1.0f, who.pedal_at = now + uint32_t(Random(5000, 16000));
    if (Random(6) == 0) g.Call(kStartVehicleHorn, {who.vehicle, uint32_t(Random(200, 1500)), 0, 0});
  }
  // Whoever is on foot in front of them is the player, now and then: past them, not over them.
  if (const Vec at = g.Coords(who.vehicle), off = g_life.you_at - at; g_life.walks && Distance(at, g_life.you_at) < 50.0f) {
    const float turn = AsFloat(g.Call(kGetEntityHeading, {who.vehicle})) / 57.29578f;
    if (-std::sin(turn) * off.x + std::cos(turn) * off.y > 0.6f * Distance2D(at, g_life.you_at)) most = std::min(most, 7.0f);
  }
  RoadTo(g, who, to, std::min(Pace(who), most), now);
}

// A club rides as one: the others stay behind the first of them, one after the other.
bool RidesAlong(const Game& g, const Party& p, Person& who, uint32_t now) {
  const Person& first = p.people.front();
  if (&who == &first || first.gone || !g.Exists(first.vehicle) || g.Dead(first.ped)) return false;
  const Vec to = g.Coords(first.vehicle);
  const float away = Distance2D(g.Coords(who.vehicle), to);
  if (away > 250.0f || (away > 30.0f && Idles(who, now))) return RoadTo(g, who, to, 42.0f, now), true;
  if (who.doing == Doing::kGoing && now - who.tasked_at < 7000) return true;
  who.doing = Doing::kGoing, who.tasked_at = now;
  g.Call(kTaskVehicleEscort, {who.ped, who.vehicle, first.vehicle, kNone, F(42.0f), kLikePlayers, F(4.0f + 5.0f * float(&who - &first)), 20, F(20.0f)});
  return true;
}

// How fast the first of a club may go, for the others to keep up.
float LeadsAt(const Game& g, const Party& p, const Person& who) {
  if (p.people.size() < 2) return 100.0f;
  float last = 0;
  for (const Person& other : p.people)
    if (&other != &who && !other.gone && g.Exists(other.vehicle)) last = std::max(last, Distance2D(g.Coords(other.vehicle), g.Coords(who.vehicle)));
  return last > 110.0f ? 5.0f : last > 60.0f ? 10.0f : 18.0f;
}

// About a place, or about wherever they are: from one street to the next, each time to one they pick.
void Cruises(const Game& g, const Party& p, Person& who, uint32_t now) {
  if (RidesAlong(g, p, who, now)) return;
  const Vec at = g.Coords(who.vehicle);
  const float round = p.row->radius ? p.row->radius : 700.0f;
  if (!who.spot.x || Distance2D(at, who.spot) < std::min(80.0f, 0.35f * round) || now - who.cruises_since > 60000) {
    who.cruises_since = now, who.spot = {};
    const float faces = AsFloat(g.Call(kGetEntityHeading, {who.vehicle})) / 57.29578f;
    for (int t = 0; t < 14; t++) {
      const float turn = Random(0.0f, 6.2832f);
      Vec there;
      float heading = 0;
      if (!RoadNear(g, p.place + Vec{std::cos(turn), std::sin(turn), 0} * Random(0.2f * round, round), 0, there, heading) || Distance2D(there, p.place) > round + 80.0f || Distance2D(there, at) < std::min(0.5f * round, 130.0f)) continue;
      if (p.people.size() > 1 && t < 10 && std::cos(faces) * (there.y - at.y) - std::sin(faces) * (there.x - at.x) < 0.4f * Distance2D(there, at)) continue;  // a club does not turn round in the road
      who.spot = there;
      break;
    }
    if (!who.spot.x) who.cruises_since = now - 57000;  // again in a moment
  }
  if (who.spot.x) TakesTheRoad(g, who, who.spot, now, LeadsAt(g, p, who));
  else Stroll(g, who, Pace(who), kLikePlayers, now);
}

void OnTheWay(const Game& g, Party& p, Person& who, uint32_t now) {
  const Way& way = kWays[p.row->way];
  const int last = Points(way) - 1;
  const Vec at = g.Coords(who.ped);
  const bool race = p.row->kind == Kind::kRace, water = p.row->kind == Kind::kSail, foot = p.on_foot;
  if (who.leg < 0) who.leg = std::clamp(int(p.along) + (p.turn > 0 ? 1 : 0), 0, last), who.doing = Doing::kNothing;
  Vec to = PointOf(way, who.leg);
  if (Distance2D(at, to) < (water ? 45.0f : foot ? 6.0f : !race && OnRoads(p.row->way) ? 70.0f : 18.0f)) {
    if (who.leg == last) p.turn = -1;
    else if (who.leg == 0) p.turn = 1;
    who.leg = std::clamp(who.leg + p.turn, 0, last), who.doing = Doing::kNothing;
    to = PointOf(way, who.leg);
  }
  if (&who == &p.people.front()) p.along = std::clamp(float(who.leg) - 0.5f * float(p.turn), 0.0f, float(last) - 0.01f);
  if (!race && !water && !foot && OnRoads(p.row->way)) return TakesTheRoad(g, who, to, now);
  if (who.doing == Doing::kGoing && now - who.tasked_at < 20000) return;
  who.doing = Doing::kGoing, who.tasked_at = now;
  if (foot) {
    g.Call(kTaskGoToCoordAnyMeans, {who.ped, F(to.x), F(to.y), F(to.z), F(p.row->way == 12 ? 2.0f : 1.0f), 0, 0, kByRoad, F(-1.0f)});
  } else if (water) {
    g.Call(kTaskBoatMission, {who.ped, who.vehicle, 0, 0, F(to.x), F(to.y), F(to.z), kGoThere, F(22.0f + 10.0f * who.skill), 786469, F(8.0f), 1071});
  } else {
    const bool road = OnRoads(p.row->way);
    const float speed = race ? 30.0f + 16.0f * who.skill : 10.0f + 7.0f * Wild(who);
    g.Call(kTaskVehicleDriveToCoord, {who.ped, who.vehicle, F(to.x), F(to.y), F(to.z), F(speed), F(1.0f), 0, road ? kFast : kOverLand, F(8.0f), F(-1.0f)});
  }
}

void FliesRound(const Game& g, Party& p, Person& who, uint32_t now) {
  if (who.doing == Doing::kGoing && now - who.tasked_at < 9000) return;
  who.doing = Doing::kGoing, who.tasked_at = now;
  const Activity& row = *p.row;
  const Vec at = g.Coords(who.ped);
  const float round = std::atan2(at.y - p.place.y, at.x - p.place.x) + 0.9f * float(p.turn), high = p.place.z + Random(-0.1f, 0.15f) * p.place.z;
  const Vec to{p.place.x + std::cos(round) * row.radius, p.place.y + std::sin(round) * row.radius, high};
  if (g.Call(kIsThisModelAPlane, {who.vehicle_model}))
    g.Call(kTaskPlaneMission, {who.ped, who.vehicle, 0, 0, F(to.x), F(to.y), F(to.z), kGoThere, F(60.0f), F(1.0f), F(-1.0f), uint32_t(high), 50});
  else
    g.Call(kTaskHeliMission, {who.ped, who.vehicle, 0, 0, F(to.x), F(to.y), F(to.z), kGoThere, F(28.0f), F(5.0f), F(-1.0f), uint32_t(high), 30, F(-1.0f), 0});
}

// The next one of them who still stands, or 0.
uint32_t OtherOf(const Game& g, const Party& p, const Person& who) {
  for (const Person& other : p.people)
    if (&other != &who && other.ped && !other.gone && !g.Dead(other.ped)) return other.ped;
  return 0;
}

// Against a wall or a tree: back a little, each time another way, and then on. True as long as it lasts.
bool BacksOff(const Game& g, const Party& p, Person& who, uint32_t now) {
  const Kind k = p.row->kind;
  if (p.going || k == Kind::kCruise || (k == Kind::kRoute && OnRoads(p.row->way)) || (k == Kind::kSteal && who.step >= 2)) return false;  // that driving gets free by itself, see RoadTo
  if (who.backing_until && int32_t(now - who.backing_until) < 0) return true;
  if (!Idles(who, now)) {
    if (now - who.stood_since < 1000) who.detour = 0;
    return false;
  }
  if ((!p.going && (InAir(k) || k == Kind::kSail || k == Kind::kMeet || k == Kind::kCircles || k == Kind::kRampage)) || now - who.backing_until < 6000) return false;
  if (g.Call(kGetVehiclePedIsIn, {who.ped, 0}) != who.vehicle || g.Call(kIsVehicleStoppedAtTrafficLights, {who.vehicle})) return false;
  static constexpr uint32_t kTurns[] = {28, 13, 23, 14};  // back, back to the left, ahead, back to the right
  g.Call(kTaskVehicleTempAction, {who.ped, who.vehicle, kTurns[uint32_t(who.detour) % 4], 1800});
  who.detour++, who.backing_until = now + 1800, who.doing = Doing::kNothing;
  REXLOG_INFO("[online] life: {} [{}] backs off, {}", who.name, p.row->what, who.detour);
  return true;
}

void Rampage(const Game& g, Party& p, Person& who, const You& you) {
  const bool tank = who.vehicle_model == Joaat("rhino"), blows = tank || who.weapon == Joaat("weapon_rpg") || who.weapon == Joaat("weapon_grenadelauncher");
  const bool on = who.target && g.Exists(who.target) && !g.Dead(who.target) && you.now - who.next_at < 9000;
  if (on && HitsYou(g.Coords(who.ped), g.Coords(who.target), you, blows ? 30.0f : 8.0f)) {  // the player has come into it: stop
    g.Call(kClearPedTasks, {who.ped});
    who.target = 0, who.doing = Doing::kNothing, who.next_at = you.now;
    return;
  }
  if (on) return;
  if (who.target) who.target = 0, who.doing = Doing::kNothing, who.next_at = you.now, p.crime_at = you.now;
  if (you.now - who.next_at > 4000 + uint32_t(6000 * (1 - who.skill)))
    if (const uint32_t it = Victim(g, who, you, tank ? 80.0f : 50.0f, blows ? 12.0f : 0.0f)) {
      who.target = it, who.next_at = you.now, who.doing = Doing::kFighting;
      if (tank) g.Call(kTaskVehicleShootAtPed, {who.ped, it, F(20.0f)});
      else g.Call(kTaskCombatPed, {who.ped, it, 0, 16});
      return;
    }
  Stroll(g, who, tank ? 9.0f : 14.0f, kLikePlayers, you.now);
}

void Hunts(const Game& g, Party& p, Person& who, uint32_t now) {
  const Vec at = g.Coords(who.ped);
  if (who.target && !g.Exists(who.target)) who.target = 0;
  if (!who.target || g.Dead(who.target)) {
    if (who.target) {
      Unneeded(g, who.target);
      REXLOG_INFO("[online] life: {} got one", who.name);
    }
    if (now < who.next_at || !ModelsReady(g, {p.animal})) return Stroll(g, who, 0, 0, now);
    who.next_at = now + 25000;
    Vec there;
    const float round = Random(0.0f, 6.2832f);
    if (!SafePlace(g, at + Vec{std::cos(round), std::sin(round), 0} * Random(45.0f, 80.0f), there)) return;
    who.target = g.Call(kCreatePed, {28, p.animal, F(there.x), F(there.y), F(there.z), F(Random(0.0f, 360.0f)), 0, 0});
    if (who.target) g.Call(kTaskWanderStandard, {who.target, F(40000.0f), 0}), who.doing = Doing::kNothing;
    return;
  }
  if (who.doing == Doing::kFighting && now - who.tasked_at < 15000) return;
  g.Call(kTaskCombatPed, {who.ped, who.target, 0, 16});
  who.doing = Doing::kFighting, who.tasked_at = now;
}

// Away with the police behind.
void Flees(const Game& g, Party& p, Person& who, uint32_t from, uint32_t now) {
  if (!from || !g.Exists(from)) return Stroll(g, who, 34.0f, kLikePlayers, now);
  if (who.doing == Doing::kGoing && now - who.tasked_at < (Idles(who, now) ? 5000u : 20000u)) return;
  g.Call(kTaskVehicleMissionPedTarget, {who.ped, who.vehicle, from, kFleeFrom, F(38.0f), kLikePlayers, F(500.0f), F(-1.0f), 1});
  who.doing = Doing::kGoing, who.tasked_at = now;
}

// Back into their own. Whoever has been kept from it tries again, and as long as the player looks nobody is simply put there.
bool GetsIn(const Game& g, Person& who, const You& you) {
  constexpr uint32_t kGetScriptTaskStatus = 0x82D3D380, kEntersVehicle = 0x950B6492, kNoTask = 7;
  const uint32_t tries = who.boarding_at ? you.now - who.boarding_at : 0;
  if (tries < 2500 || !g.Exists(who.vehicle) || !g.Call(kIsVehicleDriveable, {who.vehicle, 0})) return BackIn(g, who, you.now);
  if (g.Call(kGetScriptTaskStatus, {who.ped, kEntersVehicle}) == kNoTask && you.now - who.tasked_at > 2500)
    g.Call(kTaskEnterVehicle, {who.ped, who.vehicle, kNone, kNone, F(2.0f), 1, 0}), who.tasked_at = you.now;
  return (tries < 45000 && Seen(g, you, g.Coords(who.ped), 2.0f)) || BackIn(g, who, you.now);
}

// Theirs is gone: another one like it, brought round the corner. False as long as there is none.
bool CarComes(const Game& g, Person& who, const You& you) {
  if (int32_t(you.now - who.next_at) < 0) return false;
  who.next_at = you.now + 4000;
  if (!ModelsReady(g, {who.car})) return false;
  const float round = Random(0.0f, 6.2832f);
  Vec at;
  float heading = 0;
  if (!RoadNear(g, g.Coords(who.ped) + Vec{std::cos(round), std::sin(round), 0} * Random(35.0f, 90.0f), 0, at, heading) || Seen(g, you, at, 4.0f)) return false;
  who.vehicle = g.Call(kCreateVehicle, {who.car, F(at.x), F(at.y), F(at.z + 0.5f), F(heading), 0, 0});
  if (!who.vehicle) return false;
  who.vehicle_model = who.car;
  PutTogether(g, who.vehicle, who.car, who);
  g.Call(kSetVehicleOnGroundProperly, {who.vehicle}), g.Call(kSetModelAsNoLongerNeeded, {who.car});
  REXLOG_INFO("[online] life: {} has the car brought, {:.0f} m", who.name, Distance(at, g.Coords(who.ped)));
  return true;
}

void WalksTo(const Game& g, Person& who, const Vec& to, float speed, uint32_t now) {
  if (who.doing == Doing::kGoing && now - who.tasked_at < 12000) return;
  g.Call(kTaskGoToCoordAnyMeans, {who.ped, F(to.x), F(to.y), F(to.z), F(speed), 0, 0, kByRoad, F(-1.0f)});
  who.doing = Doing::kGoing, who.tasked_at = now;
}

// To where they mean to do it, each in their own car. The last of them there begins it.
void GoesThere(const Game& g, Party& p, Person& who, const You& you) {
  const Vec at = g.Coords(who.ped);
  const float away = Distance2D(at, p.place);
  const bool sits = who.vehicle && g.Call(kIsPedInVehicle, {who.ped, who.vehicle, 0});
  if (away < (sits ? 32.0f : 12.0f)) {
    if (sits && who.doing != Doing::kNothing) g.Call(kTaskVehicleTempAction, {who.ped, who.vehicle, 1, 3000}), who.doing = Doing::kNothing;  // the brakes
    return;
  }
  if (!sits && away < 140.0f) return WalksTo(g, who, p.place, 1.0f, you.now);
  if (!sits) {
    if (who.vehicle && Distance2D(g.Coords(who.vehicle), at) < 140.0f && GetsIn(g, who, you)) return;
    if (who.vehicle) Unneeded(g, who.vehicle);
    if (!CarComes(g, who, you)) WalksTo(g, who, p.place, 1.0f, you.now);
    return;
  }
  who.boarding_at = 0;
  TakesTheRoad(g, who, p.place, you.now);
}

// Busy with something on one spot, of their own choice within the place.
void Poses(const Game& g, const Party& p, Person& who, uint32_t now) {
  const Vec at = g.Coords(who.ped);
  if (!who.spot.x) {
    const float radius = p.row->radius ? p.row->radius : 20.0f;
    const Vec near = p.place + Vec{Random(-1.0f, 1.0f), Random(-1.0f, 1.0f), 0} * std::min(0.5f * radius, 25.0f);
    Vec spot = near;
    if (!(radius <= 10.0f ? Ground(g, spot) : SafePlace(g, near, spot)) || Distance2D(spot, p.place) > radius + 10.0f) spot = at;
    who.spot = spot, who.step_at = now, who.doing = Doing::kNothing;
    if (Distance2D(at, spot) < 3.0f) who.step = 1;
  }
  if (!who.step) {
    if (Distance2D(at, who.spot) > 1.5f && now - who.step_at < 60000) return WalksTo(g, who, who.spot, 1.0f, now);
    who.step = 1, who.doing = Doing::kNothing;
  }
  if (who.doing == Doing::kElsewhere && now - who.tasked_at < 30000) return;
  if (who.doing == Doing::kElsewhere && g.Call(kIsPedActiveInScenario, {who.ped})) return void(who.tasked_at = now);
  g.Call(kTaskStartScenarioInPlace, {who.ped, p.busy_with, 0, 1});
  who.doing = Doing::kElsewhere, who.tasked_at = now;
}

// In, a gun at whoever is behind the till, out again and off.
void Robs(const Game& g, Party& p, Person& who, const You& you) {
  const uint32_t now = you.now;
  const Vec at = g.Coords(who.ped);
  if (!who.step_at) who.step_at = now;
  switch (who.step) {
    case 0:
      if (Distance(at, p.place) > 2.2f && now - who.step_at < 60000) return WalksTo(g, who, p.place, 2.0f, now);
      if (Distance(at, p.place) > 8.0f || Distance(you.at, p.place) < 9.0f) return void(p.until = now);  // no way in, or the player shops there
      Arm(g, who, who.guns[0]);
      g.Call(kTaskAimGunAtCoord, {who.ped, F(p.place.x + 1.5f), F(p.place.y), F(at.z + 0.4f), 9000, 0, 0});
      REXLOG_INFO("[online] life: {} robs the till", who.name);
      who.step = 1, who.step_at = now, p.crime_at = now;
      return;
    case 1:
      if (now - who.step_at < 8000) return;
      who.step = 2, who.step_at = now, who.doing = Doing::kNothing;
      g.Call(kClearPedTasks, {who.ped});
      return;
    default:
      p.crime_at = now;
      if (!who.vehicle || !g.Exists(who.vehicle)) return Stroll(g, who, 0, 0, now);
      if (!g.Call(kIsPedInVehicle, {who.ped, who.vehicle, 0})) return void(GetsIn(g, who, you));
      who.boarding_at = 0;
      Flees(g, p, who, p.patrols[0].driver, now);
  }
}

// Whatever comes along, but nothing that is the player's or a mate's.
void Steals(const Game& g, Party& p, Person& who, const You& you) {
  const uint32_t now = you.now;
  const Vec at = g.Coords(who.ped), docks{kDocks[0], kDocks[1], kDocks[2]};
  if (!who.step_at) who.step_at = now;
  switch (who.step) {
    case 0: {
      if (now - who.step_at > 60000) return void(p.until = now);
      if (int32_t(now - who.next_at) < 0) return Stroll(g, who, 0, 0, now);
      who.next_at = now + 1500;
      const uint32_t car = g.Call(kGetRandomVehicleInSphere, {F(at.x), F(at.y), F(at.z), F(45.0f), 0, 70});
      if (!car || car == you.vehicle || car == you.last || TheirsToo(car) || PlayerBehind(g, car) >= 0 || AsFloat(g.Call(kGetEntitySpeed, {car})) > 7.0f || !g.Call(kIsVehicleDriveable, {car, 0})) return;
      who.target = car, who.step = 1, who.step_at = now, who.doing = Doing::kGoing;
      Unneeded(g, who.vehicle);
      g.Call(kSetEntityAsMissionEntity, {car, 1, 1});
      g.Call(kTaskEnterVehicle, {who.ped, car, 20000, kNone, F(2.0f), 9, 0});
      REXLOG_INFO("[online] life: {} takes somebody's car, {:.0f} m off", who.name, Distance(at, g.Coords(car)));
      return;
    }
    case 1:
      if (g.Call(kIsPedInVehicle, {who.ped, who.target, 0})) {
        who.vehicle = who.target, who.vehicle_model = g.Call(kGetEntityModel, {who.target}), who.target = 0;
        who.step = 2, who.step_at = now, who.doing = Doing::kNothing, p.crime_at = now;
      } else if (now - who.step_at > 22000 || !g.Exists(who.target)) {
        Unneeded(g, who.target), who.step = 0, who.next_at = now + 3000, who.doing = Doing::kNothing;
      }
      return;
    default:
      if (!who.vehicle || !g.Call(kIsPedInVehicle, {who.ped, who.vehicle, 0}) || Distance2D(at, docks) < 25.0f) {
        if (who.vehicle) g.Call(kTaskLeaveVehicle, {who.ped, who.vehicle, 0}), Unneeded(g, who.vehicle);
        return void(p.until = now);
      }
      if (now - who.step_at < 40000) p.crime_at = now;
      TakesTheRoad(g, who, docks, now);
  }
}

// The first who still stands has the price on their head.
void Bounty(const Game& g, Party& p, Person& who, const You& you) {
  Person* prey = nullptr;
  for (Person& one : p.people)
    if (!prey && one.ped && !one.gone && !g.Dead(one.ped)) prey = &one;
  if (!prey) return;
  uint32_t hunter = 0;
  for (Person& one : p.people)
    if (&one != prey && one.ped && !one.gone && !g.Dead(one.ped)) hunter = one.ped;
  if (!hunter && p.coming_until) return Stroll(g, who, Pace(who), kLikePlayers, you.now);
  if (!hunter) return void(p.until = std::min(p.until, you.now + 3000));
  if (&who == prey) {
    if (who.vehicle && g.Call(kIsPedInVehicle, {who.ped, who.vehicle, 0})) return Flees(g, p, who, hunter, you.now);
    Arm(g, who, GunOf(who, 1));
    return GoFor(g, who, hunter, you.now);
  }
  if (HitsYou(g.Coords(who.ped), g.Coords(prey->ped), you, 0)) return Stroll(g, who, 20.0f, kLikePlayers, you.now);
  Arm(g, who, GunOf(who, who.vehicle ? 0 : 1));
  p.crime_at = you.now;
  GoFor(g, who, prey->ped, you.now);
}

void GoAbout(const Game& g, Party& p, Person& who, const You& you) {
  const Activity& row = *p.row;
  const uint32_t now = you.now;
  if (p.going) return GoesThere(g, p, who, you);
  const bool sits = who.vehicle && g.Call(kIsPedInVehicle, {who.ped, who.vehicle, 0});
  if (!p.on_foot && who.vehicle && row.kind != Kind::kMeet && !sits) {
    if (InAir(row.kind)) return Stroll(g, who, 0, 0, now);
    if (GetsIn(g, who, you)) return;
    Unneeded(g, who.vehicle), who.doing = Doing::kNothing;
  }
  if (!p.on_foot && !who.vehicle) {  // lost it: the next one is their own
    if (p.model || InAir(row.kind)) return void(p.until = std::min(p.until, now + 5000));
    if (!CarComes(g, who, you)) Stroll(g, who, 0, 0, now);
    return;
  }
  // They came by car, and get out for this.
  if (p.on_foot && sits && row.kind != Kind::kRob && row.kind != Kind::kSteal) {
    if (who.doing == Doing::kNothing || now - who.tasked_at > 6000) g.Call(kTaskLeaveVehicle, {who.ped, who.vehicle, 0}), who.doing = Doing::kGoing, who.tasked_at = now;
    return;
  }
  if (p.on_foot && sits && !who.step) {
    if (who.doing == Doing::kNothing || now - who.tasked_at > 6000) g.Call(kTaskLeaveVehicle, {who.ped, who.vehicle, 0}), who.doing = Doing::kGoing, who.tasked_at = now;
    who.step_at = now;
    return;
  }
  if (sits) who.boarding_at = 0;
  switch (row.kind) {
    case Kind::kCruise: return Cruises(g, p, who, now);
    case Kind::kRoute: case Kind::kRace: case Kind::kSail: case Kind::kClimb: return OnTheWay(g, p, who, now);
    case Kind::kFly: return FliesRound(g, p, who, now);
    case Kind::kDogfight:
      if (const uint32_t other = OtherOf(g, p, who); other && now - who.tasked_at > 12000) {
        who.tasked_at = now;
        g.Call(kTaskPlaneMission, {who.ped, who.vehicle, g.Call(kGetVehiclePedIsIn, {other, 0}), other, 0, 0, 0, kAttackIt, F(75.0f), F(-1.0f), F(-1.0f), 400, 60});
        return;
      } else if (other) {
        return;
      }
      return FliesRound(g, p, who, now);
    case Kind::kCircles:
      if (now - who.tasked_at < 4000) return;
      who.tasked_at = now;
      return void(g.Call(kTaskVehicleTempAction, {who.ped, who.vehicle, p.turn > 0 ? 7u : 8u, 4500}));  // hard over, on the gas
    case Kind::kJump: {
      constexpr uint32_t kGetParachuteState = 0x82D0CD48;
      if (AsFloat(g.Call(kGetHeightAboveGround, {who.ped})) > 3.0f || int(g.Call(kGetParachuteState, {who.ped})) >= 0) return;
      p.until = std::min(p.until, now + 8000);
      return Stroll(g, who, 0, 0, now);
    }
    case Kind::kScene: case Kind::kClub: return Poses(g, p, who, now);
    case Kind::kMeet:
      if (sits) {
        if (now - who.tasked_at > 5000) g.Call(kTaskLeaveVehicle, {who.ped, who.vehicle, 0}), who.tasked_at = now, who.doing = Doing::kNothing;
        return;
      }
      if (who.doing == Doing::kElsewhere) return;
      static constexpr const char* kStands[] = {"WORLD_HUMAN_SMOKING", "WORLD_HUMAN_TOURIST_MOBILE", "WORLD_HUMAN_DRINKING"};
      g.Call(kTaskStartScenarioInPlace, {who.ped, LongText(g, kStands[Random(3)]), 0, 1});
      who.doing = Doing::kElsewhere, who.tasked_at = now;
      return;
    case Kind::kWalk:
      if (who.doing == Doing::kElsewhere && now - who.tasked_at < 90000) return;
      g.Call(kTaskWanderInArea, {who.ped, F(p.place.x), F(p.place.y), F(p.place.z), F(row.radius), F(3.0f), F(6.0f)});
      who.doing = Doing::kElsewhere, who.tasked_at = now;
      return;
    case Kind::kHunt:
      if (!who.weapon) Arm(g, who, GunFor(g, p, who));
      return Hunts(g, p, who, now);
    case Kind::kFight: {
      const uint32_t other = OtherOf(g, p, who);
      if (!other && !p.coming_until) p.until = std::min(p.until, now + 4000);
      if (!other || HitsYou(g.Coords(who.ped), g.Coords(other), you, 0)) return Stroll(g, who, 0, 0, now);
      if (!who.weapon) Arm(g, who, GunFor(g, p, who));
      if (who.weapon != kBareHands) p.crime_at = now;
      return GoFor(g, who, other, now);
    }
    case Kind::kGang: case Kind::kRampage:
      if (!who.weapon && (p.on_foot || !p.model)) Arm(g, who, GunFor(g, p, who));
      return Rampage(g, p, who, you);
    case Kind::kChased:
      p.crime_at = now;
      return Flees(g, p, who, p.patrols[0].driver, now);
    case Kind::kRob: return Robs(g, p, who, you);
    case Kind::kSteal: return Steals(g, p, who, you);
    case Kind::kBounty: return Bounty(g, p, who, you);
  }
}

// ---- the police ---------------------------------------------------------------------------------

void Police(const Game& g, Party& p, const You& you) {
  Person* wanted = nullptr;
  for (Person& who : p.people)
    if (who.ped && !who.gone && !g.Dead(who.ped)) wanted = &who;
  const bool hot = p.crime_at && you.now - p.crime_at < 60000 && wanted && !InAir(p.row->kind);
  for (Patrol& c : p.patrols) {
    if (c.vehicle) {
      const bool there = g.Exists(c.vehicle) && g.Exists(c.driver) && !g.Dead(c.driver);
      const float away = there && wanted ? Distance(g.Coords(c.driver), g.Coords(wanted->ped)) : 1e9f;
      if (!hot || !there || away > 450.0f) {
        SendPatrolHome(g, c, you);
        p.patrol_at = you.now + 45000;
        continue;
      }
      if (you.now - c.tasked_at < 12000) continue;
      c.tasked_at = you.now;
      const bool flees = g.Call(kGetVehiclePedIsIn, {wanted->ped, 0}) != 0;
      if (flees) g.Call(kTaskVehicleChase, {c.driver, wanted->ped});
      else if (away < 45.0f) g.Call(kTaskCombatPed, {c.driver, wanted->ped, 0, 16});
      else {
        const Vec to = g.Coords(wanted->ped);
        g.Call(kTaskVehicleDriveToCoord, {c.driver, c.vehicle, F(to.x), F(to.y), F(to.z), F(28.0f), F(1.0f), 0, kFast, F(20.0f), F(-1.0f)});
      }
      if (c.mate && !g.Dead(c.mate)) g.Call(kTaskCombatPed, {c.mate, wanted->ped, 0, 16});
      continue;
    }
    if (!hot || int32_t(you.now - p.patrol_at) < 0) continue;
    const uint32_t car = Joaat(Random(2) ? "police" : "police2");
    if (!ModelsReady(g, {car, kCop})) continue;
    const Vec at = g.Coords(wanted->ped);
    const float round = Random(0.0f, 6.2832f);
    Vec there;
    float heading = 0;
    if (!RoadNear(g, at + Vec{std::cos(round), std::sin(round), 0} * Random(90.0f, 150.0f), 0, there, heading) || Seen(g, you, there, 4.0f)) continue;
    c.vehicle = g.Call(kCreateVehicle, {car, F(there.x), F(there.y), F(there.z + 0.4f), F(heading), 0, 0});
    if (!c.vehicle) continue;
    c.driver = g.Call(kCreatePedInsideVehicle, {c.vehicle, 6, kCop, kNone, 0, 0});
    c.mate = g.Call(kCreatePedInsideVehicle, {c.vehicle, 6, kCop, 0, 0, 0});
    g.Call(kSetVehicleSiren, {c.vehicle, 1}), g.Call(kSetVehicleEngineOn, {c.vehicle, 1, 1});
    for (const uint32_t cop : {c.driver, c.mate}) {
      if (!cop) continue;
      g.Call(kSetPedRelationshipGroupHash, {cop, kCopGroup});
      g.Call(kGiveWeaponToPed, {cop, Joaat("weapon_pistol"), 999, 0, 1});
      g.Call(kSetBlockingOfNonTemporaryEvents, {cop, 1});  // only what they came for
      g.Call(kSetPedAccuracy, {cop, 20});
      g.Call(kSetDriverAbility, {cop, F(1.0f)});
    }
    p.patrol_at = you.now + 15000;
    REXLOG_INFO("[online] life: the police comes for {}, {:.0f} m from them", wanted->name, Distance(there, at));
    return;
  }
}

// ---- one of them, a few times a second ----------------------------------------------------------

bool AimedAt(const Game& g, const Person& who) {
  for (const uint32_t entity : {who.ped, who.vehicle})
    if (entity && (g.Call(kIsPlayerFreeAimingAtEntity, {0, entity}) || g.Call(kIsPlayerTargettingEntity, {0, entity}))) return true;
  return false;
}

void Scored(const Game& g, const Person& who, const You& you) {
  Score one;
  one.at = you.now, one.kills = who.kills, one.killed = who.killed;
  if (g.Exists(who.ped)) one.theirs = g.Call(kRegisterHeadshot, {who.ped});
  one.yours = g.Call(kRegisterHeadshot, {you.ped});
  g_life.scores.push_back(one);
  REXLOG_INFO("[online] life: the player {} - {} {}", who.killed, who.kills, who.name);
}

void ShowScores(const Game& g, uint32_t now, bool drop) {
  for (Score& one : g_life.scores) {
    if (!one.posted && !drop && one.theirs && one.yours && g.Call(kHeadshotReady, {one.theirs}) && g.Call(kHeadshotReady, {one.yours})) {
      const auto file = [&](uint32_t picture) {
        std::string name;
        for (uint32_t at = g.Call(kHeadshotTexture, {picture}); at && name.size() < 31 && g.base[at]; at++) name += char(g.base[at]);
        return LongText(g, name);
      };
      const uint32_t theirs = file(one.theirs), yours = file(one.yours);
      g.Call(kBeginFeedPost, {LongText(g, "")});
      g.Call(kEndFeedPostVersus, {theirs, theirs, uint32_t(one.kills), yours, yours, uint32_t(one.killed)});
      one.posted = true, one.at = now;
    }
    if (!drop && now - one.at < (one.posted ? 14000u : 8000u)) continue;
    if (!one.posted) REXLOG_INFO("[online] life: no faces for the score ({} {})", one.theirs, one.yours);
    if (one.theirs) g.Call(kUnregisterHeadshot, {one.theirs});
    if (one.yours) g.Call(kUnregisterHeadshot, {one.yours});
    one.at = 0;
  }
  std::erase_if(g_life.scores, [](const Score& one) { return !one.at; });
}

// Who is after the player in there, or with them; or null.
Person* Foe(Party& p) {
  for (Person& who : p.people)
    if (who.grudge || who.guard) return &who;
  return nullptr;
}

// After the player: with their car as long as it is far, and then from its window or on foot.
void After(const Game& g, Person& who, const You& you, float away) {
  const bool sits = who.vehicle && g.Call(kIsPedInVehicle, {who.ped, who.vehicle, 0});
  if (!who.weapon || sits != who.picked_sitting || you.now - who.picked_at > 20000) Arm(g, who, Pick(who, away, sits, true)), who.picked_sitting = sits, who.picked_at = you.now;
  if (away > 300.0f) who.afoot_until = 0;
  const bool afoot = int32_t(who.afoot_until - you.now) > 0;
  if (!sits) {
    who.nearest = away, who.nearer_since = you.now;
    if (away > 130.0f && !afoot) {
      if (who.vehicle && g.Exists(who.vehicle) && Distance2D(g.Coords(who.vehicle), g.Coords(who.ped)) < 60.0f) {
        if (GetsIn(g, who, you)) return;
      } else {
        if (who.vehicle) Unneeded(g, who.vehicle);
        CarComes(g, who, you);
      }
    }
  } else if (away > (who.doing == Doing::kFighting ? 110.0f : 55.0f) && (g.Call(kIsThisModelACar, {who.vehicle_model}) || g.Call(kIsThisModelABike, {who.vehicle_model}))) {
    who.boarding_at = 0;
    const bool runs = you.vehicle && AsFloat(g.Call(kGetEntitySpeed, {you.vehicle})) > 4.0f;  // a chase is no reason to get out
    if (runs || away < who.nearest - 12.0f || away > who.nearest + 90.0f) who.nearest = away, who.nearer_since = you.now;
    if (!afoot && (you.now - who.nearer_since < 15000 || away > 220.0f)) return RoadTo(g, who, you.at, Pace(who), you.now);
    if (!afoot) {
      who.afoot_until = you.now + 60000, who.doing = Doing::kNothing;
      REXLOG_INFO("[online] life: {} goes on without the car, {:.0f} m", who.name, away);
    }
    if (who.doing == Doing::kGoing && you.now - who.tasked_at < 4000) return;
    g.Call(kTaskLeaveVehicle, {who.ped, who.vehicle, 0});
    who.doing = Doing::kGoing, who.tasked_at = you.now;
    return;
  }
  GoFor(g, who, you.ped, you.now);
}

// ---- those the player has taken along -------------------------------------------------------------

int Guards() {
  int many = 0;
  for (const auto& p : g_life.parties)
    for (const Person& who : p->people) many += who.guard;
  return many;
}

void Say(const Game& g, const std::string& text) {
  g.Call(kBeginFeedPost, {LongText(g, "STRING")});
  g.Call(kAddTextPlayerName, {TextAt(g, text)});
  g.Call(kEndFeedPostTicker, {0, 1});
}

void Offer(const Game& g, const std::string& text, bool sound) {
  g.Call(kBeginHelp, {LongText(g, "STRING")});
  g.Call(kAddTextPlayerName, {TextAt(g, text)});
  g.Call(kEndHelp, {0, 0, sound, kNone});
}

// Does the player stand or walk before them and look at them?
bool Faces(const Game& g, const You& you, const Vec& at, float reach, float slow) {
  const Vec to = at - you.at;
  const float length = std::hypot(to.x, to.y);
  if (length > reach || length < 0.3f || std::fabs(to.z) > 1.5f || AsFloat(g.Call(kGetEntitySpeed, {you.ped})) > slow) return false;
  const float turned = AsFloat(g.Call(kGetEntityHeading, {you.ped})) * 0.0174533f;
  return (-std::sin(turned) * to.x + std::cos(turned) * to.y) / length > 0.8f;
}

// Right next to somebody who has greeted: one button takes them along, or lets them go again. Once a frame.
void Recruits(const Game& g, const You& you) {
  constexpr uint32_t kContext = 51;  // right on the directional pad
  constexpr float kVeryNear = 2.8f;
  Life& l = g_life;
  Party* in = nullptr;
  size_t which = 0;
  float best = 100.0f;
  const bool full = Guards() >= kMostGuards;
  const bool may = !you.dead && !you.vehicle && !l.indoors && g.Call(kIsPlayerControlOn, {0}) && !g.Call(kIsPauseMenuActive, {});
  if (may)
    for (const auto& p : l.parties)
      for (size_t k = 0; p->here && k < p->people.size(); k++) {
        const Person& who = p->people[k];
        if (!who.ped || who.gone || who.died_at || who.grudge || (!who.guard && (full || who.greeting != 2))) continue;
        if (Distance(who.seen_at, you.at) > 12.0f || g.Dead(who.ped) || g.Call(kGetVehiclePedIsIn, {who.ped, 0})) continue;
        // Rather somebody new, and still the one just asked about when two stand side by side.
        // Those are about all the time: only when the player stands and has turned to them.
        if (who.guard && (you.now - who.taken_at < 15000 || l.foes.size() || !Faces(g, you, g.Coords(who.ped), 2.6f, 0.4f))) continue;
        const float away = Distance(g.Coords(who.ped), you.at) - (who.ped == l.offered ? 0.8f : 0.0f);
        if (away > kVeryNear) continue;
        const float order = away + (who.guard ? 1.0f : 0.0f);
        if (order < best) best = order, in = p.get(), which = k;
      }
  const bool pressed = may && g.Call(kIsControlPressed, {0, kContext}), just_now = pressed && !l.button;
  l.button = pressed;
  if (!in) {
    if (l.offered) l.offered = 0, g.Call(kClearHelp, {1});
    return;
  }
  Person& who = in->people[which];
  if (l.offered != who.ped) {
    if (int32_t(you.now - l.ours_until) >= 0 && g.Call(kIsHelpShown, {})) return;  // something of the game's own has the button
    l.offered = who.ped, l.ours_until = you.now + 10000;
    Offer(g, who.guard ? "Press ~INPUT_CONTEXT~ to let " + who.name + " go." : "Press ~INPUT_CONTEXT~ to recruit " + who.name + " as your bodyguard.", !who.guard);
    return;
  }
  if (!just_now) return;
  l.offered = 0;
  g.Call(kClearHelp, {1});
  if (who.guard) {  // their own again, and off to whatever they like
    who.guard = false, who.doing = Doing::kNothing, who.greeting = 3, who.prey = 0;
    in->going = false, in->until = you.now;
    g.Call(kSetPedRelationshipGroupHash, {who.ped, kOwnGroup});
    Toughen(g, who);
    g.Call(kSetCurrentPedWeapon, {who.ped, kBareHands, 1}), who.weapon = 0;
    g.Call(kClearPedTasks, {who.ped});
    PersonOnMap(g, who);
    Say(g, who.name + " is no longer your bodyguard.");
    REXLOG_INFO("[online] life: {} is let go", who.name);
    return;
  }
  who.guard = true, who.taken_at = you.now, who.helped = 0, who.doing = Doing::kNothing, who.greeting = 2, who.greets_until = 0, who.seat = kNone;
  g.Call(kSetPedRelationshipGroupHash, {who.ped, kGuardGroup});
  Toughen(g, who);
  const uint32_t dict = LongText(g, fmt::format("anim@mp_player_intcelebration{}@thumbs_up", who.woman ? "female" : "male"));
  if (g.Call(kHasAnimDictLoaded, {dict})) g.Call(kTaskPlayAnim, {who.ped, dict, LongText(g, "thumbs_up"), F(4.0f), F(-4.0f), kNone, 0, 0, 0, 0, 0}), who.greets_until = you.now + 2200;
  PersonOnMap(g, who);
  Say(g, who.name + " is your bodyguard now.");
  REXLOG_INFO("[online] life: {} is taken along, {} now", who.name, Guards());
  in->going = false, in->until = 0;
  if (in->people.size() > 1) std::swap(in->people[which], in->people.back()), Part(*in, in->people.size() - 1, you, true), g_life.parties.back()->going = false, g_life.parties.back()->until = 0;
}

// With them the police deals as it does with the player, but not with the rest of the lobby.
void SetRelations(const Game& g, bool hunted) {
  constexpr uint32_t kPlayers = Joaat("PLAYER"), kCompanion = 0, kNeutral = 3, kHates = 5;
  const auto set = [&](uint32_t other, uint32_t how) {
    g.Call(kSetRelationshipBetweenGroups, {how, kGuardGroup, other}), g.Call(kSetRelationshipBetweenGroups, {how, other, kGuardGroup});
  };
  set(kGuardGroup, kCompanion), set(kPlayers, kCompanion), set(kOwnGroup, kNeutral);
  set(kCopGroup, hunted ? kHates : kNeutral), set(Joaat("ARMY"), hunted ? kHates : kNeutral);
}

// Whom they fight: whoever is after the player, whom the player shoots at, and the police when it is after them.
void FindFoes(const Game& g, const You& you) {
  Life& l = g_life;
  if (you.now - l.foes_looked_at < 400) return;
  l.foes_looked_at = you.now;
  l.stars = int(g.Call(kGetPlayerWantedLevel, {0}));
  if ((l.stars > 0) != l.hunted) l.hunted = l.stars > 0, SetRelations(g, l.hunted);
  const auto stands = [&](uint32_t ped, float reach) { return ped && g.Exists(ped) && !g.Dead(ped) && Distance(g.Coords(ped), you.at) < reach; };
  constexpr uint32_t kCop = 6, kSwat = 27, kArmy = 29;
  const auto police = [&](uint32_t ped) { const uint32_t type = g.Call(kGetPedType, {ped}); return type == kCop || type == kSwat || type == kArmy; };
  const bool fights = you.shooting || g.Call(kIsPedInMeleeCombat, {you.ped});
  std::vector<uint32_t> guards;
  for (const auto& p : l.parties)
    for (const Person& who : p->people)
      if (who.guard && who.ped && !who.gone && !who.died_at) guards.push_back(who.ped);
  const auto after = [&](uint32_t ped) {  // the player or one of them
    return g.Call(kIsPedInCombat, {ped, you.ped}) || std::any_of(guards.begin(), guards.end(), [&](uint32_t guard) { return g.Call(kIsPedInCombat, {ped, guard}) != 0; }) || (l.stars > 0 && police(ped)) || ((g.Call(kIsPlayerFreeAimingAtEntity, {0, ped}) || g.Call(kIsPlayerTargettingEntity, {0, ped})) && fights);
  };
  std::erase_if(l.foes, [&](uint32_t ped) { return !stands(ped, 130.0f) || !after(ped); });
  const auto on = [&](uint32_t ped) { if (l.foes.size() < 10 && std::find(l.foes.begin(), l.foes.end(), ped) == l.foes.end()) l.foes.push_back(ped); };
  for (const auto& p : l.parties)
    for (const Person& who : p->people)
      if (who.grudge && !who.gone && !who.died_at && stands(who.ped, 120.0f)) on(who.ped);
  if (!fights && !l.stars && !g.Call(kCountPedsInCombatWithTarget, {you.ped}) && std::none_of(guards.begin(), guards.end(), [&](uint32_t guard) { return g.Call(kCountPedsInCombatWithTarget, {guard}) != 0; })) return;
  // Whoever is around the player and those with them; the game keeps such a list for each.
  constexpr uint32_t kRoom = 24;
  static const uint32_t list = REX_KERNEL_MEMORY()->SystemHeapAlloc(4 * (kRoom + 1));
  const auto look = [&](uint32_t from) {
    std::memset(g.base + list, 0, 4 * (kRoom + 1)), wr(g.base, list, kRoom);
    const uint32_t many = std::min(kRoom, g.Call(kGetPedNearbyPeds, {from, list, kNone}));
    for (uint32_t i = 1; i <= many; i++)
      if (const uint32_t ped = rd(g.base, list + 4 * i); ped && ped != you.ped && !TheirsToo(ped) && stands(ped, 110.0f) && after(ped)) on(ped);
  };
  look(you.ped);
  for (const uint32_t guard : guards) look(guard);
  if (l.foes.size() != l.foes_were) {
    l.foes_were = l.foes.size();
    REXLOG_INFO("[online] life: {} after the player, {} stars", l.foes_were, l.stars);
  }
}

// One of those for each: near, and not the one the others are at.
uint32_t FoeOf(const Game& g, const Person& who, const You& you) {
  const auto& foes = g_life.foes;
  const Vec at = g.Coords(who.ped);
  uint32_t best = 0;
  float least = 1e9f;
  for (const uint32_t ped : foes) {
    if (!g.Exists(ped) || g.Dead(ped)) continue;
    const Vec there = g.Coords(ped);
    const float off = Distance(there, at);
    if (who.returns ? off > 12.0f : off > 25.0f && Distance(there, you.at) > 60.0f) continue;  // they stay with the player
    float worth = off - (ped == who.prey ? 15.0f : 0.0f);
    for (const auto& p : g_life.parties)
      for (const Person& other : p->people) worth += &other != &who && other.guard && other.ped && other.prey == ped ? 30.0f : 0.0f;
    if (worth < least) least = worth, best = ped;
  }
  return best;
}

// A free seat next to the player that none of the others is on the way to, or kNone.
uint32_t SeatWith(const Game& g, const You& you, const Person& who) {
  const uint32_t seats = std::min(8u, g.Call(kGetVehicleMaxNumberOfPassengers, {you.vehicle}));
  for (uint32_t seat = 0; seat < seats; seat++) {
    if (!g.Call(kIsVehicleSeatFree, {you.vehicle, seat})) continue;
    bool taken = false;
    for (const auto& p : g_life.parties)
      for (const Person& other : p->people) taken |= &other != &who && other.guard && other.seat == seat && other.ped && !other.gone;
    if (!taken) return seat;
  }
  return kNone;
}

// Calls it for each of the others who is with the player.
template <typename F>
void OtherGuards(const Person& who, F&& each) {
  for (const auto& p : g_life.parties)
    for (Person& other : p->people)
      if (&other != &who && other.guard && other.ped && !other.gone && !other.died_at) each(other);
}

constexpr uint32_t kTakes = 9, kJoins = 8;  // steps: on the way to a wheel, or to a seat beside another guard

// Another of them has something to drive, or is about to: with them. True as long as they are at it.
bool RidesWith(const Game& g, Person& who, uint32_t now) {
  if (who.step == kJoins && who.target) {
    if (g.Call(kIsPedInVehicle, {who.ped, who.target, 0}) || !g.Exists(who.target) || now - who.step_at > 9000) {
      who.step = 0, who.target = 0, who.seat = kNone, who.doing = Doing::kNothing, who.next_at = now + 1500;
      return false;
    }
    return true;
  }
  const Vec at = g.Coords(who.ped);
  bool waits = false;
  uint32_t into = 0, seat = kNone;
  OtherGuards(who, [&](const Person& other) {
    if (Distance(at, other.seen_at) > 25.0f || into) return;
    if (other.step == kTakes && other.target) waits |= now - other.step_at < 9000;
    if (!other.vehicle || !g.Exists(other.vehicle) || g.Call(kGetPedInVehicleSeat, {other.vehicle, kNone, 0}) != other.ped || AsFloat(g.Call(kGetEntitySpeed, {other.vehicle})) > 4.0f) return;
    for (uint32_t s = 0, most = std::min(6u, g.Call(kGetVehicleMaxNumberOfPassengers, {other.vehicle})); s < most && !into; s++) {
      bool taken = !g.Call(kIsVehicleSeatFree, {other.vehicle, s});
      OtherGuards(who, [&](const Person& third) { taken |= third.step == kJoins && third.target == other.vehicle && third.seat == s; });
      if (!taken) into = other.vehicle, seat = s;
    }
  });
  if (!into) return waits;
  who.target = into, who.seat = seat, who.step = kJoins, who.step_at = now, who.doing = Doing::kNothing;
  g.Call(kTaskEnterVehicle, {who.ped, into, 9000, seat, F(3.0f), 1, 0});
  REXLOG_INFO("[online] life: {} rides with another guard", who.name);
  return true;
}

// Something to keep up with: whatever stands or drives by, with or without somebody in it. In the air an aircraft that
// stands about. True as long as they are at it.
bool Hijacks(const Game& g, Person& who, const You& you) {
  const uint32_t now = you.now;
  if (who.step != kTakes && RidesWith(g, who, now)) return true;
  if (who.target && who.step == kTakes) {
    if (g.Call(kIsPedInVehicle, {who.ped, who.target, 0}) && g.Call(kGetPedInVehicleSeat, {who.target, kNone, 0}) == who.ped) {
      if (who.vehicle) Unneeded(g, who.vehicle);
      who.vehicle = who.target, who.vehicle_model = g.Call(kGetEntityModel, {who.target}), who.target = 0, who.step = 0, who.doing = Doing::kNothing;
      g.Call(kSetVehicleEngineOn, {who.vehicle, 1, 1});
      REXLOG_INFO("[online] life: {} has taken it", who.name);
      return false;
    }
    if (g.Exists(who.target) && now - who.step_at < 16000) return true;
    Unneeded(g, who.target), who.step = 0, who.doing = Doing::kNothing, who.next_at = now + 1500;
    return false;
  }
  if (int32_t(now - who.next_at) < 0) return false;
  who.next_at = now + 1200;
  const Vec at = g.Coords(who.ped);
  uint32_t best = 0;
  float nearest = 1e9f;
  const auto look = [&](uint32_t model, float reach, uint32_t flags) {
    const uint32_t it = g.Call(kGetRandomVehicleInSphere, {F(at.x), F(at.y), F(at.z), F(reach), model, flags});
    if (!it || it == you.vehicle || it == you.last || TheirsToo(it) || PlayerBehind(g, it) >= 0 || AsFloat(g.Call(kGetEntitySpeed, {it})) > 8.0f || !g.Call(kIsVehicleDriveable, {it, 0})) return;
    if (const float away = Distance(at, g.Coords(it)); away < nearest) nearest = away, best = it;
  };
  if (g_life.flying) {
    for (const char* name : {"maverick", "frogger", "buzzard", "buzzard2", "polmav", "annihilator", "velum", "mammatus", "duster", "stunt", "cuban800", "shamal", "luxor", "lazer"}) look(Joaat(name), 130.0f, 0);
  } else {
    for (int t = 0; t < 5; t++) look(0, 15.0f + 10.0f * float(t), 70);
  }
  if (!best) return false;
  who.target = best, who.step = kTakes, who.step_at = now, who.doing = Doing::kNothing;
  g.Call(kSetEntityAsMissionEntity, {best, 1, 1});
  g.Call(kTaskEnterVehicle, {who.ped, best, 15000, kNone, F(3.0f), 9, 0});
  REXLOG_INFO("[online] life: {} hijacks something to keep up, {:.0f} m off", who.name, nearest);
  return true;
}

// Behind the player with what they have.
void KeepsUp(const Game& g, Person& who, const You& you, float away, int nth) {
  const uint32_t now = you.now;
  bool boards = false;
  OtherGuards(who, [&](const Person& other) { boards |= other.step == kJoins && other.target == who.vehicle && now - other.step_at < 8000; });
  if (boards) {  // the others are getting in
    if (who.doing != Doing::kElsewhere || now - who.tasked_at > 2000) g.Call(kTaskVehicleTempAction, {who.ped, who.vehicle, 1, 3000}), who.doing = Doing::kElsewhere, who.tasked_at = now;
    who.stood_since = now;
    return;
  }
  const bool plane = g.Call(kIsThisModelAPlane, {who.vehicle_model}), heli = !plane && g.Call(kIsThisModelAHeli, {who.vehicle_model});
  if (plane || heli) {
    if (now - who.tasked_at < 1500) return;
    who.tasked_at = now;
    const Vec to = you.at + Vec{nth == 1 ? 28.0f : -28.0f, nth == 2 ? 30.0f : -20.0f, g_life.flying ? 6.0f + 6.0f * float(nth) : 28.0f + 8.0f * float(nth)};
    if (plane) g.Call(kTaskPlaneMission, {who.ped, who.vehicle, 0, 0, F(to.x), F(to.y), F(to.z + 15.0f), kGoThere, F(away > 200 ? 90.0f : 55.0f), F(1.0f), F(-1.0f), uint32_t(std::max(30.0f, to.z)), 40});
    else g.Call(kTaskHeliMission, {who.ped, who.vehicle, 0, 0, F(to.x), F(to.y), F(to.z), kGoThere, F(away > 80 ? 75.0f : 30.0f), F(6.0f), F(-1.0f), uint32_t(std::max(20.0f, to.z)), 20, F(-1.0f), 0});
    return;
  }
  if (away > 180.0f) {
    if (who.doing == Doing::kGoing && now - who.tasked_at < 5000) return;
    g.Call(kTaskVehicleDriveToCoordLongrange, {who.ped, who.vehicle, F(you.at.x), F(you.at.y), F(you.at.z), F(48.0f), kLikePlayers, F(12.0f)});
  } else if (you.vehicle && !g_life.flying) {
    if (who.doing == Doing::kGoing && now - who.tasked_at < 7000) return;
    g.Call(kTaskVehicleEscort, {who.ped, who.vehicle, you.vehicle, kNone, F(48.0f), kLikePlayers, F(8.0f + 7.0f * float(nth)), 20, F(20.0f)});
  } else {
    if (who.doing == Doing::kGoing && now - who.tasked_at < 4000) return;
    g.Call(kTaskVehicleDriveToCoord, {who.ped, who.vehicle, F(you.at.x), F(you.at.y), F(you.at.z), F(24.0f), F(1.0f), 0, kFast, F(9.0f), F(-1.0f)});
  }
  who.doing = Doing::kGoing, who.tasked_at = now;
}

void Guard(const Game& g, Person& who, const You& you, float away) {
  const uint32_t now = you.now;
  int nth = 0;  // which of them
  for (const auto& p : g_life.parties)
    for (const Person& other : p->people) nth += other.guard && other.dice < who.dice;
  const uint32_t in = g.Call(kGetVehiclePedIsIn, {who.ped, 0});
  const bool with = in && in == you.vehicle, own = in && in == who.vehicle;
  if (in) who.boarding_at = 0;
  if (who.prey && g.Exists(who.prey) && g.Dead(who.prey)) {
    if (g.Call(kGetPedSourceOfDeath, {who.prey}) == who.ped) {
      who.helped++;
      REXLOG_INFO("[online] life: bodyguard {} has put one down, {} so far", who.name, who.helped);
    }
    who.prey = 0;
  }
  if (away > 42.0f && !in) who.returns = true;
  else if (away < 18.0f || in) who.returns = false;
  if (const uint32_t foe = FoeOf(g, who, you); foe && (with || away < 80.0f) && !((who.step == kTakes || who.step == kJoins) && who.target) && !(you.vehicle && !in)) {
    const float off = Distance(g.Coords(foe), g.Coords(who.ped));
    if (!who.weapon || who.weapon == kBareHands || (in != 0) != who.picked_sitting || (off > 16.0f && !in && IsShotgun(who.weapon))) {
      Arm(g, who, PickForFoe(who, off, in != 0)), who.picked_sitting = in != 0;
      g.Call(kSetPedCombatAttributes, {who.ped, 2, 1}), g.Call(kSetPedCombatAttributes, {who.ped, 3, you.vehicle ? 0u : 1u});  // shoots out of the window, and stays in as long as the player does
    }
    if (!own || !you.vehicle || AsFloat(g.Call(kGetEntitySpeed, {you.vehicle})) < 5.0f) return GoFor(g, who, foe, now);
  } else if (g_life.stars && !foe) {  // the next ones are on their way
    if (!who.weapon || who.weapon == kBareHands || (in != 0) != who.picked_sitting) Arm(g, who, PickForFoe(who, 40.0f, in != 0)), who.picked_sitting = in != 0;
    if (who.doing == Doing::kFighting) who.doing = Doing::kNothing, who.prey = 0;
  } else if (who.weapon && who.weapon != kBareHands) {
    g.Call(kSetCurrentPedWeapon, {who.ped, kBareHands, 1}), who.weapon = 0, who.prey = 0, who.doing = Doing::kNothing;
    if (!in) g.Call(kClearPedTasks, {who.ped});
  }
  if (you.dead) return;
  if (with) {
    who.seat = kNone, who.doing = Doing::kNothing, who.stood_since = now;
    return;
  }
  if (you.vehicle) {
    if (own) return KeepsUp(g, who, you, away, nth);
    if ((who.step == kTakes || who.step == kJoins) && who.target) return void(Hijacks(g, who, you));
    bool along = false;
    OtherGuards(who, [&](const Person& other) { along |= in && in == other.vehicle && g.Call(kGetPedInVehicleSeat, {in, kNone, 0}) == other.ped; });
    if (along) return void(who.stood_since = now);
    // Into the player's own, as long as there is room.
    const float speed = AsFloat(g.Call(kGetEntitySpeed, {you.vehicle}));
    if (away < 45.0f && !g_life.flying && (speed < 6.0f || (who.seat != kNone && away < 14.0f))) {
      if (who.seat == kNone || !g.Call(kIsVehicleSeatFree, {you.vehicle, who.seat})) who.seat = SeatWith(g, you, who), who.boarding_at = 0;
      const bool at_door = away < 6.5f || (away < 30.0f && !g.OnScreen(g.Coords(who.ped), 1.0f));  // nobody is put in before the player's eyes
      if (who.seat != kNone) {
        if (!who.boarding_at || now - who.boarding_at > 9000) {
          if (who.boarding_at && at_door) {  // the door does not let them in
            g.Call(kSetPedIntoVehicle, {who.ped, you.vehicle, who.seat});
            REXLOG_INFO("[online] life: {} HELPED into the player's vehicle, {:.0f} m", who.name, away);
            return void(who.boarding_at = 0);
          }
          g.Call(kTaskEnterVehicle, {who.ped, you.vehicle, kNeverWarp, who.seat, F(3.0f), 1, 0});
          who.boarding_at = now, who.doing = Doing::kNothing;
        } else if (speed > 3.5f && now - who.boarding_at > 700 && at_door) {  // it is leaving
          g.Call(kSetPedIntoVehicle, {who.ped, you.vehicle, who.seat});
          REXLOG_INFO("[online] life: {} HELPED into the player's vehicle, it was leaving, {:.0f} m", who.name, away);
          who.boarding_at = 0;
        }
        return;
      }
    }
    who.seat = kNone;
    if (in) return void(now - who.tasked_at > 3000 ? (who.tasked_at = now, g.Call(kTaskLeaveVehicle, {who.ped, in, 0})) : 0u);
    if (!g_life.flying && who.vehicle && g.Exists(who.vehicle) && Distance(g.Coords(who.vehicle), g.Coords(who.ped)) < 40.0f && GetsIn(g, who, you)) return;
    who.boarding_at = 0;
    if (Hijacks(g, who, you)) return;
    if (!g_life.flying && away > 90.0f && !who.target) CarComes(g, who, you);
  } else if (in) {
    who.seat = kNone;
    if (own && (away > 28.0f || AsFloat(g.Call(kGetHeightAboveGround, {who.vehicle})) > 4.0f)) return KeepsUp(g, who, you, away, nth);
    if (who.doing != Doing::kElsewhere || now - who.tasked_at > 4000) g.Call(kTaskLeaveVehicle, {who.ped, in, 0}), who.doing = Doing::kElsewhere, who.tasked_at = now;
    return;
  } else if ((who.step == kTakes || who.step == kJoins) && who.target) {
    if (who.step == kTakes) Unneeded(g, who.target);
    who.target = 0, who.step = 0, who.doing = Doing::kNothing;
  } else if (away > 150.0f) {
    who.seat = kNone;
    if (who.vehicle && g.Exists(who.vehicle) && Distance(g.Coords(who.vehicle), g.Coords(who.ped)) < 60.0f) {
      if (GetsIn(g, who, you)) return;
    } else if (Hijacks(g, who, you)) {
      return;
    }
  }
  who.boarding_at = 0;
  if (Faces(g, you, g.Coords(who.ped), 3.4f, 2.2f) && !g_life.stars) {  // is spoken to: stays, and looks back
    if (who.doing != Doing::kElsewhere || now - who.tasked_at > 4000) g.Call(kTaskTurnPedToFaceEntity, {who.ped, you.ped, 4500}), g.Call(kTaskLookAtEntity, {who.ped, you.ped, 4500, 2048, 3}), who.doing = Doing::kElsewhere, who.tasked_at = now;
    return;
  }
  if (who.doing == Doing::kGoing && now - who.tasked_at < 12000) return;
  static constexpr Vec kBeside[] = {{-1.6f, -1.4f, 0}, {1.6f, -1.6f, 0}, {0.0f, -2.6f, 0}};
  const Vec& side = kBeside[size_t(nth) % 3];
  g.Call(kTaskFollowToOffsetOfEntity, {who.ped, you.ped, F(side.x), F(side.y), F(0), F(3.0f), kNone, F(1.8f), 1});
  who.doing = Doing::kGoing, who.tasked_at = now;
}

const Person* Whose(uint32_t entity) {
  for (const auto& p : g_life.parties)
    for (const Person& who : p->people)
      if (entity && (entity == who.ped || entity == who.vehicle)) return &who;
  return nullptr;
}

bool Greets(const Game& g, const Party& p, Person& who, const You& you, float away);

// ---- quarrels among themselves that nobody planned ----------------------------------------------

Person* OfDice(uint32_t dice, Party** in = nullptr) {
  for (const auto& p : g_life.parties)
    for (Person& who : p->people)
      if (who.dice == dice) return in ? void(*in = p.get()) : void(), &who;
  return nullptr;
}

void Quarrel(Person& one, const Person& other, uint32_t now, uint32_t ms) {
  if (one.grudge || one.guard || other.guard || &one == &other) return;
  one.rival = other.dice, one.rival_until = now + ms, one.doing = Doing::kNothing, one.prey = 0;
}

// True as long as they are at it.
bool Feuds(const Game& g, Party& p, Person& who, const You& you) {
  if (!who.rival) return false;
  Person* other = OfDice(who.rival);
  const auto over = [&] {
    who.rival = 0, who.prey = 0, who.doing = Doing::kNothing, who.target = 0;
    if (who.weapon && who.weapon != kBareHands) g.Call(kSetCurrentPedWeapon, {who.ped, kBareHands, 1});
    who.weapon = 0;
    if (!who.vehicle || !g.Call(kIsPedInVehicle, {who.ped, who.vehicle, 0})) g.Call(kClearPedTasks, {who.ped});
    return false;
  };
  if (!other || who.guard || int32_t(you.now - who.rival_until) >= 0 || other->died_at || (other->gone && other->ped)) return over();
  if (!other->ped || other->gone) return false;  // not there yet, or not any more
  const float away = Distance(who.seen_at, other->seen_at);
  if (away > 160.0f) return false;
  if (!other->rival) Quarrel(*other, who, you.now, 60000);  // shoots back
  const bool sits = who.vehicle && g.Call(kIsPedInVehicle, {who.ped, who.vehicle, 0});
  if (HitsYou(who.seen_at, other->seen_at, you, 0)) {
    if (sits) Stroll(g, who, 20.0f, kLikePlayers, you.now);
    else Stroll(g, who, 0, 0, you.now);
    return true;
  }
  if (!who.weapon || sits != who.picked_sitting) Arm(g, who, Pick(who, away, sits, Distance(other->seen_at, you.at) > 60.0f)), who.picked_sitting = sits;
  p.crime_at = you.now;
  GoFor(g, who, other->ped, you.now);
  return true;
}

// Now and then one who likes trouble does not like the look of somebody who comes by; their friends join in.
void Spark(const Game&, const You& you) {
  Life& l = g_life;
  if (!l.spark_from) l.spark_from = you.now + uint32_t(Random(120, 360)) * 1000u;
  if (you.now - l.sparked_at < 5000 || int32_t(you.now - l.spark_from) < 0) return;
  l.sparked_at = you.now;
  const float hot = you.now - l.spark_from > 60000 ? 0.1f : 0.7f;  // when nobody has lost their temper for long, less will do
  const auto open = [](const Party& p) {
    return p.here && !p.going && std::none_of(p.patrols.begin(), p.patrols.end(), [](const Patrol& c) { return c.vehicle != 0; }) && p.row->kind != Kind::kFight && p.row->kind != Kind::kBounty && p.row->kind != Kind::kClub && !InAir(p.row->kind) && p.row->kind != Kind::kSail &&
           std::none_of(p.people.begin(), p.people.end(), [](const Person& who) { return who.grudge || who.guard || who.rival || who.greets_until; });
  };
  for (const auto& p : l.parties) {
    if (!open(*p)) continue;
    for (Person& who : p->people) {
      if (!who.ped || who.gone || who.died_at || who.likes[size_t(Taste::kTrouble)] < hot || Random(3)) continue;
      for (const auto& q : l.parties) {
        if (q == p || !open(*q)) continue;
        for (Person& other : q->people) {
          if (!other.ped || other.gone || other.died_at || Distance(who.seen_at, other.seen_at) > 120.0f) continue;
          l.spark_from = you.now + uint32_t(Random(300, 720)) * 1000u;  // not all the time
          REXLOG_INFO("[online] life: {} starts on {}, {} against {}", who.name, other.name, p->people.size(), q->people.size());
          for (Person& one : p->people) Quarrel(one, q->people[size_t(Random(int(q->people.size())))], you.now, 90000);
          for (Person& one : q->people) Quarrel(one, p->people[size_t(Random(int(p->people.size())))], you.now, 90000);
          return;
        }
      }
    }
  }
}

void Live(const Game& g, Party& p, Person& who, const You& you, uint32_t slot) {
  if (!who.ped || who.gone) return;
  if (!g.Exists(who.ped)) {
    ShowTag(g, who, false), RemoveBlip(g, who);
    who.ped = who.vehicle = 0, who.gone = true, who.back_at = you.now + 8000;
    return;
  }
  if (g.Dead(who.ped)) {
    if (!who.died_at) {
      who.died_at = you.now, who.angry_until = 0;
      ShowTag(g, who, false), RemoveBlip(g, who);
      const uint32_t by = g.Call(kGetPedSourceOfDeath, {who.ped});
      const bool yours = by && (by == you.ped || by == you.vehicle);
      if (yours) {
        Feed(g, "DM_TICK2", {who.name_at});  // "you killed"
        who.killed++, who.grudge = !who.guard;  // those with the player come back to them all the same
        Scored(g, who, you);
      }
      else if (Distance(g.Coords(who.ped), you.at) < 1500.0f) {
        const Person* killer = by ? Whose(by) : nullptr;
        if (killer && killer != &who) {
          Feed(g, "TICK_KILL", {killer->name_at, who.name_at});
          if (p.row->kind != Kind::kFight && !who.rival && Random(100) < 35) Quarrel(who, *killer, you.now, 150000);  // wants revenge
        }
        else Feed(g, "TICK_DIED", {who.name_at});
      }
      REXLOG_INFO("[online] life: {} is dead, {}", who.name, yours ? "by the player" : "not by the player");
    } else if (you.now - who.died_at > (who.grudge || who.guard ? 5000u : 15000u)) {
      Unneeded(g, who.ped), Unneeded(g, who.vehicle), who.gone = true, who.back_at = you.now + (who.grudge || who.guard ? 1000 : 4000);
    }
    return;
  }
  const bool shot_at = you.shooting && AimedAt(g, who);
  const bool distant = Distance(who.seen_at, you.at) > 140.0f;
  if (!shot_at && (g.Frame() + slot) % (distant ? 25 : 10)) return;
  const Vec at = who.seen_at = g.Coords(who.ped);
  const float away = Distance(at, you.at);
  const bool robbed = who.vehicle && who.vehicle == you.vehicle;
  bool hurt = g.Call(kHasEntityBeenDamagedByEntity, {who.ped, you.ped, 1}) != 0;
  const bool knocked = who.vehicle && g.Call(kHasEntityBeenDamagedByEntity, {who.vehicle, you.ped, 1});
  if (hurt || knocked) g.Call(kClearEntityLastDamageEntity, {who.ped}), who.vehicle ? void(g.Call(kClearEntityLastDamageEntity, {who.vehicle})) : void();
  if (robbed) Unneeded(g, who.vehicle);
  if (knocked && !hurt) {  // one bump in traffic is no attack
    if (you.now - who.bumped_at > 15000) who.bumps = 0;
    who.bumps++, who.bumped_at = you.now;
    hurt = who.bumps > 3 || (g_life.shot_at && you.now - g_life.shot_at < 2500);
  }
  const auto calm = [&] {
    who.angry_until = 0, who.prey = 0, who.doing = Doing::kNothing, who.target = 0;
    g.Call(kClearPedTasks, {who.ped});
    g.Call(kSetCurrentPedWeapon, {who.ped, kBareHands, 1}), who.weapon = 0;
  };
  if (!who.guard && !you.dead && (shot_at || hurt || robbed || g.Call(kIsPedBeingJacked, {who.ped}))) {
    if (!who.grudge) {
      REXLOG_INFO("[online] life: {} fights back", who.name);
      who.grudge = true;
      PersonOnMap(g, who);
    }
  }
  if (who.grudge && away > kLetGo) {
    REXLOG_INFO("[online] life: {} lets it be, {:.0f} m away", who.name, away);
    who.grudge = false, PersonOnMap(g, who);
  }
  if (who.grudge && !you.dead && !g_life.indoors) who.angry_until = you.now + 1;
  else if (who.angry_until) calm(), p.going = false, p.until = you.now;
  Recover(g, who, you.now);
  if (who.angry_until) {
    After(g, who, you, away);
  } else if (!Feuds(g, p, who, you) && !Greets(g, p, who, you, away) && (!who.vehicle || !BacksOff(g, p, who, you.now))) {
    if (who.guard) Guard(g, who, you, away);
    else GoAbout(g, p, who, you);
  }
  if (Distance(at, who.stood) > 3.0f) who.stood = at, who.stood_since = you.now;
  std::swap(who.name_at, who.tag_at);
  ShowTag(g, who, Distance(at, g_match.viewer) < 70.0f && g.OnScreen(at, 0.6f) && g.Call(kHasEntityClearLosToEntity, {you.ped, who.ped, 17}));
  std::swap(who.name_at, who.tag_at);
}

// They see that the player is a player: the horn, a look. Whoever is walked up to stops, turns round, greets with one of
// the gestures players have, and goes on. True as long as it lasts.
bool Greets(const Game& g, const Party& p, Person& who, const You& you, float away) {
  const uint32_t now = you.now;
  if (who.greets_until) {
    if (int32_t(now - who.greets_until) < 0 && away < 12.0f && !you.dead) return true;
    who.greets_until = 0;
    if (who.greeting == 1 && away < 12.0f && !you.dead) {
      static constexpr const char* kMen[] = {"wave", "wave", "salute", "thumbs_up", "rock", "bro_love", "slow_clap", "air_guitar"};
      static constexpr const char* kWomen[] = {"wave", "wave", "thumbs_up", "bro_love", "blow_kiss", "jazz_hands", "slow_clap", "air_guitar"};
      const char* what = (who.woman ? kWomen : kMen)[(who.dice + now / 7) % 8];
      const uint32_t dict = LongText(g, fmt::format("anim@mp_player_intcelebration{}@{}", who.woman ? "female" : "male", what));
      if (!g.Call(kHasAnimDictLoaded, {dict})) {
        g.Call(kRequestAnimDict, {dict});
        if (now - who.greets_at < 4000) return who.greets_until = now + 200, true;
      } else {
        g.Call(kTaskPlayAnim, {who.ped, dict, LongText(g, what), F(4.0f), F(-4.0f), kNone, 0, 0, 0, 0, 0});
        REXLOG_INFO("[online] life: {} greets, {}, {:.1f} m", who.name, what, away);
      }
      who.greeting = 2, who.greets_until = now + 3000;
      return true;
    }
    g.Call(kClearPedTasks, {who.ped}), who.doing = Doing::kNothing;  // and goes their way
    return false;
  }
  if (who.guard) return false;
  if (away > 9.0f) who.greeting = 0;
  if (you.dead || (who.weapon != 0 && who.weapon != kBareHands) || !g.OnScreen(who.seen_at, 1.0f)) return false;
  const bool sits = who.vehicle && g.Call(kIsPedInVehicle, {who.ped, who.vehicle, 0});
  if (!sits && !you.vehicle && away < 4.5f && !who.greeting && !who.boarding_at && !g.Call(kGetVehiclePedIsIn, {who.ped, 0}) && AsFloat(g.Call(kGetHeightAboveGround, {who.ped})) < 2.0f) {
    who.greeting = 1, who.greets_at = now, who.greets_until = now + 900;
    g.Call(kClearPedTasks, {who.ped});
    g.Call(kTaskTurnPedToFaceEntity, {who.ped, you.ped, 1200});
    g.Call(kTaskLookAtEntity, {who.ped, you.ped, 5000, 2048, 3});
    return true;
  }
  if (away > 24.0f || int32_t(now - who.greets_at) < 0) return false;
  who.greets_at = now + uint32_t(Random(20000, 90000));
  if (Random(3) == 0) return false;  // not everybody is polite
  g.Call(kTaskLookAtEntity, {who.ped, you.ped, 5000, 2048, 3});
  if (sits && !InAir(p.row->kind)) g.Call(kStartVehicleHorn, {who.vehicle, uint32_t(Random(200, 900)), 0, 0});
  return false;
}

// Are they all there, or has somebody been long enough on the way?
void Meets(const Game& g, Party& p, const You& you) {
  int there = 0, all = 0;
  for (const Person& who : p.people) {
    if (!who.ped || who.gone || who.died_at) continue;
    all++, there += Distance2D(who.seen_at, p.place) < 45.0f;
  }
  if (!there) return;
  if (!p.met_at) p.met_at = you.now;
  if (there < all && you.now - p.met_at < 30000) return;
  Arrive(p, you.now);
  for (Person& who : p.people) who.doing = Doing::kNothing, who.boarding_at = 0;
  REXLOG_INFO("[online] life: {} {}: there, {} of {}", p.people.front().name, p.row->what, there, all);
}

// Comes back to life somewhere about, on their own, as one does online.
void Return(Party& p, size_t i, const You& you) {
  auto own = std::make_unique<Party>();
  Person& who = p.people[i];
  const float round = Random(0.0f, 6.2832f);
  own->at = own->place = (who.seen_at.x ? who.seen_at : p.at) + Vec{std::cos(round), std::sin(round), 0} * Random(150.0f, 350.0f);
  who.target = 0, who.seat = kNone;
  if (who.guard || (who.grudge && (who.grudge = Distance2D(who.seen_at, you.at) < kLetGo))) own->at = you.at + Vec{std::cos(round), std::sin(round), 0} * Random(110.0f, 200.0f), own->place = you.at, own->going = true;
  if (const Person* rival = who.rival ? OfDice(who.rival) : nullptr; rival && rival->ped && !rival->gone && !who.guard && !who.grudge && Distance2D(rival->seen_at, you.at) < 400.0f) {
    own->at = rival->seen_at + Vec{std::cos(round), std::sin(round), 0} * Random(100.0f, 160.0f), own->place = rival->seen_at, own->going = true;
    REXLOG_INFO("[online] life: {} comes back for {}", who.name, rival->name);
  }
  who.gone = false, who.back_at = who.died_at = 0, who.ped = who.vehicle = 0, who.weapon = 0;
  who.car = who.garage[size_t(Random(int(who.garage.size())))];
  own->row = &kActivities[0], own->since = you.now, own->until = own->going ? 0 : you.now, own->due = you.now + (own->going ? 300 : 5000);
  own->people.push_back(std::move(who));
  p.people.erase(p.people.begin() + ptrdiff_t(i));
  g_life.parties.push_back(std::move(own));
}

}  // namespace

// ---- for the others -----------------------------------------------------------------------------

std::string LifeDescribe() {
  std::string text;
  for (const auto& one : g_life.parties) {
    const Party& p = *one;
    if (!p.row) continue;
    text += fmt::format(" | life {}{} [{}] at {:.0f} {:.0f} {:.0f}", p.here ? "HERE" : "far", p.going ? " going" : "", p.row->what, p.at.x, p.at.y, p.at.z);
    for (const Person& who : p.people) text += fmt::format(" {{{} {:X} {:X} at {:.0f} {:.0f} {:.0f} angry {} gone {}}}", who.name, who.ped, who.vehicle, who.seen_at.x, who.seen_at.y, who.seen_at.z, who.angry_until ? 1 : 0, who.gone ? 1 : 0);
  }
  return text;
}

std::atomic<int> g_life_wish{-1};

// Once a frame, from free roam's own script. busy: something else goes on, and nobody may be about. indoors: the player
// is at home or in a shop, and the others are only dots.
void LifeTick(const Game& g, bool busy, bool indoors) {
  Life& l = g_life;
  if (const uint32_t id = rd(g.base, g.Thread() + 4); id != l.thread_id) {
    for (const auto& p : l.parties)
      for (Person& who : p->people) ShowTag(g, who, false);  // the rest went with the script
    l = {}, l.thread_id = id;
    g.Call(kAddRelationshipGroup, {TextAt(g, "LOBBY_PEOPLE"), g.Scratch()});
    constexpr uint32_t kNeutral = 3;  // friends would never fight each other, whatever they are told
    g.Call(kSetRelationshipBetweenGroups, {kNeutral, kOwnGroup, kOwnGroup});
    g.Call(kAddRelationshipGroup, {TextAt(g, "LOBBY_GUARDS"), g.Scratch()});
    SetRelations(g, false);
  }
  const size_t wanted = size_t(std::clamp(int(REXCVAR_GET(gtav_online_life)), 0, 30));
  You you;
  you.ped = g.Call(kPlayerPedId, {}), you.now = g.Call(kGetNetworkTime, {});
  you.dead = g.Dead(you.ped) || !g.Call(kIsPlayerPlaying, {0});
  you.at = g.Coords(you.ped), you.vehicle = g.Call(kGetVehiclePedIsIn, {you.ped, 0});
  you.shooting = !you.dead && g.Call(kIsPedShooting, {you.ped});
  if (busy || !wanted) {
    l.free_since = 0;
    ShowScores(g, you.now, true);
    if (!l.busy_since) l.busy_since = std::max(you.now, 1u);
    for (const auto& p : l.parties) {
      if (p->here) Unmake(g, *p, you, false);
      for (Person& who : p->people) RemoveBlip(g, who);
    }
    if (l.spared) g.Call(kSetEntityCanBeDamagedByRelationshipGroup, {l.spared, 1, kOwnGroup}), l.spared = 0;
    if (!wanted) l.parties.clear(), l.full = false;
    if (you.now - l.busy_since > 60000) std::erase_if(l.parties, [](const auto& p) { return !Foe(*p) || !Foe(*p)->guard; }), l.full = false;  // back from a job: another lobby
    return;
  }
  l.busy_since = 0, l.indoors = indoors;
  l.flying = you.vehicle && g.Call(kIsPedInFlyingVehicle, {you.ped}) && AsFloat(g.Call(kGetHeightAboveGround, {you.vehicle})) > 12.0f;
  if (!l.free_since) l.free_since = std::max(you.now, 1u);
  if (you.now - l.free_since < 6000) return;
  you.last = g.Call(kGetPlayersLastVehicle, {}), you.hour = int(g.Call(kGetClockHours, {}));
  g.Call(kGetFinalRenderedCamCoord, {}, &g_match.viewer);

  if (const int wish = g_life_wish.exchange(-1); wish >= 0 && wish < int(std::size(kActivities))) {
    const Activity& a = kActivities[wish];
    for (const auto& p : l.parties) {
      Unmake(g, *p, you, true);
      for (Person& who : p->people) RemoveBlip(g, who);
    }
    l.parties.clear();
    auto p = std::make_unique<Party>();
    p->at = you.at;
    for (int i = 0; i < std::max<int>(a.least, a.most); i++) p->people.push_back(NewPerson(g, you.now)), p->people.back().slot = i;
    for (Person& who : p->people)
      while (InAir(a.kind) && !who.craft) { if ((who.craft = OneOf(g, kOwnCraft[size_t(Random(int(std::size(kOwnCraft))))].names))) who.hangar.push_back(who.craft); }
    if (Begin(g, *p, a, true, you)) l.parties.push_back(std::move(p));
    else REXLOG_WARN("[online] life: {} [{}] has no model here", wish, a.what);
    l.joins_at = you.now + 600000, l.full = true;  // alone for a while
  }

  // Who is in the lobby: all of them at first, one a frame; later somebody leaves now and then, and somebody comes.
  size_t people = 0;
  for (const auto& p : l.parties) people += p->people.size();
  if (people >= wanted) l.full = true;
  if (people < wanted && (!l.full || int32_t(you.now - l.joins_at) > 0)) {
    auto p = std::make_unique<Party>();
    const Activity& home = kActivities[size_t(Random(int(std::size(kActivities))))];
    p->at = Anywhere(home) ? you.at + Vec{Random(-900.0f, 900.0f), Random(-900.0f, 900.0f), 0} : PlaceOf(home, you.at);
    p->people.push_back(NewPerson(g, you.now));
    if (l.full) Feed(g, "TICK_JOIN", {p->people.front().name_at});
    Party& it = *p;
    l.parties.push_back(std::move(p));
    Next(g, it, !l.full, you);
    l.joins_at = you.now + uint32_t(Random(5000, 40000));
  }

  l.near = 0, l.you_at = you.at, l.walks = !you.vehicle && !indoors;
  bool angry = false;
  for (const auto& p : l.parties)
    for (const Person& who : p->people) l.near += who.ped != 0, angry |= who.angry_until != 0;
  if (l.near > 5) {  // the more players about, the fewer of the town's own, as on the console
    const float left = std::max(0.45f, 1.0f - 0.055f * float(l.near - 5));
    for (const uint32_t set : {kSetPedDensityThisFrame, kSetVehicleDensityThisFrame, kSetRandomVehicleDensityThisFrame}) g.Call(set, {F(left)});
    g.Call(kSetScenarioPedDensityThisFrame, {F(left), F(left)});
  }
  if (you.shooting) l.shot_at = std::max(you.now, 1u);
  // Has one of them killed the player? Then they are even.
  if (!you.dead) l.dead_since = 0;
  else if (!l.dead_since || you.now - l.dead_since < 1500) {
    const bool counted = l.dead_since == 1;
    if (!l.dead_since) l.dead_since = std::max(you.now, 2u);
    const uint32_t by = counted ? 0 : g.Call(kGetPedSourceOfDeath, {you.ped});
    if (Person* killer = by ? const_cast<Person*>(Whose(by)) : nullptr) {
      l.dead_since = 1;
      killer->kills++, killer->grudge = false;
      REXLOG_INFO("[online] life: {} has killed the player", killer->name);
      Feed(g, "DM_TICK1", {killer->name_at});  // "killed you"
      Scored(g, *killer, you);
      if (killer->ped) PersonOnMap(g, *killer);
    }
  }
  ShowScores(g, you.now, false);
  Recruits(g, you);
  if (Guards()) FindFoes(g, you);
  else l.foes.clear(), l.stars = 0;
  Spark(g, you);
  // What they do to each other does not hurt the player who stands by.
  if (const uint32_t spare = l.near && !angry ? you.ped : 0; spare != l.spared || you.now - l.spared_at > 3000) {
    g.Call(kSetEntityCanBeDamagedByRelationshipGroup, {you.ped, spare ? 0u : 1u, kOwnGroup});
    g.Call(kSetEntityCanBeDamagedByRelationshipGroup, {you.ped, 0, kGuardGroup});  // those with the player never
    l.spared = spare, l.spared_at = you.now;
  }
  if (l.full && !indoors) Bring(g, you);
  bool made = false;
  uint32_t slot = 0;
  for (size_t i = 0; i < l.parties.size(); i++) {  // some of what is called here adds to the end of it
    Party& p = *l.parties[i];
    if (p.people.empty()) continue;
    if (p.here) {
      if (p.coming_until) MakeMore(g, p, you);
      Person* first = nullptr;
      for (Person& who : p.people) {
        Live(g, p, who, you, slot++);
        if (!first && who.ped && !who.gone && !who.died_at) first = &who;
      }
      if (first) p.at = first->seen_at.x ? first->seen_at : p.at;
      for (size_t k = p.people.size(); k-- > 0 && p.people.size() > 1;)  // whoever is after the player is that by themselves
        if ((p.people[k].grudge || p.people[k].guard) && !p.people[k].died_at) std::swap(p.people[k], p.people.back()), Part(p, p.people.size() - 1, you, true);
      if (p.going && !Foe(p)) Meets(g, p, you);
      if (g.Frame() % 30 == i % 30) Police(g, p, you);
      const bool angry = std::any_of(p.people.begin(), p.people.end(), [](const Person& who) { return who.angry_until != 0; });
      const bool stuck = first && !angry && !first->guard && (p.going || !p.on_foot || p.row->kind == Kind::kWalk || p.row->kind == Kind::kClimb) && p.row->kind != Kind::kMeet && p.row->kind != Kind::kCircles && you.now - first->stood_since > 45000;
      const float away = Distance2D(p.at, you.at);
      if (!first && std::none_of(p.people.begin(), p.people.end(), [](const Person& who) { return who.ped != 0; })) {
        Unmake(g, p, you, false);
      } else if (first && first->guard && you.vehicle && away > 95.0f && !g.Call(kGetVehiclePedIsIn, {first->ped, 0}) && !Seen(g, you, p.at, 2.0f)) {
        REXLOG_INFO("[online] life: {} was left behind on foot, {:.0f} m, and takes a car of their own", first->name, away);
        Unmake(g, p, you, false);
        p.going = true, p.place = you.at, p.due = you.now + 300;
      } else if (away > 1.7f * NearFrom(p) || (indoors && !angry) || (stuck && !Seen(g, you, p.at, 3.0f))) {
        REXLOG_INFO("[online] life: {} [{}] {}, {:.0f} m away", p.people.front().name, p.row->what, stuck ? "is stuck" : indoors ? "is out of sight" : "is left behind", away);
        Unmake(g, p, you, false);
        if (stuck) p.due = you.now + 20000;
      } else if (first && !angry && !p.going && p.until && int32_t(you.now - p.until) >= 0) {
        for (size_t k = p.people.size(); k-- > 0 && p.people.size() > 1;)  // the dead stay behind
          if (!p.people[k].ped || p.people[k].died_at) std::swap(p.people[k], p.people.back()), Part(p, p.people.size() - 1, you);
        Next(g, p, false, you);
      }
      continue;
    }
    if (you.now - p.looked_at < 500) continue;
    Person* foe = Foe(p);
    bool waits = false;
    if (foe && !foe->gone) {
      if (const float away = Distance2D(p.at, you.at); away > kLetGo && !foe->guard) {
        REXLOG_INFO("[online] life: {} lets it be, {:.0f} m away", foe->name, away);
        foe->grudge = false, foe = nullptr, p.going = false, p.until = you.now;
        for (Person& who : p.people) RemoveBlip(g, who);
      } else {
        p.place = you.at, p.going = true, p.until = 0;
        waits = away < 130.0f;  // round the corner is near enough: in plain view nobody can appear
      }
    }
    if (!waits) MoveDot(p, p.looked_at ? std::min(you.now - p.looked_at, 2000u) : 0, you);
    p.looked_at = you.now;
    for (Person& who : p.people)
      if (!who.ped && !who.gone) who.seen_at = p.at;
    if (!p.going && p.until && int32_t(you.now - p.until) >= 0 && std::none_of(p.people.begin(), p.people.end(), [](const Person& who) { return who.gone; })) Next(g, p, false, you);
    ShowDots(g, p);
    const float apart = Distance2D(p.at, you.at);
    if (p.asked.size() && apart > NearFrom(p) + 140.0f) {  // the player went past
      for (const uint32_t model : p.asked) g.Call(kSetModelAsNoLongerNeeded, {model});
      p.asked.clear();
    }
    if (made || indoors || you.dead || int32_t(you.now - p.due) < 0 || apart > NearFrom(p) + 90.0f) continue;
    bool ready = ModelsReady(g);  // loaded in good time, for whoever comes along fast
    for (const Person& who : p.people)
      if (const uint32_t model = RideOf(p, who)) {
        ready &= ModelsReady(g, {model});
        if (std::find(p.asked.begin(), p.asked.end(), model) == p.asked.end()) p.asked.push_back(model);
      }
    if (p.animal && !p.going) ready &= ModelsReady(g, {p.animal});
    if (!ready || apart > NearFrom(p)) continue;
    made = true;
    size_t k = 0;  // the first of them; the others follow
    while (k < p.people.size() && p.people[k].gone) k++;
    if (k < p.people.size() && Make(g, p, k, you)) {
      p.here = true, p.asked.clear(), p.came_at = you.now, p.coming_until = p.people.size() > 1 ? you.now + 12000 : 0, l.near++;
      if (const uint32_t model = p.people[k].vehicle ? p.people[k].vehicle_model : 0) g.Call(kSetModelAsNoLongerNeeded, {model});
    } else {
      p.due = you.now + (foe ? 600 : 1500);  // there was no room: another corner
      if (!p.going && Anywhere(*p.row)) p.at = p.place = RoundYou(p, you);
      for (int t = 0; foe && t < 8 && (!t || Seen(g, you, p.at, 4.0f)); t++) {
        const float round = Random(0.0f, 6.2832f);
        p.at = you.at + Vec{std::cos(round), std::sin(round), 0} * Random(55.0f, 125.0f);
      }
    }
  }
  for (size_t i = 0; i < l.parties.size(); i++)
    for (size_t k = l.parties[i]->people.size(); k-- > 0;) {
      const Person& who = l.parties[i]->people[k];
      if (who.gone && int32_t(you.now - who.back_at) >= 0) Return(*l.parties[i], k, you);
    }
  // One who has had enough of the evening.
  if (l.full && g.Frame() % 300 == 0)
    for (const auto& p : l.parties)
      if (!p->here && p->people.size() == 1 && !p->people.front().gone && !p->people.front().guard && int32_t(you.now - p->people.front().leaves_at) >= 0) {
        Feed(g, "TICK_LEFT", {p->people.front().name_at});
        RemoveBlip(g, p->people.front());
        p->people.clear();
        l.joins_at = std::max(l.joins_at, you.now + uint32_t(Random(5000, 40000)));
        break;
      }
  std::erase_if(l.parties, [](const auto& p) { return p->people.empty(); });
}

}  // namespace gtav::online::bots
