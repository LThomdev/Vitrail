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
    // Explorer clips each button to its own slot (an InsetClip on its visual), which would cut off the
    // highlight and running indicator as they slide with the icon. Widened sideways while magnifying.
    wuc::InsetClip clip{nullptr};
    float clipLeft = 0, clipRight = 0;  // Explorer's insets, put back afterwards
  };

  bool Enabled() const;
  bool HidesHighlights() const;  // hover or active highlight switched off
  void Attach(Button& b);
  void Detach(Button& b);
  void ApplyCorner(Button& b);
  void UpdateHighlight(Button& b);
  void OnPointer(const wuxi::PointerRoutedEventArgs& e, bool leaving);
  void OnPress(const wuxi::PointerRoutedEventArgs& e, bool down);
  float DragDistance() const;

  // Dock magnify.
  bool CreateOverlay();
  void DestroyOverlay();
  void AttachDock(Button& b);
  void DetachDock(Button& b);
  void MeasureBase();
  void ActivateDock();
  void RefreshIdentity(Button& b);
  void RefreshParts(Button& b);  // picks up highlight / icon / indicator elements Explorer replaced
  void DeactivateDock();
  void StartFrames();
  void StopFrames();
  void OnFrame();
  void LayoutDock();
  void CreateGlow();
  void PlaceGlow();
  void CreateHoverBar();
  void PlaceHoverBar();
  float HoverWeight(const Button& b) const;
  void WidenClip(Button& b);
  void RestoreClip(Button& b);
  void LoadNextIcon();
  // Where the real cursor is, in XAML root coordinates of the taskbar (false if unknown).
  bool CursorInRoot(float& x, float& y) const;
  // Follows the real cursor: on the bar, on the part of an enlarged icon above it, or gone.
  void CheckPointer();
  void SetOverlayInput(bool on);
  // Puts the overlay window back above the taskbar's window if Explorer has raised the taskbar over
  // it (it does that when apps close, for example); the enlarged icons would draw under the glass.
  void KeepOverlayOnTop();
  void CloseTooltips();
  float PopTopAt(float x) const;    // top of the enlarged icon at root x (negative: above the bar)
  bool OnIconTop(float x, float y) const;   // root point on the part of an enlarged icon above the bar
  bool ScreenToRoot(POINT p, float& x, float& y) const;
  // Clicks on the enlarged tops, above the bar. They can't be left to the overlay window: while a
  // window preview is open, Windows covers the space between the bar and the preview with an
  // invisible window of its own that takes them. So, only while the pointer is on the tops, a
  // low-level mouse hook takes the button presses there and replays them on the button below.
  static LRESULT CALLBACK ClickHook(int code, WPARAM wp, LPARAM lp);
  bool OnHookButton(POINT p, DWORD down, DWORD up, bool isDown);
  void UpdateClickHook();
  void ForwardClick(POINT p, DWORD down, DWORD up);  // replay a click from above the bar on the bar
  void Retarget();
  void StartCollapse();
  void StopCollapse();
  float CollapseProgress() const;  // 0..1 through the collapse
  void LogSlidAway() const;
  bool BarMoved() const;            // the taskbar started sliding (auto-hide) since magnify began
  bool BarShown() const;            // the taskbar is fully on its monitor (not hidden or sliding)
  float ScaleAt(float distance) const;
  float SpreadAt(float distance) const;

  wux::FrameworkElement repeater_{nullptr};
  GlassSettings settings_;
  bool applied_ = false;
  std::vector<Button> buttons_;
  // Pointer handlers on the repeater (added with handledEventsToo, since the buttons handle them).
  wf::IInspectable movedHandler_{nullptr}, exitedHandler_{nullptr};
  wf::IInspectable pressedHandler_{nullptr}, releasedHandler_{nullptr};
  // Drag to reorder: left button down on the buttons (pressX_: root x then), and moved since.
  bool pressed_ = false;
  bool dragging_ = false;
  float pressX_ = 0;
  std::chrono::steady_clock::time_point dragEnded_{};

  // Dock magnify.
  float maxScale_ = 1.0f;
  float slot_ = 44.0f;            // button pitch, DIPs
  float rowLeft_ = 0, rowRight_ = 0;
  float popHeight_ = 0;           // overlay height above the taskbar
  wuxc::Primitives::Popup overlay_{nullptr};
  wuxc::Canvas overlayCanvas_{nullptr};
  wuc::SpriteVisual glow_{nullptr};  // soft light behind the hovered icon (HoverGlow), in the canvas
  // The hovered icon's indicator grown into a bar (HoverIndicator), in the canvas.
  wuc::ShapeVisual bar_{nullptr};
  wuc::CompositionRoundedRectangleGeometry barGeometry_{nullptr};
  wuc::CompositionColorBrush barBrush_{nullptr};
  float indicatorY_ = 0;          // top of the running indicators, root coordinates
  float indicatorHeight_ = 3.0f;
  bool barShown_ = false;
  bool barSettled_ = true;        // the bar has reached the hovered icon (frames may stop)
  float barX_ = 0, barWidth_ = 0;
  std::chrono::steady_clock::time_point barTime_{};
  HWND overlayWindow_ = nullptr;
  bool loggedRaise_ = false;
  bool dockActive_ = false;
  float pointerX_ = 0, smoothX_ = 0;
  float amount_ = 0, target_ = 0;
  winrt::event_token frameToken_{};
  bool framing_ = false;
  std::chrono::steady_clock::time_point lastFrame_{};
  bool collapsing_ = false;        // the compositor is playing the collapse (see StartCollapse)
  float collapseFrom_ = 0;         // amount_ when it started
  std::chrono::steady_clock::time_point collapseStart_{};
  wuxma::Storyboard handoff_{nullptr};  // swaps the copies back for the real icons at its end
  wux::DispatcherTimer iconTimer_{nullptr};
  // While magnifying: follows the real cursor (see CheckPointer). Every 120 ms on the bar, as a safety
  // net for a pointer that left without an exit event; every 15 ms above it, where the taskbar sees
  // no pointer input at all.
  wux::DispatcherTimer pointerTimer_{nullptr};
  HWND barWindow_ = nullptr;  // Shell_TrayWnd: the overlay's owner, and the bar's rectangle
  RECT barRect_{};            // its rectangle when magnify began
  bool overlayInput_ = false; // the overlay takes the pointer (it is over an enlarged icon's top)
  bool rootCalibrated_ = false;
  float rootOffsetX_ = 0, rootOffsetY_ = 0;  // the XAML root's origin in the taskbar window, in DIPs
  HHOOK clickHook_ = nullptr;
  DWORD heldDown_ = 0;        // the button pressed on a top, swallowed until it is released
  wux::DispatcherTimer clickTimer_{nullptr};  // runs the replay after the hook has returned
  DWORD pendingDown_ = 0, pendingUp_ = 0;
  POINT pendingAt_{};
  std::map<std::wstring, wuxm::ImageSource> iconCache_;
  std::function<void()> spreadChanged_;
};

}  // namespace vitrail::tap
