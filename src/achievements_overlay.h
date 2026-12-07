#pragma once

#include <functional>
#include <memory>

#include <rex/ui/ui_system.h>

#include "achievement_icons.h"

namespace rex::kernel {
class TitleRuntime;
}  // namespace rex::kernel

namespace crackdown {

// ReXGlue's achievements list, sized and centred for the viewport, with a B Back footer. The owner closes it.
class AchievementsOverlay final : public rex::ui::DialogBase {
 public:
  struct Controls {
    std::function<void()> request_close;  // Escape, the X and B; called on the UI thread during a frame
    std::function<float()> scroll_axis;   // -1 up .. 1 down, read every frame
  };

  // `runtime` must stay loaded while the overlay exists. Show it with IUISystem::AddDialog(*overlay) and keep the
  // guard; request_close releases the guard and destroys the overlay from IUISystem::PostTask. UI thread only.
  AchievementsOverlay(rex::ui::IUISystem& ui, rex::kernel::TitleRuntime& runtime, Controls controls);
  ~AchievementsOverlay() override;

  bool Draw(ImGuiIO& io) override;

 private:
  rex::ui::IUISystem& ui_;
  rex::kernel::TitleRuntime& runtime_;
  AchievementIconCache icons_;
  Controls controls_;
  // The last layout written to the log: one line per change of viewport, not one per frame.
  float logged_scale_ = 0.0f;
  ImVec2 logged_viewport_{0.0f, 0.0f};
};

}  // namespace crackdown
