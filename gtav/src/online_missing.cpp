// gtav - online jobs without the add-on packs they were made for (--xlive_local).
//
// The jobs were edited for years, and use models, cutscenes, animations, effects and sounds of packs
// that may not be on this device. The online scripts wait for each of them without ever giving up,
// because the title does not let anyone online without the packs. So here the commands that load
// things have an answer for a thing that is in none of the game's files:
//   models     a similar one is loaded and made; the scripts are told it is the one they asked for,
//              because they treat some things (a camera, a deposit box) by their model
//   the rest   "it has loaded": the script goes on, and that sound or effect is not there
// With the packs installed nothing here does anything: everything is asked for first.

#include "online_missing.h"

#include "online_bots_game.h"

#include <iterator>
#include <mutex>
#include <set>
#include <utility>

namespace gtav::online::missing {

using bots::Game;
using bots::Joaat;
using bots::rd;
using bots::wr;

namespace {

// ---- models -------------------------------------------------------------------------------------

struct StandIn {
  uint32_t wanted, shown;
};
constexpr StandIn kStandIns[] = {
    // Cameras to shoot, and the box that is drilled open.
    {Joaat("hei_prop_bank_cctv_01"), Joaat("prop_cctv_cam_06a")},
    {Joaat("hei_prop_bank_cctv_02"), Joaat("prop_cctv_cam_07a")},
    {Joaat("hei_prop_heist_safedeposit"), Joaat("prop_security_case_01")},
    {Joaat("hei_prop_heist_safedepdoor"), Joaat("prop_ld_keypad_01")},
    {Joaat("hei_prop_heist_deposit_box"), Joaat("prop_security_case_01")},
    // The container a car is taken from.
    {Joaat("hei_prop_cntrdoor_mph_l"), Joaat("prop_cntrdoor_ld_l")},
    {Joaat("hei_prop_cntrdoor_mph_r"), Joaat("prop_cntrdoor_ld_r")},
    {Joaat("hei_prop_container_lock"), Joaat("prop_cs_padlock")},
    // The gates of the bank.
    {0xF2C06AFF, Joaat("v_ilev_bk_gate")},
    {0x2C841B21, Joaat("v_ilev_bk_gate2")},
    {0xA6185112, Joaat("v_ilev_bk_safegate")},
    // Junction boxes, which the loader takes for those of a pack.
    {0x0AD9D82F, Joaat("prop_elecbox_24")},
    {0x01282769, Joaat("prop_elecbox_24b")},
    // What people hold and put down at work.
    {Joaat("hei_prop_heist_thermite"), Joaat("prop_bomb_01")},
    {Joaat("hei_prop_heist_thermite_flash"), Joaat("prop_bomb_01")},
    {0xC7B48DFF, Joaat("prop_cs_duffel_01")},  // the bag on the back
    {0x01282D5C, Joaat("prop_ld_keypad_01")},  // the drilled hole
    {Joaat("hei_prop_heist_drill"), Joaat("prop_ld_keypad_01")},
    {Joaat("hei_prop_heist_cash_pile"), Joaat("prop_drug_package")},
    {Joaat("hei_prop_hei_id_bio"), Joaat("prop_ld_keypad_01")},
    {Joaat("hei_prop_hst_laptop"), Joaat("prop_laptop_01a")},
    {Joaat("hei_prop_heist_card_hack_02"), Joaat("prop_ld_keypad_01")},
    // What vehicles carry.
    {Joaat("hei_prop_heist_weed_pallet_02"), Joaat("prop_box_wood04a")},
    {0x6BADA9DA, Joaat("prop_box_ammo04a")},
    {0x4CEAE56A, Joaat("prop_box_ammo04a")},
    {0x189B03B6, Joaat("prop_box_ammo04a")},
    {Joaat("hei_prop_heist_transponder"), Joaat("prop_box_ammo07a")},
    {Joaat("hei_prop_drug_statue_stack"), Joaat("prop_box_wood03a")},
    {Joaat("hei_prop_heist_tub_truck"), Joaat("prop_box_wood04a")},
    {Joaat("hei_prop_heist_emp"), Joaat("prop_box_ammo07a")},
    {Joaat("hei_prop_hei_ammo_pile_02"), Joaat("prop_box_ammo04a")},
    {Joaat("hei_prop_hei_ammo_pile"), Joaat("prop_box_ammo04a")},
    {Joaat("hei_prop_crate_stack_01"), Joaat("prop_box_wood03a")},
    {Joaat("hei_prop_hei_skid_chair"), Joaat("prop_off_chair_01")},
    // Doors of homes. Their scripts wait for these without an end, with the controls off.
    {Joaat("hei_v_ilev_fh_heistdoor2"), Joaat("v_ilev_mp_mid_frontdoor")},  // inside, of the big flats
    {Joaat("hei_heist_apart2_door"), Joaat("v_ilev_mp_mid_frontdoor")},
    {0x3B6561BF, Joaat("v_ilev_mp_mid_frontdoor")},  // outside, by building
    {0x67DBE3A8, Joaat("v_ilev_mp_mid_frontdoor")},
    {0xB7B3ED9B, Joaat("v_ilev_mp_mid_frontdoor")},
    {0xC3F13FCC, Joaat("prop_ld_keypad_01")},  // holds a door shut, and is not seen
    // People the scripts know by their model.
    {Joaat("s_m_m_fibsec_01"), Joaat("s_m_m_ciasec_01")},
    {Joaat("ig_rashcosvki"), Joaat("s_m_y_prisoner_01")},
    {Joaat("ig_money"), Joaat("a_m_y_busicas_01")},
};

constexpr uint32_t kIsModelInCdimage = 0x82CF0B50, kGetEntityModel = 0x82CB2690, kIsPedModel = 0x82D0C350,
                   kIsVehicleModel = 0x82D4E0E8;

struct Command {
  uint32_t address;
  uint8_t model;       // which argument is a model; a vector is three
  bool makes = false;  // answers something of that model
};
constexpr Command kModelCommands[] = {
    {0x82CF0CC0, 0},        // REQUEST_MODEL
    {0x82CF0A90, 0},        // HAS_MODEL_LOADED
    {0x82CF0AE0, 0},        // SET_MODEL_AS_NO_LONGER_NEEDED
    {kIsModelInCdimage, 0},
    {0x82CF0BC0, 0},        // IS_MODEL_VALID
    {0x82CF0C48, 0},        // IS_MODEL_A_VEHICLE
    {0x82CF0CD0, 0},        // HAS_COLLISION_FOR_MODEL_LOADED
    {0x82C88388, 0},        // GET_MODEL_DIMENSIONS
    {0x82D31548, 0},        // GET_VEHICLE_MODEL_NUMBER_OF_SEATS
    {0x82D1E4A0, 0, true},  // CREATE_OBJECT
    {0x82D1E4B0, 0, true},  // CREATE_OBJECT_NO_OFFSET
    {0x82CF97B0, 5, true},  // CREATE_PORTABLE_PICKUP(kind, at, on the ground, model)
    {0x82CF9810, 5, true},  // CREATE_NON_NETWORKED_PORTABLE_PICKUP
    {0x82CF9790, 6, true},  // CREATE_AMBIENT_PICKUP(kind, at, flags, value, model ..)
    {0x82CE60F0, 1, true},  // CREATE_PED(kind, model ..)
    {0x82D1F6E8, 2, true},  // CREATE_PED_INSIDE_VEHICLE(vehicle, kind, model ..)
    {0x82D5CBC8, 0, true},  // CREATE_VEHICLE
    {0x82CF9418, 4, true},  // GET_CLOSEST_OBJECT_OF_TYPE(at, radius, model ..)
    {0x82CE35F0, 4},        // DOES_OBJECT_OF_TYPE_EXIST_AT_COORDS(at, radius, model ..)
    {0x82D5F218, 4, true},  // GET_CLOSEST_VEHICLE(at, radius, model ..)
    {0x82CE2F90, 1},        // ADD_DOOR_TO_SYSTEM(door, model ..)
    {0x82CE33F0, 3},        // DOOR_SYSTEM_FIND_EXISTING_DOOR(at, model ..)
    {0x82C814F0, 0},        // LINK_NAMED_RENDERTARGET
    {0x82C81560, 0},        // IS_NAMED_RENDERTARGET_LINKED
};

struct Made {
  uint32_t wanted, shown;
};
std::unordered_map<uint32_t, Made> g_made;  // by script handle, which is not used again for long
PPCFunc* g_model_commands[std::size(kModelCommands)] = {};
PPCFunc *g_get_entity_model = nullptr, *g_is_ped_model = nullptr, *g_is_vehicle_model = nullptr;

uint32_t Arg(const uint8_t* base, uint32_t call, uint32_t i) { return rd(base, rd(base, call + 8) + 4 * i); }
void SetArg(uint8_t* base, uint32_t call, uint32_t i, uint32_t v) { wr(base, rd(base, call + 8) + 4 * i, v); }
uint32_t Result(const uint8_t* base, uint32_t call) { return rd(base, rd(base, call)); }
void Answer(uint8_t* base, uint32_t call, uint32_t v) { wr(base, rd(base, call), v); }

const StandIn* Find(uint32_t model) {
  static const auto table = [] {
    std::unordered_map<uint32_t, const StandIn*> t;
    for (const StandIn& s : kStandIns) t.emplace(s.wanted, &s);
    return t;
  }();
  const auto it = table.find(model);
  return it == table.end() ? nullptr : it->second;
}

void Say(const char* what, std::string name) {
  static std::mutex mutex;
  static std::set<std::string> said;
  std::lock_guard lock(mutex);
  if (said.insert(what + name).second) REXLOG_INFO("[online] {} not in the game's files: {}", what, name);
}

// Asks one of the game's own commands something, whatever stands in its place in the table.
uint32_t Ask(PPCContext& ctx, uint8_t* base, PPCFunc* command, uint32_t argument) {
  const PPCContext saved = ctx;
  const uint32_t call = Game{ctx, base}.CallFrame(), argv = call + 112, result = call + 176;
  for (uint32_t i = 0; i < 112; i += 4) wr(base, call + i, 0);
  wr(base, call, result), wr(base, call + 4, 1), wr(base, call + 8, argv);
  wr(base, argv, argument), wr(base, result, 0);
  ctx.r1.u32 = (ctx.r1.u32 - 768) & ~15u;
  ctx.r3.u64 = call;
  command(ctx, base);
  ctx = saved;
  return rd(base, result);
}

template <size_t I>
void ModelCommand(PPCContext& ctx, uint8_t* base) {
  constexpr Command c = kModelCommands[I];
  const uint32_t call = ctx.r3.u32, model = Arg(base, call, c.model);
  const StandIn* s = Find(model);
  static PPCFunc* there = [] {  // the game's own, not this
    for (size_t i = 0; i < std::size(kModelCommands); i++)
      if (kModelCommands[i].address == kIsModelInCdimage) return g_model_commands[i];
    return static_cast<PPCFunc*>(nullptr);
  }();
  if (!s || !there || Ask(ctx, base, there, model)) return g_model_commands[I](ctx, base);
  Say("a model", fmt::format("{:08X}, {:08X} in its place", s->wanted, s->shown));
  SetArg(base, call, c.model, s->shown);  // not put back: the answer may be in the same place
  g_model_commands[I](ctx, base);
  if constexpr (c.makes) {
    if (g_made.size() > 2000) g_made.clear();
    if (const uint32_t entity = Result(base, call)) g_made[entity] = {s->wanted, s->shown};
  }
}

const Made* MadeFor(PPCContext& ctx, uint8_t* base, uint32_t entity) {
  const auto it = g_made.find(entity);
  if (it == g_made.end() || Ask(ctx, base, g_get_entity_model, entity) != it->second.shown) return nullptr;
  return &it->second;
}

void GetEntityModel(PPCContext& ctx, uint8_t* base) {
  const uint32_t call = ctx.r3.u32, entity = Arg(base, call, 0);
  if (const Made* m = MadeFor(ctx, base, entity)) return Answer(base, call, m->wanted);
  g_get_entity_model(ctx, base);
}

void IsOfModel(PPCContext& ctx, uint8_t* base, PPCFunc* original) {
  const uint32_t call = ctx.r3.u32;
  if (const Made* m = MadeFor(ctx, base, Arg(base, call, 0))) return Answer(base, call, Arg(base, call, 1) == m->wanted);
  original(ctx, base);
}
void IsPedModel(PPCContext& ctx, uint8_t* base) { IsOfModel(ctx, base, g_is_ped_model); }
void IsVehicleModel(PPCContext& ctx, uint8_t* base) { IsOfModel(ctx, base, g_is_vehicle_model); }

// ---- cutscenes ----------------------------------------------------------------------------------

constexpr uint32_t kIsCutsceneActive = 0x82C78A68;
std::string g_scene;  // asked for, and in none of the game's files

PPCFunc *g_request_cutscene = nullptr, *g_request_cutscene_parts = nullptr, *g_has_cutscene_loaded = nullptr,
        *g_can_request_cutscene_assets = nullptr, *g_start_cutscene = nullptr, *g_start_cutscene_at = nullptr,
        *g_remove_cutscene = nullptr;

void RequestScene(PPCContext& ctx, uint8_t* base, PPCFunc* original) {
  const uint32_t call = ctx.r3.u32, name = Arg(base, call, 0);
  Game g{ctx, base};
  const bool other = g.Call(kIsCutsceneActive, {}) != 0;
  original(ctx, base);
  if (other || !name) return;
  g_scene = g.Call(kIsCutsceneActive, {}) ? "" : reinterpret_cast<const char*>(base + name);
  if (!g_scene.empty()) Say("a cutscene", g_scene);
}
void RequestCutscene(PPCContext& ctx, uint8_t* base) { RequestScene(ctx, base, g_request_cutscene); }
void RequestCutsceneParts(PPCContext& ctx, uint8_t* base) { RequestScene(ctx, base, g_request_cutscene_parts); }

// "Yes" while such a cutscene is asked for.
void SceneYes(PPCContext& ctx, uint8_t* base, PPCFunc* original) {
  if (g_scene.empty()) return original(ctx, base);
  Answer(base, ctx.r3.u32, 1);
}
void HasCutsceneLoaded(PPCContext& ctx, uint8_t* base) { SceneYes(ctx, base, g_has_cutscene_loaded); }
void CanRequestCutsceneAssets(PPCContext& ctx, uint8_t* base) { SceneYes(ctx, base, g_can_request_cutscene_assets); }
void StartCutscene(PPCContext& ctx, uint8_t* base) {
  if (g_scene.empty()) g_start_cutscene(ctx, base);
}
void StartCutsceneAt(PPCContext& ctx, uint8_t* base) {
  if (g_scene.empty()) g_start_cutscene_at(ctx, base);
}
void RemoveCutscene(PPCContext& ctx, uint8_t* base) {
  g_scene.clear();
  g_remove_cutscene(ctx, base);
}

// ---- animations, effects, pictures, sounds ------------------------------------------------------

// The game's own look-ups of a hashed name in its stores: -1 (or 0 for the sets of clips) for none.
uint32_t LookUp(PPCContext& ctx, uint8_t* base, uint32_t function, uint32_t r3, uint32_t r4) {
  static std::unordered_map<uint32_t, PPCFunc*> functions;
  PPCFunc*& fn = functions[function];
  if (!fn) fn = REX_KERNEL_STATE()->function_dispatcher()->GetFunction(function);
  if (!fn) return 1;
  const PPCContext saved = ctx;
  ctx.r1.u32 = (ctx.r1.u32 - 768) & ~15u;
  ctx.r3.u64 = r3, ctx.r4.u64 = r4;
  fn(ctx, base);
  const uint32_t r = ctx.r3.u32;
  ctx = saved;
  return r;
}
bool TexturesExist(PPCContext& ctx, uint8_t* base, uint32_t name) {
  return LookUp(ctx, base, 0x82D5C1A0, 0x83E2B82C, name) != uint32_t(-1);
}
bool ClipSetExists(PPCContext& ctx, uint8_t* base, uint32_t name) {
  const uint32_t at = Game{ctx, base}.Scratch();
  wr(base, at, name);
  return LookUp(ctx, base, 0x835ECC40, at, 0) != 0;
}
bool CutFileExists(PPCContext& ctx, uint8_t* base, uint32_t name) {
  const uint32_t at = Game{ctx, base}.Scratch();
  wr(base, at, name);
  return LookUp(ctx, base, 0x824D5CF8, 0x83A6BEF4, at) != uint32_t(-1);
}
bool EffectsExist(PPCContext&, uint8_t* base, uint32_t name) {
  constexpr uint32_t kStore = 0x83E1A300;  // chains of {hash, slot, next} from a table of heads
  const uint32_t heads = rd(base, kStore + 100), items = rd(base, kStore + 96), many = rd(base, kStore + 104) >> 16;
  const auto half = [&](uint32_t at) { return uint32_t(base[at]) << 8 | base[at + 1]; };
  if (!many || !heads || !items) return true;
  for (uint32_t i = half(heads + 2 * (name % many)), left = 65536; i != 0xFFFF && left; left--) {
    if (rd(base, items + 8 * i) == name) return true;
    i = half(items + 8 * i + 6);
  }
  return false;
}

// Loaded: when the game says so, or when there is no such thing.
template <PPCFunc*& Original, bool (*Exists)(PPCContext&, uint8_t*, uint32_t)>
void HasLoaded(PPCContext& ctx, uint8_t* base) {
  const uint32_t call = ctx.r3.u32, name = Arg(base, call, 0);
  Original(ctx, base);
  if (!name || Result(base, call)) return;
  const char* text = reinterpret_cast<const char*>(base + name);
  if (Exists(ctx, base, Joaat(text))) return;
  Say("something", text);
  Answer(base, call, 1);
}

PPCFunc *g_has_textures = nullptr, *g_has_clip_set = nullptr, *g_has_cut_file = nullptr, *g_has_effects = nullptr,
        *g_has_screen = nullptr, *g_request_sounds = nullptr;

// The movies of the screens, by the number a script has for them: one that is not in the files has no
// place in their store. A number that is no movie (0 before the script asks for one) is not missing,
// it is only not loaded yet: the phone waits for its screen that way before it shows who is calling.
bool ScreenExists(uint8_t* base, uint32_t movie) {
  constexpr uint32_t kOfScripts = 0x83B53200, kMovies = 0x839F7F10, kPlace = 128, kMost = 50;
  if (movie < 1 || movie > 10) return true;
  const uint32_t place = rd(base, kOfScripts + 64 * (movie - 1));
  return place >= kMost || rd(base, rd(base, kMovies) + 432 * place + kPlace) != uint32_t(-1);
}

void HasScreen(PPCContext& ctx, uint8_t* base) {
  const uint32_t call = ctx.r3.u32, movie = Arg(base, call, 0);
  g_has_screen(ctx, base);
  if (!Result(base, call) && !ScreenExists(base, movie)) Answer(base, call, 1);
}

// The end of a heist has three movies of its own. Those of every other job do the same and know the
// same calls, but do not say how far they are: 1 it is up, 3 it goes, 5 it is gone.
PPCFunc *g_request_screen = nullptr, *g_get_screen_flag = nullptr, *g_reset_screen_flag = nullptr, *g_add_text = nullptr;
bool g_other_wall = false;
uint32_t g_wall_at = 0;
constexpr uint32_t kWallFlag = 10;

void RequestScreen(PPCContext& ctx, uint8_t* base) {
  const uint32_t call = ctx.r3.u32, name = Arg(base, call, 0);
  g_request_screen(ctx, base);
  if (!name || !Result(base, call) || ScreenExists(base, Result(base, call))) return;
  const std::string text = reinterpret_cast<const char*>(base + name);
  Say("a screen", text);
  if (!text.starts_with("HEIST_CELEBRATION")) return;
  const Game g{ctx, base};
  wr(base, g.Scratch(), Result(base, call));
  g.Call(0x82C7E750 /* SET_SCALEFORM_MOVIE_AS_NO_LONGER_NEEDED */, {g.Scratch()});
  const std::string other = "MP" + text.substr(5);
  std::copy_n(other.c_str(), other.size() + 1, reinterpret_cast<char*>(base + g.Scratch()));
  Answer(base, call, g.Call(0x82C7E650, {g.Scratch()}));
  g_other_wall = true;
}

// The colour of the heists' wall is not one they know: its letters would be as dark as the wall. The
// text stands in the script's own memory, so once is enough.
void AddText(PPCContext& ctx, uint8_t* base) {
  constexpr std::string_view kTheirs = "HUD_COLOUR_HSHARD", kKnown = "HUD_COLOUR_BLACK";
  if (const uint32_t text = g_other_wall ? Arg(base, ctx.r3.u32, 0) : 0) {
    char* at = reinterpret_cast<char*>(base + text);
    if (std::string_view(at, strnlen(at, 32)) == kTheirs) std::copy_n(kKnown.data(), kKnown.size() + 1, at);
  }
  g_add_text(ctx, base);
}

// The wall's numbers are holes in it: what is behind must be bright. The heists have effects of their
// own for that; where one is not in the files, the one of every other job is played.
PPCFunc *g_play_effect = nullptr, *g_stop_effect = nullptr, *g_is_effect_on = nullptr;
constexpr uint32_t kPlayEffect = 0x82C7EEA8, kStopEffect = 0x82C7EF20, kIsEffectOn = 0x82C7EF68;
std::string g_effect;  // of the heist, played by another
bool g_effect_asked = false;
std::string g_new_effect;  // of the heist, just begun: whether it runs shows a few frames later
uint32_t g_new_effect_frame = 0;

const char* OtherEffect(std::string_view name) {
  return !name.starts_with("HeistCeleb") ? nullptr : name.starts_with("HeistCelebFail") ? "MP_Celeb_Lose" : "MP_Celeb_Win";
}

bool OnOtherEffect(const Game& g, uint32_t what, const char* name, std::initializer_list<uint32_t> more = {}) {
  std::copy_n(name, strlen(name) + 1, reinterpret_cast<char*>(g.base + g.Scratch()));
  return more.size() ? g.Call(what, {g.Scratch(), 0, 1}) : g.Call(what, {g.Scratch()});
}

void PlayEffect(PPCContext& ctx, uint8_t* base) {
  const uint32_t name = Arg(base, ctx.r3.u32, 0);
  g_play_effect(ctx, base);
  const char* text = name ? reinterpret_cast<const char*>(base + name) : "";
  if (OtherEffect(text)) g_new_effect = text, g_new_effect_frame = Game{ctx, base}.Frame();
}

void IsEffectOn(PPCContext& ctx, uint8_t* base) {
  const uint32_t call = ctx.r3.u32, name = Arg(base, call, 0);
  g_is_effect_on(ctx, base);
  if (!name || Result(base, call)) return;
  const std::string_view asked = reinterpret_cast<const char*>(base + name);
  if (g_effect == asked && !g_effect.empty()) Answer(base, call, 1), g_effect_asked = true;
  if (g_new_effect == asked && !g_new_effect.empty()) Answer(base, call, 1);
}

// Stopped by who asked first: the others only make room for the heist's next one, which is the same.
void StopEffect(PPCContext& ctx, uint8_t* base) {
  const uint32_t name = Arg(base, ctx.r3.u32, 0);
  const bool ours = g_effect_asked && name && g_effect == reinterpret_cast<const char*>(base + name);
  g_stop_effect(ctx, base);
  if (name && g_new_effect == reinterpret_cast<const char*>(base + name)) g_new_effect.clear();
  if (!ours) return;
  const char* other = OtherEffect(g_effect);
  g_effect.clear();
  g_effect_asked = false;
  OnOtherEffect(Game{ctx, base}, kStopEffect, other);
}

void ResetScreenFlag(PPCContext& ctx, uint8_t* base) {
  if (Arg(base, ctx.r3.u32, 0) == kWallFlag) g_wall_at = Game{ctx, base}.Call(bots::kGetNetworkTime, {});
  g_reset_screen_flag(ctx, base);
}

void GetScreenFlag(PPCContext& ctx, uint8_t* base) {
  constexpr uint32_t kCelebrations = Joaat("celebrations"), kLasts = 309 + 81, kNothingMore = 8000;  // at its end
  const uint32_t call = ctx.r3.u32, flag = Arg(base, call, 0);
  g_get_screen_flag(ctx, base);
  const Game g{ctx, base};
  const uint32_t thread = g.Thread();
  if (!g_other_wall || flag != kWallFlag || !thread || rd(base, thread + 176) != kCelebrations) return;
  const uint32_t up = g.Call(bots::kGetNetworkTime, {}) - g_wall_at, lasts = std::clamp(rd(base, rd(base, thread + 84) + 4 * kLasts), 14000u, 68000u) - kNothingMore;
  Answer(base, call, up < 700 ? 0 : up < lasts ? 1 : up < lasts + 1000 ? 3 : 5);
}

void RequestSounds(PPCContext& ctx, uint8_t* base) {  // answers whether they are there
  const uint32_t call = ctx.r3.u32, name = Arg(base, call, 0);
  g_request_sounds(ctx, base);
  if (!name || Result(base, call)) return;
  const std::string_view text = reinterpret_cast<const char*>(base + name);
  // There is no look-up for these; the packs' banks have the pack in their name.
  if (!text.starts_with("DLC_MPHEIST")) return;
  Say("sounds", std::string(text));
  Answer(base, call, 1);
}

// The winner scene after a job, and the people in the stories of the jobs, wait for animations. "It
// has loaded" lets the script go on, and that animation is not played. Hands-on work is something
// else: its script counts on the animation to come to an end. That goes on waiting, and online_bots
// does the work in another way.
constexpr uint32_t kDoesAnimDictExist = 0x82CF0D68;
PPCFunc *g_has_anim_dict_loaded = nullptr, *g_does_anim_dict_exist = nullptr;
constexpr std::string_view kWork[] = {"@hostages@", "grab_cash", "money_grab", "@keycards", "@drilling", "@emp@hack_door",
                                      "ornate_bank@hack", "thermal_charge", "mp_heists@keypad@", "bank_vault_door"};
uint32_t g_work = 0, g_work_at = 0;

void HasAnimDictLoaded(PPCContext& ctx, uint8_t* base) {
  const uint32_t call = ctx.r3.u32, name = Arg(base, call, 0);
  g_has_anim_dict_loaded(ctx, base);
  if (!name || Result(base, call) || Ask(ctx, base, g_does_anim_dict_exist, name)) return;
  const std::string_view text = reinterpret_cast<const char*>(base + name);
  Say("animations", std::string(text));
  if (std::any_of(std::begin(kWork), std::end(kWork), [&](std::string_view w) { return text.find(w) != text.npos; })) {
    if (text.find("@hostages@") != text.npos) return;
    g_work = Joaat(text), g_work_at = Game{ctx, base}.Call(bots::kGetNetworkTime, {});
    return;
  }
  Answer(base, call, 1);
}

// ---- installing ---------------------------------------------------------------------------------

bool Replace(uint32_t address, PPCFunc* by, PPCFunc*& original) {
  auto* functions = REX_KERNEL_STATE()->function_dispatcher();
  original = functions->GetFunction(address);
  if (!original) {
    REXLOG_WARN("[online] script command {:08X} not found in the function table", address);
    return false;
  }
  functions->SetFunction(address, by);
  return true;
}

template <size_t... I>
void InstallModels(std::index_sequence<I...>) {
  (Replace(kModelCommands[I].address, ModelCommand<I>, g_model_commands[I]), ...);
}

}  // namespace

void EveryFrame(const Game& g) {
  if (g_new_effect.empty() || g.Frame() - g_new_effect_frame < 3 || !g.Thread()) return;
  const std::string name = std::exchange(g_new_effect, {});
  if (OnOtherEffect(g, kIsEffectOn, name.c_str())) return;
  Say("a screen effect", name.c_str());
  g_effect = name;
  const char* other = OtherEffect(name);
  if (!OnOtherEffect(g, kIsEffectOn, other)) OnOtherEffect(g, kPlayEffect, other, {0, 1});
}

bool CutsceneAskedFor() { return !g_scene.empty(); }
uint32_t WorkAskedFor(uint32_t now) { return g_work && now - g_work_at < 500 ? g_work : 0; }

void Install() {
  if (g_get_entity_model) return;
  Replace(kGetEntityModel, GetEntityModel, g_get_entity_model);
  Replace(kIsPedModel, IsPedModel, g_is_ped_model);
  Replace(kIsVehicleModel, IsVehicleModel, g_is_vehicle_model);
  InstallModels(std::make_index_sequence<std::size(kModelCommands)>{});
  Replace(0x82C78558, RequestCutscene, g_request_cutscene);
  Replace(0x82C785A8, RequestCutsceneParts, g_request_cutscene_parts);
  Replace(0x82C78608, HasCutsceneLoaded, g_has_cutscene_loaded);
  Replace(0x82C786E8, CanRequestCutsceneAssets, g_can_request_cutscene_assets);
  Replace(0x82C78860, StartCutscene, g_start_cutscene);
  Replace(0x82C788B0, StartCutsceneAt, g_start_cutscene_at);
  Replace(0x82C68F40, RemoveCutscene, g_remove_cutscene);
  Replace(0x82CB4890, HasLoaded<g_has_cut_file, CutFileExists>, g_has_cut_file);
  Replace(0x82CB5708, HasLoaded<g_has_textures, TexturesExist>, g_has_textures);
  Replace(0x82D1AA08, HasLoaded<g_has_clip_set, ClipSetExists>, g_has_clip_set);
  Replace(0x82D21228, HasLoaded<g_has_effects, EffectsExist>, g_has_effects);
  Replace(0x82C7E690, HasScreen, g_has_screen);
  Replace(0x82C7E650, RequestScreen, g_request_screen);
  Replace(0x82C83250, GetScreenFlag, g_get_screen_flag);
  Replace(0x82C83290, ResetScreenFlag, g_reset_screen_flag);
  Replace(0x82C808F8, AddText, g_add_text);
  Replace(kPlayEffect, PlayEffect, g_play_effect);
  Replace(kStopEffect, StopEffect, g_stop_effect);
  Replace(kIsEffectOn, IsEffectOn, g_is_effect_on);
  Replace(0x82C71878, RequestSounds, g_request_sounds);
  g_does_anim_dict_exist = REX_KERNEL_STATE()->function_dispatcher()->GetFunction(kDoesAnimDictExist);
  if (g_does_anim_dict_exist) Replace(0x82CF0DF0, HasAnimDictLoaded, g_has_anim_dict_loaded);
}

}  // namespace gtav::online::missing
