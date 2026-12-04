#include "button_effects.h"

#include <algorithm>
#include <cmath>

#include "../shared/log.h"
#include "icon_loader.h"

namespace vitrail::tap {
namespace {

using wux::Hosting::ElementCompositionPreview;

constexpr float kPi = 3.14159265f;
// Gaussian falloff of the magnification, per button of distance: e^(-k d^2). With k = 0.5 the next
// icon gets about 60% of the hovered icon's growth, the one after 14%, the third 1%.
constexpr float kFalloff = 0.5f;
// How much the icons slide apart, relative to their growth. Just above icon size / button pitch
// (24 / 44), so the gaps between icons widen slightly instead of closing.
constexpr float kSpread = 0.6f;
// Time constants of the easing, in seconds: growing in, collapsing, and following the pointer.
constexpr float kGrowTime = 0.07f;
constexpr float kCollapseTime = 0.11f;
constexpr float kFollowTime = 0.035f;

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

void SetTranslation(const wux::UIElement& element, float x, float y) {
  if (!element) return;
  ElementCompositionPreview::GetElementVisual(element).Properties().InsertVector3(L"Translation", {x, y, 0});
}

void EnableTranslation(const wux::UIElement& element) {
  if (element) ElementCompositionPreview::SetIsTranslationEnabled(element, true);
}

// The windowed-popup windows that belong to this (XAML) thread.
std::vector<HWND> PopupWindows() {
  std::vector<HWND> found;
  EnumThreadWindows(
      GetCurrentThreadId(),
      [](HWND hwnd, LPARAM lp) -> BOOL {
        wchar_t cls[64] = {};
        GetClassNameW(hwnd, cls, 64);
        if (wcscmp(cls, L"Xaml_WindowedPopupClass") == 0) reinterpret_cast<std::vector<HWND>*>(lp)->push_back(hwnd);
        return TRUE;
      },
      reinterpret_cast<LPARAM>(&found));
  return found;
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
  if (applied_) Restore();  // settings changed: start again from Explorer's own state
  settings_ = settings;
  if (!Enabled()) return;

  repeater_ = repeater;
  maxScale_ = 1.0f + settings_.magnify / 100.0f;
  if (settings_.magnify > 0 && !CreateOverlay()) maxScale_ = 1.0f;  // no overlay: no magnify

  movedHandler_ = winrt::box_value(wuxi::PointerEventHandler(
      [this](const wf::IInspectable&, const wuxi::PointerRoutedEventArgs& e) { OnPointer(e, false); }));
  exitedHandler_ = winrt::box_value(wuxi::PointerEventHandler(
      [this](const wf::IInspectable&, const wuxi::PointerRoutedEventArgs& e) { OnPointer(e, true); }));
  repeater_.AddHandler(wux::UIElement::PointerMovedEvent(), movedHandler_, true);
  repeater_.AddHandler(wux::UIElement::PointerExitedEvent(), exitedHandler_, true);
  repeater_.AddHandler(wux::UIElement::PointerCaptureLostEvent(), exitedHandler_, true);
  repeater_.AddHandler(wux::UIElement::PointerCanceledEvent(), exitedHandler_, true);
  applied_ = true;
  Sync();
  Log(L"Button effects on: magnify %d%%%s, round highlights %s, hover highlight %s.", settings_.magnify,
      settings_.magnify > 0 && maxScale_ == 1.0f ? L" (unavailable)" : L"", settings_.roundHighlights ? L"on" : L"off",
      settings_.hoverHighlight ? L"on" : L"off");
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
    } else if (!known->background || !known->icon || (overlayCanvas_ && !known->overlay)) {
      Attach(*known);  // its template was not applied yet last time
    } else {
      ApplyCorner(*known);  // its size may have changed
    }
  }
  if (overlayCanvas_) {
    MeasureBase();
    if (dockActive_) LayoutDock();
  }
}

void ButtonEffects::Attach(Button& b) {
  if (!b.background) b.background = FindChildByName(b.item, L"BackgroundElement", 4).try_as<wuxc::Border>();
  if (!b.icon) b.icon = FindChildByName(b.item, L"Icon", 4);
  if (b.background && !b.backgroundAttached) {
    b.backgroundAttached = true;
    b.originalCorner = b.background.CornerRadius();
    b.originalOpacity = b.background.Opacity();
    if (settings_.roundHighlights) {
      // Keep the corners round if Explorer sets them again (for example on a theme change).
      b.cornerToken = b.background.RegisterPropertyChangedCallback(
          wuxc::Border::CornerRadiusProperty(),
          [this, item = b.item](const wux::DependencyObject&, const wux::DependencyProperty&) {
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
  if (overlayCanvas_ && b.icon && !b.overlay) AttachDock(b);
}

void ButtonEffects::Detach(Button& b) {
  try {
    DetachDock(b);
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

// ---- Dock magnify ----------------------------------------------------------------------------

bool ButtonEffects::CreateOverlay() {
  const auto root = repeater_.XamlRoot();
  if (!root) return false;
  const auto size = root.Size();
  // Room above the bar for the tallest icon (24 px icons sit 12 px below the top of a 48 px bar).
  popHeight_ = std::max(0.0f, std::ceil(24.0f * maxScale_ - 36.0f)) + 4.0f;

  overlayCanvas_ = wuxc::Canvas();
  overlayCanvas_.Width(size.Width);
  overlayCanvas_.Height(size.Height + popHeight_);
  overlayCanvas_.IsHitTestVisible(false);
  overlayCanvas_.Opacity(0.0);  // shown only while magnifying
  overlay_ = wuxc::Primitives::Popup();
  overlay_.XamlRoot(root);
  overlay_.ShouldConstrainToRootBounds(false);
  overlay_.IsHitTestVisible(false);
  overlay_.Child(overlayCanvas_);
  overlay_.HorizontalOffset(0);
  overlay_.VerticalOffset(-popHeight_);

  const auto before = PopupWindows();
  overlay_.IsOpen(true);
  overlayWindow_ = nullptr;
  for (HWND w : PopupWindows()) {
    if (std::find(before.begin(), before.end(), w) == before.end()) overlayWindow_ = w;
  }
  if (!overlayWindow_) {
    Log(L"Magnify: the overlay window was not found; magnify stays off.");
    DestroyOverlay();
    return false;
  }
  // Let the pointer through to the taskbar underneath (a layered window needs its alpha set to show).
  SetWindowLongPtrW(overlayWindow_, GWL_EXSTYLE,
                    GetWindowLongPtrW(overlayWindow_, GWL_EXSTYLE) | WS_EX_TRANSPARENT | WS_EX_LAYERED | WS_EX_NOACTIVATE);
  SetLayeredWindowAttributes(overlayWindow_, 0, 255, LWA_ALPHA);

  iconTimer_ = wux::DispatcherTimer();
  iconTimer_.Interval(std::chrono::milliseconds(40));
  iconTimer_.Tick([this](const auto&, const auto&) { LoadNextIcon(); });
  leaveTimer_ = wux::DispatcherTimer();
  leaveTimer_.Interval(std::chrono::milliseconds(120));
  leaveTimer_.Tick([this](const auto&, const auto&) { CheckPointerLeft(); });
  return true;
}

void ButtonEffects::DestroyOverlay() {
  if (iconTimer_) iconTimer_.Stop();
  iconTimer_ = nullptr;
  if (leaveTimer_) leaveTimer_.Stop();
  leaveTimer_ = nullptr;
  if (overlay_) {
    try {
      overlay_.IsOpen(false);
      overlay_.Child(nullptr);
    } catch (...) {
    }
  }
  overlay_ = nullptr;
  overlayCanvas_ = nullptr;
  overlayWindow_ = nullptr;
  iconCache_.clear();
}

void ButtonEffects::AttachDock(Button& b) {
  b.indicator = FindChildByName(b.item, L"RunningIndicator", 4);
  b.appId = AppIdFromAutomationId(std::wstring(wux::Automation::AutomationProperties::GetAutomationId(b.item)));
  const float size = std::round(24.0f * maxScale_);  // laid out at full size, so it rasterizes sharply
  if (const auto image = b.icon.try_as<wuxc::Image>()) {
    wuxc::Image copy;
    copy.Stretch(wuxm::Stretch::Uniform);
    const auto cached = iconCache_.find(b.appId);
    if (cached != iconCache_.end() && cached->second) {
      copy.Source(cached->second);
      b.hiRes = true;
    } else {
      copy.Source(image.Source());
    }
    b.overlay = copy;
  } else if (const auto child = ElementCompositionPreview::GetElementChildVisual(b.icon)) {
    // Start / Task view draw their icon as composition content: mirror it live.
    const auto compositor = child.Compositor();
    const auto surface = compositor.CreateVisualSurface();
    surface.SourceVisual(child);
    const float w = b.icon.ActualWidth() > 0 ? static_cast<float>(b.icon.ActualWidth()) : 24.0f;
    const float h = b.icon.ActualHeight() > 0 ? static_cast<float>(b.icon.ActualHeight()) : 24.0f;
    surface.SourceSize({w, h});
    const auto brush = compositor.CreateSurfaceBrush(surface);
    brush.Stretch(wuc::CompositionStretch::Uniform);
    const auto sprite = compositor.CreateSpriteVisual();
    sprite.Brush(brush);
    sprite.Size({size, size});
    wuxc::Border host;
    ElementCompositionPreview::SetElementChildVisual(host, sprite);
    b.overlay = host;
  }
  if (b.overlay) {
    b.overlay.Width(size);
    b.overlay.Height(size);
    b.overlay.IsHitTestVisible(false);
    overlayCanvas_.Children().Append(b.overlay);
    EnableTranslation(b.overlay);
    b.overlayVisual = ElementCompositionPreview::GetElementVisual(b.overlay);
    b.overlayVisual.CenterPoint({size / 2, size, 0});  // grow from the bottom center
    if (!b.hiRes && !b.appId.empty() && b.icon.try_as<wuxc::Image>() && iconTimer_) iconTimer_.Start();
  }
  if (dockActive_) {
    // A button that appears while magnifying joins in.
    if (b.overlay) {
      b.iconOpacity = b.icon.Opacity();
      b.icon.Opacity(0.0);
      b.iconHidden = true;
    }
  }
}

void ButtonEffects::DetachDock(Button& b) {
  if (b.overlay && overlayCanvas_) {
    uint32_t index = 0;
    if (overlayCanvas_.Children().IndexOf(b.overlay, index)) overlayCanvas_.Children().RemoveAt(index);
  }
  b.overlay = nullptr;
  b.overlayVisual = nullptr;
  if (b.iconHidden && b.icon) b.icon.Opacity(b.iconOpacity);
  b.iconHidden = false;
  if (b.translated) {
    SetTranslation(b.background, 0, 0);
    SetTranslation(b.indicator, 0, 0);
    SetTranslation(b.icon, 0, 0);
  }
  b.translated = false;
  b.shift = 0;
  b.hiRes = false;
}

void ButtonEffects::LoadNextIcon() {
  for (auto& b : buttons_) {
    if (b.hiRes || b.appId.empty() || !b.overlay) continue;
    const auto copy = b.overlay.try_as<wuxc::Image>();
    if (!copy) continue;
    auto cached = iconCache_.find(b.appId);
    if (cached == iconCache_.end()) {
      const double scale = repeater_.XamlRoot() ? repeater_.XamlRoot().RasterizationScale() : 1.0;
      const int pixels = static_cast<int>(std::ceil(24.0 * maxScale_ * scale / 16.0)) * 16;
      const auto start = std::chrono::steady_clock::now();
      wuxm::ImageSource source{nullptr};
      try {
        source = LoadAppIcon(b.appId, pixels);
      } catch (...) {
      }
      const auto ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
      Log(L"Magnify: %s icon for %s (%d px, %.1f ms).", source ? L"loaded the" : L"no large", b.appId.c_str(), pixels, ms);
      cached = iconCache_.emplace(b.appId, source).first;
    }
    if (cached->second) copy.Source(cached->second);
    b.hiRes = true;  // done with this one, with or without a large icon
    return;          // one per tick, so Explorer's UI thread never stalls
  }
  iconTimer_.Stop();
}

// The bar's part of the overlay window is the taskbar itself (the window moves with it, also when it
// auto-hides). A cursor outside it means the pointer left, whether or not XAML said so.
void ButtonEffects::CheckPointerLeft() {
  if (!dockActive_ || !overlayWindow_ || target_ <= 0) return;
  POINT cursor{};
  RECT rc{};
  if (!GetCursorPos(&cursor) || !GetWindowRect(overlayWindow_, &rc)) return;
  const double scale = repeater_.XamlRoot() ? repeater_.XamlRoot().RasterizationScale() : 1.0;
  const LONG barTop = rc.top + static_cast<LONG>(std::lround(popHeight_ * scale));
  if (cursor.x >= rc.left && cursor.x < rc.right && cursor.y >= barTop && cursor.y < rc.bottom) return;
  target_ = 0;
  StartFrames();
}

void ButtonEffects::MeasureBase() {
  float left = 1e9f, right = -1e9f, pitch = 0;
  for (auto& b : buttons_) {
    if (!b.icon || b.icon.Visibility() != wux::Visibility::Visible || b.item.Visibility() != wux::Visibility::Visible) {
      b.baseSize = 0;
      continue;
    }
    const float w = static_cast<float>(b.icon.ActualWidth());
    const float h = static_cast<float>(b.icon.ActualHeight());
    if (w < 1 || h < 1) {
      b.baseSize = 0;
      continue;
    }
    const auto p = b.icon.TransformToVisual(nullptr).TransformPoint({w / 2, h});
    // Recycled buttons are parked far outside the taskbar.
    if (p.X < -100 || p.X > overlayCanvas_.Width() + 100) {
      b.baseSize = 0;
      continue;
    }
    b.baseCenter = p.X;
    b.baseBottom = p.Y;
    b.baseSize = w;
    left = std::min(left, p.X);
    right = std::max(right, p.X);
    pitch = std::max(pitch, static_cast<float>(b.item.ActualWidth()));
  }
  if (pitch > 0) slot_ = pitch;
  rowLeft_ = right >= left ? left - slot_ / 2 : 0;
  rowRight_ = right >= left ? right + slot_ / 2 : 0;
}

float ButtonEffects::ScaleAt(float distance) const {
  const float d = distance / slot_;
  return 1.0f + (maxScale_ - 1.0f) * amount_ * std::exp(-kFalloff * d * d);
}

// The integral of the growth from the pointer out to `distance`: icons further out slide by the room
// the growing icons between them and the pointer take up. Continuous as the pointer moves across.
float ButtonEffects::SpreadAt(float distance) const {
  const float scale = kSpread * (maxScale_ - 1.0f) * amount_ * slot_ / 2.0f * std::sqrt(kPi / kFalloff);
  return scale * std::erf(std::sqrt(kFalloff) * distance / slot_);
}

bool ButtonEffects::Spreading() const { return applied_ && dockActive_ && amount_ > 0.0005f; }

float ButtonEffects::MapX(float x) const { return Spreading() ? x + SpreadAt(x - smoothX_) : x; }

float ButtonEffects::ShiftOf(const wux::FrameworkElement& item) const {
  for (const auto& b : buttons_) {
    if (b.item == item) return b.shift;
  }
  return 0;
}

void ButtonEffects::OnPointer(const wuxi::PointerRoutedEventArgs& e, bool leaving) {
  if (!applied_ || !overlayCanvas_ || maxScale_ <= 1.0f) return;
  const auto p = e.GetCurrentPoint(repeater_).Position();
  // Exit events bubble up from each button as the pointer crosses between them: only a pointer that
  // has really left the taskbar collapses the icons.
  const bool outside = p.X < 0 || p.Y < 0 || p.X > repeater_.ActualWidth() || p.Y > repeater_.ActualHeight();
  if (leaving) {
    if (outside) {
      target_ = 0;
      StartFrames();
    }
    return;
  }
  const auto origin = repeater_.TransformToVisual(nullptr).TransformPoint({0, 0});
  pointerX_ = p.X + origin.X;
  if (rowRight_ <= rowLeft_) MeasureBase();
  // Magnify only over the icons themselves, not the empty parts of the taskbar.
  target_ = (!outside && pointerX_ >= rowLeft_ && pointerX_ <= rowRight_) ? 1.0f : 0.0f;
  if (target_ > 0 && !dockActive_) {
    smoothX_ = pointerX_;
    ActivateDock();
  }
  StartFrames();
}

void ButtonEffects::ActivateDock() {
  MeasureBase();
  dockActive_ = true;
  amount_ = std::max(amount_, 0.0f);
  LayoutDock();  // place the copies exactly over the real icons before they swap
  overlayCanvas_.Opacity(1.0);
  if (leaveTimer_) leaveTimer_.Start();
  for (auto& b : buttons_) {
    if (b.overlay && b.icon && !b.iconHidden && b.baseSize > 0) {
      if (!b.hiRes) {
        if (const auto image = b.icon.try_as<wuxc::Image>()) b.overlay.as<wuxc::Image>().Source(image.Source());
      }
      b.iconOpacity = b.icon.Opacity();
      b.icon.Opacity(0.0);
      b.iconHidden = true;
    }
  }
}

void ButtonEffects::DeactivateDock() {
  if (!dockActive_) return;
  dockActive_ = false;
  amount_ = 0;
  if (leaveTimer_) leaveTimer_.Stop();
  if (overlayCanvas_) overlayCanvas_.Opacity(0.0);
  for (auto& b : buttons_) {
    try {
      if (b.iconHidden && b.icon) b.icon.Opacity(b.iconOpacity);
      b.iconHidden = false;
      if (b.translated) {
        SetTranslation(b.background, 0, 0);
        SetTranslation(b.indicator, 0, 0);
        SetTranslation(b.icon, 0, 0);
      }
      b.shift = 0;
    } catch (...) {
    }
  }
  if (spreadChanged_) spreadChanged_();
}

void ButtonEffects::StartFrames() {
  if (framing_) return;
  framing_ = true;
  lastFrame_ = std::chrono::steady_clock::now();
  frameToken_ = wuxm::CompositionTarget::Rendering([this](const auto&, const auto&) { OnFrame(); });
}

void ButtonEffects::StopFrames() {
  if (!framing_) return;
  framing_ = false;
  wuxm::CompositionTarget::Rendering(frameToken_);
}

void ButtonEffects::OnFrame() {
  const auto now = std::chrono::steady_clock::now();
  const float dt = std::clamp(std::chrono::duration<float>(now - lastFrame_).count(), 0.0f, 0.05f);
  lastFrame_ = now;
  // Exponential easing toward the targets: settles like a critically damped spring.
  const float tau = target_ > amount_ ? kGrowTime : kCollapseTime;
  amount_ += (target_ - amount_) * (1.0f - std::exp(-dt / tau));
  smoothX_ += (pointerX_ - smoothX_) * (1.0f - std::exp(-dt / kFollowTime));
  const bool settled = std::fabs(amount_ - target_) < 0.003f && std::fabs(smoothX_ - pointerX_) < 0.3f;
  if (settled) {
    amount_ = target_;
    smoothX_ = pointerX_;
  }
  if (!dockActive_) {
    StopFrames();
    return;
  }
  LayoutDock();
  if (spreadChanged_) spreadChanged_();
  if (settled) {
    StopFrames();
    if (target_ <= 0) DeactivateDock();
  }
}

void ButtonEffects::LayoutDock() {
  if (!overlayCanvas_) return;
  for (auto& b : buttons_) {
    if (b.baseSize <= 0) continue;
    const float distance = b.baseCenter - smoothX_;
    const float scale = ScaleAt(distance);
    const float shift = SpreadAt(distance);
    if (!b.translated) {
      EnableTranslation(b.background);
      EnableTranslation(b.indicator);
      if (!b.overlay) EnableTranslation(b.icon);
      b.translated = true;
    }
    // The highlight and running indicator slide with the icon; an icon without a copy slides too.
    SetTranslation(b.background, shift, 0);
    SetTranslation(b.indicator, shift, 0);
    b.shift = shift;
    if (!b.overlay) {
      SetTranslation(b.icon, shift, 0);
      continue;
    }
    const float size = static_cast<float>(b.overlay.Width());
    const float ratio = scale * b.baseSize / size;
    b.overlayVisual.Scale({ratio, ratio, 1});
    // Canvas y = root y + popHeight_. Bottom edge stays where the real icon's bottom is.
    SetTranslation(b.overlay, b.baseCenter + shift - size / 2, popHeight_ + b.baseBottom - size);
  }
}

void ButtonEffects::Restore() {
  if (!applied_) return;
  applied_ = false;
  StopFrames();
  try {
    if (repeater_) {
      repeater_.RemoveHandler(wux::UIElement::PointerMovedEvent(), movedHandler_);
      repeater_.RemoveHandler(wux::UIElement::PointerExitedEvent(), exitedHandler_);
      repeater_.RemoveHandler(wux::UIElement::PointerCaptureLostEvent(), exitedHandler_);
      repeater_.RemoveHandler(wux::UIElement::PointerCanceledEvent(), exitedHandler_);
    }
  } catch (...) {
  }
  try {
    DeactivateDock();
  } catch (...) {
  }
  for (auto& b : buttons_) Detach(b);
  buttons_.clear();
  DestroyOverlay();
  movedHandler_ = exitedHandler_ = nullptr;
  repeater_ = nullptr;
  amount_ = target_ = 0;
  dockActive_ = false;
  Log(L"Button effects removed.");
}

}  // namespace vitrail::tap
