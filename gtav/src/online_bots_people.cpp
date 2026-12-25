// gtav - who the computer players are: names, ranks, faces, clothes, guns and cars, all made up at
// random; see online_bots.cpp.

#include <algorithm>
#include <bit>
#include <cctype>
#include <iterator>

#include <rex/cvar.h>

#include "online_bots_game.h"

REXCVAR_DECLARE(int32_t, gtav_online_bot_skill);

namespace gtav::online::bots {

namespace {

template <class List>
const auto& Pick(const List& list) { return list[size_t(Random(int(std::size(list))))]; }
bool OneIn(int n) { return Random(n) == 0; }

// ---- names --------------------------------------------------------------------------------------

constexpr const char* kFirst[] = {
    "Rusty",  "Turbo",  "Salty",  "Lazy",   "Neon",   "Mellow", "Grim",   "Lucky",  "Silent", "Funky",  "Dusty",  "Hyper",
    "Swift",  "Foggy",  "Brisk",  "Loud",   "Shady",  "Crisp",  "Vivid",  "Rapid",  "Sleepy", "Cosmic", "Tiny",   "Mighty",
    "Iron",   "Velvet", "Frozen", "Solar",  "Lunar",  "Atomic", "Pixel",  "Retro",  "Royal",  "Feral",  "Rogue",  "Stormy",
    "Smooth", "Spicy",  "Sneaky", "Groovy", "Epic",   "Quiet",  "Wild",   "Golden", "Copper", "Plaid",  "Static", "Burnt",
    "Chrome", "Misty",  "Hollow", "Bitter", "Jolly",  "Moody",  "Nimble", "Wobbly", "Cranky", "Fuzzy",  "Gloomy", "Zesty",
    "Arctic", "Desert", "Urban",  "Midnight"};
constexpr const char* kSecond[] = {
    "Otter",  "Bandit", "Pickle", "Falcon", "Waffle", "Moose",  "Comet",  "Badger", "Rocket", "Noodle", "Viper",  "Goose",
    "Tofu",   "Panda",  "Raven",  "Biscuit", "Mango", "Wombat", "Piston", "Cactus", "Yeti",   "Walrus", "Gecko",  "Nacho",
    "Bison",  "Cobra",  "Domino", "Ferret", "Goblin", "Hornet", "Jackal", "Kettle", "Lizard", "Magnet", "Nomad",  "Onion",
    "Pirate", "Quokka", "Ranger", "Saddle", "Toaster", "Urchin", "Wizard", "Zebra", "Anvil",  "Beetle", "Cleaver", "Dingo",
    "Ember",  "Fossil", "Gadget", "Hammer", "Igloo",  "Joker",  "Koala",  "Lobster", "Muffin", "Ninja", "Ostrich", "Parrot",
    "Raccoon", "Sniper", "Turnip", "Vulture", "Wrench", "Yak",  "Zombie", "Burrito", "Coyote", "Duck",  "Engine", "Flamingo"};
constexpr const char* kSound[] = {"ka",  "zo",  "ri",  "ven", "tor", "mal", "dex", "lu",  "mar", "os",  "bra", "quin", "tal",
                                  "shu", "vex", "ro",  "len", "jax", "mir", "dar", "fen", "gor", "hal", "il",  "ky",   "lor",
                                  "nex", "or",  "pax", "ren", "sol", "tev", "ul",  "vor", "wyn", "xan", "yor", "zed",  "el"};
constexpr const char* kTitle[] = {"Sir", "Mr", "Dr", "Lil", "Big", "Old", "The", "DJ", "El", "Capt", "Uncle", "King", "Its", "Not"};

std::string Lower(std::string s) {
  std::transform(s.begin(), s.end(), s.begin(), [](char c) { return char(std::tolower(uint8_t(c))); });
  return s;
}
std::string Spoken(int sounds) {
  std::string s;
  while (sounds-- > 0) s += Pick(kSound);
  s[0] = char(std::toupper(uint8_t(s[0])));
  return s;
}
std::string Number() {
  switch (Random(4)) {
    case 0: return std::to_string(1975 + Random(35));
    case 1: return std::to_string(100 + Random(900));
    default: return std::to_string(1 + Random(99));
  }
}

}  // namespace

// Letters, numbers and spaces, 15 at most, as a gamertag has: made-up words put together in the ways
// people do.
std::string RandomName() {
  for (;;) {
    const std::string a = Pick(kFirst), b = Pick(kSecond), made = Spoken(2 + Random(2));
    std::string name;
    switch (Random(16)) {
      case 0: name = a + b + Number(); break;
      case 1: name = a + " " + b; break;
      case 2: name = "x" + a + b + "x"; break;
      case 3: name = b + Number(); break;
      case 4: name = Lower(a + b); break;
      case 5: name = Lower(b) + Number(); break;
      case 6: name = made; break;
      case 7: name = made + Number(); break;
      case 8: name = made + " " + b; break;
      case 9: name = std::string(Pick(kTitle)) + " " + b; break;
      case 10: name = std::string(Pick(kTitle)) + made; break;
      case 11: name = "i" + a + b; break;
      case 12: name = a + made; break;
      case 13: name = Lower(made) + " " + Number(); break;
      case 14: name = std::string("xX ") + b + " Xx"; break;
      default:
        name = a + b;
        for (char& c : name) c = c == 'e' ? '3' : c == 'a' ? '4' : c == 'o' ? '0' : c == 'i' ? '1' : c;
    }
    if (name.size() >= 4 && name.size() <= 15) return name;
  }
}

// ---- the person ---------------------------------------------------------------------------------

// Tough unless asked otherwise: strong opponents of different strength, one in five a very strong
// one. All of them make mistakes.
float RandomSkill() {
  switch (REXCVAR_GET(gtav_online_bot_skill)) {
    case 1: return Random(0.05f, 0.3f);
    case 2: return Random(0.3f, 0.6f);
    case 4: return Random(0.9f, 1.0f);
    default: return Random(5) ? Random(0.55f, 0.85f) : Random(0.88f, 0.97f);
  }
}

Bot RandomPerson(uint32_t own_level) {
  Bot bot;
  bot.name = RandomName();
  bot.woman = Random(5) < 2;
  // Half of them of about the player's rank, the others of any.
  bot.level = uint32_t(OneIn(2) ? std::clamp(int(own_level) + Random(41) - 15, 1, 250) : 1 + Random(OneIn(4) ? 250 : 120));
  bot.skill = RandomSkill();
  bot.gun = uint32_t(Random(1 << 16));
  bot.follows_player = Random(3) != 0;
  // Two parents for the shape of the face, and two for the skin, of the character creator's.
  Look& look = bot.look;
  look.mother = uint32_t(21 + Random(21)), look.father = uint32_t(Random(21));
  look.skin_mother = uint32_t(21 + Random(21)), look.skin_father = uint32_t(Random(21));
  look.likeness = Random(0.0f, 1.0f), look.tone = Random(0.0f, 1.0f);
  return bot;
}

// ---- guns ---------------------------------------------------------------------------------------

// The gun somebody brings along where the job leaves it to them. Against a beginner only small ones.
uint32_t OwnGun(const Game& g, const Bot& bot) {
  static constexpr uint32_t kSmall[] = {Joaat("weapon_pistol"), Joaat("weapon_combatpistol"), Joaat("weapon_microsmg"), Joaat("weapon_sawnoffshotgun"), Joaat("weapon_appistol")};
  static constexpr uint32_t kAny[] = {
      Joaat("weapon_combatpistol"), Joaat("weapon_appistol"),      Joaat("weapon_microsmg"),     Joaat("weapon_smg"),
      Joaat("weapon_assaultsmg"),   Joaat("weapon_assaultrifle"),  Joaat("weapon_carbinerifle"), Joaat("weapon_advancedrifle"),
      Joaat("weapon_mg"),           Joaat("weapon_combatmg"),      Joaat("weapon_pumpshotgun"),  Joaat("weapon_sawnoffshotgun"),
      Joaat("weapon_assaultshotgun"), Joaat("weapon_sniperrifle"), Joaat("weapon_assaultrifle"), Joaat("weapon_carbinerifle")};
  const bool beginner = g.Global(PlayerInfo(0) + 184) < 12;
  return beginner ? kSmall[bot.gun % std::size(kSmall)] : kAny[bot.gun % std::size(kAny)];
}

// ---- looks --------------------------------------------------------------------------------------
// The game's own command for random clothes writes past its list when add-on packs have added to it,
// and spoils the memory after it. It also mixes parts that do not belong together. These are from
// the game's shops: tops with the arms and the shirt that go with them, and the colours there are.

namespace {

struct Garment {
  uint8_t piece;
  uint16_t colours;  // a bit each
  uint8_t arms = 0, under = 15;
};
constexpr uint16_t kAllColours = 0xFFFF, kCounted = 0;  // kCounted: as many as the game says
constexpr Garment kMenTops[] = {{0, 0x09BF},     {1, 0x59FB},          {9, 0xFCFF},          {3, kAllColours, 14, 0}, {7, kAllColours, 14, 1},
                                {6, 0x0B7B, 14, 2}, {12, 0x0FFF, 12},     {14, kAllColours, 12}, {8, 0x6401, 8}};
constexpr Garment kWomenTops[] = {{0, kAllColours}, {1, 0x4A77, 5},     {2, kAllColours, 2}, {3, 0x7C1F, 3},          {5, 0x0283, 4},
                                  {7, 0x0107, 5, 0}, {8, 0x1007, 5, 0}, {9, 0x7FFF},         {14, kAllColours, 14},   {10, 0xAC87, 5, 0}};
constexpr Garment kMenLegs[] = {{0, kAllColours}, {1, kAllColours}, {3, kAllColours}, {4, 0x0017}, {5, kAllColours}, {7, kAllColours}, {9, kAllColours}, {12, 0x10B1}};
constexpr Garment kWomenLegs[] = {{0, kAllColours}, {1, kAllColours}, {2, 0x0007}, {3, kAllColours}, {4, kAllColours}, {9, kAllColours}, {10, 0x0007}, {12, kAllColours}};
constexpr Garment kMenShoes[] = {{1, 0x0001}, {3, 0x0001}, {12, 0x0001}, {4, 0x0001}};
constexpr Garment kWomenShoes[] = {{1, 0x0001}, {3, 0x0001}, {6, 0x0001}};
// Hats: the later ones come with title updates and packs, and are asked for.
constexpr Garment kMenHats[] = {{2, 0x00FF},   {4, 0x0003},   {5, 0x0003},   {6, 0x00FF},  {7, 0x00FF},  {12, 0x0001}, {13, 0x00FF},
                                {14, 0x00FF},  {15, 0x00FF},  {20, kCounted}, {21, kCounted}, {22, kCounted}, {23, kCounted}, {24, kCounted},
                                {25, kCounted}, {26, kCounted}, {27, kCounted}, {41, kCounted}, {42, kCounted}, {51, kCounted}};
constexpr Garment kWomenHats[] = {{4, 0x00FF},   {5, 0x0003},   {6, 0x00FF},   {7, 0x00FF},   {9, 0x0003},   {13, 0x00FF},  {14, 0x00FF},
                                  {15, 0x00FF},  {20, kCounted}, {21, kCounted}, {22, kCounted}, {23, kCounted}, {24, kCounted},
                                  {25, kCounted}, {26, kCounted}, {40, kCounted}, {41, kCounted}, {50, kCounted}, {51, kCounted}};
constexpr uint8_t kMenGlasses[] = {1, 2, 3, 4, 5, 7, 8, 9, 10, 12, 13, 15, 16, 17, 18, 19, 20};
constexpr uint8_t kWomenGlasses[] = {0, 1, 2, 3, 4, 6, 7, 8, 9, 10, 11, 14, 16, 17, 18, 19, 20, 21};

uint8_t Colour(uint16_t of) {
  int left = Random(std::popcount(of));
  for (uint8_t c = 0; c < 16; c++)
    if (of >> c & 1 && !left--) return c;
  return 0;
}

enum : uint32_t { kHair = 2, kArms = 3, kLegs = 4, kShoes = 6, kUnder = 8, kTop = 11 };
enum : uint32_t { kOnHead = 0, kOnEyes = 1 };

void ChooseClothes(const Game& g, const Bot& bot, Look& look) {
  const auto wear = [&](uint32_t part, const Garment& garment) { look.clothes[part] = {garment.piece, Colour(garment.colours)}; };
  const Garment top = bot.woman ? Pick(kWomenTops) : Pick(kMenTops);
  look.clothes.fill({});
  wear(kTop, top);
  look.clothes[kArms][0] = top.arms, look.clothes[kUnder][0] = top.under;
  wear(kLegs, bot.woman ? Pick(kWomenLegs) : Pick(kMenLegs));
  wear(kShoes, bot.woman ? Pick(kWomenShoes) : Pick(kMenShoes));
  const auto counted = [&](uint32_t where, const Garment& garment) -> uint32_t {
    return garment.colours ? garment.colours : (1u << std::min(16u, g.Call(kGetNumberOfPedPropTextureVariations, {bot.ped, where, garment.piece}))) - 1;
  };
  bool covered = false;
  if (OneIn(3)) {
    const Garment hat = bot.woman ? Pick(kWomenHats) : Pick(kMenHats);
    if (const uint32_t colours = counted(kOnHead, hat)) look.worn[kOnHead] = {hat.piece, Colour(uint16_t(colours))}, covered = hat.piece != 15;
  }
  if (OneIn(4)) {
    const Garment glasses{bot.woman ? Pick(kWomenGlasses) : Pick(kMenGlasses), kCounted};
    if (const uint32_t colours = counted(kOnEyes, glasses)) look.worn[kOnEyes] = {glasses.piece, Colour(uint16_t(colours))};
  }
  const uint32_t hair = uint32_t(Random(covered ? 2 : 16)), shades = g.Call(kGetNumberOfPedTextureVariations, {bot.ped, kHair, hair});
  look.clothes[kHair] = {uint8_t(hair), uint8_t(shades ? Random(int(std::min(shades, 6u))) : 0)};
}

// Beards, eyebrows, age, make-up and marks: the character creator's.
void ChooseFace(const Game& g, const Bot& bot, Look& look) {
  enum { kBlemishes, kBeard, kEyebrows, kAge, kMakeUp, kBlush, kComplexion };
  const std::array<int, Look::kLayers> chance = bot.woman ? std::array<int, Look::kLayers>{15, 0, 100, 15, 60, 35, 30} : std::array<int, Look::kLayers>{20, 65, 100, 35, 4, 0, 30};
  for (uint32_t i = 0; i < Look::kLayers; i++) {
    const uint32_t kinds = g.Call(kGetPedHeadOverlayNum, {i});
    look.layers[i] = {uint8_t(kinds && Random(100) < chance[i] ? Random(int(std::min(kinds, 64u))) : 255), Random(i == kEyebrows || i == kBeard ? 0.75f : 0.4f, 1.0f)};
  }
}

// Of the tattoo shops', on the arms, chest and back.
void ChooseTattoos(const Game& g, const Bot& bot, Look& look) {
  if (!OneIn(3)) return;
  for (int n = 1 + Random(3), tries = 0; n > 0 && tries < 12; tries++) {
    const uint32_t which = Joaat(fmt::format("FM_Tat_{}_{:03}", bot.woman ? 'F' : 'M', Random(48)));
    constexpr uint32_t kNowhere = 6;
    if (g.Call(kGetPedDecorationZone, {kTattoos, which}) >= kNowhere) continue;
    look.tattoos[size_t(--n)] = which;
  }
}

}  // namespace

// The parents' blend, or what is on the skin (brows, beard, make-up): both, unless `skin` says which.
void PutOnFace(const Game& g, uint32_t ped, const Look& look, std::optional<bool> skin) {
  if (!skin.value_or(false))
    g.Call(kSetPedHeadBlendData, {ped, look.mother, look.father, 0, look.skin_mother, look.skin_father, 0, F(look.likeness), F(look.tone), F(0.0f), 0});
  if (!skin.value_or(true)) return;
  for (uint32_t i = 0; i < Look::kLayers; i++)
    if (look.layers[i].kind != 255) g.Call(kSetPedHeadOverlay, {ped, i, look.layers[i].kind, F(look.layers[i].strength)});
}

void DressUp(const Game& g, Bot& bot) {
  // The character creator's blend of parents, then clothes: random the first time, theirs later.
  Look& look = bot.look;
  g.Call(kSetPedDefaultComponentVariation, {bot.ped});
  PutOnFace(g, bot.ped, look, false);
  if (!look.chosen) ChooseClothes(g, bot, look), ChooseFace(g, bot, look), ChooseTattoos(g, bot, look);
  look.chosen = true;
  for (uint32_t c = 1; c < look.clothes.size(); c++)
    g.Call(kSetPedComponentVariation, {bot.ped, c, look.clothes[c][0], look.clothes[c][1], 0});
  for (uint32_t w = 0; w < look.worn.size(); w++)
    if (look.worn[w][0] != 255) g.Call(kSetPedPropIndex, {bot.ped, w, look.worn[w][0], look.worn[w][1], 1});
  PutOnFace(g, bot.ped, look, true);
  for (uint32_t tattoo : look.tattoos)
    if (tattoo) g.Call(kAddPedDecoration, {bot.ped, kTattoos, tattoo});
}

// A crash helmet for someone on a motorbike.
void PutOnHelmet(const Game& g, const Bot& bot) {
  constexpr int kHelmets[] = {16, 17, 18};
  g.Call(kSetPedPropIndex, {bot.ped, kOnHead, uint32_t(Pick(kHelmets)), uint32_t(Random(8)), 1});
}

// ---- cars ---------------------------------------------------------------------------------------

// What the garage does to a car, by chance: paint, plate, glass, wheels, parts, engine.
void Customise(const Game& g, uint32_t vehicle, uint32_t model) {
  struct Paints {
    uint8_t first, last;
  };
  static constexpr Paints kPaints[] = {{0, 11}, {27, 42}, {49, 55}, {61, 74}, {82, 84}, {88, 107}, {111, 112}, {134, 135}, {137, 137}, {141, 146}, {148, 155}};
  const auto paint = [] {
    int left = 0;
    for (const Paints& p : kPaints) left += p.last - p.first + 1;
    left = Random(left);
    for (const Paints& p : kPaints) {
      if (left <= p.last - p.first) return uint32_t(p.first + left);
      left -= p.last - p.first + 1;
    }
    return 0u;
  };
  const uint32_t body = paint();
  g.Call(kSetVehicleColours, {vehicle, body, OneIn(2) ? body : paint()});
  g.Call(kSetVehicleExtraColours, {vehicle, OneIn(2) ? paint() : body, OneIn(3) ? paint() : 156u});
  std::string plate;
  const auto digit = [] { return char('0' + Random(10)); };
  const auto letter = [] { return char('A' + Random(26)); };
  plate = {digit(), digit(), letter(), letter(), letter(), digit(), digit(), digit()};
  static const uint32_t text = GuestText(g.base, "", 0);
  GuestText(g.base, plate, text);
  g.Call(kSetVehiclePlateText, {vehicle, text});
  g.Call(kSetVehiclePlateKind, {vehicle, uint32_t(Random(5))});
  const bool bike = g.Call(kIsThisModelABike, {model}) != 0;
  if (!bike && !g.Call(kIsThisModelACar, {model})) return;
  if (!g.Call(kGetNumModKits, {vehicle})) return;
  g.Call(kSetVehicleModKit, {vehicle, 0});
  if (!bike) g.Call(kSetVehicleWindowTint, {vehicle, uint32_t(Random(6))});
  const auto fit = [&](uint32_t part) {
    if (const int kinds = int(g.Call(kGetNumVehicleMods, {vehicle, part})); kinds > 0) g.Call(kSetVehicleMod, {vehicle, part, uint32_t(Random(kinds)), 0});
  };
  constexpr uint32_t kFrontWheels = 23, kBackWheels = 24, kTurbo = 18, kXenon = 22;
  for (uint32_t part = 0; part <= 10; part++)
    if (OneIn(3)) fit(part);
  for (uint32_t part : {11u, 12u, 13u, 15u})
    if (OneIn(2)) fit(part);
  if (OneIn(2)) {
    g.Call(kSetVehicleWheelType, {vehicle, bike ? 6u : uint32_t(Random(6))});
    fit(kFrontWheels);
    if (bike) fit(kBackWheels);
  }
  if (OneIn(2)) g.Call(kToggleVehicleMod, {vehicle, kTurbo, 1});
  if (OneIn(3)) g.Call(kToggleVehicleMod, {vehicle, kXenon, 1});
}

}  // namespace gtav::online::bots
