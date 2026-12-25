// gtav - computer players in a playlist: the same people from its first job to its last, with
// points and a place in its own table.
//
// The playlist's script runs beside its jobs. After each of them it gives points for the places,
// waits until everyone has seen the table and is ready, and goes on with the next. It knows people
// the way a job does, by a slot of its own for each and by the commands that say who is there.

#include "online_bots_game.h"

#include <algorithm>

namespace gtav::online::bots {

namespace {

constexpr uint32_t kSlots = 1339, kSlotSize = 17;  // state, stage of the job, ..., +3 side, +5 ready
constexpr uint32_t kJobs = 859768 + 64, kJobSize = 66, kPlaces = 59;
constexpr uint32_t kPlayerOk = 2394222;

struct {
  uint32_t frame = 0;  // when its script last asked for anything
  uint32_t people = 0;
} g_playlist;

}  // namespace

bool PlaylistOn(const Game& g) { return g_playlist.frame && g.Frame() - g_playlist.frame < 120; }

uint32_t PlaylistPeople() { return g_playlist.people; }

// As many as its smallest job has places for: nobody has to sit one out.
int PlaylistPlaces(const Game& g) {
  int least = 0;
  for (uint32_t i = 0; i < 16; i++) {
    const uint32_t at = kJobs + kJobSize * i + kPlaces;
    const int places = g.HasGlobal(at) ? int(g.Global(at)) : 0;
    if (places > 0 && places <= 30 && (!least || places < least)) least = places;
  }
  return least;
}

void PlaylistTick(const Game& g, uint32_t statics, uint32_t playing) {
  if (!PlaylistOn(g)) g_playlist.people = 0;
  g_playlist.frame = std::max(1u, g.Frame());
  const int places = PlaylistPlaces(g);
  const uint32_t most = places > 0 ? uint32_t(places - 1) : uint32_t(kMaxInMatch - 1);
  const uint32_t people = std::min(std::max(g_playlist.people, playing), most);
  if (people != g_playlist.people) REXLOG_INFO("[online] playlist: {} computer players take part", people);
  g_playlist.people = people;
  // Everyone is as far as the player, and agrees with them on what comes next.
  const uint32_t own = statics + 4 * (kSlots + 1), info = PlayerInfo(0);
  for (uint32_t p = 1; p <= people; p++) {
    const uint32_t slot = own + 4 * kSlotSize * p, theirs = PlayerInfo(p);
    for (const uint32_t w : {0u, 1u, 2u, 4u, 5u, 8u}) wr(g.base, slot + 4 * w, rd(g.base, own + 4 * w));
    wr(g.base, slot + 4 * 3, 0);
    for (const uint32_t w : {14u, 16u, 18u}) g.SetGlobal(theirs + w, g.Global(info + w));
    g.SetGlobalBit(theirs + 49, 14, false);
    if (g.Global(theirs + 178) == 8) g.SetGlobal(theirs + 178, 0);
    g.SetGlobal(kPlayerOk + p, 1);
  }
  static uint32_t round = 0;
  if (const uint32_t now = rd(g.base, statics + 4 * (554 + 97)) << 8 | (rd(g.base, statics + 4 * (554 + 36)) & 1); now != round) {
    round = now;
    std::string table;
    for (uint32_t r = 0; r <= people; r++) {
      const uint32_t row = statics + 4 * (708 + 1 + 35 * r);
      table += fmt::format(" {}:{}", int(rd(g.base, row + 4)), int(rd(g.base, row + 4 * 5)));
    }
    REXLOG_INFO("[online] playlist: {} jobs done, points by player{}", now >> 8, table);
  }
}

// Its script is gone: nobody of it is left in free roam.
void PlaylistOver(const Game& g) {
  if (!g_playlist.frame || PlaylistOn(g)) return;
  for (uint32_t p = 1; p <= g_playlist.people; p++) {
    g.SetGlobal(PlayerInfo(p) + 14, 0);
    g.SetGlobal(kPlayerOk + p, 0);
  }
  REXLOG_INFO("[online] playlist is over");
  g_playlist = {};
}

}  // namespace gtav::online::bots
