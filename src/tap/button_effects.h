#pragma once

#include <vector>

#include "../shared/glass_settings.h"
#include "winrt_includes.h"

namespace vitrail::tap {

// Per-button effects on the taskbar's app buttons (and Start, Search, Task view):
//   * Magnify: icons near the pointer grow a little, the closest the most, like a subtle dock. Done
//     with the icon's own composition visual (Scale + an implicit animation), so it runs on the
//     compositor and moves nothing in the layout.
//   * Round highlights: the highlight behind a button (Border#BackgroundElement) gets a corner radius
//     of half its height, a circle that stays inside the pill instead of a square poking out of it.
//   * No hover highlight: while the pointer is over a button that is not the active window, the
//     highlight is hidden (the magnify shows the hover instead). The active window keeps its highlight.
// Everything is put back by Restore(): original corner radius and opacity, icon scale 1, handlers removed.
class ButtonEffects {
 public:
  ButtonEffects() = default;
  ~ButtonEffects();
  ButtonEffects(const ButtonEffects&) = delete;
  ButtonEffects& operator=(const ButtonEffects&) = delete;

  // Starts (or updates, after a settings change) the effects on the buttons inside `repeater`.
  void Apply(const wux::FrameworkElement& repeater, const GlassSettings& settings);
  // Picks up buttons that appeared or were recycled since the last call. Cheap; call on layout changes.
  void Sync();
  void Restore();

 private:
  struct Button {
    wux::FrameworkElement item{nullptr};     // the TaskListButton / ExperienceToggleButton
    wuxc::Border background{nullptr};        // Border#BackgroundElement: the highlight
    wux::FrameworkElement icon{nullptr};     // #Icon (an Image, or an AnimatedVisualPlayer)
    wuc::Visual iconVisual{nullptr};
    wux::CornerRadius originalCorner{};
    double originalOpacity = 1.0;
    int64_t cornerToken = 0;
    bool backgroundAttached = false;
    bool cornerChanged = false;              // we set the corner radius (restore it)
    bool settingCorner = false;              // our own change, not Explorer's
    bool highlightHidden = false;
    float scale = 1.0f;
    std::vector<winrt::event_token> stateTokens;
    std::vector<wux::VisualStateGroup> stateGroups;
  };

  bool Enabled() const;
  void Attach(Button& b);
  void Detach(Button& b);
  void ApplyCorner(Button& b);
  void UpdateHighlight(Button& b);
  void OnPointer(const wuxi::PointerRoutedEventArgs& e, bool leaving);
  void SetScale(Button& b, float scale);
  void ResetScales();

  wux::FrameworkElement repeater_{nullptr};
  GlassSettings settings_;
  bool applied_ = false;
  wuc::ImplicitAnimationCollection implicit_{nullptr};
  std::vector<Button> buttons_;
  // Pointer handlers on the repeater (added with handledEventsToo, since the buttons handle them).
  wf::IInspectable movedHandler_{nullptr}, exitedHandler_{nullptr};
};

}  // namespace vitrail::tap
