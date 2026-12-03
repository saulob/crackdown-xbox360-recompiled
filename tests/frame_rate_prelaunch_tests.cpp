// The window title code runs on the UI thread while the launcher is shown, before any title runtime exists.
// Run: crackdown_frame_rate_prelaunch_tests
#include <string>
#include <thread>

#include <rex/ui/ui_system.h>

#include "check.h"
#include "frame_rate.h"
#include "settings.h"

// mouse_look.cpp links against the window host; no window exists in this test.
float WindowContentScale(rex::ui::IUISystem&) {
  return 1.0f;
}

namespace {

struct Host {
  std::string title;
  int video_size_calls = 0;
};

crackdown::FrameRateWindow MakeWindow(Host& host) {
  return {[&host] {
            ++host.video_size_calls;
            return std::pair<uint32_t, uint32_t>{1280, 720};
          },
          [&host](const std::string& title) { host.title = title; },
          [](std::function<void()> fn) { fn(); }};
}

void TestTitleShowsRenderResolutionWithoutARuntime() {
  std::printf("the render resolution comes from the host video mode on a thread with no runtime\n");
  (void)crackdown::Settings().show_render_resolution.SetText(rex::SettingLayer::kRuntime, "true");
  (void)crackdown::Settings().resolution_scale.SetText(rex::SettingLayer::kRuntime, "2");
  Host host;
  std::thread ui_thread([&host] { crackdown::AttachFrameRate(MakeWindow(host)); });
  ui_thread.join();
  CHECK(host.video_size_calls == 1);
  CHECK(host.title.find("2560x1440") != std::string::npos);
  crackdown::DetachFrameRate();
}

void TestTitleSkipsTheVideoModeWhenResolutionIsHidden() {
  std::printf("the video mode is not read while the render resolution is hidden\n");
  (void)crackdown::Settings().show_render_resolution.SetText(rex::SettingLayer::kRuntime, "false");
  Host host;
  crackdown::AttachFrameRate(MakeWindow(host));
  CHECK(host.video_size_calls == 0);
  CHECK(host.title.find("1280x720") == std::string::npos);
  crackdown::DetachFrameRate();
}

}  // namespace

int main() {
  TestTitleShowsRenderResolutionWithoutARuntime();
  TestTitleSkipsTheVideoModeWhenResolutionIsHidden();
  return check::Finish("frame_rate_prelaunch");
}
