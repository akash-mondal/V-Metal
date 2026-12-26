// gtav - shared by the files that make computer players (online_bots*.cpp); see online_bots.cpp.
#pragma once

#include <rex/hook.h>
#include <rex/logging.h>
#include <rex/system/kernel_state.h>
#include <rex/system/xmemory.h>

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstdint>
#include <initializer_list>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace gtav::online::bots {

constexpr int kMaxPlayers = 18;  // the scripts' arrays; two of them are spectators only
constexpr int kMaxInMatch = 16;

inline uint32_t rd(const uint8_t* base, uint32_t at) {
  const uint8_t* p = base + at;
  return uint32_t(p[0]) << 24 | uint32_t(p[1]) << 16 | uint32_t(p[2]) << 8 | p[3];
}
inline void wr(uint8_t* base, uint32_t at, uint32_t v) {
  uint8_t* p = base + at;
  p[0] = uint8_t(v >> 24), p[1] = uint8_t(v >> 16), p[2] = uint8_t(v >> 8), p[3] = uint8_t(v);
}
constexpr uint32_t F(float v) { return std::bit_cast<uint32_t>(v); }
constexpr float AsFloat(uint32_t v) { return std::bit_cast<float>(v); }
constexpr uint32_t kNone = uint32_t(-1);
constexpr uint32_t kNeverWarp = kNone;  // TASK_ENTER_VEHICLE's time limit: past any other the game puts them into the seat, from wherever they are

constexpr uint32_t Joaat(std::string_view text) {
  uint32_t h = 0;
  for (char c : text) {
    h += uint8_t(c >= 'A' && c <= 'Z' ? c + 32 : c);
    h += h << 10;
    h ^= h >> 6;
  }
  h += h << 3;
  h ^= h >> 11;
  return h + (h << 15);
}

int Random(int below);
float Random(float low, float high);

struct Vec {
  float x = 0, y = 0, z = 0;
  Vec operator+(const Vec& b) const { return {x + b.x, y + b.y, z + b.z}; }
  Vec operator-(const Vec& b) const { return {x - b.x, y - b.y, z - b.z}; }
  Vec operator*(float s) const { return {x * s, y * s, z * s}; }
  Vec Turned(float angle) const { return {x * std::cos(angle) - y * std::sin(angle), x * std::sin(angle) + y * std::cos(angle), z}; }
};
inline float Distance2D(const Vec& a, const Vec& b) { return std::hypot(a.x - b.x, a.y - b.y); }
inline float Distance(const Vec& a, const Vec& b) { return std::hypot(a.x - b.x, a.y - b.y, a.z - b.z); }
uint32_t GuestText(uint8_t* base, std::string_view text, uint32_t at);
inline float HeadingOf(const Vec& d) { return std::atan2(-d.x, d.y) * 57.29578f; }

// Script commands by handler address (title update 27).
enum : uint32_t {
  // World and time.
  kGetNetworkTime = 0x82CE0438,
  kGetFinalRenderedCamCoord = 0x82C77278,
  kIsSphereVisible = 0x82C76CE8,
  kGetGroundZ = 0x82C87798,
  kGetClosestVehicleNodeWithHeading = 0x82CE4BD0,
  kCalculateTravelDistance = 0x82CE5740,
  kGetSafeCoordForPed = 0x82CE4BA0,
  // Models.
  kRequestModel = 0x82CF0CC0,
  kHasModelLoaded = 0x82CF0A90,
  kIsModelInCdimage = 0x82CF0B50,
  kSetModelAsNoLongerNeeded = 0x82CF0AE0,
  // Entities.
  kDeleteEntity = 0x82C9BC50,
  kDoesEntityExist = 0x82C7B318,
  kIsEntityDead = 0x82C9B7D0,
  kIsEntityUpsidedown = 0x82C9BAB0,
  kHasEntityClearLosToEntity = 0x82C9AB90,
  kIsEntityWaitingForWorldCollision = 0x82C9BB70,
  kIsEntityAttachedToAnyPed = 0x82C9B708,
  kIsEntityAttachedToEntity = 0x82C9B788,
  kGetEntityAttachedTo = 0x82C9AD98,
  kGetEntityModel = 0x82CB2690,
  kNetworkDoesNetworkIdExist = 0x82CDE0D8,
  kNetToEntity = 0x82CDE2D0,
  kAttachPortablePickup = 0x82CF9870,
  kDetachPortablePickup = 0x82CF9880,
  kGetEntityCoords = 0x82C9ADD8,
  kGetEntitySpeed = 0x82C9B270,
  kGetEntityHeading = 0x82C9AF18,
  kGetEntityHealth = 0x82C9AF98,
  kSetEntityCoords = 0x82C9BFE0,
  kSetEntityCoordsNoOffset = 0x82C9C000,
  kSetEntityHeading = 0x82C9C068,
  kSetEntityRotation = 0x82C9C258,
  kSetEntityHealth = 0x82C9C078,
  kSetEntityMaxHealth = 0x82C9B018,
  kSetEntityCollision = 0x82C9BF30,
  kSetEntityVisible = 0x82C9C280,
  kSetEntityInvincible = 0x82C9C088,
  kSetEntityLoadCollisionFlag = 0x82C9C0F0,
  kSetEntityAsNoLongerNeeded = 0x82C9BE78,
  kFreezeEntityPosition = 0x82C9BC60,
  // Vehicles.
  kCreateVehicle = 0x82D5CBC8,
  kSetVehicleOnGroundProperly = 0x82D4E168,
  kGetVehicleEngineHealth = 0x82D50A18,
  kSetVehicleEngineOn = 0x82D4FD50,
  kSetVehicleFixed = 0x82D503C8,
  kSetVehicleForwardSpeed = 0x82D4EDB0,
  kSetVehicleDoorsLocked = 0x82D4E510,
  kSetVehicleCheatPowerIncrease = 0x82D524D8,
  kSetHeliBladesFullSpeed = 0x82D4FB30,
  kControlLandingGear = 0x82D51148,
  kGetHeightAboveGround = 0x82C9B028,
  kIsPedSwimming = 0x82D0E350,
  kIsPedSwimmingUnderWater = 0x82D0E390,
  kGetWaterHeight = 0x82D54308,
  kSetEntityNoCollisionEntity = 0x82CB2718,
  kSetVehicleBoostActive = 0x82C8F2D0,
  kShootBullet = 0x82CB2F60,  // from, to, damage, , weapon, who, , , speed, not at
  kDoesPickupExist = 0x82CE38F8,
  kIsPedInFlyingVehicle = 0x82D0C920,
  kIsThisModelAPlane = 0x82D31DA0,
  kIsThisModelAHeli = 0x82D31E28,
  kIsThisModelABicycle = 0x82D32000,
  kIsThisModelABoat = 0x82D31D18,
  kIsVehicleSeatFree = 0x82D4EC48,
  kGetVehicleMaxNumberOfPassengers = 0x82D4E318,
  kGetVehicleColor = 0x82D52260,
  kSetVehicleColours = 0x82D4E830,
  kSetVehicleExtraColours = 0x82D50340,
  kSetVehiclePlateText = 0x82D4F3B0,
  kSetVehiclePlateKind = 0x82D4F418,
  kIsThisModelACar = 0x82D31EB0,
  kIsThisModelABike = 0x82D31FC0,
  kGetNumModKits = 0x82D51908,
  kSetVehicleModKit = 0x82D51948,
  kSetVehicleWheelType = 0x82D51A18,
  kSetVehicleMod = 0x82D51C90,
  kGetNumVehicleMods = 0x82D51D38,
  kToggleVehicleMod = 0x82D51D88,
  kSetVehicleWindowTint = 0x82D52160,
  kIsVehicleDriveable = 0x82D50BD8,
  kGetPedInVehicleSeat = 0x82D4EC90,
  kSetVehicleDoorsLockedForAllPlayers = 0x82D4E660,
  // People.
  kPlayerPedId = 0x82CE9CA8,
  kParticipantId = 0x82CDDE50,
  kCreatePed = 0x82CE60F0,
  kCreatePedInsideVehicle = 0x82D1F6E8,
  kSetPedIntoVehicle = 0x82D0C3D8,
  kIsPedInVehicle = 0x82D0BE90,
  kGetVehiclePedIsIn = 0x82D0C510,
  kResurrectPed = 0x82D0F7F8,
  kClearPedTasks = 0x82D3D400,
  kClearPedTasksImmediately = 0x82D3D8B8,
  kIsPedShooting = 0x82D0C2C0,
  kIsPedReloading = 0x82D0C080,
  kGetInteriorFromEntity = 0x82CAFD18,
  kIsPedInCombat = 0x82D0D6B8,
  kCountPedsInCombatWithTarget = 0x82D0DB88,
  // The player's companions.
  kGetPlayerGroup = 0x82CE9778,
  kIsPedGroupMember = 0x82D0D5C0,
  kSetPedAsGroupMember = 0x82D0D580,
  kSetPedNeverLeavesGroup = 0x82D0E048,
  kSetPedCanTeleportToGroupLeader = 0x82D0D590,
  kSetGroupSeparationRange = 0x82CE6450,
  kRemovePedFromGroup = 0x82D0D5B0,
  kSetBlockingOfNonTemporaryEvents = 0x82D1CD70,
  kSetPedCanBeKnockedOffVehicle = 0x82D0E2A0,
  kSetPedConfigFlag = 0x82D10430,
  kGetNumberOfPedTextureVariations = 0x82D1F818,
  kSetPedDefaultComponentVariation = 0x82D0EB08,
  kSetPedComponentVariation = 0x82D0EAC8,
  kGetPedDrawableVariation = 0x82D0E970,
  kGetPedTextureVariation = 0x82D0E9B0,
  kSetPedHeadBlendData = 0x82D0EC18,
  kSetPedHeadOverlay = 0x82D0ECD8,
  kGetPedHeadOverlayNum = 0x82CE6940,
  kSetPedPropIndex = 0x82D0EFE0,
  kGetNumberOfPedPropTextureVariations = 0x82D1F8A0,
  kAddPedDecoration = 0x82D0FD08,
  kGetPedDecorationZone = 0x82CE6A10,
  kSetPedMaxHealth = 0x82D0E0C8,
  kSetPedArmour = 0x82D0C3C8,
  kGetPedArmour = 0x82D0C9A0,
  kSetPedSuffersCriticalHits = 0x82D0C698,
  kGetPedSourceOfDeath = 0x82D0DAC8,
  kGetPedLastDamageBone = 0x82D0CA20,
  kSetPedRelationshipGroupHash = 0x82D0DC20,
  // Driving.
  kSetDriverAbility = 0x82D0F208,
  kSetDriverAggressiveness = 0x82D0F218,
  kSetDriverRacingModifier = 0x82D0F1F8,
  kSetDriveTaskCruiseSpeed = 0x82D3D9E0,
  kTaskVehicleDriveToCoord = 0x82D3CBF8,
  kTaskVehicleTempAction = 0x82D3D4A0,
  kTaskEnterVehicle = 0x82D3CB88,
  kTaskLeaveVehicle = 0x82D3CBB0,
  kTaskBoatMission = 0x82D3D6E0,
  kTaskVehicleEscort = 0x82D5E338,
  // Fighting.
  kGiveWeaponToPed = 0x82D5C0C8,
  kSetCurrentPedWeapon = 0x82D5BFD0,
  kGetSelectedPedWeapon = 0x82D57A40,
  kTaskVehicleChase = 0x82D5A490,
  kTaskGoStraightToCoord = 0x82D2FE40,
  kTaskDriveBy = 0x82D3D730,
  kSetTaskVehicleChaseIdealPursuitDistance = 0x82D3D620,
  kRemoveAllPedWeapons = 0x82D57618,
  kSetPedInfiniteAmmo = 0x82D575A8,
  kSetPedDropsWeaponsWhenDead = 0x82D576A8,
  kSetPedAccuracy = 0x82D0C300,
  kSetPedShootRate = 0x82D0DE00,
  kSetPedCombatAttributes = 0x82D10BA0,
  kSetPedCombatMovement = 0x82D109B8,
  kSetPedCombatAbility = 0x82D10A70,
  kSetPedCombatRange = 0x82D10AE8,
  kSetPedFleeAttributes = 0x82D10E38,
  kSetPedSeeingRange = 0x82D0D148,
  kSetPedHearingRange = 0x82D0D1C0,
  kTaskCombatPed = 0x82D3D968,
  kTaskCombatHatedTargets = 0x82D306C8,
  kTaskStandStill = 0x82D2FD90,
  kTaskStartScenarioInPlace = 0x82D30410,
  kGetWeaponFromPickup = 0x82CE3BC8,
  kSetPedSphereDefensiveArea = 0x82D0F540,
  // Going somewhere.
  kTaskGoToCoordAnyMeans = 0x82D3CF68,
  kAddNavmeshRequiredRegion = 0x82CE5458,
  kRemoveNavmeshRequiredRegions = 0x82CD2848,
  kTaskFollowNavMeshToCoord = 0x82D3CDA8,
  kTaskVehicleMission = 0x82D3D4B8,
  kTaskVehicleMissionPedTarget = 0x82D3D520,
  kTaskPlaneMission = 0x82D3D688,
  kTaskHeliMission = 0x82D3D678,
  // Between the players' consoles.
  kTriggerScriptEvent = 0x82D13B38,
  // A camera of our own.
  kCreateCamWithParams = 0x82C75988,
  kDestroyCam = 0x82C75AB8,
  kSetCamCoord = 0x82C75E98,
  kPointCamAtCoord = 0x82C75F80,
  kRenderScriptCams = 0x82C758E0,
  kSetFocusEntity = 0x82D21278,
  // What the player sees of them.
  kAddBlipForEntity = 0x82CA1F58,
  kSetBlipColour = 0x82C81CC8,
  kSetBlipScale = 0x82C821C8,
  kSetBlipAsShortRange = 0x82C82198,
  kRemoveBlip = 0x82C82248,
  kCreateFakeGamerTag = 0x82CA2190,
  kRemoveGamerTag = 0x82CA21E0,
  kSetGamerTagVisibility = 0x82CA2208,
  kBeginFeedPost = 0x82C80038,
  kAddTextPlayerName = 0x82C808F8,
  kEndFeedPostTicker = 0x82C80458,
  kScriptRacePlayerHitCheckpoint = 0x82C899C8,
};

// The game as seen from inside a script command: calls other commands with scratch space below the
// script's stack pointer.
struct Game {
  PPCContext& ctx;
  uint8_t* base;

  uint32_t CallFrame() const { return ((ctx.r1.u32 - 768) & ~15u) + 256; }
  // 200 bytes for what a command takes or gives by address.
  uint32_t Scratch() const { return CallFrame() + 256; }
  uint32_t Call(uint32_t handler, std::initializer_list<uint32_t> args, Vec* vector = nullptr) const;
  uint32_t Engine(uint32_t function, std::initializer_list<uint32_t> args) const;  // a function of the game that is no script command

  Vec Coords(uint32_t entity) const {
    Vec v;
    Call(kGetEntityCoords, {entity, 0}, &v);
    return v;
  }
  uint32_t Frame() const { return rd(base, 0x83DDDBEC); }  // what GET_FRAME_COUNT reads
  bool Exists(uint32_t entity) const { return entity && Call(kDoesEntityExist, {entity}); }
  bool Dead(uint32_t entity) const { return Call(kIsEntityDead, {entity}) != 0; }
  void Delete(uint32_t& entity) const {
    if (Exists(entity)) {
      wr(base, Scratch(), entity);
      Call(kDeleteEntity, {Scratch()});
    }
    entity = 0;
  }
  bool OnScreen(const Vec& at, float radius) const {
    return Call(kIsSphereVisible, {F(at.x), F(at.y), F(at.z), F(radius)}) != 0;
  }

  // The running script's thread (thread-local block +308).
  uint32_t Thread() const {
    const uint32_t tls = rd(base, ctx.r13.u32);
    return tls ? rd(base, tls + 308) : 0;
  }
  // A script global: a table of blocks of 0x40000 words.
  bool HasGlobal(uint32_t index) const { return rd(base, 0x83DDD930 + 4 * (index >> 18)) != 0; }  // loaded yet?
  uint32_t GlobalAt(uint32_t index) const { return rd(base, 0x83DDD930 + 4 * (index >> 18)) + 4 * (index & 0x3FFFF); }
  uint32_t Global(uint32_t index) const { return rd(base, GlobalAt(index)); }
  float GlobalFloat(uint32_t index) const { return AsFloat(Global(index)); }
  Vec GlobalVec(uint32_t index) const { return {GlobalFloat(index), GlobalFloat(index + 1), GlobalFloat(index + 2)}; }
  void SetGlobal(uint32_t index, uint32_t value) const { wr(base, GlobalAt(index), value); }
  void SetGlobalBit(uint32_t index, int bit, bool on) const {
    const uint32_t v = Global(index);
    SetGlobal(index, on ? v | 1u << bit : v & ~(1u << bit));
  }
};

inline bool Swims(const Game& g, uint32_t ped) { return g.Call(kIsPedSwimming, {ped}) || g.Call(kIsPedSwimmingUnderWater, {ped}); }

// Every player's part of the script globals: G1581767[p /*306*/] and G2390201[p /*223*/].
constexpr uint32_t PlayerInfo(uint32_t player) { return 1581768 + 306 * player; }
constexpr uint32_t PlayerState(uint32_t player) { return 2390202 + 223 * player; }

enum class Doing { kNothing, kFighting, kGoing, kElsewhere, kStopping };  // what someone was told last

// Faces and clothes.
struct Look {
  uint32_t mother = 0, father = 0, skin_mother = 0, skin_father = 0;
  float likeness = 0.5f, tone = 0.5f;
  bool chosen = false;  // the rest, which takes a body to choose for
  std::array<std::array<uint8_t, 2>, 12> clothes{};
  std::array<std::array<uint8_t, 2>, 2> worn{{{255, 0}, {255, 0}}};  // hat and glasses; 255 = none
  struct Layer {
    uint8_t kind = 255;
    float strength = 1;
  };
  static constexpr uint32_t kLayers = 7;
  std::array<Layer, kLayers> layers{};
  std::array<uint32_t, 3> tattoos{};
};
inline constexpr uint32_t kTattoos = Joaat("multiplayer_overlays");

struct Bot {
  // Who they are: the same person from the lobby to the last job of the evening.
  std::string name;
  uint32_t name_at = 0;  // the same in guest memory, for GET_PLAYER_NAME
  bool woman = false;
  uint32_t level = 1;    // the rank shown beside the name
  float skill = 0.5f;    // 0 .. 1
  std::array<uint32_t, 2> handle{};  // the words of a gamer handle that tell people apart
  Look look;
  uint32_t gun = 0;      // which one they bring along, see OwnGun

  // In the world.
  uint32_t ped = 0, vehicle = 0, vehicle_model = 0, blip = 0;
  int slot = -1;         // for those in no match: which place of the tables is theirs that walking and driving keep, see SlotOf
  uint32_t tag = kNone;
  bool tag_shown = false;
  int team = -1;
  uint32_t still_since = 0, tasked_at = 0;
  uint32_t hurries_until = 0;  // at the wheel with the police behind, or after something that does not wait
  int vote_wait = 0;
  bool follows_player = false;  // votes as the player does

  // Racing.
  int lap = 1, target = 0, passed = 0;
  uint32_t lap_start = 0, best_lap = 0, finish_time = 0;
  bool finished = false, out = false;
  float pace = 1.0f;        // what the driver is told, of the skill's speed
  bool straight = false;    // drives at the checkpoint, not along the roads
  bool ahead = false;       // already told to go to the checkpoint after this one
  float nearest = 1e9f;     // to the checkpoint so far
  uint32_t nearest_at = 0;  // when

  // In a race with weapons.
  enum Item { kNothing, kRocket, kBoost, kPistol, kSmg } item = kNothing;
  uint32_t item_at = 0, boost_until = 0, shot_at = 0;
  int shots = 0;

  // Fighting.
  int kills = 0, deaths = 0, score = 0;
  uint32_t weapon = 0, down_at = 0, died_at = 0, armed_at = 0;  // down: dead, but not yet known by whom
  int target_player = -1;
  uint32_t prey = 0;        // who they are after: a player, or one of the game's own people
  int health = 0;           // when last looked at
  int loud = -1;            // in the jobs for one side: do they fight, or keep quiet?
  uint32_t hurt_at = 0, healed_at = 0;
  uint32_t packed_for = 0, ate_at = 0, dressed_at = 0;  // snacks and vests, new for every job
  int snacks = 0, vests = 0;
  int most = 200;  // of health; it grows with the rank, as with players
  uint32_t chosen_at = 0, saw_at = 0;  // when they chose their target, and last had them in sight
  Doing doing = Doing::kNothing;
  Vec was_at;               // when last told to go on, to see who is stuck
  Vec fought_at;            // where they fight from, since when, and until when they go nearer
  uint32_t fought_since = 0, push_until = 0, hits_at = 0, fired_at = 0, loads_since = 0, storm_until = 0, steady_until = 0;
  uint32_t no_way_at = 0;   // when the game last found no whole way on foot, and to where
  Vec no_way_to;
  int prey_health = 0;  // of whom they fight, and since when nobody has hurt that one
  uint32_t prey_hurt_at = 0;
  bool closes_in = false, point_blank = false, blank_helped = false;
  uint32_t blank_since = 0;  // for so long they stand right before their prey and fire
  int blank_health = 0;
  Vec push_from;
  int detour = 0;           // how often that led nowhere
  uint32_t gate_at = 0;     // when they last stood before a gate that opens for them
  uint32_t looked_at = 0, backing_until = 0, boarding_at = 0;  // at the wheel
  int good_legs = 0;
  uint32_t walked_at = 0;   // the last time they were sent somewhere on foot
  int tries = 0;            // to put them on the grid
  Vec goal, asked, leg_end;
  Vec measured_to;          // the way to this place: how near they have come, and when
  float least_left = 0;
  float slack = 0;  // so far beside the place is near enough
  Vec via;          // where they drive first, for a free way in from another side
  uint32_t via_at = 0, vias = 0;
  uint32_t nearer_at = 0;

  // In the jobs of the mission script.
  bool armed = true;
  uint32_t moved_at = 0, arrival = 0;
  bool gliding = false;     // nobody sees them: moved along
  // In capture: which bag or car they are after and which they have.
  int wants = -1, cargo = -1;
  bool lent = false;        // what they sit in belongs to the job
  uint32_t wanted_at = 0, took_at = 0, home_since = 0, busy_until = 0;
  // In the other jobs of team against team.
  bool pilot = false;       // of the plane it is about
  uint32_t rolling_since = 0, rolled_at = 0;  // for take-off
  // At the controls of an aircraft in a heist: where they were last wanted, and where they turned away.
  Vec post, wait_at;
  bool posted = false;
  Vec fell_at;              // where they were last alive
  int lives_used = 0;       // where the job has lives; lifeless: fell with none left, does not come back
  bool lifeless = false;
  // At the guns of an aircraft.
  uint32_t aimed_at = 0, burst_at = 0, burst_end = 0, round_at = 0, rocket_at = 0;
  Vec aimed_there;
  float sight = 110.0f;     // how far they shoot
  Vec seen_at;
};

enum class Mode { kNone, kRace, kDeathmatch, kMission, kSurvival, kParachute, kGolf, kTennis, kRange, kDarts, kArmWrestling, kImpromptu, kSprint };

struct Match {
  Mode mode = Mode::kNone;
  uint32_t thread = 0, thread_id = 0;  // the job's script
  uint32_t statics = 0;
  uint32_t frame = 0;
  std::vector<Bot> bots;               // bots[i] is player and participant i + 1 (tennis and arm wrestling: participant 0)
  std::vector<uint32_t> vehicle_models;
  uint32_t entity_wait = 0;            // creations are spread over frames
  bool prepared = false, started = false, over = false, counted = false;
  uint32_t last_time = 0;
  // Who fights whom: a side for every player (one each when it is everyone for themselves), and the
  // sides that are friends (bit 4a+b).
  std::array<int, kMaxPlayers> side{};
  uint32_t friends = 0;
  Vec viewer;                          // the camera
  bool own_dead = false;               // the player, when last looked at
  uint32_t own_down_at = 0;            // dead, but not yet known by whom
  int own_score = 0, own_deaths = 0, own_deaths_in_a_row = 0;  // when last alive
  int teams_shared = -1;          // deathmatch: for how many teams, and the player in which
  float floor = 1e9f;                  // the lowest place anyone started at
  std::vector<uint32_t> foes;          // the game's own people who are against them
  uint32_t stage = 0, stage_at = 0, began_at = 0;  // of survival
  std::array<uint32_t, 4> scored_at{};  // when each team last brought something home
  uint32_t fight_until = 0;            // in the jobs for one side: there is shooting
  std::array<bool, kMaxPlayers> with_player{};  // stays with the player
  int hits = 0;                        // on the plane of a versus job, where nobody sees it
};
extern Match g_match;

// Where the tables that walking and driving keep have somebody: the players of a match, and behind them the lobby of free roam.
constexpr size_t kLobbyMost = 32, kDrivers = kMaxPlayers + kLobbyMost;
inline size_t SlotOf(const Bot& bot) { return bot.slot >= 0 ? kMaxPlayers + size_t(bot.slot) % kLobbyMost : size_t(&bot - g_match.bots.data()) % kMaxPlayers; }

inline Bot* BotAt(uint32_t player) {
  return player >= 1 && player <= g_match.bots.size() ? &g_match.bots[player - 1] : nullptr;
}

// The statics of the job's script.
struct View {
  const Game& g;
  uint32_t Get(uint32_t s) const { return rd(g.base, g_match.statics + 4 * s); }
  float GetFloat(uint32_t s) const { return AsFloat(Get(s)); }
  void Set(uint32_t s, uint32_t v) const { wr(g.base, g_match.statics + 4 * s, v); }
};

inline constexpr uint32_t kMan = Joaat("mp_m_freemode_01"), kWoman = Joaat("mp_f_freemode_01");

bool ModelsReady(const Game& g, std::initializer_list<uint32_t> more = {});
// Who they are (online_bots_people.cpp).
std::string RandomName();
Bot RandomPerson(uint32_t own_level);
uint32_t OwnGun(const Game& g, const Bot& bot);
void DressUp(const Game& g, Bot& bot);
void PutOnFace(const Game& g, uint32_t ped, const Look& look, std::optional<bool> skin = {});
void PutOnHelmet(const Game& g, const Bot& bot);
void Customise(const Game& g, uint32_t vehicle, uint32_t model);

void ShowTag(const Game& g, Bot& bot, bool show);
void AddBlip(const Game& g, Bot& bot, uint32_t entity, uint32_t colour, float scale);
void RemoveBlip(const Game& g, Bot& bot);
// A line in the feed above the map: a game text with up to two names.
void Feed(const Game& g, const char* label, std::initializer_list<uint32_t> names);
// What the lobby and free roam know of a player who is in a job; every tick, before the script.
void Present(const Game& g, uint32_t player);
// The results screens and the vote for the next job.
void Votes(const Game& g, uint32_t player);

// Fighting, in any mode (online_bots_fight.cpp). Players are numbered as participants: 0 is the
// person playing, 1..N are bots[0..N-1].
bool Enemies(uint32_t a, uint32_t b);
uint32_t PedOf(const Game& g, uint32_t player);
// Out of the picture, or behind something: under the ground or in a building, however much the camera points there.
inline bool Unseen(const Game& g, uint32_t ped) {
  const Vec at = g.Coords(ped);
  if (!g.OnScreen(at, 1.5f)) return true;
  const uint32_t you = PedOf(g, 0);
  return Distance(at, g.Coords(you)) > 25.0f && !g.Call(kHasEntityClearLosToEntity, {you, ped, 17});
}
int PlayerBehind(const Game& g, uint32_t entity);  // whose person or car this is; -1 for nobody's
// Who killed someone who is dead, or -1 for nobody. An explosion only says so a moment later: false until then.
bool KilledBy(const Game& g, Bot& bot, uint32_t now, int& killer);
void MakeFighter(const Game& g, Bot& bot, uint32_t group);
void AgainstMany(const Game& g, uint32_t ped);
void Recover(const Game& g, Bot& bot, uint32_t now, int whole = 150);  // from wounds, as players do
void Refresh(const Game& g, Bot& bot, uint32_t now);                   // snacks and vests out of their pockets, as players in a crew do
void Arm(const Game& g, Bot& bot, uint32_t weapon);
void ChooseTarget(const Game& g, uint32_t player, uint32_t now);
void Hunt(const Game& g, uint32_t player, uint32_t now);  // chooses someone, goes there, fights
void Chase(const Game& g, uint32_t player, uint32_t ped, uint32_t now);  // the same with a certain one
void Storm(const Game& g, Bot& bot, uint32_t until);  // out of their cover and at them until then; 0: careful again
void Provoke(const Game& g, const Bot& bot, uint32_t ped);  // makes one person an enemy, or no bullet hurts them
void Steady(const Game& g, Bot& bot, uint32_t until);  // until then no hit makes them do something else
void LoadLive(const Game& g, const Bot& bot, uint32_t target);  // before each order to shoot at somebody: so that it can hurt them
bool Jammed(const Game& g, Bot& bot, uint32_t since, uint32_t now);  // each tick of an order to shoot: true when it has to be cleared
bool Pressed(const Game& g, uint32_t player, float reach);  // is an enemy that near?
void KillLine(const Game& g, int killer, uint32_t victim);  // in the feed

// Getting about (online_bots_move.cpp).
bool SafePlace(const Game& g, const Vec& near, Vec& out);  // where someone can stand
bool Penned(const Game& g, const Vec& at);  // with a wall or a fence all round
bool InBase(const Vec& at);
const Vec* BaseGate(const Vec& at, const Vec& to);  // where cars stop when the way leads into the army's base, which is shut
bool WalksIntoBase(const Game& g, Bot& bot, uint32_t now);  // from there on foot
void WalkTo(const Game& g, Bot& bot, const Vec& to, uint32_t now);  // every few seconds, until they are there
bool StandsAndFights(const Game& g, const Bot& bot, uint32_t now);  // true while they are left to it
bool GetsUpFromWater(const Game& g, Bot& bot, const Vec& to, bool begins, uint32_t now);  // onto a deck, when nobody sees it
void RunOn(const Game& g, const Bot& bot, uint32_t until);  // on foot, whoever shoots at them
void EndRun(const Game& g, const Bot& bot);  // no longer on through the fire of others, but back at them
bool ThroughVaultDoor(const Game& g, uint32_t player, const Vec* to, uint32_t now);  // to: where they want to be, or nowhere in particular; true while they are at it
void DriveTo(const Game& g, Bot& bot, const Vec& to, float speed, bool legs, uint32_t now);  // these, all the time
void ForGates(const Game& g, Bot& bot, const Vec& to, uint32_t now);  // a car that stands before a gate of the town: it opens
bool LineFree(const Game& g, const Vec& from, const Vec& to, uint32_t ignore, uint32_t passes = 7, uint32_t what = 1 | 16);
struct Struck {
  bool hit = false;
  uint32_t thing = 0;
  Vec at{};
};
Struck Probe(const Game& g, Vec from, const Vec& to, uint32_t ignore, uint32_t passes = 7, uint32_t what = 1 | 16);
// Down in a canal or a drain, where the next road is the street above and the game's drivers turn round for it: true while
// they drive on by sight instead. Called all the time, before what follows the roads.
bool BySight(const Game& g, Bot& bot, const Vec& to, float speed, uint32_t now);
bool LooksForWayOut(const Bot& bot);  // they stand still for it
bool OffTheDeck(const Game& g, Bot& bot, const Vec& at, const Vec& to, uint32_t now);  // true while they get down from a boat or a car
bool OnWayOut(const Bot& bot);       // and drive it
void LookForWayIn(const Game& g, Bot& bot, const Vec& to, uint32_t now);  // to a place with walls round it: WayOut does it from there on
bool CameIn(const Bot& bot, Vec& from);
void SawWayIn(const Bot& bot, Vec& at);                                   // they stand before the opening; the line that leads in
int WayOverApron(const Game& g, Bot& bot, const Vec& to, float half, uint32_t now, std::vector<Vec>& corners);  // the same for a plane that rolls
bool LostWayIn(const Bot& bot);                                           // they had one and have come off it
void WedgedAgain(Bot& bot, const Vec& at, uint32_t now);  // on foot, between things the game's own ways do not know of
bool FeelsWay(const Game& g, Bot& bot, const Vec& at, const Vec& to, uint32_t now);  // round those: true while they are at it
bool LeavesWater(const Game& g, uint32_t player, const Vec* to, uint32_t now);  // up onto a ship or a quay, when what they want is there: true while they are at it
void ForgetShore();
bool WayOut(const Game& g, Bot& bot, const Vec& to, uint32_t now);  // off a car park's roof, out of a yard: true while they are at it
void Ram(const Game& g, Bot& bot, uint32_t prey, const Vec& way, bool legs, uint32_t now);
bool BackIn(const Game& g, Bot& bot, uint32_t now);
// The ground people can walk on is only there around the player; this keeps it for a whole arena.
void KeepGround(const Game& g, const std::vector<Vec>& places);

void RaceTick(const Game& g);
bool PairLobby(const Game& g);  // the lobby of a race with two in a car
void PairLobbyTick(const Game& g, uint32_t bots);
void ParachuteTick(const Game& g);
void GolfTick(const Game& g);
void GolfBetween(const Game& g);  // at every command, while the script plays a computer player's shot
void TennisTick(const Game& g);
void RangeTick(const Game& g);
void DartsTick(const Game& g);
void ArmWrestlingTick(const Game& g);
// One against one in free roam: a deathmatch without a job.
void ImpromptuTick(const Game& g);
bool StartImpromptu(const Game& g, bool vehicles);
void SprintTick(const Game& g);  // a race to a point, agreed in free roam
// Jobs one after the other, and a table of their own (online_bots_playlist.cpp).
void PlaylistTick(const Game& g, uint32_t statics, uint32_t playing);  // playing: computer players in its job now
void PlaylistOver(const Game& g);
bool PlaylistOn(const Game& g);
uint32_t PlaylistPeople();
int PlaylistPlaces(const Game& g);  // 0: not known
void DuelPlace(const Game& g, bool first, Vec& at, float& heading);
void GoFor(const Game& g, Bot& bot, uint32_t target, uint32_t now);  // after someone, whoever it is
// Goes their way, like anyone in the street.
void Release(const Game& g, Bot& bot, bool drives_on = false);
// The people of the evening (online_bots.cpp), at least so many; and the one who is player 1.
std::vector<Bot>& Crew(const Game& g, size_t count);
void FirstInCrew(const Game& g, size_t who);

// About in free roam (online_bots_roam.cpp).
void RoamTick(const Game& g);
bool LobbyAway(const Game& g);  // the player does something in which nobody else of the lobby is about
bool Indoors(const Game& g);    // at home, or in a shop
void LifeTick(const Game& g, bool busy, bool indoors);
std::string LifeDescribe();

// While one of these lives, the dice fall as this seed says; afterwards they go on as before.
struct SameDice {
  explicit SameDice(uint32_t seed);
  ~SameDice();
  SameDice(const SameDice&) = delete;
  SameDice& operator=(const SameDice&) = delete;
  void* before;
};
std::vector<Bot>* RoamShown();  // whom free roam's script knows just now, or null
uint32_t RoamWeapon();          // what they killed the player with
void RoamAsked();               // the player asks them for a duel
bool RoamPlace(const Game& g, Vec& at, float& heading);
std::string RoamDescribe();     // for "debug bots"
bool Testing();                 // gtav_debug_commands: what only somebody who tests wants to know
uint32_t DuelWeapon(const Game& g);
void DeathmatchTick(const Game& g);
// Points the host gives a participant in an event to their own console.
void MissionPoints(uint8_t* base, uint32_t player, uint32_t points);
void MissionTick(const Game& g);
void AfterHeist(const Game& g);  // once a frame, in free roam
bool InOwnFlat(const Game& g);
void SetHeistFromHome(bool home);
bool HeistFromHome();
bool SecondPartNext(const Game& g);  // of a job in two parts, the first being over
void SecondPart(const Game& g);      // once a frame, in free roam
void HeistMoney(const Game& g);
void CrewBoard(const Game& g, uint32_t bots, uint32_t now);
int PartOnBoard(const Game& g, uint32_t player);
int HeistPart(const Game& g);  // the team the player gets by default
void CoopEnd(const Game& g);
void SurvivalTick(const Game& g);

}  // namespace gtav::online::bots
