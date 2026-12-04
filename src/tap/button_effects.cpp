#include "button_effects.h"

#include <algorithm>
#include <chrono>
#include <cmath>

#include "../shared/log.h"

namespace vitrail::tap {
namespace {

using wux::Hosting::ElementCompositionPreview;

constexpr float kPi = 3.14159265f;
// How far the magnify reaches, in button widths from the pointer: the hovered icon grows the most,
// its neighbours a little, and icons further away not at all.
constexpr float kReachInButtons = 1.6f;
constexpr auto kScaleAnimation = std::chrono::milliseconds(110);

wux::FrameworkElement FindChildByName(const wux::DependencyObject& start, const wchar_t* name, int maxDepth) {
  if (!start || maxDepth < 0) return nullptr;
  const int n = wuxm::VisualTreeHelper::GetChildrenCount(start);
  for (int i = 0; i < n; ++i) {
    const auto child = wuxm::VisualTreeHelper::GetChild(start, i);
    if (const auto fe = child.try_as<wux::FrameworkElement>(); fe && fe.Name() == name) return fe;
    if (auto found = FindChildByName(child, name, maxDepth - 1)) return found;
  }
  return nullptr;
}

bool IsTaskbarButton(const wux::FrameworkElement& item) {
  const auto name = winrt::get_class_name(item);
  return name == L"Taskbar.TaskListButton" || name == L"Taskbar.ExperienceToggleButton";
}

// What the button's visual states say: pointer over it, pressed, and whether it is the active window.
struct ButtonState {
  bool pointerOver = false;
  bool pressed = false;
  bool active = false;
};

ButtonState ReadState(const std::vector<wux::VisualStateGroup>& groups) {
  ButtonState s;
  for (const auto& group : groups) {
    const auto state = group.CurrentState();
    if (!state) continue;
    const std::wstring_view name = state.Name();
    if (name.find(L"PointerOver") != std::wstring_view::npos) s.pointerOver = true;
    if (name.find(L"Pressed") != std::wstring_view::npos) s.pressed = true;
    if (name.find(L"Active") != std::wstring_view::npos) s.active = true;
  }
  return s;
}

}  // namespace

ButtonEffects::~ButtonEffects() {
  try {
    Restore();
  } catch (...) {
  }
}

bool ButtonEffects::Enabled() const {
  return settings_.magnify > 0 || settings_.roundHighlights || !settings_.hoverHighlight;
}

void ButtonEffects::Apply(const wux::FrameworkElement& repeater, const GlassSettings& settings) {
  if (applied_ && repeater != repeater_) Restore();
  if (applied_ && settings.magnify == settings_.magnify && settings.roundHighlights == settings_.roundHighlights &&
      settings.hoverHighlight == settings_.hoverHighlight) {
    Sync();  // the glass changed, not the button effects
    return;
  }
  settings_ = settings;
  if (!Enabled()) {
    Restore();
    return;
  }
  if (!applied_) {
    repeater_ = repeater;
    const auto compositor = ElementCompositionPreview::GetElementVisual(repeater_).Compositor();
    auto animation = compositor.CreateVector3KeyFrameAnimation();
    animation.Target(L"Scale");
    animation.InsertExpressionKeyFrame(1.0f, L"this.FinalValue");
    animation.Duration(kScaleAnimation);
    implicit_ = compositor.CreateImplicitAnimationCollection();
    implicit_.Insert(L"Scale", animation);

    movedHandler_ = winrt::box_value(wuxi::PointerEventHandler(
        [this](const wf::IInspectable&, const wuxi::PointerRoutedEventArgs& e) { OnPointer(e, false); }));
    exitedHandler_ = winrt::box_value(wuxi::PointerEventHandler(
        [this](const wf::IInspectable&, const wuxi::PointerRoutedEventArgs& e) { OnPointer(e, true); }));
    repeater_.AddHandler(wux::UIElement::PointerMovedEvent(), movedHandler_, true);
    repeater_.AddHandler(wux::UIElement::PointerExitedEvent(), exitedHandler_, true);
    repeater_.AddHandler(wux::UIElement::PointerCaptureLostEvent(), exitedHandler_, true);
    repeater_.AddHandler(wux::UIElement::PointerCanceledEvent(), exitedHandler_, true);
    applied_ = true;
  } else {
    // Settings changed: start each button again from Explorer's own state.
    for (auto& b : buttons_) Detach(b);
    buttons_.clear();
  }
  Sync();
  Log(L"Button effects on: magnify %d%%, round highlights %s, hover highlight %s.", settings_.magnify,
      settings_.roundHighlights ? L"on" : L"off", settings_.hoverHighlight ? L"on" : L"off");
}

void ButtonEffects::Sync() {
  if (!applied_) return;
  // Drop buttons that left the repeater (Explorer destroyed them), and add new or recycled ones.
  std::vector<wux::FrameworkElement> items;
  const int n = wuxm::VisualTreeHelper::GetChildrenCount(repeater_);
  items.reserve(static_cast<size_t>(n));
  for (int i = 0; i < n; ++i) {
    if (auto item = wuxm::VisualTreeHelper::GetChild(repeater_, i).try_as<wux::FrameworkElement>();
        item && IsTaskbarButton(item)) {
      items.push_back(std::move(item));
    }
  }
  for (auto it = buttons_.begin(); it != buttons_.end();) {
    if (std::find(items.begin(), items.end(), it->item) == items.end()) {
      Detach(*it);
      it = buttons_.erase(it);
    } else {
      ++it;
    }
  }
  for (const auto& item : items) {
    auto known = std::find_if(buttons_.begin(), buttons_.end(), [&](const Button& b) { return b.item == item; });
    if (known == buttons_.end()) {
      Button b;
      b.item = item;
      buttons_.push_back(std::move(b));
      Attach(buttons_.back());
    } else if (!known->background || !known->icon) {
      Attach(*known);  // its template was not applied yet last time
    } else {
      ApplyCorner(*known);  // its size may have changed
    }
  }
}

void ButtonEffects::Attach(Button& b) {
  if (!b.background) b.background = FindChildByName(b.item, L"BackgroundElement", 4).try_as<wuxc::Border>();
  if (!b.icon) {
    b.icon = FindChildByName(b.item, L"Icon", 4);
    if (b.icon && settings_.magnify > 0) {
      b.iconVisual = ElementCompositionPreview::GetElementVisual(b.icon);
      b.iconVisual.ImplicitAnimations(implicit_);
    }
  }
  if (b.background && !b.backgroundAttached) {
    b.backgroundAttached = true;
    b.originalCorner = b.background.CornerRadius();
    b.originalOpacity = b.background.Opacity();
    if (settings_.roundHighlights) {
      // Keep the corners round if Explorer sets them again (for example on a theme change).
      b.cornerToken = b.background.RegisterPropertyChangedCallback(
          wuxc::Border::CornerRadiusProperty(), [this, item = b.item](const wux::DependencyObject&, const wux::DependencyProperty&) {
            for (auto& x : buttons_) {
              if (x.item != item || x.settingCorner) continue;
              x.originalCorner = x.background.CornerRadius();
              ApplyCorner(x);
            }
          });
      ApplyCorner(b);
    }
    // The visual state groups live on the root of the button's template.
    if (!settings_.hoverHighlight) {
      if (const auto root = wuxm::VisualTreeHelper::GetChildrenCount(b.item) > 0
                                ? wuxm::VisualTreeHelper::GetChild(b.item, 0).try_as<wux::FrameworkElement>()
                                : nullptr) {
        for (const auto& group : wux::VisualStateManager::GetVisualStateGroups(root)) {
          b.stateGroups.push_back(group);
          b.stateTokens.push_back(group.CurrentStateChanged(
              [this, item = b.item](const wf::IInspectable&, const wux::VisualStateChangedEventArgs&) {
                for (auto& x : buttons_) {
                  if (x.item == item) UpdateHighlight(x);
                }
              }));
        }
      }
      UpdateHighlight(b);
    }
  }
}

void ButtonEffects::Detach(Button& b) {
  try {
    for (size_t i = 0; i < b.stateGroups.size(); ++i) b.stateGroups[i].CurrentStateChanged(b.stateTokens[i]);
    if (b.background) {
      if (b.cornerToken) b.background.UnregisterPropertyChangedCallback(wuxc::Border::CornerRadiusProperty(), b.cornerToken);
      if (b.cornerChanged) {
        b.settingCorner = true;
        b.background.CornerRadius(b.originalCorner);
        b.settingCorner = false;
      }
      if (b.highlightHidden) b.background.Opacity(b.originalOpacity);
    }
    if (b.iconVisual) {
      b.iconVisual.ImplicitAnimations(nullptr);
      b.iconVisual.Scale({1, 1, 1});
      b.iconVisual.CenterPoint({0, 0, 0});
    }
  } catch (...) {
    // The button may already be gone with its taskbar.
  }
  b.stateGroups.clear();
  b.stateTokens.clear();
  b.cornerToken = 0;
  b.cornerChanged = false;
  b.backgroundAttached = false;
  b.highlightHidden = false;
}

void ButtonEffects::ApplyCorner(Button& b) {
  if (!settings_.roundHighlights || !b.background) return;
  const double h = b.background.ActualHeight();
  const double w = b.background.ActualWidth();
  if (h < 1 || w < 1) return;  // not laid out yet; Sync() comes back after layout
  const double r = std::min(w, h) / 2.0;
  const auto current = b.background.CornerRadius();
  if (current.TopLeft == r && current.TopRight == r && current.BottomLeft == r && current.BottomRight == r) return;
  b.settingCorner = true;
  b.background.CornerRadius({r, r, r, r});
  b.settingCorner = false;
  b.cornerChanged = true;
}

void ButtonEffects::UpdateHighlight(Button& b) {
  if (!b.background || settings_.hoverHighlight) return;
  const ButtonState s = ReadState(b.stateGroups);
  const bool hide = s.pointerOver && !s.active && !s.pressed;
  if (hide == b.highlightHidden) return;
  if (hide) b.originalOpacity = b.background.Opacity();
  b.background.Opacity(hide ? 0.0 : b.originalOpacity);
  b.highlightHidden = hide;
}

void ButtonEffects::OnPointer(const wuxi::PointerRoutedEventArgs& e, bool leaving) {
  if (!applied_ || settings_.magnify <= 0) return;
  const auto p = e.GetCurrentPoint(repeater_).Position();
  // Exit events bubble up from each button as the pointer crosses between them: only a pointer that
  // has really left the button row resets the icons.
  const bool outside = p.X < 0 || p.Y < 0 || p.X > repeater_.ActualWidth() || p.Y > repeater_.ActualHeight();
  if (leaving && outside) {
    ResetScales();
    return;
  }
  const float amount = settings_.magnify / 100.0f;
  for (auto& b : buttons_) {
    if (!b.iconVisual || !b.icon || b.icon.Visibility() != wux::Visibility::Visible) continue;
    const float w = static_cast<float>(b.icon.ActualWidth());
    const float h = static_cast<float>(b.icon.ActualHeight());
    const float itemWidth = static_cast<float>(b.item.ActualWidth());
    if (w < 1 || h < 1 || itemWidth < 1) continue;
    const auto center = b.icon.TransformToVisual(repeater_).TransformPoint({w / 2, h / 2});
    const float reach = kReachInButtons * itemWidth;
    const float d = std::fabs(p.X - center.X) / reach;
    // A smooth bump: 1 under the pointer, easing to 0 at `reach`.
    const float bump = d >= 1.0f ? 0.0f : std::pow(std::cos(d * kPi / 2), 2.0f);
    b.iconVisual.CenterPoint({w / 2, h / 2, 0});
    SetScale(b, 1.0f + amount * bump);
  }
}

void ButtonEffects::SetScale(Button& b, float scale) {
  if (std::fabs(scale - b.scale) < 0.004f) return;
  b.scale = scale;
  b.iconVisual.Scale({scale, scale, 1});
}

void ButtonEffects::ResetScales() {
  for (auto& b : buttons_) {
    if (b.iconVisual) SetScale(b, 1.0f);
  }
}

void ButtonEffects::Restore() {
  if (!applied_) return;
  applied_ = false;
  try {
    if (repeater_) {
      repeater_.RemoveHandler(wux::UIElement::PointerMovedEvent(), movedHandler_);
      repeater_.RemoveHandler(wux::UIElement::PointerExitedEvent(), exitedHandler_);
      repeater_.RemoveHandler(wux::UIElement::PointerCaptureLostEvent(), exitedHandler_);
      repeater_.RemoveHandler(wux::UIElement::PointerCanceledEvent(), exitedHandler_);
    }
  } catch (...) {
  }
  for (auto& b : buttons_) Detach(b);
  buttons_.clear();
  movedHandler_ = exitedHandler_ = nullptr;
  implicit_ = nullptr;
  repeater_ = nullptr;
  Log(L"Button effects removed.");
}

}  // namespace vitrail::tap
