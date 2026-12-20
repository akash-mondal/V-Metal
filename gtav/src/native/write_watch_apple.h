// gtav - the write watch on macOS and iOS (write_watch.cpp includes this once). There is no kernel
// facility to ask which pages were written, but the draw guard (draw_guard.h) already keeps the
// pages queued draws read write-protected and moves a per-page epoch at every write it is told of
// (a fault, a release, NoteWrite). A copy hashed while all of its pages were protected is unchanged
// while they still are and their epochs have not moved: the buffer cache then skips the hash.
// Textures are not guarded, so Watch() returns 0 for them and they are hashed as before.
// OFF by default: --gtav_native_write_watch_verify still found 17 missed changes on a 3-minute
// freeway drive (12-20, after the Release fix; 161 before): some writes reach unarmed pages.

#pragma once

#include "draw_guard.h"

#include <rex/cvar.h>

REXCVAR_DEFINE_BOOL(gtav_native_write_watch_guard, false, "GTAV",
                    "macOS/iOS: a cached vertex or index buffer whose pages the draw guard kept "
                    "write-protected since it was hashed is not hashed again (read at start)");

namespace gtav::native::write_watch::apple {

inline bool Enabled() {
  static const bool on = REXCVAR_GET(gtav_native_write_watch_guard) && draw_guard::Enabled();
  return on;
}
inline uint64_t Watch(uint32_t physical, uint32_t size) {
  if (!size || !draw_guard::Protected(physical, size)) return 0;
  return draw_guard::WriteEpochs(physical, size) | 1;
}
inline bool Clean(uint32_t physical, uint32_t size, uint64_t epoch) {
  return epoch && size && draw_guard::Protected(physical, size) &&
         (draw_guard::WriteEpochs(physical, size) | 1) == epoch;
}
inline void Touch(uint32_t physical, uint32_t size) { draw_guard::NoteWrite(physical, size); }

}  // namespace gtav::native::write_watch::apple
