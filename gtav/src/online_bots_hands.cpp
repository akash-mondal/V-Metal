// gtav - what computer team mates do with their hands for a job: cards at two readers, a drill, thermite, hacks, safes, locks,
// charges, trolleys of money. See online_bots_errands.cpp, which brings them there.
//
// The mission script does all of this for its own player only: it asks for the button, plays the clips, writes the player's words
// (8 = near which thing, 24 = works on which, 23 = is through with which) and sends the events. For a team mate the same is done
// here, with the same clips at the same places, in the time a person takes, and told to the host in the same words. The clips and
// many of the things come from the add-on packs; where they are missing a pose has to do, and the log says so.
#include "online_bots_errands.h"

#include <cstring>

namespace gtav::online::bots {
namespace {

enum : uint32_t {
  // Clips.
  kDoesAnimDictExist = 0x82CF0D68,
  kRequestAnimDict = 0x82CF0DE0,
  kHasAnimDictLoaded = 0x82CF0DF0,
  kTaskPlayAnim = 0x82D3D070,
  kTaskPlayAnimAdvanced = 0x82D3D080,
  kPlayEntityAnim = 0x82C9BCA0,
  kIsEntityPlayingAnim = 0x82CAC920,
  kGetEntityAnimCurrentTime = 0x82C9AD08,
  kHasAnimEventFired = 0x82C9BE18,
  kForcePedAiAndAnimationUpdate = 0x82D10FF0,
  kGetAnimInitialOffsetPosition = 0x82CE67A8,
  kGetAnimInitialOffsetRotation = 0x82CE6810,
  // Clips of several at one place.
  kCreateSynchronizedScene = 0x82CE6B48,
  kTaskSynchronizedScene = 0x82D3E108,
  kPlaySynchronizedEntityAnim = 0x82C9BCB0,
  kStopSynchronizedEntityAnim = 0x82C9BDC0,
  kIsSynchronizedSceneRunning = 0x82CE6B88,
  kSetSynchronizedScenePhase = 0x82CE6BE8,
  kGetSynchronizedScenePhase = 0x82CE6C48,
  kSetSynchronizedSceneRate = 0x82CE6CC0,
  kSetSynchronizedSceneLooped = 0x82CE6D48,
  kSetSynchronizedSceneHoldLastFrame = 0x82CE6E20,
  // The drill's own mover.
  kTaskMoveNetworkAdvancedByName = 0x82D5D118,
  kIsTaskMoveNetworkActive = 0x82D3DE20,
  kIsTaskMoveNetworkReady = 0x82D3DE60,
  kRequestTaskMoveNetworkState = 0x82D3DEA0,
  kSetTaskMoveNetworkSignalFloat = 0x82D3DF00,
  kGetTaskMoveNetworkEvent = 0x82D3DF80,
  // Things.
  kCreateObject = 0x82D1E4A0,
  kAttachEntityToEntity = 0x82C9BBD0,
  kDetachEntity = 0x82CB26D0,
  kGetPedBoneIndex = 0x82D11268,
  kGetEntityRotation = 0x82C9B1C8,
  kGetOffsetFromEntity = 0x82C9B0D0,
  kGetModelDimensions = 0x82C88388,
  // Fire, smoke, noise.
  kRequestNamedPtfxAsset = 0x82D21218,
  kHasNamedPtfxAssetLoaded = 0x82D21228,
  kUseParticleFxAsset = 0x82C7DE00,
  kStartParticleFxOnEntity = 0x82CA0B18,        // once
  kStartParticleFxLoopedOnEntity = 0x82CA0B58,  // until stopped
  kStopParticleFxLooped = 0x82CA0B98,
  kSetParticleFxLoopedEvolution = 0x82CA0C48,
  kRequestScriptAudioBank = 0x82C71878,
  kGetSoundId = 0x82C71918,
  kStopSound = 0x82C71AC0,
  kPlaySoundFromCoord = 0x82C71A38,
  kPlaySoundFromEntity = 0x82C8E8A0,
  // Walking the last steps, shooting, throwing.
  kTaskGoStraightToCoord = 0x82D2FE40,
  kTaskAchieveHeading = 0x82D2FE60,
  kTaskShootAtEntity = 0x82D5A4A0,
  kTaskThrowProjectile = 0x82D5A580,  // who, where: four words (its code reads no more)
  kExplodeProjectiles = 0x82D57A80,   // whose, which kind, at once
  kIsProjectileTypeWithinDistance = 0x82CA4FB8,
  kIsExplosionInSphere = 0x82C7B8D8,
  kAddOwnedExplosion = 0x82CB2820,  // whose, where, kind, strength, heard, unseen, shake
  kIsBulletInAngledArea = 0x82C88820,
  kHasEntityBeenDamagedByEntity = 0x82C9AB38,
};

constexpr uint32_t kBare = 0xA2719263, kSticky = 0x2C3731D9;                     // weapons
constexpr uint32_t kRightHand = 28422, kLeftHand = 60309;                        // bones
constexpr uint32_t kBag = 0xC7B48DFF, kCard = 0x03A46739, kPanelCard = 0xE772E301, kLaptop = 0xD7AD02F4, kPhone = 0xE188FB85;
constexpr uint32_t kDrillModel = 0xE591CC5D, kBoxInside = 0xB233C4A1, kDrilledHole = 0x01282D5C;
constexpr uint32_t kCharge = 0x339773BB, kChargeLit = 0xEBFABFBC, kBundle = 0x4A49E444, kCloner = 0x18A2A46E;
constexpr uint32_t kContainerLock = 0x3CF90808, kBankPanel = 0xF668491C, kGaragePanel = 0xAD37DED0, kRoofPanel = 0x5293CC8D;
constexpr uint32_t kGoldTrolley = 0xAEB74C05, kCashTrolley = 0x1016DFB7;
constexpr uint32_t kOnce = 0x114100A, kRound = 0x1141009;                        // clip flags: stay at the end; go round

// The participant's words.
constexpr uint32_t kNearThing = 8, kThrough = 23, kWorksOn = 24, kGaveUp = 25, kFailed = 26, kTimeSpent = 86, kTimesWorked = 87;
constexpr uint32_t kCardStage = 114, kCardWent = 139;
constexpr uint32_t kSwiped = 1u << 24, kAtReader = 1u << 31;  // of Mission::kBits

enum class Kind : uint8_t { kNone, kSafe, kHack, kPanel, kCards, kCash, kClone, kDrill, kLock, kBlast, kThermite, kUnknown };
constexpr const char* kNames[] = {"nothing", "a safe", "a hack", "a card panel", "a card at one of two readers", "a trolley", "copying a card",
                                  "drilling", "a lock to shoot", "a charge", "thermite", "work of an unknown kind"};

struct Hands {
  Kind kind = Kind::kNone;
  uint32_t index = kNone, object = 0;
  int step = 0;
  uint32_t since = 0, began = 0, last = 0;           // this step, all of it, and when last here
  uint32_t walks = 0, asked = 0, loads = 0, says = 0;  // the last steps; waiting for the files; in the log
  uint32_t slips = 0;                                  // when the hand is next too heavy
  bool there = false, plain = false, told = false, done = false;
  uint32_t scene = kNone, cart = kNone, sound = kNone;
  std::array<uint32_t, 4> props{};
  std::array<uint32_t, 2> fire{};
  float far = 0, heat = 0, lean = 0, pins = 0;       // how deep, how hot, where the hand is
  uint32_t did = 0;                                    // of the long part, before something came between
  int count = 0, tries = 0;
};
std::array<Hands, kMaxPlayers> g_hands;

uint32_t FileOf(uint32_t o) { return kLists[3].file + kLists[3].stride * o; }
uint32_t WorkBits(const Game& g, uint32_t o) { return g.Global(FileOf(o) + 41); }
uint32_t WorkModel(const Game& g, uint32_t o) { return g.Global(FileOf(o) + 15); }

// Which kind, in the order the script looks at the bits (mission.c 191180-191215).
constexpr float kLockInSight = 30.0f;

Kind KindOf(const Mission& m, uint32_t o) {
  const uint32_t bits = WorkBits(m.g, o);
  const auto has = [&](int bit) { return (bits >> bit & 1) != 0; };
  if (has(2)) return Kind::kSafe;
  if (has(1) || has(10)) return Kind::kHack;
  if (has(9)) {
    if (WorkModel(m.g, o) == kContainerLock) return Kind::kLock;
    return has(15) ? Kind::kThermite : Kind::kBlast;
  }
  if (has(12)) return Kind::kPanel;
  if (has(20)) return Kind::kCards;
  if (has(11)) return Kind::kCash;
  if (has(14)) return Kind::kClone;
  if (has(19)) return Kind::kDrill;
  return Kind::kUnknown;
}

// Names for commands that take several at once: each stays in the guest's memory.
uint32_t Text(const Game& g, std::string_view text) {
  static std::unordered_map<std::string, uint32_t> known;
  uint32_t& at = known[std::string(text)];
  if (!at) {
    at = REX_KERNEL_MEMORY()->SystemHeapAlloc(uint32_t(text.size() + 1));
    std::memcpy(g.base + at, text.data(), text.size());
    g.base[at + text.size()] = 0;
  }
  return at;
}

float Turned(float degrees) {
  const float d = std::fmod(degrees + 540.0f, 360.0f) - 180.0f;
  return d < -180.0f ? d + 360.0f : d;
}

// The player stands at this reader, and someone of their own team asks.
bool PlayerAtReader(const Mission& m, uint32_t player, uint32_t reader) {
  const uint32_t thing = reader == kNone ? 0 : m.Thing(m.Get(kLists[3].net + reader));
  return g_match.side[player] == g_match.side[0] && !g_match.own_dead && thing && m.Slot(0, kNearThing) == reader &&
         Distance(m.g.Coords(PedOf(m.g, 0)), m.g.Coords(thing)) < 3.0f;
}

struct Worker {
  const Mission& m;
  const Game& g;
  uint32_t player, o, object, now;
  Bot& bot;
  Hands& h;

  // ---- small things -----------------------------------------------------------------------------

  void Go(int step) { h.step = step, h.since = now; }
  bool Long(uint32_t ms) const { return now - h.since > ms; }
  bool Worked(uint32_t ms) const { return now - h.since + h.did > ms; }  // with what they did before a fight
  uint32_t Slow(uint32_t quick, uint32_t slow) const { return slow - uint32_t(float(slow - quick) * std::clamp(bot.skill, 0.0f, 1.0f)); }
  void Word(uint32_t field, uint32_t v) const { m.Slot(player, field, v); }
  void Bits(uint32_t field, uint32_t bits, bool on) const {
    const uint32_t v = m.Slot(player, field);
    m.Slot(player, field, on ? v | bits : v & ~bits);
  }
  void Send(std::initializer_list<uint32_t> words) const {
    uint32_t i = 0;
    for (uint32_t w : words) wr(g.base, g.Scratch() + 4 * i++, w);
    g.Call(kTriggerScriptEvent, {1, g.Scratch(), i, 1});
  }

  Vec At() const { return g.Coords(object); }
  Vec Me() const { return g.Coords(bot.ped); }
  Vec Beside(uint32_t entity, const Vec& by) const {
    Vec v;
    g.Call(kGetOffsetFromEntity, {entity, F(by.x), F(by.y), F(by.z)}, &v);
    return v;
  }
  Vec TurnOf(uint32_t entity) const {
    Vec v;
    g.Call(kGetEntityRotation, {entity, 2}, &v);
    return v;
  }
  Vec Upright(float by = 0) const { return {0, 0, AsFloat(g.Call(kGetEntityHeading, {object})) + by}; }

  // Files. True when all are there, or when they never will be: then a pose has to do.
  bool Have(std::string_view dict, std::initializer_list<uint32_t> models = {}, std::string_view effects = {}) {
    if (h.plain) return true;
    if (!h.loads) h.loads = now;
    if (!g.Call(kDoesAnimDictExist, {Text(g, dict)})) return Miss(dict, "is not in the files");
    g.Call(kRequestAnimDict, {Text(g, dict)});
    bool ready = g.Call(kHasAnimDictLoaded, {Text(g, dict)}) != 0;
    for (uint32_t model : models) {
      if (!g.Call(kIsModelInCdimage, {model}) || g.Call(kHasModelLoaded, {model})) continue;
      g.Call(kRequestModel, {model}), ready = false;
    }
    if (!effects.empty()) {
      g.Call(kRequestNamedPtfxAsset, {Text(g, effects)});
      ready = g.Call(kHasNamedPtfxAssetLoaded, {Text(g, effects)}) && ready;
    }
    if (!ready && now - h.loads > 25000) {
      if (!g.Call(kHasAnimDictLoaded, {Text(g, dict)})) return Miss(dict, "does not load");
      REXLOG_WARN("[online] SKIPPED: a thing or an effect for {} does not load; {} goes on without", kNames[int(h.kind)], bot.name);
      return true;
    }
    return ready;
  }
  bool Miss(std::string_view dict, std::string_view why) {
    h.plain = true;
    REXLOG_WARN("[online] SKIPPED: the clips {} {}: {} only poses for {}", dict, why, bot.name, kNames[int(h.kind)]);
    return true;
  }
  // Without the clips: a pose for as long as the work takes.
  bool Pretend(std::string_view pose, uint32_t takes) {
    if (h.step < 100) Pose(g, bot, pose, At()), Go(100);
    return Worked(takes);
  }

  // Things.
  uint32_t Make(size_t slot, uint32_t model, bool seen) {
    uint32_t& prop = h.props[slot];
    if (g.Exists(prop)) return prop;
    if (!g.Call(kHasModelLoaded, {model})) return prop = 0;
    const Vec at = Me();
    prop = g.Call(kCreateObject, {model, F(at.x), F(at.y), F(at.z - 5.0f), 0, 0, 0});
    if (!prop) return 0;
    g.Call(kSetEntityCollision, {prop, 0, 0});
    g.Call(kSetEntityInvincible, {prop, 1});
    if (!seen) Show(slot, false);
    return prop;
  }
  void Show(size_t slot, bool seen) const {
    if (g.Exists(h.props[slot])) g.Call(kSetEntityVisible, {h.props[slot], seen});
  }
  void Attach(size_t slot, uint32_t to, uint32_t bone, const Vec& by = {}) const {
    if (g.Exists(h.props[slot])) g.Call(kAttachEntityToEntity, {h.props[slot], to, bone, F(by.x), F(by.y), F(by.z), 0, 0, 0, 0, 0, 0, 0, 2, 1});
  }
  void InHand(size_t slot, uint32_t bone) const { Attach(slot, bot.ped, g.Call(kGetPedBoneIndex, {bot.ped, bone})); }

  // Clips of their own.
  void Clip(std::string_view dict, std::string_view clip, uint32_t flags, float in = 8.0f, float out = -8.0f) {
    if (h.plain) return;
    g.Call(kTaskPlayAnim, {bot.ped, Text(g, dict), Text(g, clip), F(in), F(out), kNone, flags, 0, 0, 0, 0});
    g.Call(kForcePedAiAndAnimationUpdate, {bot.ped, 0, 0});
    bot.doing = Doing::kStopping;
  }
  void ClipAt(std::string_view dict, std::string_view clip, const Vec& at, const Vec& turn, uint32_t flags, float in = 4.0f, float out = -8.0f) {
    if (h.plain) return;
    g.Call(kTaskPlayAnimAdvanced, {bot.ped, Text(g, dict), Text(g, clip), F(at.x), F(at.y), F(at.z), F(turn.x), F(turn.y), F(turn.z), F(in), F(out), kNone,
                                   flags, 0, 2, 0});
    bot.doing = Doing::kStopping;
  }
  // How far a clip is, 0 to 1; -1 when it is not being played.
  float Time(std::string_view dict, std::string_view clip) const {
    if (h.plain || !g.Call(kIsEntityPlayingAnim, {bot.ped, Text(g, dict), Text(g, clip), 3})) return -1.0f;
    return AsFloat(g.Call(kGetEntityAnimCurrentTime, {bot.ped, Text(g, dict), Text(g, clip)}));
  }
  // At its end, or as long ago as the script waits for it.
  bool Played(std::string_view dict, std::string_view clip, uint32_t most, float end = 0.98f) const {
    return h.plain ? Long(std::min(most, 1500u)) : Time(dict, clip) > end || Long(most);
  }

  // Clips together with things, around one place.
  uint32_t NewScene(const Vec& at, const Vec& turn, bool holds, bool round, float from = 0, float rate = 1) const {
    const uint32_t scene = g.Call(kCreateSynchronizedScene, {F(at.x), F(at.y), F(at.z), F(turn.x), F(turn.y), F(turn.z), 2});
    g.Call(kSetSynchronizedSceneHoldLastFrame, {scene, holds});
    g.Call(kSetSynchronizedSceneLooped, {scene, round});
    if (from > 0) g.Call(kSetSynchronizedScenePhase, {scene, F(from)});
    if (rate != 1) g.Call(kSetSynchronizedSceneRate, {scene, F(rate)});
    return scene;
  }
  void Join(uint32_t scene, std::string_view dict, std::string_view clip, float in, float out, uint32_t flags) {
    g.Call(kTaskSynchronizedScene, {bot.ped, scene, Text(g, dict), Text(g, clip), F(in), F(out), flags, 16, F(1000.0f), 0});
    g.Call(kForcePedAiAndAnimationUpdate, {bot.ped, 0, 0});
    bot.doing = Doing::kStopping;
  }
  void JoinThing(uint32_t entity, uint32_t scene, std::string_view dict, std::string_view clip, float in = 1000.0f, float out = -8.0f) const {
    if (g.Exists(entity)) g.Call(kPlaySynchronizedEntityAnim, {entity, scene, Text(g, clip), Text(g, dict), F(in), F(out), 0, F(1000.0f)});
  }
  float Phase(uint32_t scene) const {
    if (scene == kNone || !g.Call(kIsSynchronizedSceneRunning, {scene})) return -1.0f;
    return AsFloat(g.Call(kGetSynchronizedScenePhase, {scene}));
  }
  bool Over(float end, uint32_t most) const { return Phase(h.scene) >= end || Long(most); }

  // Fire and noise.
  uint32_t Burn(std::string_view effects, std::string_view name, const Vec& by, const Vec& turn = {}) const {
    g.Call(kUseParticleFxAsset, {Text(g, effects)});
    return g.Call(kStartParticleFxLoopedOnEntity, {Text(g, name), object, F(by.x), F(by.y), F(by.z), F(turn.x), F(turn.y), F(turn.z), F(1.0f), 0, 0, 0});
  }
  void Puff(uint32_t entity, std::string_view effects, std::string_view name, const Vec& by, const Vec& turn) const {
    if (!g.Exists(entity)) return;
    g.Call(kUseParticleFxAsset, {Text(g, effects)});
    g.Call(kStartParticleFxOnEntity, {Text(g, name), entity, F(by.x), F(by.y), F(by.z), F(turn.x), F(turn.y), F(turn.z), F(1.0f), 0, 0, 0});
  }
  void Evolve(size_t which, std::string_view name, float v) const {
    if (h.fire[which]) g.Call(kSetParticleFxLoopedEvolution, {h.fire[which], Text(g, name), F(v), 0});
  }
  void Quench() {
    for (uint32_t& f : h.fire)
      if (f) g.Call(kStopParticleFxLooped, {f, 0}), f = 0;
  }
  void Noise(std::string_view name, uint32_t entity, std::string_view set) const {
    g.Call(kPlaySoundFromEntity, {kNone, Text(g, name), entity, Text(g, set), 0, 0});
  }
  void Silence() {
    if (h.sound != kNone) g.Call(kStopSound, {h.sound});
  }

  // The last steps, to where a clip begins. The script waits for its own player in the same way, and goes on after a while.
  bool Stand(const Vec& spot, float heading) {
    if (h.there) return true;
    const Vec me = Me();
    const float off = Distance2D(me, spot), turn = std::fabs(Turned(heading - AsFloat(g.Call(kGetEntityHeading, {bot.ped}))));
    if (!h.walks) h.walks = now, h.asked = 0, g.Call(kSetCurrentPedWeapon, {bot.ped, kBare, 1});
    const uint32_t walked = now - h.walks;
    if ((off < 0.2f && turn < 12.0f) || (walked > 9000 && off < 0.7f)) return h.there = true;
    if (walked > 30000 && off < 3.0f) {
      REXLOG_WARN("[online] SKIPPED: {} does not get to the place for {}, {:.1f} m off; begins from there", bot.name, kNames[int(h.kind)], off);
      return h.there = true;
    }
    if (h.asked && now - h.asked < 4000) return false;
    const bool again = h.asked != 0;
    h.asked = now;
    if (off < 0.25f)
      g.Call(kTaskAchieveHeading, {bot.ped, F(heading), 3000});
    else if (!again || off > 1.5f)
      g.Call(kTaskFollowNavMeshToCoord, {bot.ped, F(spot.x), F(spot.y), F(spot.z), F(1.0f), 20000, F(0.1f), 512, F(heading)});
    else
      g.Call(kTaskGoStraightToCoord, {bot.ped, F(spot.x), F(spot.y), F(spot.z), F(1.0f), 20000, F(heading), F(0.1f)});
    bot.doing = Doing::kStopping, bot.tasked_at = now;
    return false;
  }
  bool StandFor(std::string_view dict, std::string_view clip, const Vec& at, const Vec& turn) {
    if (h.there) return true;
    Vec spot, facing;
    const std::initializer_list<uint32_t> args = {Text(g, dict), Text(g, clip), F(at.x), F(at.y), F(at.z), F(turn.x), F(turn.y), F(turn.z), 0, 2};
    g.Call(kGetAnimInitialOffsetPosition, args, &spot);
    g.Call(kGetAnimInitialOffsetRotation, args, &facing);
    return Stand(OnGround(spot), facing.z);
  }
  Vec OnGround(Vec at) const {
    if (g.Call(kGetGroundZ, {F(at.x), F(at.y), F(at.z + 0.5f), g.Scratch()})) at.z = AsFloat(rd(g.base, g.Scratch()));
    return at;
  }

  // Puts everything away, but nothing that has been done.
  void PutAway() {
    Quench();
    Silence();
    for (uint32_t& p : h.props) g.Delete(p);
    // The heap stays where it is when the hands go.
    if (h.kind == Kind::kCash && h.cart != kNone && g.Call(kIsSynchronizedSceneRunning, {h.cart})) g.Call(kSetSynchronizedSceneRate, {h.cart, 0});
    if (!g.Exists(bot.ped) || g.Dead(bot.ped)) return;
    if (h.kind == Kind::kDrill) g.Call(kFreezeEntityPosition, {bot.ped, 0});
    g.Call(kClearPedTasks, {bot.ped});
    if (bot.weapon) g.Call(kSetCurrentPedWeapon, {bot.ped, bot.weapon, 1});
    bot.doing = Doing::kNothing;
  }

  // ---- the kinds of work: called until they are true ----------------------------------------------

  // A panel in the bank: card in, laptop on, bag down. func_143db3 with the model F668491C.
  bool BankPanel() {
    constexpr std::string_view d = "anim@heists@ornate_bank@hack";
    constexpr uint32_t kFlags = 3341;
    enum { kACard, kALaptop, kABag };
    const Vec from = Beside(object, {0, 0.07f, 0}), turn = Upright();
    const auto scene = [&](std::string_view clip, std::string_view bag, bool holds, bool round, float out) {
      h.scene = NewScene(from, turn, holds, round);
      Join(h.scene, d, clip, 8.0f, out, kFlags);
      JoinThing(h.props[kACard], h.scene, d, std::string(clip) + "_card", 8.0f);
      JoinThing(h.props[kALaptop], h.scene, d, std::string(clip) + "_laptop", 8.0f);
      JoinThing(h.props[kABag], h.scene, d, bag, 8.0f);
    };
    switch (h.step) {
      case 0:
        if (!Have(d, {kPanelCard, kLaptop, kBag})) return false;
        if (h.plain || !StandFor(d, "hack_enter", from, turn)) break;
        Make(kACard, kPanelCard, false), Make(kALaptop, kLaptop, false), Make(kABag, kBag, true);
        scene("hack_enter", "Hack_Enter_bag", true, false, -8.0f);
        Go(1);
        break;
      case 1:
        if (Phase(h.scene) > 0.227f) Show(kACard, true);
        if (Phase(h.scene) > 0.714f) Show(kALaptop, true);
        if (!Over(0.932f, 8000)) break;
        Show(kACard, true), Show(kALaptop, true);
        scene("hack_loop", "Hack_Loop_bag", false, true, -8.0f);
        Go(2);
        break;
      case 2:  // two puzzles for a person
        if (!Worked(Slow(30000, 60000))) break;
        scene("hack_exit", "Hack_Exit_bag", true, false, -1.5f);
        Go(3);
        break;
      case 3: {
        // Beside the vault its door opens while they still pack: what the script of the bank waits for. mission.c 197148-197160
        const bool vault = Distance2D(Me(), {253.1f, 228.4f, 0}) < 2.5f;
        if (vault && Over(0.6f, 8000)) g.SetGlobal(1592429 + 65583, 1);
        return Over(vault ? 0.6f : 0.915f, 8000);
      }
    }
    return h.plain && Pretend("PROP_HUMAN_PARKING_METER", Slow(35000, 65000));
  }

  // The phone at a garage door.
  bool GaragePanel() {
    constexpr std::string_view d = "anim@heists@humane_labs@emp@hack_door";
    const Vec at = At(), turn = Upright(100.0f);
    switch (h.step) {
      case 0:
        if (!Have(d, {kPhone})) return false;
        if (h.plain || !StandFor(d, "hack_intro", at, turn)) break;
        Make(0, kPhone, false), InHand(0, kRightHand);
        ClipAt(d, "hack_intro", at, turn, 1839114);
        Go(1);
        break;
      case 1:
        if (Time(d, "hack_intro") > 0.15f) Show(0, true);
        if (!Played(d, "hack_intro", 8000)) break;
        Show(0, true);
        Clip(d, "hack_loop", 1314825);
        Go(2);
        break;
      case 2:
        if (!Worked(Slow(14000, 28000))) break;
        Clip(d, "hack_outro", kOnce);
        Noise("Hack_Success", bot.ped, "DLC_HEIST_BIOLAB_PREP_HACKING_SOUNDS");
        Go(3);
        break;
      case 3:
        if (Time(d, "hack_outro") > 0.599f) Show(0, false);
        return Played(d, "hack_outro", 8000);
    }
    return h.plain && Pretend("WORLD_HUMAN_STAND_MOBILE", Slow(18000, 32000));
  }

  // A box on a roof or a wall.
  bool RoofPanel() {
    constexpr std::string_view d = "missheist_jewel@hacking";
    const Vec at = At(), turn = Upright(), from = Beside(object, {-0.1f, -0.8f, Me().z - at.z});
    const auto scene = [&](std::string_view clip, bool holds, bool round, float in) {
      h.scene = NewScene(from, turn, holds, round);
      Join(h.scene, d, clip, in, -8.0f, 3341);
    };
    switch (h.step) {
      case 0:
        if (!Have(d)) return false;
        if (h.plain || !StandFor(d, "hack_intro", from, turn)) break;
        scene("hack_intro", true, false, 4.0f);
        Go(1);
        break;
      case 1:
        if (!Over(0.99f, 8000)) break;
        scene("hack_loop", false, true, 8.0f);
        Go(2);
        break;
      case 2:
        if (!Worked(Slow(18000, 36000))) break;
        scene("hack_outro", true, false, 8.0f);
        Go(3);
        break;
      case 3: return Over(0.95f, 8000);
    }
    return h.plain && Pretend("WORLD_HUMAN_STAND_MOBILE", Slow(20000, 38000));
  }

  // Anything else to hack: a keypad.
  bool Keypad() {
    const std::string_view d = g.Call(kDoesAnimDictExist, {Text(g, "anim@heists@keypad@")}) ? "anim@heists@keypad@" : "mp_heists@keypad@";
    const Vec turn = Upright(), from = Beside(object, {-0.02f, -0.445f, Me().z - At().z});
    switch (h.step) {
      case 0:
        if (!Have(d)) return false;
        if (h.plain || !StandFor(d, "enter", from, turn)) break;
        ClipAt(d, "enter", from, turn, 1835018);
        Go(1);
        break;
      case 1:
        if (!Played(d, "enter", 6000, 0.99f)) break;
        Clip(d, "idle_a", 1310729);
        Go(2);
        break;
      case 2:
        if (!Worked(Slow(12000, 26000))) break;
        Clip(d, "exit", 1048586);
        Go(3);
        break;
      case 3: return Played(d, "exit", 5000);
    }
    return h.plain && Pretend("WORLD_HUMAN_STAND_MOBILE", Slow(15000, 28000));
  }

  bool Hack() {
    switch (WorkModel(g, o)) {
      case kBankPanel: return BankPanel();
      case kGaragePanel: return GaragePanel();
      case kRoofPanel: return RoofPanel();
      default: return Keypad();
    }
  }

  // An ear at the door, the dial, the door open. func_14996c, 199165-199180, 199731-199746
  bool Safe() {
    constexpr std::string_view d = "mini@safe_cracking";
    const Vec turn = Upright(), from = Beside(object, {m.GetFloat(184), m.GetFloat(185), m.GetFloat(186)});
    switch (h.step) {
      case 0:
        if (!Have(d)) return false;
        if (h.plain || !StandFor(d, "step_into", from, turn)) break;
        ClipAt(d, "step_into", from, turn, 1835008);
        Go(1);
        break;
      case 1:
        if (!Played(d, "step_into", 6000)) break;
        ClipAt(d, "idle_base", from, turn, 1835009, 4.0f, 0.1f);
        h.asked = now;
        Go(2);
        break;
      case 2: {  // three numbers, one way and the other
        if (Worked(Slow(24000, 48000))) {
          // The door is part of the clip, so the clip begins where the door is.
          const Vec open = Upright(90.0f), at = At();
          Vec by;
          g.Call(kGetAnimInitialOffsetPosition, {Text(g, d), Text(g, "DOOR_OPEN_SUCCEED_STAND_SAFE"), 0, 0, 0, F(open.x), F(open.y), F(open.z), 0, 2}, &by);
          h.scene = NewScene(at - by, open, true, false);
          Join(h.scene, d, "DOOR_OPEN_SUCCEED_STAND", 8.0f, -8.0f, 1437);
          JoinThing(object, h.scene, d, "DOOR_OPEN_SUCCEED_STAND_SAFE", 8.0f);
          Go(3);
          break;
        }
        const uint32_t turnings = (now - h.asked) / 2600;
        if (int(turnings) == h.count) break;
        h.count = int(turnings);
        const std::string_view clip = h.count % 3 == 0 ? "idle_base" : h.count / 3 % 2 ? "dial_turn_anti_fast" : "dial_turn_clock_fast";
        ClipAt(d, clip, from, turn, 1835009, 4.0f, 0.1f);
        break;
      }
      case 3: return Over(0.9f, 8000);
    }
    return h.plain && Pretend("PROP_HUMAN_PARKING_METER", Slow(28000, 52000));
  }

  // A card through a panel, and back. func_14130f
  bool Panel() {
    constexpr std::string_view d = "anim@heists@keycard@";
    const Vec turn = Upright(), from = Beside(object, {0, -0.45f, Me().z - At().z});
    switch (h.step) {
      case 0:
        if (!Have(d, {kCard})) return false;
        if (h.plain || !Stand(OnGround(from), turn.z)) break;
        Make(0, kCard, true), InHand(0, kRightHand);
        Clip(d, "enter", 1572874);
        Go(1);
        break;
      case 1:
        if (!Played(d, "enter", 5000)) break;
        Clip(d, "idle_a", 0x110000A);
        Send({114, player, uint32_t(g_match.side[player])});
        Bits(Mission::kBits, kSwiped, true), Word(kCardWent, 1);
        Go(2);
        break;
      case 2:
        if (!Long(2500)) break;
        Clip(d, "exit", 0x1100008);
        Go(3);
        break;
      case 3:
        if (!Played(d, "exit", 4000)) break;
        Bits(Mission::kBits, kSwiped, false);
        return true;
    }
    return h.plain && Pretend("PROP_HUMAN_PARKING_METER", 6000);
  }

  // A card copied from a case. func_13cd8c
  bool Clone() {
    constexpr std::string_view d = "anim@heists@ornate_bank@clone_card";
    enum { kACard, kACloner };
    switch (h.step) {
      case 0:
        if (!Have(d, {kCard, kCloner})) return false;
        if (h.plain || !StandFor(d, "clone_action", At(), TurnOf(object))) break;
        Make(kACard, kCard, false), Make(kACloner, kCloner, false), InHand(kACloner, kLeftHand);
        h.scene = NewScene(At(), TurnOf(object), true, false);
        Join(h.scene, d, "clone_action", 4.0f, -4.0f, 29);
        JoinThing(h.props[kACard], h.scene, d, "card_clone_action", 4.0f, -4.0f);
        JoinThing(object, h.scene, d, "case_clone_action", 4.0f, -4.0f);
        Go(1);
        break;
      case 1:
        if (g.Call(kHasAnimEventFired, {bot.ped, Joaat("PHONE_APPEAR")})) Show(kACloner, true), Show(kACard, true);
        if (g.Call(kHasAnimEventFired, {bot.ped, Joaat("PHONE_DISAPPEAR")})) Show(kACloner, false);
        return Over(0.97f, 25000);
    }
    return h.plain && Pretend("PROP_HUMAN_BUM_BIN", 12000);
  }

  // ---- the box in the vault -----------------------------------------------------------------------
  //
  // A person presses and lets go again so that the drill does not get too hot. func_1399ca
  bool Drill() {
    constexpr std::string_view d = "anim@heists@fleeca_bank@drilling", kSparks = "FM_Mission_Controler", kSounds = "DLC_HEIST_FLEECA_SOUNDSET";
    enum { kADrill, kABag, kInside, kHole };
    const Vec from = Beside(object, {-0.175f, -0.24f, -0.02f}), turn = Upright(), hole{0.074f, -0.235f, -0.02f}, out{90.0f, 0, 0};
    const uint32_t door = m.Thing(m.Get(13275));
    if (h.step > 0 && h.step < 100 && !h.told) h.told = true, Send({137, player, 0});
    switch (h.step) {
      case 0:
        if (!Have(d, {kDrillModel, kBag, kBoxInside, kDrilledHole}, kSparks)) return false;
        g.Call(kRequestScriptAudioBank, {Text(g, "DLC_MPHEIST\\HEIST_FLEECA_DRILL"), 1});
        g.Call(kRequestScriptAudioBank, {Text(g, "DLC_MPHEIST\\HEIST_FLEECA_DRILL_2"), 1});
        if (h.plain || !StandFor(d, "intro", from, turn)) break;
        Make(kADrill, kDrillModel, false), InHand(kADrill, kRightHand), Make(kABag, kBag, true);
        g.Call(kTaskMoveNetworkAdvancedByName, {bot.ped, Text(g, "minigame_drilling"), F(from.x), F(from.y), F(from.z), 0, 0, F(turn.z), 2, F(0.5f), 0,
                                                Text(g, d), 4});
        g.Call(kForcePedAiAndAnimationUpdate, {bot.ped, 0, 0});
        g.Call(kFreezeEntityPosition, {bot.ped, 1});
        bot.doing = Doing::kStopping;
        h.scene = NewScene(from, turn, true, false);
        h.tries = 0, h.slips = 0;
        JoinThing(h.props[kABag], h.scene, d, "bag_intro", 1000.0f, -1.5f);
        Go(1);
        break;
      case 1: {
        if (Phase(h.scene) > 0.36f) Show(kADrill, true);
        const bool moves = g.Call(kIsTaskMoveNetworkActive, {bot.ped}) != 0;
        if (moves && g.Call(kGetTaskMoveNetworkEvent, {bot.ped, Text(g, "IntroFinished")})) h.tries = 1;  // seen for one frame only
        if (!h.tries && !Long(12000)) break;
        if (moves && !Long(18000) &&
            !(g.Call(kIsTaskMoveNetworkReady, {bot.ped}) && g.Call(kRequestTaskMoveNetworkState, {bot.ped, Text(g, "Cutting")})))
          break;
        h.tries = 0;
        if (!moves) {
          REXLOG_WARN("[online] SKIPPED: the drill's mover does not run; {} only holds the drill", bot.name);
          Clip(d, "drill_straight_idle", kRound);
        }
        Show(kADrill, true);
        if (g.Exists(h.props[kABag])) g.Call(kStopSynchronizedEntityAnim, {h.props[kABag], F(-1000.0f), 0});
        InHand(kABag, kLeftHand);
        if (g.Exists(h.props[kABag])) g.Call(kPlayEntityAnim, {h.props[kABag], Text(g, "bag_drill_straight_idle"), Text(g, d), F(1000.0f), 1, 0, 0, 0, 0});
        h.sound = g.Call(kGetSoundId, {});
        g.Call(kPlaySoundFromEntity, {h.sound, Text(g, "Drill"), bot.ped, Text(g, kSounds), 0, 0});
        h.fire[0] = Burn(kSparks, "scr_drill_debris", hole, out);
        h.asked = now;
        Go(2);
        break;
      }
      case 2: {
        // The script's own numbers (192376-192545): at full trigger 0.025 a second, from 0.08 to 0.775, past three pins; leaning
        // on it too hard makes heat and no way. A steady hand seldom does that; when it is hot they let go until it is not.
        constexpr float kFrom = 0.08f, kTo = 0.775f, kPins[] = {0.325f, 0.475f, 0.625f};
        const float dt = std::min(0.1f, float(now - h.asked) / 1000.0f);
        h.asked = now;
        const bool rests = h.tries != 0;
        if (h.far < kFrom) h.far = kFrom;
        const int slipping = h.slips ? int(now - h.slips) : -1;
        if (!h.slips || slipping > 700 + int(1100 * (1 - bot.skill))) h.slips = now + 3500 + uint32_t(3500 * bot.skill) + uint32_t(Random(2000));
        const bool too_hard = !rests && slipping >= 0;
        const float trigger = rests ? 0.0f : 0.75f + 0.25f * bot.skill;
        h.heat = std::clamp(h.heat + dt * (rests ? -0.1f : too_hard ? 0.35f + 0.2f * trigger - 0.08f : -0.08f), 0.0f, 1.0f);
        if (rests ? h.heat < 0.3f : h.heat > 0.68f) h.tries = !rests;
        if (!rests && !too_hard) h.far += dt * 0.025f * trigger;
        if (h.count < int(std::size(kPins)) && h.far > kPins[h.count]) h.far = kPins[h.count++] + 0.015f;
        const float soon = std::min(1.0f, 6.0f * dt);
        h.lean += ((rests ? 0.0f : h.far) - h.lean) * soon;
        h.pins += (0.06f * float(h.count) - h.pins) * soon;
        if (g.Call(kIsTaskMoveNetworkActive, {bot.ped})) {
          g.Call(kSetTaskMoveNetworkSignalFloat, {bot.ped, Text(g, "z_axis"), F(h.lean + h.pins)});
          g.Call(kSetTaskMoveNetworkSignalFloat, {bot.ped, Text(g, "drill_force"), F(1.0f - trigger)});
        }
        Evolve(0, "power", trigger);
        if (!h.fire[1] && h.heat > 0.05f) h.fire[1] = Burn(kSparks, "scr_drill_overheat", hole, out);
        Evolve(1, "heat", h.heat);
        if (!h.props[kHole] && door && Make(kHole, kDrilledHole, true)) Attach(kHole, door, 0, {0.249f, 0.0117f, 0.0025f});
        if (h.far < kTo) break;
        Quench(), Silence();
        Make(kInside, kBoxInside, true);
        if (g.Exists(h.props[kABag])) g.Call(kDetachEntity, {h.props[kABag], 1, 1});
        if (door) g.Call(kFreezeEntityPosition, {door, 0});
        g.Call(kFreezeEntityPosition, {bot.ped, 0});
        h.scene = NewScene(from, turn, true, false);
        Join(h.scene, d, "outro", 1000.0f, -8.0f, 3341);
        JoinThing(h.props[kABag], h.scene, d, "bag_outro");
        JoinThing(h.props[kInside], h.scene, d, "safety_boxoutro");
        JoinThing(door, h.scene, d, "outro_door");
        Puff(door ? door : object, kSparks, "scr_drill_out", door ? Vec{0.25f, 0, 0} : hole, out);
        Go(3);
        break;
      }
      case 3:
        if (!Over(0.9f, 12000)) break;
        if (door) g.Call(kFreezeEntityPosition, {door, 1});
        Send({137, player, 1});
        return true;
    }
    if (h.plain && h.step == 0) h.told = true, Send({137, player, 0});
    if (!h.plain || !Pretend("WORLD_HUMAN_WELDING", Slow(42000, 75000))) return false;
    Send({137, player, 1});
    return true;
  }

  // ---- thermite on a gate -------------------------------------------------------------------------
  //
  // Out of the bag, on the lock, hands before the eyes; it burns through in 12 s. func_141c44: 195273-195968
  bool Thermite() {
    constexpr std::string_view d = "anim@heists@ornate_bank@thermal_charge", kHeat = "scr_ornate_heist";
    constexpr uint32_t kArms = 48;  // the upper body only, besides what the legs do
    enum { kABag, kACharge, kLit };
    const Vec at = At(), turn = Upright();
    Vec from = Beside(object, {-0.02f, -0.05f, -0.08f});
    const uint32_t burnt = h.told || h.step >= 2 ? now - h.asked : 0;
    if (h.step >= 2 && h.step < 100) {
      // The gate gives at 6 s, which the host is told; the fire dies from the tenth to the twelfth.
      if (burnt >= 6000 && !h.told) TellGate();
      if (burnt >= 10000) Evolve(0, "DieOff", std::min(1.0f, float(burnt - 10000) / 2000.0f));
      if (burnt >= 10000 && h.count == 0) {
        h.count = 1;
        g.Call(kPlaySoundFromCoord, {kNone, Text(g, "Gate_Lock_Break"), F(at.x), F(at.y), F(at.z), Text(g, "DLC_HEISTS_ORNATE_BANK_FINALE_SOUNDS"), 0, 0, 0});
      }
      if (burnt >= 12000) Quench();
    }
    switch (h.step) {
      case 0: {
        if (!Have(d, {kBag, kCharge, kChargeLit}, kHeat)) return false;
        if (h.plain) break;
        Vec stands;  // the height comes from the ground there
        g.Call(kGetAnimInitialOffsetPosition, {Text(g, d), Text(g, "thermal_charge"), F(from.x), F(from.y), F(from.z), 0, 0, F(turn.z), 0, 2}, &stands);
        from.z = OnGround(stands).z + 1.08f;
        if (!StandFor(d, "thermal_charge", from, turn)) break;
        Make(kABag, kBag, true), Make(kACharge, kCharge, false), InHand(kACharge, kRightHand);
        h.scene = NewScene(from, turn, true, false);
        Join(h.scene, d, "thermal_charge", 1.25f, -1.5f, 3341);
        JoinThing(h.props[kABag], h.scene, d, "bag_thermal_charge");
        Go(1);
        break;
      }
      case 1: {
        const float phase = Phase(h.scene);
        if (phase > 0.24f && phase < 0.54f) Show(kACharge, true);
        if ((phase > 0.54f || Long(9000)) && !h.props[kLit] && g.Exists(h.props[kACharge])) {
          const Vec on = g.Coords(h.props[kACharge]), lies = TurnOf(h.props[kACharge]);
          if (const uint32_t lit = Make(kLit, kChargeLit, true)) {
            g.Call(kSetEntityCoordsNoOffset, {lit, F(on.x), F(on.y), F(on.z), 0, 0, 1});
            g.Call(kSetEntityRotation, {lit, F(lies.x), F(lies.y), F(lies.z), 2, 1});
            g.Call(kFreezeEntityPosition, {lit, 1});
            Show(kACharge, false);
          }
        }
        if (!h.fire[0] && (phase >= 0.833f || Long(10000))) {
          const float up = (g.Exists(h.props[kLit]) ? g.Coords(h.props[kLit]).z - at.z : 0.0f) - 0.08f;
          h.fire[0] = Burn(kHeat, "scr_heist_ornate_thermal_burn", {-0.02f, 0.95f, up});
          h.fire[1] = Burn(kHeat, "scr_heist_ornate_metal_drip", {-0.02f, -0.05f, up});
        }
        if (phase < 0.9f && !Long(11000)) break;
        h.asked = now;
        g.Delete(h.props[kABag]);
        g.Call(kClearPedTasks, {bot.ped});
        Clip(d, "cover_eyes_intro", kArms + 2);
        REXLOG_INFO("[online] {} has lit the thermite", bot.name);
        Go(2);
        break;
      }
      case 2:
        if (!Played(d, "cover_eyes_intro", 1500)) break;
        Clip(d, "cover_eyes_loop", kArms + 1);
        Go(3);
        break;
      case 3:
        if (burnt < 10000) break;
        Clip(d, "cover_eyes_exit", kArms);
        Go(4);
        break;
      case 4: return burnt >= 12300;
    }
    if (!h.plain) return false;
    if (Pretend("WORLD_HUMAN_WELDING", 8000 + 12300)) return true;
    if (Long(8000 + 6000) && !h.told) TellGate();
    return false;
  }
  // The rule the object is for, for their team: the doors of that rule open. mission.c 195612, 256470
  void TellGate() {
    h.told = true;
    Send({109, player, m.Get(kLists[3].rule + 5 * o + uint32_t(g_match.side[player]))});
  }

  // ---- a trolley of money -------------------------------------------------------------------------
  //
  // 45 bundles. The heap gets smaller with the clip, and each bundle that goes into the bag is an event for the host, which adds
  // up what the team has. func_13d38e, func_13eaf9, func_13ef88
  bool Cash() {
    static constexpr float kBundles[] = {0.022253f, 0.043811f, 0.061196f, 0.084145f, 0.102225f, 0.118915f, 0.138387f, 0.156467f, 0.182197f,
                                         0.202364f, 0.226704f, 0.249652f, 0.270515f, 0.292768f, 0.315021f, 0.342142f, 0.3637f,   0.385257f,
                                         0.40612f,  0.426287f, 0.454798f, 0.476356f, 0.503477f, 0.524339f, 0.541725f, 0.565369f, 0.586926f,
                                         0.611961f, 0.63491f,  0.655772f, 0.678025f, 0.698192f, 0.71975f,  0.738526f, 0.760779f, 0.781641f,
                                         0.812239f, 0.83032f,  0.853268f, 0.886648f, 0.913769f, 0.934631f, 0.953408f, 0.975661f, 1.0f};
    constexpr int kFull = int(std::size(kBundles));
    constexpr uint32_t kFlags = 13, kSeen = 2399048 + 3603;
    const uint32_t model = g.Call(kGetEntityModel, {object});
    const std::string_view d = model == kCashTrolley   ? "anim@heists@ornate_bank@grab_cash"
                               : model == kGoldTrolley ? "anim@heists@ornate_bank@ig_4_grab_gold"
                                                       : "anim@heists@money_grab@duffel";
    enum { kABag, kABundle };
    const Vec at = At(), turn = TurnOf(object);
    const auto bag = [&](std::string_view clip) { return bot.woman ? std::string(clip) + "_female" : std::string(clip); };
    // The heap stays as it is while nobody takes from it.
    const auto heap = [&] {
      h.cart = NewScene(at, turn, true, false, h.far, 0.0f);
      JoinThing(object, h.cart, d, "cart_cash_dissapear", 1000.0f, -4.0f);
    };
    if (h.step == 0) {  // where it was left, by them or by somebody else
      h.count = std::clamp(Taken(o), h.count, kFull), h.tries = int(m.Get(kFirstOnes + o));
      if (h.count > 0) h.far = kBundles[h.count - 1];
      if (h.count >= kFull) return true;
    }
    switch (h.step) {
      case 0:
        if (!Have(d, {kBag, kBundle})) return false;
        if (h.plain || !StandFor(d, "intro", at, turn)) break;
        Make(kABag, kBag, true), Make(kABundle, kBundle, false), InHand(kABundle, kLeftHand);
        h.scene = NewScene(at, turn, true, false);
        Join(h.scene, d, "intro", 1.5f, -8.0f, kFlags);
        JoinThing(h.props[kABag], h.scene, d, bag("bag_intro"), 1000.0f, -1000.0f);
        heap();
        Go(1);
        break;
      case 1:
        if (!Over(0.99f, 8000)) break;
        // The same clip for the hands, the bag and the heap, so that they go together.
        h.scene = h.cart = NewScene(at, turn, true, false, h.far);
        Join(h.scene, d, "grab", 4.0f, -4.0f, kFlags);
        JoinThing(h.props[kABag], h.scene, d, bag("bag_grab"), 1000.0f, -1000.0f);
        JoinThing(object, h.scene, d, "cart_cash_dissapear", 1000.0f, -4.0f);
        h.asked = now;
        Go(2);
        break;
      case 2: {
        const float phase = Phase(h.scene);
        if (Long(2000) && (phase < 0 || Time(d, "grab") < 0)) {  // fell over, or was pushed away: no hands, no money
          REXLOG_WARN("[online] {} is not at the trolley any more, has {} bundles and begins again", bot.name, h.count);
          if (phase >= 0) g.Call(kSetSynchronizedSceneRate, {h.scene, 0});
          h.there = false, Go(0);
          break;
        }
        h.far = std::max(h.far, phase);
        // Pressing the button fast enough all the time is not for everyone.
        if (now - h.asked > 1500) h.asked = now, g.Call(kSetSynchronizedSceneRate, {h.scene, F(Random(0.72f + 0.2f * bot.skill, 1.0f))});
        if (g.Call(kHasAnimEventFired, {bot.ped, Joaat("CASH_APPEAR")})) Show(kABundle, true);
        if (g.Call(kHasAnimEventFired, {bot.ped, Joaat("RELEASE_CASH_DESTROY")})) Show(kABundle, false);
        if (h.count < kFull && h.far >= kBundles[h.count] - 0.0005f) Bundle(kFull);
        if (h.count < kFull) break;
        Show(kABundle, false);
        heap();
        h.scene = NewScene(at, turn, true, false);
        Join(h.scene, d, "exit", 4.0f, -1.5f, kFlags);
        JoinThing(h.props[kABag], h.scene, d, bag("bag_exit"), 1000.0f, -1000.0f);
        Go(3);
        break;
      }
      case 3: return Over(0.7f, 6000);
    }
    if (h.step > 0 && h.step < 100 && !h.told) {
      h.told = true;
      if (!g.Global(kSeen)) Send({106, player}), g.SetGlobal(kSeen, 1);
    }
    if (!h.plain) return false;
    if (Pretend("PROP_HUMAN_BUM_BIN", 0) && now - h.asked > Slow(1300, 1900) && h.count < kFull) h.asked = now, Bundle(kFull);
    return h.count >= kFull;
  }
  // What a bundle is worth: the first few of a trolley more than the others, and all of them by how hard the job is.
  static constexpr uint32_t kFirstOnes = 13256, kMoneyOf = 13243, kTunables = 262145;
  uint32_t Worth(bool first) const {
    const uint32_t hard = g.Global(1592429 + 15);
    const float factor = g.GlobalFloat(kTunables + (hard == 0 ? 6846 : hard == 2 ? 6848 : 6847));
    return uint32_t(std::max(0.0f, std::floor(float(int(g.Global(kTunables + (first ? 6841 : 6840)))) * factor)));
  }
  // How many are gone from a trolley: the host has the money of each and how many of the first ones. 193122-193138
  int Taken(uint32_t trolley) const {
    const uint32_t first = m.Get(kFirstOnes + trolley), money = m.Get(kMoneyOf + trolley), more = first * Worth(true), each = Worth(false);
    return int(first + (each && money > more ? (money - more) / each : 0));
  }
  void Bundle(int full) {
    const uint32_t firsts = g.Global(kTunables + 6842);
    const bool first = m.Get(kFirstOnes + o) < firsts && uint32_t(h.tries) < firsts;
    const uint32_t amount = Worth(first);
    h.count++, h.tries += first;
    // The very last one sounds different: nothing is left on any trolley.
    bool last = h.count >= full;
    for (const Thing& t : g_things[size_t(g_match.side[player])])
      if (t.what == Class::kObject && t.kind == kWork && t.which != o && KindOf(m, t.which) == Kind::kCash && Taken(t.which) < full) last = false;
    Send({104, player, o, amount, uint32_t(h.count), first, last});
    if (h.count % 15 == 1 || h.count >= full)
      REXLOG_INFO("[online] {} has bundle {} of trolley {}, {}; the team has {}", bot.name, h.count, o, amount, m.Get(13270));
  }

  // ---- cards that have to go through two readers at once ------------------------------------------
  //
  // The player's script counts the swipes of its team (event 114, S7733) and gives them 2.2 s; the count only helps when the
  // player's own swipe began it, or when another one's slot says that theirs went through (word 139). So a team mate stands ready
  // at the other reader, moves with the player and swipes a moment after them. 194130-194990, 256898
  enum CardStep { kAway, kEnters, kReady, kSwipes, kSwipedOnce, kPasses, kMisses };
  uint32_t OtherReader(bool& any) const {
    any = false;
    for (const Thing& t : g_things[size_t(g_match.side[player])])
      if (t.what == Class::kObject && t.kind == kWork && t.which != o && KindOf(m, t.which) == Kind::kCards) return any = true, t.which;
    return kNone;
  }
  bool PersonAt(uint32_t reader) const { return PlayerAtReader(m, player, reader); }
  const Hands* MateAt(uint32_t reader) const {
    for (uint32_t p = 1; p <= g_match.bots.size() && p < kMaxPlayers; p++)
      if (p != player && g_match.side[p] == g_match.side[player] && g_hands[p].kind == Kind::kCards && g_hands[p].index == reader && now - g_hands[p].last < 1500)
        return &g_hands[p];
    return nullptr;
  }
  bool Cards() {
    const std::string_view d = "anim@heists@humane_labs@finale@keycards";
    const bool left = WorkBits(g, o) >> 21 & 1;
    const std::string who = left ? "ped_a_" : "ped_b_";
    const auto play = [&](std::string_view clip, bool round) {
      Clip(d, who + std::string(clip), round ? kRound : kOnce);
      Card(who + std::string(clip), round, 1000.0f);
    };
    const uint32_t team = uint32_t(g_match.side[player]);
    // The player, or another of them, is at this one: the other is theirs then.
    if (h.step <= kReady && (PersonAt(o) || (h.step == kAway && MateAt(o) && MateAt(o)->step > kAway))) {
      REXLOG_INFO("[online] {} leaves reader {} to {}", bot.name, o, PersonAt(o) ? "the player" : "another");
      g_errands[player].on = false;
      DropHands(m, player);
      return false;
    }
    bool two = false;
    const uint32_t other = OtherReader(two);
    const bool person = two && PersonAt(other);
    switch (h.step) {
      case kAway: {
        if (!Have(d, {kCard})) return false;
        const Vec at = At(), turn = TurnOf(object);
        if (h.plain ? !Stand(OnGround(Beside(object, {0, -0.6f, 0})), turn.z) : !StandFor(d, who + "enter", at, turn)) return false;
        Make(0, kCard, true), InHand(0, left ? kLeftHand : kRightHand);
        if (h.plain) Pose(g, bot, "PROP_HUMAN_PARKING_METER", at);
        ClipAt(d, who + "enter", at, turn, 1576970);
        Card(who + "enter", false, 8.0f);
        Word(kCardWent, kNone), Bits(Mission::kBits, kAtReader, true);
        Word(kCardStage, 3);
        Go(kEnters);
        return false;
      }
      case kEnters:
        if (!Played(d, who + "enter", 6000)) return false;
        play("enter_loop", true);
        Word(kCardStage, 5);
        Go(kReady);
        return false;
      case kReady: {
        g_errands[player].since = now;  // as long as it takes
        bool begin = !two || int(m.Get(10249 + team)) <= 1;  // the other one is open already, or there is nobody else: one card does
        if (person) {
          begin = m.Slot(0, kCardStage) == 6 || (m.Slot(0, kCardStage) == 7 && m.Slot(0, Mission::kBits) & kSwiped);
        } else if (const Hands* mate = two ? MateAt(other) : nullptr) {
          // Two of them do it together, a moment after both are ready.
          begin = (mate->step >= kSwipes && mate->step <= kPasses) || (mate->step == kReady && Long(700) && now - mate->since > 700);
        }
        if (!begin) {
          if (now - h.says > 60000) {
            if (h.says) REXLOG_INFO("[online] {} waits at reader {} for somebody at reader {}", bot.name, o, other);
            h.says = now;
          }
          return false;
        }
        play("intro_b", false);
        Word(kCardStage, 6);
        h.told = person;
        h.tries = two && !person, h.count = 0;  // with another of them, and have they swiped?
        Go(kSwipes);
        return false;
      }
      case kSwipes: {
        // Not before the player: their script takes the first swipe for its own. And not much later: they have 2.2 s.
        const bool went = h.told && m.Slot(0, Mission::kBits) & kSwiped;
        if (!went && !Played(d, who + "intro_b", 4000)) return false;
        if (h.told) {
          if (!went) {
            if (Long(6000)) play("enter_loop", true), Word(kCardStage, 5), Go(kReady);  // they have let go
            return false;
          }
          if (!h.asked || now - h.asked > 5000) h.asked = now;
          if (now - h.asked < 120 + uint32_t(250 * (1 - bot.skill))) return false;
        }
        play("loop", false);
        Send({114, player, team});
        Bits(Mission::kBits, kSwiped, true), Word(kCardWent, 1), Word(kCardStage, 7);
        REXLOG_INFO("[online] {} swipes at reader {}{}, {} counted before", bot.name, o, h.told ? " with the player" : "", m.Get(7734 + team));
        Go(kSwipedOnce);
        return false;
      }
      case kSwipedOnce: {
        const uint32_t result = m.Get(19159);  // of the player's reader: 1 too late, 2 both went through
        if (const Hands* mate = h.tries ? MateAt(other) : nullptr; mate && (mate->step == kSwipedOnce || mate->step == kPasses)) h.count = 1;
        if (h.told ? result >> 1 & 1 || Long(6000) : h.tries && !h.count && Long(2200)) {
          h.asked = 0;
          play(left ? "fail_c" : "fail_a", false);
          Noise("Keycard_Fail", object, "DLC_HEISTS_BIOLAB_FINALE_SOUNDS");
          Bits(Mission::kBits, kSwiped, false), Word(kCardWent, kNone), Word(kCardStage, 4);
          REXLOG_INFO("[online] the two cards were not in time, {} tries again", bot.name);
          Go(kMisses);
          return false;
        }
        if (h.told ? !(result >> 2 & 1) : !Long(1000) || (h.tries && !h.count)) return false;
        play("pass", false);
        Noise("Keycard_Success", object, "DLC_HEISTS_BIOLAB_FINALE_SOUNDS");
        Go(kPasses);
        return false;
      }
      case kMisses:
        if (!Played(d, who + (left ? "fail_c" : "fail_a"), 5000)) return false;
        play("enter_loop", true);
        Word(kCardStage, 5);
        Go(kReady);
        return false;
      case kPasses:
        if (!Played(d, who + "pass", 5000)) return false;
        Bits(Mission::kBits, kSwiped | kAtReader, false), Word(kCardStage, kNone);
        return true;
    }
    return false;
  }
  void Card(const std::string& clip, bool round, float in) const {
    if (h.plain || !g.Exists(h.props[0])) return;
    g.Call(kPlayEntityAnim, {h.props[0], Text(g, clip + "_keycard"), Text(g, "anim@heists@humane_labs@finale@keycards"), F(in), round, !round, 0, 0, 0});
  }

  // ---- a lock to shoot ----------------------------------------------------------------------------
  //
  // The padlock of a container: a bullet in it, from nearer than 90 m. mission.c 195232-195252
  bool Lock() {
    const uint32_t lock = m.Thing(m.Get(14092));
    if (!lock) {
      if (!Long(15000) || h.step) return false;
      REXLOG_WARN("[online] SKIPPED: there is no lock on the container, {} uses a charge", bot.name);
      h.kind = Kind::kBlast, Go(0);
      return false;
    }
    const float off = Distance(Me(), g.Coords(lock));
    // Did one go in? Asked all the time, as the script does; one of theirs, so only while they shoot.
    if (h.step == 2 && g.Call(kIsPedShooting, {bot.ped})) h.asked = now;
    if (h.step == 2 && h.asked && now - h.asked < 400) {
      const uint32_t a = g.Scratch(), b = a + 16;
      g.Call(kGetModelDimensions, {g.Call(kGetEntityModel, {lock}), a, b});
      const auto corner = [&](uint32_t from) { return Vec{AsFloat(rd(g.base, from)), AsFloat(rd(g.base, from + 4)), AsFloat(rd(g.base, from + 8))}; };
      const Vec low = corner(a), high = corner(b), p = Beside(lock, low), q = Beside(lock, high);
      if (g.Call(kIsBulletInAngledArea, {F(p.x), F(p.y), F(p.z), F(q.x), F(q.y), F(q.z), F(0.4f), 0}) || g.Call(kHasEntityBeenDamagedByEntity, {lock, bot.ped, 1})) {
        Bits(Mission::kMoreBits, 1u << 17, true);
        REXLOG_INFO("[online] {} has shot the lock from {:.1f} m", bot.name, off);
        return true;
      }
    }
    const bool sees = g.Call(kHasEntityClearLosToEntity, {bot.ped, lock, 17}) != 0;
    // It is no bigger than a hand, and the computer's own people aim beside it: right before it the third try counts.
    if (h.step == 2 && h.asked && h.tries >= 2 && off < 6.0f && sees) {
      Bits(Mission::kMoreBits, 1u << 17, true);
      REXLOG_WARN("[online] {} HELPED: their shot at the lock from {:.1f} m counts, on try {}", bot.name, off, h.tries + 1);
      return true;
    }
    const float reach = std::max(1.5f, kLockInSight - 8.0f * float(h.tries));
    switch (h.step) {
      case 0:
        if (off > reach || !sees) {
          Reach(m, player, g.Coords(lock), 1.6f, now);
          if (off < 2.0f) Go(1);
          return false;
        }
        Go(1);
        return false;
      case 1:
        if (!bot.weapon) Arm(g, bot, OwnGun(g, bot));
        g.Call(kSetCurrentPedWeapon, {bot.ped, bot.weapon, 1});
        g.Call(kTaskShootAtEntity, {bot.ped, lock, 5000, 0xC6EE6B4C});
        bot.doing = Doing::kStopping, bot.tasked_at = now;
        h.asked = 0;
        Go(2);
        return false;
      default:
        if (!Long(5500)) return false;
        h.tries = std::min(h.tries + 1, 4);
        if (h.tries == 4) REXLOG_WARN("[online] SKIPPED: {} shoots at the lock from {:.1f} m and does not hit it", bot.name, off);
        Go(0);
        return false;
    }
  }

  // ---- something to blow up -----------------------------------------------------------------------
  //
  // A control box that only an explosion within five metres counts for (bit 9 without bit 15), theirs: 195253-195266. A sticky
  // bomb on it, away from it, and off it goes when nobody else is beside it.
  bool Blast() {
    constexpr float kSafeAway = 11.0f;
    const Vec at = At(), me = Me();
    const float off = Distance(me, at);
    if (h.step >= 3 && g.Call(kIsExplosionInSphere, {kNone, F(at.x), F(at.y), F(at.z), F(5.0f)})) {
      REXLOG_INFO("[online] {} has blown up object {}", bot.name, o);
      return true;
    }
    const auto on_it = [&] { return g.Call(kIsProjectileTypeWithinDistance, {F(at.x), F(at.y), F(at.z), kSticky, F(3.0f), 0}) != 0; };
    switch (h.step) {
      case 0:
        if (off > 6.0f || !g.Call(kHasEntityClearLosToEntity, {bot.ped, object, 17})) {
          Reach(m, player, at, 2.0f, now);
          if (off > 2.6f) return false;
        }
        g.Call(kGiveWeaponToPed, {bot.ped, kSticky, 5, 0, 1});
        g.Call(kSetCurrentPedWeapon, {bot.ped, kSticky, 1});
        g.Call(kSetEntityHeading, {bot.ped, F(HeadingOf(at - me))});
        g.Call(kTaskThrowProjectile, {bot.ped, F(at.x), F(at.y), F(at.z)});
        bot.doing = Doing::kStopping, bot.tasked_at = now;
        Go(1);
        return false;
      case 1:
        if (on_it() && Long(800)) {
          REXLOG_INFO("[online] {} has put a sticky bomb on object {}", bot.name, o);
          Go(2);
        } else if (Long(6000)) {
          if (++h.tries < 3) {
            Go(0);
          } else {
            REXLOG_WARN("[online] HELPED: {} cannot throw the sticky bomb to object {}, it is set off there without", bot.name, o);
            Go(2);
          }
        }
        return false;
      case 2: {
        if (off < kSafeAway && !Long(12000)) {
          Vec away = me - at;
          const float length = std::max(0.5f, std::hypot(away.x, away.y));
          Vec to = at + Vec{away.x, away.y, 0} * ((kSafeAway + 3.0f) / length), safe;
          if (SafePlace(g, to, safe) && Distance2D(safe, at) > kSafeAway) to = safe;
          WalkTo(g, bot, to, now);
          return false;
        }
        for (uint32_t p = 0; p <= g_match.bots.size(); p++)  // a person looks who stands there
          if (p != player && !Long(30000) && Distance(g.Coords(PedOf(g, p)), at) < 6.0f && !g.Dead(PedOf(g, p))) return false;
        g.Call(kExplodeProjectiles, {bot.ped, kSticky, 1});
        Go(3);
        return false;
      }
      default:
        if (!Long(1500)) return false;
        if (h.step == 3) {
          REXLOG_WARN("[online] HELPED: {}'s sticky bomb does not go off by itself, an explosion of theirs is put on object {}", bot.name, o);
          g.Call(kAddOwnedExplosion, {bot.ped, F(at.x), F(at.y), F(at.z), 2, F(1.0f), 1, 0, F(0.6f)});
          Go(4);
          return false;
        }
        REXLOG_WARN("[online] SKIPPED: no explosion at object {} was seen, {} begins again", o, bot.name);
        Go(0);
        return false;
    }
  }

  bool Work() {
    switch (h.kind) {
      case Kind::kSafe: return Safe();
      case Kind::kHack: return Hack();
      case Kind::kPanel: return Panel();
      case Kind::kCards: return Cards();
      case Kind::kCash: return Cash();
      case Kind::kClone: return Clone();
      case Kind::kDrill: return Drill();
      case Kind::kLock: return Lock();
      case Kind::kBlast: return Blast();
      case Kind::kThermite: return Thermite();
      default: h.plain = true; return Pretend("PROP_HUMAN_PARKING_METER", 10000);
    }
  }
  // The script writes down who works on it only for what it does with the hands: not for shooting, charges and cards.
  bool Claims() const { return h.kind != Kind::kLock && h.kind != Kind::kBlast && h.kind != Kind::kCards; }
};

}  // namespace

bool PlayersReader(const Mission& m, uint32_t player, uint32_t object_index) { return KindOf(m, object_index) == Kind::kCards && PlayerAtReader(m, player, object_index); }

// A lock is shot from wherever it is in sight: nobody climbs up to it for that.
bool LockInSight(const Mission& m, uint32_t player, uint32_t object_index) {
  if (KindOf(m, object_index) != Kind::kLock) return false;
  const uint32_t lock = m.Thing(m.Get(14092)), ped = g_match.bots[player - 1].ped;
  return lock && m.g.Exists(lock) && !m.g.Call(kGetVehiclePedIsIn, {ped, 0}) && Distance(m.g.Coords(ped), m.g.Coords(lock)) < kLockInSight && m.g.Call(kHasEntityClearLosToEntity, {ped, lock, 17});
}

float HandsReach(const Mission& m, uint32_t object_index) {
  // Who has begun may move about: away from what blows up, to where a lock can be seen.
  const bool begun = std::any_of(g_hands.begin(), g_hands.end(), [&](const Hands& h) { return h.kind != Kind::kNone && h.index == object_index && h.step > 0; });
  switch (KindOf(m, object_index)) {
    case Kind::kLock: return begun ? kLockInSight : 9.0f;
    case Kind::kBlast: return begun ? 25.0f : 6.0f;
    default: return begun ? 4.0f : 2.5f;
  }
}

bool HandsOn(const Mission& m, uint32_t player, uint32_t object_index, uint32_t object, uint32_t now) {
  Bot* bot = BotAt(player);
  if (!bot || player >= kMaxPlayers || !object) return false;
  const Game& g = m.g;
  const uint32_t o = object_index;
  if (g_hands[player].kind != Kind::kNone && (g_hands[player].index != o || g_hands[player].object != object)) DropHands(m, player);
  Hands& h = g_hands[player];
  Worker w{m, g, player, o, object, now, *bot, h};
  if (h.kind == Kind::kNone) {
    const Kind kind = KindOf(m, o);
    // One at a time: whoever the host has written down.
    if (kind != Kind::kCards && m.Get(12235 + o) != kNone && m.Get(12235 + o) != player && m.Slot(m.Get(12235 + o) % kMaxPlayers, kWorksOn) == o) {
      g_errands[player].on = false;
      return false;
    }
    h = {}, h.kind = kind, h.index = o, h.object = object, h.began = h.since = h.last = now;
    m.Slot(player, kThrough, kNone);
    if (o < 32) w.Bits(kGaveUp, 1u << o, false), w.Bits(kFailed, 1u << o, false);
    REXLOG_INFO("[online] {} begins with {} (object {}, bits {:x}, model {:x})", bot->name, kNames[int(kind)], o, WorkBits(g, o), WorkModel(g, o));
    if (kind == Kind::kUnknown) REXLOG_WARN("[online] SKIPPED: nobody has looked at this kind of work; {} only poses", bot->name);
  }
  // Something came between, a fight: the clips are gone, what has been done stays.
  if (!h.done && h.step && now - h.last > 1500 && h.kind != Kind::kLock && h.kind != Kind::kBlast) {
    const bool burns = h.kind == Kind::kThermite && h.step >= 2;
    REXLOG_INFO("[online] {} comes back to {} after {} ms", bot->name, kNames[int(h.kind)], now - h.last);
    if (!burns) {
      // The numbers found and the boards solved stay found.
      if (h.step == 100 || (h.step == 2 && (h.kind == Kind::kHack || h.kind == Kind::kSafe))) h.did += h.last - h.since;
      w.PutAway();
      h.scene = h.cart = h.sound = kNone, h.there = false, h.walks = h.asked = 0;
      w.Go(0);
    }
  }
  h.last = now;
  if (!h.done) {
    m.Slot(player, kNearThing, o);
    if (w.Claims()) m.Slot(player, kWorksOn, o);
    g_errands[player].since = now;  // nobody is late while they work
    if (!w.Work()) return false;
    if (g_hands[player].kind == Kind::kNone) return false;
    m.Slot(player, kThrough, o), m.Slot(player, kWorksOn, kNone);
    if (h.kind == Kind::kDrill || h.kind == Kind::kCash)
      m.Slot(player, kTimeSpent, now - h.began);
    else
      m.Add(player, kTimeSpent, now - h.began);
    if (h.kind == Kind::kDrill || h.kind == Kind::kCash || h.kind == Kind::kHack) m.Add(player, kTimesWorked, 1);
    w.PutAway();
    h.done = true;
  }
  if (!Done(m, player, kWorkDone, o, now)) return false;
  REXLOG_INFO("[online] {} is through with {} after {} s", bot->name, kNames[int(h.kind)], (now - h.began) / 1000);
  if (m.Slot(player, kNearThing) == o) m.Slot(player, kNearThing, kNone);
  h = {};
  return true;
}

void DropHands(const Mission& m, uint32_t player) {
  Bot* bot = BotAt(player);
  if (!bot || player >= kMaxPlayers || g_hands[player].kind == Kind::kNone) return;
  Hands& h = g_hands[player];
  if (!h.done) {
    Worker w{m, m.g, player, h.index, h.object, h.last, *bot, h};
    REXLOG_INFO("[online] {} leaves {} at step {}", bot->name, kNames[int(h.kind)], h.step);
    w.PutAway();
    if (m.Slot(player, kNearThing) == h.index) m.Slot(player, kNearThing, kNone);
    if (m.Slot(player, kWorksOn) == h.index) m.Slot(player, kWorksOn, kNone);
    if (h.kind == Kind::kDrill && h.told) w.Send({137, player, 1});
    if (h.kind == Kind::kCards || h.kind == Kind::kPanel) {
      w.Bits(Mission::kBits, kSwiped | kAtReader, false);
      m.Slot(player, kCardStage, kNone), m.Slot(player, kCardWent, kNone);
    }
  }
  h = {};
}

void ForgetHands() { g_hands = {}; }

}  // namespace gtav::online::bots
