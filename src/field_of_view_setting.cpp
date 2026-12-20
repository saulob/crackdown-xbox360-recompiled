#include "field_of_view.h"

#include <atomic>

#include <rex/logging/log_category.h>

#include "settings.h"

namespace crackdown {
namespace {

std::atomic<double> g_scale{1.0};

}  // namespace

void ApplyFieldOfView() {
  const int degrees = Settings().field_of_view.Get();
  const double scale = fov::ScaleFor(degrees);
  if (g_scale.exchange(scale, std::memory_order_relaxed) != scale) {
    REXLOG_INFO("Field of view: {} degrees (original {})", degrees, fov::kOriginalDegrees);
  }
}

double fov::ActiveScale() { return g_scale.load(std::memory_order_relaxed); }

}  // namespace crackdown
