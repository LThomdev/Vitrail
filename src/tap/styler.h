#pragma once

#include <functional>
#include <memory>
#include <vector>

#include "../shared/glass_settings.h"
#include "button_effects.h"
#include "winrt_includes.h"

namespace vitrail::tap {

// Turns one taskbar (one XAML root) into floating glass pills, and puts it back exactly as it was.
//
// What it changes in explorer's XAML tree:
//   * the opacity of Rectangle#BackgroundFill and Rectangle#BackgroundStroke (set to 0; originals kept)
//   * one Grid of its own, added to the background grid behind the buttons, holding the pill shapes
// Everything else (buttons, tray, layout) is left untouched. Restore() undoes both changes.
class TaskbarStyler {
 public:
  explicit TaskbarStyler(const wux::FrameworkElement& frame);
  ~TaskbarStyler();
  TaskbarStyler(const TaskbarStyler&) = delete;
  TaskbarStyler& operator=(const TaskbarStyler&) = delete;

  bool IsFor(const wux::FrameworkElement& frame) const;
  bool Alive() const;

  // Finds the parts of the taskbar and applies the style. Returns false if the tree is not ready yet.
  bool Apply(const GlassSettings& settings);
  // Recomputes pill positions from the current button layout. Cheap when nothing moved.
  void UpdateLayout();
  void Restore();

  // The taskbar with the tray and clock, rather than one on another display.
  bool Primary() const { return trayPanel_ != nullptr; }
  // The app pills in pixels from the taskbar window's top left corner, full height, with the free space
  // beside them that a Dock magnify can spread into.
  std::vector<RECT> AppsArea() const;

  template <typename F>
  void OnLayoutChanged(F&& handler) { layoutHandler_ = std::forward<F>(handler); }

 private:
  struct Pill {
    wuxc::Grid root{nullptr};
    wuxc::Border blur{nullptr};
    wuxc::Border tint{nullptr};
    wuxc::Border outline{nullptr};  // only with GlassSettings::outlineWidth > 0
    wf::Rect rect{};
    bool round = false;
  };

  bool FindParts();
  void FindTray();
  void HideBackground(const wuxs::Shape& shape, double& original, int64_t& token);
  void BuildBrushes();
  Pill MakePill();
  enum class Part { Apps, Widgets, Tray };
  void PlacePill(Pill& pill, const wf::Rect& rect, Part part);
  std::vector<wf::Rect> ComputePillRects() const;
  void PlacePills();

  winrt::weak_ref<wux::FrameworkElement> frame_;
  wux::FrameworkElement root_{nullptr};
  wuxc::Grid backgroundGrid_{nullptr};
  wuxs::Shape fill_{nullptr};
  wuxs::Shape stroke_{nullptr};
  wux::FrameworkElement repeater_{nullptr};
  wuxc::Panel trayPanel_{nullptr};
  double fillOpacity_ = 1.0;
  double strokeOpacity_ = 1.0;
  int64_t fillToken_ = 0;
  int64_t strokeToken_ = 0;
  bool applied_ = false;

  GlassSettings settings_;
  wuxc::Grid host_{nullptr};
  std::vector<Pill> pills_;
  std::vector<wf::Rect> baseRects_;      // where the pills go before any Dock magnify spread
  mutable std::vector<Part> parts_;      // what each of baseRects_ holds
  mutable float widgetsEdge_ = 0;        // right edge of the Widgets button's pill (DIPs), 0 = none
  int reportedEdge_ = -2;                // last edge sent to the host, in pixels
  void ReportWidgetsEdge();
  wuxm::Brush blurBrush_{nullptr};
  wuxm::Brush tintBrush_{nullptr};
  wuxm::Brush rimBrush_{nullptr};
  wuxm::Brush outlineBrush_{nullptr};
  // Windows' own taskbar acrylic (BackgroundFill's brush), used as the pills' blur with its tint off.
  void TuneWindowsAcrylic();
  void UntuneWindowsAcrylic();
  wuxm::AcrylicBrush windowsAcrylic_{nullptr};
  double windowsTintOpacity_ = 0;
  wf::IReference<double> windowsLuminosity_{nullptr};

  wux::FrameworkElement::LayoutUpdated_revoker layoutRevoker_;
  std::function<void()> layoutHandler_;
  ButtonEffects effects_;  // magnify and highlight changes on the buttons
};

}  // namespace vitrail::tap
