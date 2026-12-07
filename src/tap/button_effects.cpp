#include "button_effects.h"

#include <algorithm>
#include <cmath>

#include <windowsx.h>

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
// Time constants of the easing, in seconds: growing in, settling, and following the pointer.
constexpr float kGrowTime = 0.07f;
constexpr float kCollapseTime = 0.06f;
constexpr float kFollowTime = 0.035f;
// The collapse when the pointer leaves the icons: a compositor animation (see StartCollapse) this
// long, with this cubic Bezier easing (fast at first, then settling, like the rest of the motion).
// It must be over well before an auto-hiding taskbar starts to slide away, about 400 ms after the
// pointer leaves it.
constexpr auto kCollapseDuration = std::chrono::milliseconds(220);
// After an icon was dragged to a new place, Explorer slides the icons into their new order. The
// magnify waits this long after the drop so it measures where they end up.
constexpr auto kAfterDrag = std::chrono::milliseconds(450);
constexpr float kCollapseEase[4] = {0.2f, 0.6f, 0.35f, 1.0f};
// Hover glow: a soft round light behind the icon under the pointer. Its diameter relative to the
// (magnified) icon, its strength at the centre (mostly hidden by the icon) and at the icon's edge,
// and how sharply it settles on one icon: weights e^(-k d^2) per button of distance, so it sits on
// the nearest icon and only blends with the next while the pointer crosses the gap between them.
constexpr float kGlowSize = 2.1f;
constexpr float kGlowCentre = 0.34f;
constexpr float kGlowEdge = 0.16f;
constexpr float kGlowSharpness = 28.0f;  // blends only within ~3 px of the boundary between buttons
// Hover indicator: the running indicator under the hovered icon grows into a bar this wide, at full
// opacity in its own colour; an app that isn't running gets a dot this wide, white at this opacity.
constexpr float kBarWidth = 24.0f;
constexpr float kDotWidth = 6.0f;
constexpr float kDotAlpha = 0.5f;
// Marks the input Vitrail replays (dwExtraInfo), so its own click hook lets it through.
constexpr ULONG_PTR kReplayMark = 0x56545250;  // "VTRP"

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

// The collapse easing at progress x (0..1), as the compositor evaluates it: the y of the cubic Bezier
// through (0,0), (x1,y1), (x2,y2), (1,1) where its x is the given one.
float CollapseEase(float x) {
  const auto curve = [](float a, float b, float t) {
    const float u = 1 - t;
    return 3 * u * u * t * a + 3 * u * t * t * b + t * t * t;
  };
  float lo = 0, hi = 1, t = x;
  for (int i = 0; i < 24; ++i) {
    t = (lo + hi) / 2;
    (curve(kCollapseEase[0], kCollapseEase[2], t) < x ? lo : hi) = t;
  }
  return curve(kCollapseEase[1], kCollapseEase[3], t);
}

}  // namespace

ButtonEffects::~ButtonEffects() {
  try {
    Restore();
  } catch (...) {
  }
}

bool ButtonEffects::Enabled() const {
  return settings_.magnify > 0 || settings_.roundHighlights || HidesHighlights();
}

bool ButtonEffects::HidesHighlights() const { return !settings_.hoverHighlight || !settings_.activeHighlight; }

void ButtonEffects::Apply(const wux::FrameworkElement& repeater, const GlassSettings& settings) {
  if (applied_ && repeater != repeater_) Restore();
  if (applied_ && settings.magnify == settings_.magnify && settings.roundHighlights == settings_.roundHighlights &&
      settings.hoverHighlight == settings_.hoverHighlight && settings.activeHighlight == settings_.activeHighlight &&
      settings.hoverGlow == settings_.hoverGlow && (!settings.hoverGlow || settings.rimColor == settings_.rimColor) &&
      settings.hoverIndicator == settings_.hoverIndicator) {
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
  pressedHandler_ = winrt::box_value(wuxi::PointerEventHandler(
      [this](const wf::IInspectable&, const wuxi::PointerRoutedEventArgs& e) { OnPress(e, true); }));
  releasedHandler_ = winrt::box_value(wuxi::PointerEventHandler(
      [this](const wf::IInspectable&, const wuxi::PointerRoutedEventArgs& e) { OnPress(e, false); }));
  repeater_.AddHandler(wux::UIElement::PointerPressedEvent(), pressedHandler_, true);
  repeater_.AddHandler(wux::UIElement::PointerReleasedEvent(), releasedHandler_, true);
  repeater_.AddHandler(wux::UIElement::PointerMovedEvent(), movedHandler_, true);
  repeater_.AddHandler(wux::UIElement::PointerExitedEvent(), exitedHandler_, true);
  repeater_.AddHandler(wux::UIElement::PointerCaptureLostEvent(), exitedHandler_, true);
  repeater_.AddHandler(wux::UIElement::PointerCanceledEvent(), exitedHandler_, true);
  applied_ = true;
  Sync();
  Log(L"Button effects on: magnify %d%%%s, round highlights %s, hover highlight %s, active highlight %s, hover glow "
      L"%s, hover indicator %s.",
      settings_.magnify, settings_.magnify > 0 && maxScale_ == 1.0f ? L" (unavailable)" : L"",
      settings_.roundHighlights ? L"on" : L"off", settings_.hoverHighlight ? L"on" : L"off",
      settings_.activeHighlight ? L"on" : L"off", glow_ ? L"on" : L"off", bar_ ? L"on" : L"off");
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
      RefreshIdentity(*known);
    }
  }
  if (overlayCanvas_) {
    // The overlay is as wide as the taskbar, which changes with the display's resolution and scale.
    if (const auto root = repeater_.XamlRoot()) {
      const auto size = root.Size();
      if (size.Width > 0 && std::fabs(size.Width - overlayCanvas_.Width()) >= 0.5) {
        overlayCanvas_.Width(size.Width);
        if (bar_) bar_.Size({size.Width, static_cast<float>(overlayCanvas_.Height())});
      }
    }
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
    if (HidesHighlights()) {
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
  if (!b.background || !HidesHighlights()) return;
  const ButtonState s = ReadState(b.stateGroups);
  // A press always shows (it is the click feedback). Over the active app, a hover highlight that is on
  // still shows.
  const bool hideHover = !settings_.hoverHighlight && s.pointerOver && !s.active;
  const bool hideActive = !settings_.activeHighlight && s.active && !(s.pointerOver && settings_.hoverHighlight);
  const bool hide = !s.pressed && (hideHover || hideActive);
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
  overlayCanvas_.Opacity(0.0);  // shown only while magnifying
  // The window is click-through except while the pointer is on the top of an enlarged icon (see
  // CheckPointer): then it takes the pointer, so Explorer counts the pointer as still on the taskbar.
  // Only then is the canvas hit-testable too: XAML hit-tests popups ahead of the taskbar's own
  // content, so a hit-testable canvas over the bar would take the pointer away from the buttons.
  // Clicks there are handled by ClickHook.
  overlayCanvas_.IsHitTestVisible(false);
  overlayCanvas_.Background(wuxm::SolidColorBrush(winrt::Windows::UI::Colors::Transparent()));
  overlay_ = wuxc::Primitives::Popup();
  overlay_.XamlRoot(root);
  overlay_.ShouldConstrainToRootBounds(false);
  overlay_.Child(overlayCanvas_);
  overlay_.HorizontalOffset(0);
  overlay_.VerticalOffset(-popHeight_);
  if (settings_.hoverGlow) CreateGlow();
  if (settings_.hoverIndicator) CreateHoverBar();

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
  overlayInput_ = false;
  // The popup belongs to the taskbar's window, whose rectangle is the bar on screen (it moves when
  // the taskbar auto-hides).
  barWindow_ = GetWindow(overlayWindow_, GW_OWNER);
  if (!barWindow_) barWindow_ = FindWindowW(L"Shell_TrayWnd", nullptr);

  iconTimer_ = wux::DispatcherTimer();
  iconTimer_.Interval(std::chrono::milliseconds(40));
  iconTimer_.Tick([this](const auto&, const auto&) { LoadNextIcon(); });
  pointerTimer_ = wux::DispatcherTimer();
  pointerTimer_.Interval(std::chrono::milliseconds(120));
  pointerTimer_.Tick([this](const auto&, const auto&) {
    KeepOverlayOnTop();
    CheckPointer();
  });
  clickTimer_ = wux::DispatcherTimer();
  clickTimer_.Interval(std::chrono::milliseconds(1));
  clickTimer_.Tick([this](const auto&, const auto&) {
    clickTimer_.Stop();
    const DWORD down = pendingDown_, up = pendingUp_;
    pendingDown_ = pendingUp_ = 0;
    if (down) ForwardClick(pendingAt_, down, up);
    UpdateClickHook();
  });
  return true;
}

// The glow is a composition sprite on an element of its own, first in the canvas so the icon copies
// draw over it. The light edge colour (RimColor) tints it, fading out to nothing at its rim.
void ButtonEffects::CreateGlow() {
  try {
    wuxc::Border host;
    host.IsHitTestVisible(false);
    overlayCanvas_.Children().InsertAt(0, host);
    const auto compositor = ElementCompositionPreview::GetElementVisual(overlayCanvas_).Compositor();
    const auto brush = compositor.CreateRadialGradientBrush();
    const auto stop = [&](float offset, float alpha) {
      winrt::Windows::UI::Color c{static_cast<uint8_t>(std::lround(alpha * 255)),
                                  static_cast<uint8_t>(settings_.rimColor >> 16), static_cast<uint8_t>(settings_.rimColor >> 8),
                                  static_cast<uint8_t>(settings_.rimColor)};
      brush.ColorStops().Append(compositor.CreateColorGradientStop(offset, c));
    };
    stop(0.0f, kGlowCentre);
    stop(1.0f / kGlowSize, kGlowEdge);  // the icon's edge
    stop(0.75f, kGlowEdge * 0.3f);
    stop(1.0f, 0.0f);
    glow_ = compositor.CreateSpriteVisual();
    glow_.Brush(brush);
    glow_.Opacity(0.0f);
    ElementCompositionPreview::SetElementChildVisual(host, glow_);
  } catch (...) {
    glow_ = nullptr;
    Log(L"Magnify: the hover glow could not be created (0x%08X).", static_cast<unsigned>(winrt::to_hresult()));
  }
}

// The hover bar: a rounded rectangle on a shape visual as big as the canvas, so moving and resizing
// it only touches the geometry.
void ButtonEffects::CreateHoverBar() {
  try {
    wuxc::Border host;
    host.IsHitTestVisible(false);
    overlayCanvas_.Children().InsertAt(0, host);
    const auto compositor = ElementCompositionPreview::GetElementVisual(overlayCanvas_).Compositor();
    barGeometry_ = compositor.CreateRoundedRectangleGeometry();
    barBrush_ = compositor.CreateColorBrush(winrt::Windows::UI::Colors::Transparent());
    const auto shape = compositor.CreateSpriteShape(barGeometry_);
    shape.FillBrush(barBrush_);
    bar_ = compositor.CreateShapeVisual();
    bar_.Size({static_cast<float>(overlayCanvas_.Width()), static_cast<float>(overlayCanvas_.Height())});
    bar_.Shapes().Append(shape);
    bar_.Opacity(0.0f);
    ElementCompositionPreview::SetElementChildVisual(host, bar_);
  } catch (...) {
    bar_ = nullptr;
    barGeometry_ = nullptr;
    barBrush_ = nullptr;
    Log(L"Magnify: the hover indicator could not be created (0x%08X).", static_cast<unsigned>(winrt::to_hresult()));
  }
}

// How much the icon of `b` counts as the one under the pointer: 1 on it, falling to 0 within a few
// pixels past the boundary with the next button.
float ButtonEffects::HoverWeight(const Button& b) const {
  if (b.baseSize <= 0 || !b.overlay) return 0.0f;
  const float d = (b.baseCenter - smoothX_) / slot_;
  return std::exp(-kGlowSharpness * d * d);
}

// Grows the indicator under the hovered icon into a bar (or shows a dot for an app that isn't
// running), as far as the magnify has grown. It always belongs to one icon, the one whose button the
// pointer is in, and glides over when that changes, rather than stopping between two icons.
void ButtonEffects::PlaceHoverBar() {
  if (!bar_) return;
  const auto now = std::chrono::steady_clock::now();
  const float dt = std::clamp(std::chrono::duration<float>(now - barTime_).count(), 0.0f, 0.05f);
  barTime_ = now;
  // The icon whose button the pointer is in: the nearest one, unless the pointer is past either end.
  const Button* hovered = nullptr;
  float best = 1e9f;
  for (const auto& b : buttons_) {
    if (b.baseSize <= 0 || !b.overlay) continue;
    const float d = std::fabs(b.baseCenter - smoothX_);
    if (d < best) {
      best = d;
      hovered = &b;
    }
  }
  if (!hovered || best > slot_ / 2 + 1.0f) {
    bar_.Opacity(0.0f);
    barShown_ = false;
    barSettled_ = true;
    return;
  }
  const float t = std::clamp(amount_, 0.0f, 1.0f);
  winrt::Windows::UI::Color colour{static_cast<uint8_t>(kDotAlpha * 255 * t), 255, 255, 255};
  float rest = 0, grown = kDotWidth, height = indicatorHeight_;
  if (const auto& ind = hovered->indicator; ind && ind.ActualWidth() > 0 && ind.Visibility() == wux::Visibility::Visible) {
    rest = static_cast<float>(ind.ActualWidth());
    grown = std::max(kBarWidth, rest);
    height = static_cast<float>(ind.ActualHeight());
    colour = {255, 255, 255, 255};
    if (const auto shape = ind.try_as<wuxs::Shape>()) {
      if (const auto fill = shape.Fill().try_as<wuxm::SolidColorBrush>()) colour = fill.Color();
    }
    colour.A = static_cast<uint8_t>(colour.A + (255 - colour.A) * t);  // from its own opacity to full
  }
  const float x = hovered->baseCenter + hovered->shift;
  const float width = rest + (grown - rest) * t;
  if (!barShown_) {
    barX_ = x;
    barWidth_ = width;
    barShown_ = true;
  } else {
    // The same easing as the icons follow the pointer with, a little slower so the move reads.
    const float k = 1.0f - std::exp(-dt / (kFollowTime * 1.6f));
    barX_ += (x - barX_) * k;
    barWidth_ += (width - barWidth_) * k;
    if (std::fabs(barX_ - x) < 0.3f) barX_ = x;
    if (std::fabs(barWidth_ - width) < 0.3f) barWidth_ = width;
  }
  barSettled_ = barX_ == x && barWidth_ == width;
  barBrush_.Color(colour);
  barGeometry_.Size({barWidth_, height});
  barGeometry_.Offset({barX_ - barWidth_ / 2, popHeight_ + indicatorY_});
  barGeometry_.CornerRadius({height / 2, height / 2});
  bar_.Opacity(1.0f);
}

// Centres the glow on the icon under the pointer, sized to it, as bright as the magnify is grown.
void ButtonEffects::PlaceGlow() {
  if (!glow_) return;
  float total = 0, x = 0, bottom = 0, size = 0;
  for (const auto& b : buttons_) {
    const float w = HoverWeight(b);
    if (w <= 0) continue;
    total += w;
    x += w * (b.baseCenter + b.shift);
    bottom += w * (popHeight_ + b.baseBottom);
    size += w * ScaleAt(b.baseCenter - smoothX_) * b.baseSize;
  }
  if (total < 1e-4f) {
    glow_.Opacity(0.0f);
    return;
  }
  x /= total;
  bottom /= total;
  size /= total;
  const float diameter = size * kGlowSize;
  glow_.Size({diameter, diameter});
  glow_.Offset({x - diameter / 2, bottom - size / 2 - diameter / 2, 0});
  glow_.Opacity(std::clamp(amount_, 0.0f, 1.0f));
}

void ButtonEffects::DestroyOverlay() {
  if (iconTimer_) iconTimer_.Stop();
  iconTimer_ = nullptr;
  if (pointerTimer_) pointerTimer_.Stop();
  pointerTimer_ = nullptr;
  if (clickTimer_) clickTimer_.Stop();
  clickTimer_ = nullptr;
  barWindow_ = nullptr;
  overlayInput_ = false;
  heldDown_ = pendingDown_ = pendingUp_ = 0;
  UpdateClickHook();  // off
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
  glow_ = nullptr;
  bar_ = nullptr;
  barGeometry_ = nullptr;
  barBrush_ = nullptr;
  barShown_ = false;
  barSettled_ = true;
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
    WidenClip(b);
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
  RestoreClip(b);
}

void ButtonEffects::WidenClip(Button& b) {
  if (b.clip || !b.item) return;
  try {
    const auto clip = ElementCompositionPreview::GetElementVisual(b.item).Clip().try_as<wuc::InsetClip>();
    if (!clip) return;
    b.clip = clip;
    b.clipLeft = clip.LeftInset();
    b.clipRight = clip.RightInset();
    // Wider than any slide: neighbours move at most a few slots.
    const float slack = -4.0f * slot_;
    clip.LeftInset(slack);
    clip.RightInset(slack);
  } catch (...) {
  }
}

void ButtonEffects::RestoreClip(Button& b) {
  if (!b.clip) return;
  try {
    // Only if Explorer still uses it; a clip it has replaced is none of ours.
    if (b.item && ElementCompositionPreview::GetElementVisual(b.item).Clip() == b.clip) {
      b.clip.LeftInset(b.clipLeft);
      b.clip.RightInset(b.clipRight);
    }
  } catch (...) {
  }
  b.clip = nullptr;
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

bool ButtonEffects::CursorInRoot(float& x, float& y) const {
  POINT cursor{};
  return GetCursorPos(&cursor) && ScreenToRoot(cursor, x, y);
}

bool ButtonEffects::ScreenToRoot(POINT p, float& x, float& y) const {
  // The root's place on screen: the taskbar window's corner, plus the offset measured from the first
  // pointer event (see OnPointer). Known whenever magnify is on, since it only starts from one.
  if (!rootCalibrated_ || !repeater_ || !barWindow_) return false;
  RECT bar{};
  if (!GetWindowRect(barWindow_, &bar)) return false;
  const double scale = repeater_.XamlRoot() ? repeater_.XamlRoot().RasterizationScale() : 1.0;
  x = static_cast<float>((p.x - bar.left) / scale) - rootOffsetX_;
  y = static_cast<float>((p.y - bar.top) / scale) - rootOffsetY_;
  return true;
}

bool ButtonEffects::OnIconTop(float x, float y) const {
  return dockActive_ && target_ > 0 && y < 0 && y >= PopTopAt(x) && x >= MapX(rowLeft_) && x <= MapX(rowRight_);
}

bool ButtonEffects::BarMoved() const {
  RECT now{};
  if (!barWindow_ || !GetWindowRect(barWindow_, &now)) return false;
  return std::abs(now.top - barRect_.top) > 1 || std::abs(now.left - barRect_.left) > 1;
}

bool ButtonEffects::BarShown() const {
  RECT bar{};
  if (!barWindow_ || !GetWindowRect(barWindow_, &bar)) return true;
  MONITORINFO monitor{sizeof(monitor)};
  if (!GetMonitorInfoW(MonitorFromWindow(barWindow_, MONITOR_DEFAULTTONEAREST), &monitor)) return true;
  const RECT& m = monitor.rcMonitor;
  return bar.left >= m.left && bar.top >= m.top && bar.right <= m.right && bar.bottom <= m.bottom;
}

// Top edge of the enlarged icons at root x: the outline the magnified row draws, gaps included, so
// the pointer can glide along the tops of the icons. Negative values are above the bar.
float ButtonEffects::PopTopAt(float x) const {
  for (const auto& b : buttons_) {
    if (b.baseSize > 0) return b.baseBottom - b.baseSize * ScaleAt(x - smoothX_) - 2.0f;
  }
  return 0;
}

// A click on the top of an enlarged icon, above the bar: replay it on the real button straight below,
// so it does exactly what clicking the taskbar does (switch to the app, its menu, a new window).
// The pointer goes into the bar for the click and comes straight back, in one batch of input.
void ButtonEffects::ForwardClick(POINT p, DWORD down, DWORD up) {
  if (!rootCalibrated_) return;
  float iconTop = 12.0f;  // where the real icons' tops are on the bar
  for (const auto& b : buttons_) {
    if (b.baseSize > 0) {
      iconTop = b.baseBottom - b.baseSize;
      break;
    }
  }
  const double scale = repeater_.XamlRoot() ? repeater_.XamlRoot().RasterizationScale() : 1.0;
  RECT bar{};
  GetWindowRect(barWindow_, &bar);
  const LONG barY = bar.top + static_cast<LONG>(std::lround((rootOffsetY_ + iconTop + 2.0f) * scale));
  SetOverlayInput(false);  // the replayed click must reach the taskbar

  const int vx = GetSystemMetrics(SM_XVIRTUALSCREEN), vy = GetSystemMetrics(SM_YVIRTUALSCREEN);
  const int vw = std::max(2, GetSystemMetrics(SM_CXVIRTUALSCREEN)), vh = std::max(2, GetSystemMetrics(SM_CYVIRTUALSCREEN));
  auto at = [&](LONG x, LONG y, DWORD flags) {
    INPUT in{};
    in.type = INPUT_MOUSE;
    in.mi.dx = MulDiv(x - vx, 65535, vw - 1);
    in.mi.dy = MulDiv(y - vy, 65535, vh - 1);
    in.mi.dwFlags = MOUSEEVENTF_MOVE | MOUSEEVENTF_ABSOLUTE | MOUSEEVENTF_VIRTUALDESK | flags;
    in.mi.dwExtraInfo = kReplayMark;
    return in;
  };
  INPUT inputs[] = {at(p.x, barY, 0), at(p.x, barY, down), at(p.x, barY, up), at(p.x, p.y, 0)};
  if (SendInput(4, inputs, sizeof(INPUT)) != 4) Log(L"Magnify: a click above the bar could not be passed on.");
}

namespace {
ButtonEffects* g_hookOwner = nullptr;
}

LRESULT CALLBACK ButtonEffects::ClickHook(int code, WPARAM wp, LPARAM lp) {
  // Runs on the taskbar's thread (the one that set the hook), between its messages.
  if (code == HC_ACTION && g_hookOwner) {
    const auto* info = reinterpret_cast<const MSLLHOOKSTRUCT*>(lp);
    DWORD down = 0, up = 0;
    bool isDown = false;
    switch (wp) {
      case WM_LBUTTONDOWN: isDown = true; [[fallthrough]];
      case WM_LBUTTONUP: down = MOUSEEVENTF_LEFTDOWN, up = MOUSEEVENTF_LEFTUP; break;
      case WM_RBUTTONDOWN: isDown = true; [[fallthrough]];
      case WM_RBUTTONUP: down = MOUSEEVENTF_RIGHTDOWN, up = MOUSEEVENTF_RIGHTUP; break;
      case WM_MBUTTONDOWN: isDown = true; [[fallthrough]];
      case WM_MBUTTONUP: down = MOUSEEVENTF_MIDDLEDOWN, up = MOUSEEVENTF_MIDDLEUP; break;
      default: break;
    }
    // The replay goes through untouched.
    if (down && info->dwExtraInfo != kReplayMark) {
      try {
        if (g_hookOwner->OnHookButton(info->pt, down, up, isDown)) return 1;
      } catch (...) {
      }
    }
  }
  return CallNextHookEx(nullptr, code, wp, lp);
}

// True when the hook should swallow this button event. A press on a top is held back; its release
// replays the click on the bar if the pointer is still on a top, and is dropped otherwise (like
// pressing a button and sliding off it).
bool ButtonEffects::OnHookButton(POINT p, DWORD down, DWORD up, bool isDown) {
  float x = 0, y = 0;
  const bool onTop = ScreenToRoot(p, x, y) && OnIconTop(x, y);
  if (isDown) {
    if (heldDown_ || !onTop) return false;
    heldDown_ = down;
    return true;
  }
  if (heldDown_ != down) return false;
  heldDown_ = 0;
  if (onTop) {
    pendingDown_ = down;
    pendingUp_ = up;
    pendingAt_ = p;
  }
  if (clickTimer_) clickTimer_.Start();  // replay (and unhook if the pointer has left) after returning
  return true;
}

// The hook is on only while the pointer is on the tops, or a press there awaits its release.
void ButtonEffects::UpdateClickHook() {
  const bool want = overlayWindow_ && (overlayInput_ || heldDown_);
  if (want && !clickHook_ && !g_hookOwner) {
    HMODULE module = nullptr;
    GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                       reinterpret_cast<LPCWSTR>(&ClickHook), &module);
    clickHook_ = SetWindowsHookExW(WH_MOUSE_LL, &ClickHook, module, 0);
    if (clickHook_) {
      g_hookOwner = this;
    } else {
      Log(L"Magnify: clicks above the bar can't be caught (error %lu).", GetLastError());
    }
  } else if (!want && clickHook_) {
    UnhookWindowsHookEx(clickHook_);
    clickHook_ = nullptr;
    if (g_hookOwner == this) g_hookOwner = nullptr;
    heldDown_ = 0;
  }
}

void ButtonEffects::SetOverlayInput(bool on) {
  if (!overlayWindow_ || on == overlayInput_) return;
  overlayInput_ = on;
  if (overlayCanvas_) overlayCanvas_.IsHitTestVisible(on);
  const LONG_PTR style = GetWindowLongPtrW(overlayWindow_, GWL_EXSTYLE);
  SetWindowLongPtrW(overlayWindow_, GWL_EXSTYLE, on ? (style & ~WS_EX_TRANSPARENT) : (style | WS_EX_TRANSPARENT));
  if (pointerTimer_) {
    // A new interval only counts from the next start.
    const bool running = pointerTimer_.IsEnabled();
    pointerTimer_.Stop();
    pointerTimer_.Interval(std::chrono::milliseconds(on ? 15 : 120));
    if (running) pointerTimer_.Start();
  }
  UpdateClickHook();
  Log(L"Magnify: pointer %s the top of the icons.", on ? L"on" : L"off");
}

// The pointer went from the bar onto the overlay and from there off the taskbar, so the button it
// left never heard that it left: its tooltip would stay up for seconds, and with it an auto-hiding
// taskbar. Close the taskbar's open tooltips (only tooltips: menus and flyouts stay).
void ButtonEffects::CloseTooltips() {
  const auto root = repeater_ ? repeater_.XamlRoot() : nullptr;
  if (!root) return;
  for (const auto& popup : wuxm::VisualTreeHelper::GetOpenPopupsForXamlRoot(root)) {
    if (popup == overlay_) continue;
    if (const auto tip = popup.Child().try_as<wuxc::ToolTip>()) tip.IsOpen(false);
  }
}

// The taskbar reports pointer moves only while the pointer is on the bar, and its exit event carries
// the last position inside it. So the real cursor decides:
//   * on the bar, over the icons: the taskbar's own pointer events drive the magnify;
//   * on the top of an enlarged icon (above the bar): the overlay takes the pointer, so the taskbar
//     stays up (Explorer counts its own popups as part of it) and the click goes to that app; the
//     magnify follows the cursor from here;
//   * anywhere else: the icons collapse.
// When the taskbar starts sliding away (auto-hide), the magnify switches off at once instead.
void ButtonEffects::CheckPointer() {
  if (!dockActive_ || !overlayCanvas_) return;
  if (BarMoved()) {
    LogSlidAway();
    DeactivateDock();
    StopFrames();
    return;
  }
  float x = 0, y = 0;
  if (!CursorInRoot(x, y)) return;
  const float height = repeater_.XamlRoot() ? static_cast<float>(repeater_.XamlRoot().Size().Height) : 48.0f;
  const bool onBar = y >= 0 && y < height;
  if (onBar && x >= rowLeft_ && x <= rowRight_) {
    SetOverlayInput(false);
    return;
  }
  if (OnIconTop(x, y)) {
    SetOverlayInput(true);
    if (std::fabs(x - pointerX_) > 0.01f) {
      pointerX_ = x;
      StartFrames();
    }
    return;
  }
  const bool wasOnTop = overlayInput_;
  SetOverlayInput(false);
  if (wasOnTop) {
    try {
      CloseTooltips();
    } catch (...) {
    }
  }
  if (target_ > 0) {
    Log(L"Magnify: pointer left at %.0f, %.0f (icon top there %.0f).", x, y, PopTopAt(x));
    target_ = 0;
    Retarget();
    StartFrames();
  }
}

void ButtonEffects::MeasureBase() {
  float left = 1e9f, right = -1e9f, pitch = 0;
  bool foundIndicator = false;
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
    if (!foundIndicator && b.indicator && b.indicator.ActualHeight() > 0) {
      // Every button's indicator sits at the same height; the hover bar uses it for all of them.
      indicatorY_ = b.indicator.TransformToVisual(nullptr).TransformPoint({0, 0}).Y;
      indicatorHeight_ = static_cast<float>(b.indicator.ActualHeight());
      foundIndicator = true;
    } else if (!foundIndicator) {
      indicatorY_ = p.Y + 4.0f;  // where Windows puts it: 4 px under a 24 px icon on a 48 px bar
    }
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
    // Its position is the last one inside the taskbar: ask where the cursor really is.
    if (dockActive_) {
      CheckPointer();
    } else if (outside) {
      target_ = 0;
    }
    return;
  }
  const auto origin = repeater_.TransformToVisual(nullptr).TransformPoint({0, 0});
  pointerX_ = p.X + origin.X;
  const float pointerY = p.Y + origin.Y;
  if (!barWindow_) return;
  // Dragging an icon to move it: Explorer moves the real button, which the enlarged copies can't
  // follow. So the magnify goes off as soon as a press turns into a drag, and stays off until the
  // button is up and Explorer has finished sliding the icons into their new order.
  const bool leftDown = e.GetCurrentPoint(repeater_).Properties().IsLeftButtonPressed();
  if (!leftDown) {
    if (dragging_) dragEnded_ = std::chrono::steady_clock::now();
    pressed_ = dragging_ = false;
  } else if (pressed_ && !dragging_ && std::fabs(pointerX_ - pressX_) >= DragDistance()) {
    dragging_ = true;
    Log(L"Magnify: off while an icon is dragged.");
    target_ = 0;
    if (dockActive_) {
      DeactivateDock();
      StopFrames();
    }
  }
  if (dragging_ || std::chrono::steady_clock::now() - dragEnded_ < kAfterDrag) return;
  const DWORD pos = GetMessagePos();
  POINT at{GET_X_LPARAM(pos), GET_Y_LPARAM(pos)};
  // Where the XAML root sits in the taskbar window, measured once: the message's screen position
  // against the event's root position. The window's own corner gives the rest, live.
  if (!rootCalibrated_) {
    RECT bar{};
    GetWindowRect(barWindow_, &bar);
    const double scale = repeater_.XamlRoot() ? repeater_.XamlRoot().RasterizationScale() : 1.0;
    rootOffsetX_ = static_cast<float>((at.x - bar.left) / scale) - pointerX_;
    rootOffsetY_ = static_cast<float>((at.y - bar.top) / scale) - pointerY;
    rootCalibrated_ = true;
    Log(L"Magnify: the taskbar's XAML root is at %.1f, %.1f in its window (window at %ld, %ld).", rootOffsetX_,
        rootOffsetY_, bar.left, bar.top);
  }
  // When a window preview closes, XAML replays the last pointer move it saw, at that old position,
  // though the cursor may be far away by now (the message says where it really is). Trust only
  // moves where the two agree.
  float mx = 0, my = 0;
  if (ScreenToRoot(at, mx, my) && (std::fabs(mx - pointerX_) > 6.0f || std::fabs(my - pointerY) > 6.0f)) {
    if (dockActive_) CheckPointer();
    return;
  }
  if (rowRight_ <= rowLeft_) MeasureBase();
  // Magnify only over the icons themselves, not the empty parts of the taskbar.
  target_ = (!outside && pointerX_ >= rowLeft_ && pointerX_ <= rowRight_) ? 1.0f : 0.0f;
  // An auto-hiding taskbar that is still sliding into view: wait until it is all there.
  if (target_ > 0 && !dockActive_ && !BarShown()) return;
  if (target_ > 0 && !dockActive_) {
    smoothX_ = pointerX_;
    ActivateDock();
  }
  Retarget();
  StartFrames();
}

// Left button down / up anywhere on the buttons (seen even though the buttons handle them).
void ButtonEffects::OnPress(const wuxi::PointerRoutedEventArgs& e, bool down) {
  if (!applied_ || !overlayCanvas_) return;
  if (down) {
    if (!e.GetCurrentPoint(repeater_).Properties().IsLeftButtonPressed()) return;
    pressed_ = true;
    pressX_ = static_cast<float>(e.GetCurrentPoint(nullptr).Position().X);
    return;
  }
  if (dragging_) dragEnded_ = std::chrono::steady_clock::now();
  pressed_ = dragging_ = false;
}

// How far the pointer may move with the button down before it counts as a drag: a little less than
// Windows' own drag distance, so the magnify is off before Explorer starts moving the button.
float ButtonEffects::DragDistance() const {
  const double scale = repeater_ && repeater_.XamlRoot() ? repeater_.XamlRoot().RasterizationScale() : 1.0;
  return std::max(2.0f, static_cast<float>(GetSystemMetrics(SM_CXDRAG) / scale) - 1.0f);
}

// Explorer reuses a closed app's button for the next app that opens: the copy must follow.
void ButtonEffects::RefreshIdentity(Button& b) {
  if (!b.overlay || !b.item) return;
  const auto appId = AppIdFromAutomationId(std::wstring(wux::Automation::AutomationProperties::GetAutomationId(b.item)));
  if (appId == b.appId) return;
  b.appId = appId;
  b.hiRes = false;
  const auto image = b.icon.try_as<wuxc::Image>();
  const auto copy = b.overlay.try_as<wuxc::Image>();
  if (!image || !copy) return;
  const auto cached = iconCache_.find(b.appId);
  if (cached != iconCache_.end() && cached->second) {
    copy.Source(cached->second);
    b.hiRes = true;
  } else {
    copy.Source(image.Source());
    if (!b.appId.empty() && iconTimer_) iconTimer_.Start();
  }
}

// Explorer can swap the parts inside a button for new ones (seen with the running indicator after
// apps had opened and closed for a while), and then the slide moved elements that were no longer
// shown. Each magnify starts by looking the parts up again.
void ButtonEffects::RefreshParts(Button& b) {
  if (!b.item) return;
  const auto background = FindChildByName(b.item, L"BackgroundElement", 4).try_as<wuxc::Border>();
  const auto icon = FindChildByName(b.item, L"Icon", 4);
  if ((background && background != b.background) || (icon && icon != b.icon)) {
    Log(L"Magnify: Explorer replaced the %s of a button; using the new one.", icon != b.icon ? L"icon" : L"highlight");
    Detach(b);  // its highlight and dock state belong to the old parts
    b.background = nullptr;
    b.icon = nullptr;
    b.indicator = nullptr;
    Attach(b);
    return;
  }
  const auto indicator = FindChildByName(b.item, L"RunningIndicator", 4);
  if (indicator == b.indicator) return;
  if (b.indicator) Log(L"Magnify: Explorer replaced a running indicator; using the new one.");
  try {
    if (b.translated && b.indicator) SetTranslation(b.indicator, 0, 0);
  } catch (...) {
  }
  b.indicator = indicator;
  if (b.translated) EnableTranslation(b.indicator);
}

void ButtonEffects::ActivateDock() {
  for (auto& b : buttons_) RefreshParts(b);
  MeasureBase();
  for (auto& b : buttons_) {
    if (b.baseSize > 0) {
      RefreshIdentity(b);
      WidenClip(b);
    }
  }
  dockActive_ = true;
  amount_ = std::max(amount_, 0.0f);
  LayoutDock();  // place the copies exactly over the real icons before they swap
  KeepOverlayOnTop();
  overlayCanvas_.Opacity(1.0);
  if (barWindow_) GetWindowRect(barWindow_, &barRect_);
  if (pointerTimer_) pointerTimer_.Start();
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

void ButtonEffects::KeepOverlayOnTop() {
  if (!overlayWindow_ || !barWindow_) return;
  // Walk up from the overlay through the windows above it. The topmost band is short, so this stops
  // after a few steps; give up after 64 rather than walk the whole desktop.
  int steps = 0;
  for (HWND w = GetWindow(overlayWindow_, GW_HWNDPREV); w && steps < 64; w = GetWindow(w, GW_HWNDPREV), ++steps) {
    if (w == barWindow_) {
      SetWindowPos(overlayWindow_, HWND_TOPMOST, 0, 0, 0, 0,
                   SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_NOOWNERZORDER);
      if (!loggedRaise_) {
        Log(L"Magnify: the taskbar had come above the overlay window; put the overlay back on top.");
        loggedRaise_ = true;
      }
      return;
    }
  }
}

void ButtonEffects::DeactivateDock() {
  if (!dockActive_) return;
  dockActive_ = false;
  amount_ = 0;
  SetOverlayInput(false);
  if (pointerTimer_) pointerTimer_.Stop();
  if (overlayCanvas_) overlayCanvas_.Opacity(0.0);
  if (glow_) glow_.Opacity(0.0f);
  if (bar_) bar_.Opacity(0.0f);
  barShown_ = false;
  barSettled_ = true;
  for (auto& b : buttons_) {
    try {
      if (b.iconHidden && b.icon) b.icon.Opacity(b.iconOpacity);
    } catch (...) {
    }
  }
  // The values just set are where the collapse ends, so ending its animations changes nothing.
  StopCollapse();
  for (auto& b : buttons_) {
    try {
      b.iconHidden = false;
      if (b.translated) {
        SetTranslation(b.background, 0, 0);
        SetTranslation(b.indicator, 0, 0);
        SetTranslation(b.icon, 0, 0);
      }
      b.shift = 0;
    } catch (...) {
    }
    RestoreClip(b);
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
  if (!dockActive_) {
    StopFrames();
    return;
  }
  if (BarMoved()) {  // the taskbar is sliding away: switch off at once rather than ride along
    LogSlidAway();
    DeactivateDock();
    StopFrames();
    return;
  }
  Retarget();
  if (collapsing_) {
    // The compositor moves the icons; follow along for the pill, which widens with the spread.
    const float t = CollapseProgress();
    if (t >= 1.0f) {
      StopFrames();
      DeactivateDock();
      return;
    }
    amount_ = collapseFrom_ * (1.0f - CollapseEase(t));
    if (handoff_) {
      for (auto& b : buttons_) {
        if (b.baseSize > 0) b.shift = SpreadAt(b.baseCenter - smoothX_);
      }
    } else {
      LayoutDock();  // the animations could not start
    }
    if (spreadChanged_) spreadChanged_();
    return;
  }
  // Exponential easing toward the targets: settles like a critically damped spring.
  const float tau = target_ > amount_ ? kGrowTime : kCollapseTime;
  amount_ += (target_ - amount_) * (1.0f - std::exp(-dt / tau));
  smoothX_ += (pointerX_ - smoothX_) * (1.0f - std::exp(-dt / kFollowTime));
  const bool settled = std::fabs(amount_ - target_) < 0.003f && std::fabs(smoothX_ - pointerX_) < 0.3f && barSettled_;
  if (settled) {
    amount_ = target_;
    smoothX_ = pointerX_;
  }
  LayoutDock();
  if (spreadChanged_) spreadChanged_();
  if (settled) {
    StopFrames();
    if (target_ <= 0) DeactivateDock();
  }
}

// The taskbar's slide blocks its thread, so icons still enlarged when it starts stay frozen above the
// bar until it ends. That must not happen; say so if it does.
void ButtonEffects::LogSlidAway() const {
  if (!collapsing_ && amount_ > 0.001f) {
    Log(L"Magnify: the taskbar slid away with the icons still enlarged (%.2f, target %.0f).", amount_, target_);
  }
}

float ButtonEffects::CollapseProgress() const {
  const auto elapsed = std::chrono::steady_clock::now() - collapseStart_;
  return std::clamp(std::chrono::duration<float>(elapsed).count() /
                        std::chrono::duration<float>(kCollapseDuration).count(),
                    0.0f, 1.0f);
}

// After target_ changed: a pointer that left the icons starts the collapse; one that came back to
// them during it takes over from wherever the collapse has got to.
void ButtonEffects::Retarget() {
  if (!dockActive_) return;
  if (target_ <= 0 && !collapsing_ && amount_ > 0.001f) {
    StartCollapse();
  } else if (target_ > 0 && collapsing_) {
    amount_ = collapseFrom_ * (1.0f - CollapseEase(CollapseProgress()));
    StopCollapse();
  }
}

// The collapse runs on the compositor, not frame by frame. Right after the pointer leaves, Explorer
// can stop the taskbar's thread for half a second (with an app's tooltip open it often does, and then
// slides an auto-hiding taskbar away), and icons left enlarged in the overlay would hang above the
// bar until the slide was over. So the copies shrink back over the real icons, the highlights and
// running indicators slide home, and at the end the copies go and the real icons come back: all
// animations the compositor plays by itself, whatever the taskbar's thread is doing.
void ButtonEffects::StartCollapse() {
  if (!overlayCanvas_) return;
  collapsing_ = true;
  collapseFrom_ = amount_;
  collapseStart_ = std::chrono::steady_clock::now();
  pointerX_ = smoothX_;
  try {
    const auto compositor = ElementCompositionPreview::GetElementVisual(overlayCanvas_).Compositor();
    const auto ease = compositor.CreateCubicBezierEasingFunction({kCollapseEase[0], kCollapseEase[1]},
                                                                 {kCollapseEase[2], kCollapseEase[3]});
    const wf::TimeSpan duration = kCollapseDuration;
    const auto animate = [&](const wuc::Visual& visual, const wchar_t* property, wf::Numerics::float3 to) {
      auto a = compositor.CreateVector3KeyFrameAnimation();
      a.InsertKeyFrame(1.0f, to, ease);
      a.Duration(duration);
      visual.StartAnimation(property, a);
    };
    const auto slideHome = [&](const wux::UIElement& e) {
      if (e) animate(ElementCompositionPreview::GetElementVisual(e), L"Translation", {0, 0, 0});
    };
    // XAML owns Opacity, so the swap at the end is a storyboard (Opacity animations run on the
    // compositor too); it holds the end values until DeactivateDock sets them for good.
    handoff_ = wuxma::Storyboard();
    const auto atEnd = [&](const wux::DependencyObject& target, double value) {
      wuxma::DiscreteDoubleKeyFrame key;
      key.KeyTime(wuxma::KeyTimeHelper::FromTimeSpan(duration));
      key.Value(value);
      wuxma::DoubleAnimationUsingKeyFrames a;
      a.KeyFrames().Append(key);
      wuxma::Storyboard::SetTarget(a, target);
      wuxma::Storyboard::SetTargetProperty(a, L"Opacity");
      handoff_.Children().Append(a);
    };
    atEnd(overlayCanvas_, 0.0);
    for (const auto& visual : {wuc::Visual(glow_), wuc::Visual(bar_)}) {
      if (!visual) continue;
      auto fade = compositor.CreateScalarKeyFrameAnimation();
      fade.InsertKeyFrame(1.0f, 0.0f, ease);
      fade.Duration(duration);
      visual.StartAnimation(L"Opacity", fade);
    }
    for (auto& b : buttons_) {
      if (b.translated) {
        slideHome(b.background);
        slideHome(b.indicator);
        if (!b.overlay) slideHome(b.icon);
      }
      if (b.overlay && b.overlayVisual && b.baseSize > 0) {
        const float size = static_cast<float>(b.overlay.Width());
        const float ratio = b.baseSize / size;
        animate(b.overlayVisual, L"Scale", {ratio, ratio, 1});
        animate(b.overlayVisual, L"Translation", {b.baseCenter - size / 2, popHeight_ + b.baseBottom - size, 0});
      }
      if (b.iconHidden && b.icon) atEnd(b.icon, b.iconOpacity);
    }
    handoff_.Begin();
  } catch (...) {
    // Then the frames do the collapse (OnFrame), as long as the taskbar's thread runs.
    Log(L"Magnify: the collapse animation could not start (0x%08X).", static_cast<unsigned>(winrt::to_hresult()));
    StopCollapse();
    collapsing_ = true;
  }
}

// Ends the collapse animations; what they animated stays where they had got to.
void ButtonEffects::StopCollapse() {
  if (!collapsing_) return;
  collapsing_ = false;
  const auto stop = [](const wux::UIElement& e) {
    if (e) ElementCompositionPreview::GetElementVisual(e).StopAnimation(L"Translation");
  };
  try {
    if (glow_) glow_.StopAnimation(L"Opacity");
    if (bar_) bar_.StopAnimation(L"Opacity");
  } catch (...) {
  }
  for (auto& b : buttons_) {
    try {
      stop(b.background);
      stop(b.indicator);
      stop(b.icon);
      stop(b.overlay);
      if (b.overlayVisual) b.overlayVisual.StopAnimation(L"Scale");
    } catch (...) {
    }
  }
  try {
    if (handoff_) handoff_.Stop();
  } catch (...) {
  }
  handoff_ = nullptr;
}

void ButtonEffects::LayoutDock() {
  if (!overlayCanvas_) return;
  for (auto& b : buttons_) {
    if (b.baseSize <= 0) {
      // Not on the bar (a closed app's button that Explorer parked for reuse): no copy either.
      if (b.overlay && b.overlay.Visibility() != wux::Visibility::Collapsed) b.overlay.Visibility(wux::Visibility::Collapsed);
      continue;
    }
    if (b.overlay && b.overlay.Visibility() != wux::Visibility::Visible) b.overlay.Visibility(wux::Visibility::Visible);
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
  PlaceGlow();
  PlaceHoverBar();
}

void ButtonEffects::Restore() {
  if (!applied_) return;
  applied_ = false;
  StopFrames();
  try {
    if (repeater_) {
      repeater_.RemoveHandler(wux::UIElement::PointerPressedEvent(), pressedHandler_);
      repeater_.RemoveHandler(wux::UIElement::PointerReleasedEvent(), releasedHandler_);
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
  movedHandler_ = exitedHandler_ = pressedHandler_ = releasedHandler_ = nullptr;
  pressed_ = dragging_ = false;
  repeater_ = nullptr;
  amount_ = target_ = 0;
  dockActive_ = false;
  Log(L"Button effects removed.");
}

}  // namespace vitrail::tap
