namespace rex::ui {
class IUISystem;
}  // namespace rex::ui

// The settings closure links mouse_look.cpp, which scales by the window; these tests open no window.
float WindowContentScale(rex::ui::IUISystem&) {
  return 1.0f;
}
