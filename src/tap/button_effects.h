#pragma once

#include <chrono>
#include <functional>
#include <map>
#include <string>
#include <vector>

#include "../shared/glass_settings.h"
#include "winrt_includes.h"

namespace vitrail::tap {

// Per-button effects on the taskbar's app buttons (and Start, Search, Task view):
//
//   * Dock magnify, like the macOS Dock: icons near the pointer grow from the bottom up and pop out
//     above the bar, the closest the most, with a Gaussian falloff over about three icons each side.
//     Icons slide apart so they never overlap, and the pill widens with them (see MapX).
//     The taskbar's window is only as tall as the bar, so the enlarged icons are drawn in a
//     click-through overlay: a windowed XAML Popup (its own topmost window, rendered by Explorer's
//     compositor in step with the taskbar) with WS_EX_TRANSPARENT | WS_EX_LAYERED, so the pointer
//     reaches the taskbar underneath. While the overlay shows, the real icons are hidden (opacity 0)
//     and each button's highlight and running indicator slide with its icon. Icons come from the
//     shell at full resolution (the taskbar's own are 24 px); the 24 px bitmap is the fallback.
//   * Round highlights: the highlight behind a button (Border#BackgroundElement) gets a corner radius
//     of half its height, a circle that stays inside the pill.
//   * No hover highlight: while the pointer is over a button that is not the active window, the
//     highlight is hidden. The active window and pressed buttons keep theirs.
//
// Everything is put back by Restore(): corner radius, opacities, translations, overlay, handlers.
class ButtonEffects {
 public:
  ButtonEffects() = default;
  ~ButtonEffects();
  ButtonEffects(const ButtonEffects&) = delete;
  ButtonEffects& operator=(const ButtonEffects&) = delete;

  // Starts (or updates, after a settings change) the effects on the buttons inside `repeater`.
  void Apply(const wux::FrameworkElement& repeater, const GlassSettings& settings);
  // Picks up buttons that appeared, moved or were recycled. Cheap; call on layout changes.
  void Sync();
  void Restore();

  // For the styler, to widen the pill around the icons. All in XAML root coordinates.
  bool Spreading() const;
  float AnchorX() const { return smoothX_; }
  float MapX(float x) const;  // where position x moves to with the current spread
  // How far the highlight inside `item` currently slides sideways (layout positions include it).
  float ShiftOf(const wux::FrameworkElement& item) const;
  template <typename F>
  void OnSpreadChanged(F&& handler) { spreadChanged_ = std::forward<F>(handler); }

 private:
  struct Button {
    wux::FrameworkElement item{nullptr};       // the TaskListButton / ExperienceToggleButton
    wuxc::Border background{nullptr};          // Border#BackgroundElement: the highlight
    wux::FrameworkElement icon{nullptr};       // #Icon (an Image, or an AnimatedVisualPlayer)
    wux::FrameworkElement indicator{nullptr};  // Rectangle#RunningIndicator (app buttons only)
    std::wstring appId;

    // Highlight and corner state.
    wux::CornerRadius originalCorner{};
    double originalOpacity = 1.0;
    int64_t cornerToken = 0;
    bool backgroundAttached = false;
    bool cornerChanged = false;  // we set the corner radius (restore it)
    bool settingCorner = false;  // our own change, not Explorer's
    bool highlightHidden = false;
    std::vector<winrt::event_token> stateTokens;
    std::vector<wux::VisualStateGroup> stateGroups;

    // Dock state.
    wux::FrameworkElement overlay{nullptr};  // the enlarged copy in the overlay
    wuc::Visual overlayVisual{nullptr};
    bool hiRes = false;            // overlay shows the shell's full-size icon
    bool iconHidden = false;       // real icon hidden while the overlay shows its copy
    double iconOpacity = 1.0;
    bool translated = false;       // highlight / indicator / icon given a Translation
    float shift = 0;               // current sideways slide
    float baseCenter = 0;          // icon center x, root coordinates, before any spread
    float baseBottom = 0;          // icon bottom y, root coordinates
    float baseSize = 0;            // icon size (24)
  };

  bool Enabled() const;
  void Attach(Button& b);
  void Detach(Button& b);
  void ApplyCorner(Button& b);
  void UpdateHighlight(Button& b);
  void OnPointer(const wuxi::PointerRoutedEventArgs& e, bool leaving);

  // Dock magnify.
  bool CreateOverlay();
  void DestroyOverlay();
  void AttachDock(Button& b);
  void DetachDock(Button& b);
  void MeasureBase();
  void ActivateDock();
  void DeactivateDock();
  void StartFrames();
  void StopFrames();
  void OnFrame();
  void LayoutDock();
  void LoadNextIcon();
  void CheckPointerLeft();
  float ScaleAt(float distance) const;
  float SpreadAt(float distance) const;

  wux::FrameworkElement repeater_{nullptr};
  GlassSettings settings_;
  bool applied_ = false;
  std::vector<Button> buttons_;
  // Pointer handlers on the repeater (added with handledEventsToo, since the buttons handle them).
  wf::IInspectable movedHandler_{nullptr}, exitedHandler_{nullptr};

  // Dock magnify.
  float maxScale_ = 1.0f;
  float slot_ = 44.0f;            // button pitch, DIPs
  float rowLeft_ = 0, rowRight_ = 0;
  float popHeight_ = 0;           // overlay height above the taskbar
  wuxc::Primitives::Popup overlay_{nullptr};
  wuxc::Canvas overlayCanvas_{nullptr};
  HWND overlayWindow_ = nullptr;
  bool dockActive_ = false;
  float pointerX_ = 0, smoothX_ = 0;
  float amount_ = 0, target_ = 0;
  winrt::event_token frameToken_{};
  bool framing_ = false;
  std::chrono::steady_clock::time_point lastFrame_{};
  wux::DispatcherTimer iconTimer_{nullptr};
  // While magnifying: notices a pointer that left without an exit event (or a bar that auto-hid).
  wux::DispatcherTimer leaveTimer_{nullptr};
  std::map<std::wstring, wuxm::ImageSource> iconCache_;
  std::function<void()> spreadChanged_;
};

}  // namespace vitrail::tap
