// gtav - guest physical page write tracking (see write_watch.h). macOS and iOS give no cheap way to
// ask which pages were written (no userfaultfd): the draw guard's write-protected pages stand in for
// vertex and index buffers (write_watch_apple.h); everything else is hashed by the caches.

#include "write_watch.h"
#include "write_watch_apple.h"

namespace gtav::native::write_watch {

bool Enabled() { return apple::Enabled(); }
void Harvest() {}
uint64_t Watch(uint32_t physical, uint32_t size) { return Enabled() ? apple::Watch(physical, size) : 0; }
bool Pending(uint32_t, uint32_t) { return false; }
bool Clean(uint32_t physical, uint32_t size, uint64_t epoch) {
  return Enabled() && apple::Clean(physical, size, epoch);
}
void Touch(uint32_t physical, uint32_t size) {
  if (Enabled()) apple::Touch(physical, size);
}
Stats TakeStats() { return {}; }

}  // namespace gtav::native::write_watch
