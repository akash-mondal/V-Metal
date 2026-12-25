// gtav - what the player is doing by hand, for the touch controls.
//
// A button list (touch_prompts.cpp) says which buttons do something. Some work is not a matter of
// buttons: drilling takes two pressures at once, a safe's dial wants to be let go at the right
// moment, a golf swing is a pull and a flick. Here is which of these is going on and its live
// values, read from the words of the script that runs it. Nothing is written.

#include "online_bots.h"
#include "touch_prompts.h"

#include <algorithm>
#include <bit>
#include <cmath>
#include <string_view>

namespace gtav::touch_prompts {
namespace {

constexpr uint32_t kThreads = 0x83DDD928, kGlobalBlocks = 0x83DDD930;

uint32_t rd(const uint8_t* base, uint32_t at) {
  const uint8_t* p = base + at;
  return uint32_t(p[0]) << 24 | uint32_t(p[1]) << 16 | uint32_t(p[2]) << 8 | p[3];
}
constexpr uint32_t Hash(std::string_view s) {
  uint32_t h = 0;
  for (const char c : s) h += uint8_t(c >= 'A' && c <= 'Z' ? c + 32 : c), h += h << 10, h ^= h >> 6;
  h += h << 3, h ^= h >> 11;
  return h + (h << 15);
}

struct Words {
  const uint8_t* base;
  uint32_t statics = 0;
  int32_t S(uint32_t i) const { return int32_t(rd(base, statics + 4 * i)); }
  float F(uint32_t i) const { return std::bit_cast<float>(S(i)); }
  bool Bit(uint32_t i, int bit) const { return uint32_t(S(i)) >> bit & 1; }
  int32_t G(uint32_t i) const {
    const uint32_t block = rd(base, kGlobalBlocks + 4 * (i >> 18));
    return block ? int32_t(rd(base, block + 4 * (i & 0x3FFFF))) : 0;
  }
  bool GBit(uint32_t i, int bit) const { return uint32_t(G(i)) >> bit & 1; }
};

// The scripts with work of this kind, and how each one's words say what is going on.
void Mission(const Words& w, PGWork* out) {
  const uint32_t part = uint32_t(w.S(2535));
  if (part >= 32) return;
  const auto say = [&](int kind, int step, std::initializer_list<float> values = {}) {
    out->kind = kind, out->step = step;
    std::copy_n(values.begin(), std::min<size_t>(values.size(), 6), out->value);
  };
  if (w.Bit(6865, 13)) return say(PGWorkSteer, w.S(6609), {w.Bit(6865, 1) ? 1.0f : 0.0f});  // the circuit board
  if (w.Bit(6385, 1) && w.S(6390) < 3) return say(PGWorkDial, w.S(6390), {w.F(6428), w.Bit(6385, 7) ? 1.0f : 0.0f});
  if (w.Bit(19159, 0) && w.S(16431 + 140 * part) == 5) return say(PGWorkSwipe, 5);
  if (w.S(6521) == 3) {
    const uint32_t scene = uint32_t(w.S(6525)), camera = uint32_t(w.S(6523));
    if (scene < 5 && camera < 16 && w.GBit(1648850 + 1269 * scene + camera, 4)) return say(PGWorkCameras, int(camera));
  }
  const uint32_t object = uint32_t(w.S(16341 + 140 * part));
  if (object >= 40) return;
  const uint32_t what = uint32_t(w.G(1619026 + 84 * object));
  const int stage = w.S(6159);
  constexpr uint32_t kLaptop = 1u << 1, kPins = 1u << 10, kCash = 1u << 11, kDrill = 1u << 19;
  if (what & kDrill && (stage == 5 || stage == 99))
    return say(PGWorkDrill, stage, {w.F(5932), w.F(5934), w.F(5936), w.F(5938), w.F(5939), w.F(5940)});
  if (what & kCash && stage == 1 && (w.S(5965) == 3 || w.S(5965) == 4)) return say(PGWorkTap, w.S(5965), {w.F(5978)});
  if (what & (kLaptop | kPins) && stage == 10) {
    switch (const int screen = w.S(109)) {
      case 2: case 3: case 4: return say(PGWorkCursor, screen);
      case 5: return say(PGWorkGrid, screen);
      case 6: return say(PGWorkStop, screen);
      case 8: {  // eight pins, each at its own height
        const uint32_t pin = std::min(uint32_t(w.S(132)), 7u);
        const float height = w.F(116 + 2 * pin + 1);
        return say(PGWorkStop, screen, {height >= 0.53f && height <= 0.60f ? 1.0f : 0.0f});
      }
      default: break;
    }
  }
}
void Golf(const Words& w, PGWork* out) {
  const uint32_t golfer = uint32_t(w.S(1943));
  if (w.S(1544) != 2 || golfer >= 4) return;
  const uint32_t g = 1560 + 63 * golfer;
  constexpr int kOwn = 2;
  if (w.S(g + 1) != kOwn || w.S(g) < 3 || w.S(g) > 5) return;
  out->kind = PGWorkGolf, out->step = w.S(g);
  out->value[0] = w.F(g + 15), out->value[1] = w.F(1547), out->value[2] = float(w.S(1545));
}
void Tennis(const Words& w, PGWork* out) {
  if (w.S(718) != 12 || w.S(3500) != 11) return;
  out->kind = PGWorkTennis, out->step = uint32_t(w.S(847)) & 512 ? 1 : 2;
  out->value[0] = w.S(1146) == 74 ? w.F(1170) : 0.0f;
}
void Darts(const Words& w, PGWork* out) {
  const uint32_t me = uint32_t(w.S(348));
  if (me >= 2) return;
  const uint32_t d = 1727 + 60 * me;
  if ((w.S(d) == 12 || w.S(d) == 16) && w.S(1649 + me) == 0 && w.S(d + 1) == 0) out->kind = PGWorkDarts, out->step = w.S(1688);
}
void ArmWrestling(const Words& w, PGWork* out) {
  if (w.S(1045) != 1) return;
  for (const uint32_t slot : {1078u, 1117u})
    if (w.S(slot) == 8) out->kind = PGWorkArms, out->value[0] = w.F(1050);
}
void Race(const Words& w, PGWork* out) {
  const int stage = std::max(w.S(5415), w.S(5415 + 125));
  if (stage != 2 && stage != 3) return;
  out->kind = PGWorkRace, out->step = stage;
  constexpr uint32_t kRocket = 1312302, kSpikes = 1312295, kBoost = 1312294;
  if (w.S(4472) == 1) out->value[0] = w.G(kRocket) == 1 ? 1.0f : w.G(kSpikes) == 1 ? 2.0f : w.G(kBoost) == 1 ? 3.0f : 0.0f;
  out->value[1] = w.S(4472) == 2 ? 1.0f : 0.0f;  // rally: the passenger points the way
}
void Freemode(const Words& w, PGWork* out) {  // knocked down: tapping shortens the wait
  if (w.G(2395768) == 2 && w.GBit(2395823, 11)) out->kind = PGWorkRespawn, out->step = w.GBit(2395823, 1) ? 1 : 0;
}
// The screens before a job. On the team screen the button list names A only on the rows that take it, as
// "Select", and never the arrows: the row says what they do.
void Lobby(const Words& w, PGWork* out) {
  constexpr uint32_t kScreen = 1581768 + 163;  // of the own player, always the first one here
  constexpr int kTeamScreen = 25, kLast = 30;
  const int screen = w.G(kScreen);
  if (screen <= 0 || screen > kLast) return;
  out->kind = PGWorkLobby, out->step = screen;
  if (screen != kTeamScreen) return;
  const int row = w.S(4854);
  constexpr int kTeam = 0, kTakeTeam = 1, kReady = 13;
  out->value[0] = float(row);
  out->value[1] = row == kTeam || (row >= 3 && row <= 10) ? 1.0f : 0.0f;
  out->value[2] = row == kTakeTeam ? 1.0f : row == kReady ? 2.0f : 0.0f;
}

struct Watched {
  uint32_t script;
  void (*look)(const Words&, PGWork*);
};
constexpr Watched kWatched[] = {
    {Hash("freemode"), Freemode},
    {Hash("fm_mission_controller"), Mission},
    {Hash("golf_mp"), Golf},
    {Hash("tennis_network_mp"), Tennis},
    {Hash("am_darts"), Darts},
    {Hash("am_armwrestling"), ArmWrestling},
    {Hash("fm_race_controler"), Race},
    {Hash("fmmc_launcher"), Lobby},
};

}  // namespace

PGWork ReadWork(const uint8_t* base, int parachute) {
  PGWork out{};
  const uint32_t table = rd(base, kThreads), count = std::min(rd(base, kThreads + 4) >> 16, 512u);
  for (const Watched& one : kWatched) {
    for (uint32_t i = 0; table && i < count && !out.kind; i++) {
      const uint32_t thread = rd(base, table + 4 * i);
      if (!thread || !rd(base, thread + 4) || rd(base, thread + 176) != one.script) continue;
      if (one.look == Freemode) out.online = true, out.crew = online::bots::CrewWheel();
      if (const uint32_t statics = rd(base, thread + 84)) one.look({base, statics}, &out);
    }
    if (out.kind) return out;
  }
  if (parachute >= 0 && parachute <= 2) out.kind = PGWorkParachute, out.step = parachute;
  return out;
}

}  // namespace gtav::touch_prompts
