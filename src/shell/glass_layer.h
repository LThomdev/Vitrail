#pragma once

#include <functional>
#include <vector>

#include "../shared/glass_settings.h"
#include "../tap/winrt_includes.h"

namespace vitrail::shell {

// Turns one of the shell's acrylic panels (a Border or a Grid whose Background is an AcrylicBrush)
// into Vitrail's glass, and puts it back exactly as it was.
//
// The blur stays Windows' own: in Start and Quick Settings only the acrylic brushes Windows created
// actually blur (a new AcrylicBrush shows its solid fallback, because those windows are never the
// active one, and a Composition backdrop brush draws black). So:
//   * the panel's AcrylicBrush gets its tint turned off (TintOpacity and TintLuminosityOpacity 0);
//     the original values are put back by Restore(). With Blur=none the panel's Background is made
//     transparent instead. If Windows sets a new brush later (a theme change), it gets the same.
//   * the panel's CornerRadius follows Vitrail's.
//   * one Grid of its own lies over the panel's background, under its content: the tint, the rim
//     light along the edge and the outline, as on the taskbar pills.
class GlassLayer {
 public:
  explicit GlassLayer(const wux::FrameworkElement& panel);
  ~GlassLayer();
  GlassLayer(const GlassLayer&) = delete;
  GlassLayer& operator=(const GlassLayer&) = delete;

  bool IsFor(const wux::FrameworkElement& panel) const { return panel_.get() == panel; }
  bool Alive() const { return panel_.get() != nullptr; }
  // Still in place: the panel exists, and the overlay is where it was put.
  bool Intact() const;

  // Applies (or reapplies) the glass with these settings. False if the panel can't take it.
  bool Apply(const GlassSettings& settings);
  void Restore();

  // Called when the panel leaves the tree (Windows rebuilt that part): time to look for its successor.
  template <typename F>
  void OnUnloaded(F&& handler) { unloadedHandler_ = std::forward<F>(handler); }

 private:
  struct TunedBrush {
    wuxm::AcrylicBrush brush{nullptr};
    double tintOpacity = 0;
    wf::IReference<double> luminosity{nullptr};
  };

  wuxm::Brush Background(const wux::FrameworkElement& panel) const;
  void SetBackground(const wux::FrameworkElement& panel, const wuxm::Brush& brush) const;
  wux::DependencyProperty BackgroundProperty() const;
  wux::DependencyProperty CornerRadiusProperty() const;
  // Makes the panel's current background what the settings want (tuned acrylic or transparent).
  void FixBackground(const wux::FrameworkElement& panel);
  void Tune(const wuxm::AcrylicBrush& brush);
  void UntuneAll();
  void RemoveOverlay();

  winrt::weak_ref<wux::FrameworkElement> panel_;
  bool isBorder_ = false;
  bool clearBackground_ = false;  // Blur=none: transparent instead of Windows' acrylic
  wuxm::Brush original_{nullptr};  // the background Windows wants, while it is replaced (Blur=none)
  wuxm::SolidColorBrush clear_{nullptr};
  std::vector<TunedBrush> tuned_;
  int64_t backgroundToken_ = 0;
  bool watching_ = false;
  wf::IInspectable originalCorners_{nullptr};  // local value before ours, or UnsetValue
  bool cornersSet_ = false;

  wuxc::Panel parent_{nullptr};  // where overlay_ lives
  wuxc::Grid overlay_{nullptr};
  wux::FrameworkElement::Unloaded_revoker unloadedRevoker_;
  std::function<void()> unloadedHandler_;
};

}  // namespace vitrail::shell
