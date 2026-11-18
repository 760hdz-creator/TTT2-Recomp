// Linux: the Fighting Lounge has no D3D11/GDI presenter here (kernel/lounge_view.cpp paints with
// GDI). Available() stays false, so lounge.cpp uses the native menu list instead.
#include "lounge_view.h"

namespace lounge_view {
void Publish(const View&) {}
bool Paint(std::vector<uint32_t>&, uint64_t&) { return false; }
bool Available() { return false; }
void SetAvailable(bool) {}
} // namespace lounge_view
