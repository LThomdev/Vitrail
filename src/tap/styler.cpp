#include "styler.h"

#include <algorithm>
#include <cmath>

#include "../shared/log.h"

namespace vitrail::tap {
namespace {

using wux::Hosting::ElementCompositionPreview;

// Depth-first search below `start` for a FrameworkElement with the given x:Name.
wux::FrameworkElement FindByName(const wux::DependencyObject& start, const wchar_t* name, int maxDepth) {
  if (!start || maxDepth < 0) return nullptr;
  const int n = wuxm::VisualTreeHelper::GetChildrenCount(start);
  for (int i = 0; i < n; ++i) {
    const auto child = wuxm::VisualTreeHelper::GetChild(start, i);
    if (const auto fe = child.try_as<wux::FrameworkElement>(); fe && fe.Name() == name) return fe;
    if (auto found = FindByName(child, name, maxDepth - 1)) return found;
  }
  return nullptr;
}

// Depth-first search below `start` for an element whose runtime class name is `className`.
wux::FrameworkElement FindByClass(const wux::DependencyObject& start, const wchar_t* className, int maxDepth) {
  if (!start || maxDepth < 0) return nullptr;
  const int n = wuxm::VisualTreeHelper::GetChildrenCount(start);
  for (int i = 0; i < n; ++i) {
    const auto child = wuxm::VisualTreeHelper::GetChild(start, i);
    if (winrt::get_class_name(child) == className) return child.try_as<wux::FrameworkElement>();
    if (auto found = FindByClass(child, className, maxDepth - 1)) return found;
  }
  return nullptr;
}

winrt::Windows::UI::Color ArgbColor(UINT32 argb) {
  return {static_cast<uint8_t>(argb >> 24), static_cast<uint8_t>(argb >> 16), static_cast<uint8_t>(argb >> 8),
          static_cast<uint8_t>(argb)};
}

// The RGB of `rgb` with the given opacity (0-1).
winrt::Windows::UI::Color WithOpacity(UINT32 rgb, double opacity) {
  return {static_cast<uint8_t>(std::lround(std::clamp(opacity, 0.0, 1.0) * 255)), static_cast<uint8_t>(rgb >> 16),
          static_cast<uint8_t>(rgb >> 8), static_cast<uint8_t>(rgb)};
}

bool Near(float a, float b) { return std::fabs(a - b) < 0.5f; }

}  // namespace

TaskbarStyler::TaskbarStyler(const wux::FrameworkElement& frame) : frame_(winrt::make_weak(frame)) {}

TaskbarStyler::~TaskbarStyler() {
  try {
    Restore();
  } catch (...) {
  }
}

bool TaskbarStyler::IsFor(const wux::FrameworkElement& frame) const { return frame_.get() == frame; }

bool TaskbarStyler::Alive() const { return frame_.get() != nullptr; }

bool TaskbarStyler::FindParts() {
  const auto frame = frame_.get();
  if (!frame) return false;
  fill_ = FindByName(frame, L"BackgroundFill", 8).try_as<wuxs::Shape>();
  stroke_ = FindByName(frame, L"BackgroundStroke", 8).try_as<wuxs::Shape>();
  repeater_ = FindByName(frame, L"TaskbarFrameRepeater", 6);
  if (!fill_ || !repeater_) return false;
  backgroundGrid_ = wuxm::VisualTreeHelper::GetParent(fill_).try_as<wuxc::Grid>();
  if (!backgroundGrid_) return false;

  FindTray();
  return true;
}

// The tray sits next to the frame under the same root (it is absent on secondary taskbars).
void TaskbarStyler::FindTray() {
  const auto frame = frame_.get();
  if (!frame) return;
  wux::DependencyObject node = frame;
  while (const auto parent = wuxm::VisualTreeHelper::GetParent(node)) node = parent;
  root_ = node.try_as<wux::FrameworkElement>();
  trayPanel_ = nullptr;
  if (const auto tray = FindByClass(node, L"SystemTray.SystemTrayFrame", 8)) {
    trayPanel_ = FindByName(tray, L"SystemTrayFrameGrid", 3).try_as<wuxc::Panel>();
  }
}

void TaskbarStyler::HideBackground(const wuxs::Shape& shape, double& original, int64_t& token) {
  if (!shape) return;
  original = shape.Opacity();
  shape.Opacity(0.0);
  // Explorer may reset the opacity (for example on a theme change): keep it hidden, but remember the
  // new value so Restore() puts back what Explorer wanted.
  token = shape.RegisterPropertyChangedCallback(
      wux::UIElement::OpacityProperty(), [&original](const wux::DependencyObject& sender, const wux::DependencyProperty&) {
        const auto s = sender.as<wuxs::Shape>();
        if (s.Opacity() != 0.0) {
          original = s.Opacity();
          s.Opacity(0.0);
        }
      });
}

void TaskbarStyler::BuildBrushes() {
  tintBrush_ = wuxm::SolidColorBrush(ArgbColor(settings_.tint));

  const double rim = settings_.rimLight / 100.0;
  wuxm::LinearGradientBrush rimBrush;
  rimBrush.StartPoint({0, 0});
  rimBrush.EndPoint({0, 1});
  const std::pair<double, double> stops[] = {{0.0, rim}, {0.45, rim * 0.25}, {1.0, rim * 0.12}};
  for (const auto& [offset, opacity] : stops) {
    wuxm::GradientStop stop;
    stop.Offset(offset);
    stop.Color(WithOpacity(settings_.rimColor, opacity));
    rimBrush.GradientStops().Append(stop);
  }
  rimBrush_ = rimBrush;
  outlineBrush_ = settings_.outlineWidth > 0 ? wuxm::SolidColorBrush(ArgbColor(settings_.outlineColor)) : nullptr;

  blurBrush_ = nullptr;
  // The blur is Windows' own taskbar acrylic (BackgroundFill's brush) with its tint turned off.
  // A new AcrylicBrush only blurs while the taskbar is the active window, which it almost never is
  // (it shows its fallback colour: plain tint with sharp text behind). A Composition host backdrop
  // brush draws black in Explorer's island, so Blur=gaussian's extra blur cannot be added here
  // either: on the taskbar it is the same as acrylic (it still applies to Vitrail's own windows).
  if (settings_.blur != GlassSettings::Blur::None) {
    TuneWindowsAcrylic();
    blurBrush_ = windowsAcrylic_;
  } else {
    UntuneWindowsAcrylic();
  }
}

void TaskbarStyler::TuneWindowsAcrylic() {
  const auto rect = fill_.try_as<wuxs::Rectangle>();
  const auto acrylic = rect ? rect.Fill().try_as<wuxm::AcrylicBrush>() : nullptr;
  if (acrylic == windowsAcrylic_) {
    if (acrylic) {
      acrylic.TintOpacity(0.0);
      acrylic.TintLuminosityOpacity(wf::IReference<double>(0.0));
    }
    return;
  }
  UntuneWindowsAcrylic();  // Windows replaced the brush (a theme change): put the old one back
  windowsAcrylic_ = acrylic;
  if (!acrylic) {
    Log(L"The taskbar's background is not acrylic here; the pills get no blur.");
    return;
  }
  windowsTintOpacity_ = acrylic.TintOpacity();
  windowsLuminosity_ = acrylic.TintLuminosityOpacity();
  acrylic.TintOpacity(0.0);
  acrylic.TintLuminosityOpacity(wf::IReference<double>(0.0));
}

void TaskbarStyler::UntuneWindowsAcrylic() {
  if (!windowsAcrylic_) return;
  try {
    windowsAcrylic_.TintOpacity(windowsTintOpacity_);
    windowsAcrylic_.TintLuminosityOpacity(windowsLuminosity_);
  } catch (...) {
  }
  windowsAcrylic_ = nullptr;
}

TaskbarStyler::Pill TaskbarStyler::MakePill() {
  Pill pill;
  pill.root = wuxc::Grid();
  pill.root.HorizontalAlignment(wux::HorizontalAlignment::Left);
  pill.root.VerticalAlignment(wux::VerticalAlignment::Top);
  pill.root.IsHitTestVisible(false);

  pill.blur = wuxc::Border();
  if (blurBrush_) pill.blur.Background(blurBrush_);

  pill.tint = wuxc::Border();
  pill.tint.Background(tintBrush_);
  pill.tint.BorderBrush(rimBrush_);
  pill.tint.BorderThickness({1, 1, 1, 1});

  pill.root.Children().Append(pill.blur);
  pill.root.Children().Append(pill.tint);
  if (outlineBrush_) {
    pill.outline = wuxc::Border();
    pill.outline.BorderBrush(outlineBrush_);
    const double w = settings_.outlineWidth;
    pill.outline.BorderThickness({w, w, w, w});
    pill.root.Children().Append(pill.outline);
  }
  pill.rect = {-1, -1, -1, -1};
  return pill;
}

void TaskbarStyler::PlacePill(Pill& pill, const wf::Rect& r, Part part) {
  const bool round = part == Part::Widgets ? settings_.pillWidgets
                     : part == Part::Tray  ? settings_.pillTray
                                           : settings_.pillApps;
  if (Near(pill.rect.X, r.X) && Near(pill.rect.Y, r.Y) && Near(pill.rect.Width, r.Width) &&
      Near(pill.rect.Height, r.Height) && pill.round == round) {
    return;  // unchanged: setting values again would trigger another layout pass
  }
  pill.rect = r;
  pill.round = round;
  pill.root.Margin({r.X, r.Y, 0, 0});
  pill.root.Width(r.Width);
  pill.root.Height(r.Height);
  const double radius = round ? r.Height / 2.0 : std::min<double>(settings_.cornerRadius, r.Height / 2.0);
  pill.blur.CornerRadius({radius, radius, radius, radius});
  pill.tint.CornerRadius({radius, radius, radius, radius});
  if (pill.outline) pill.outline.CornerRadius({radius, radius, radius, radius});
}

std::vector<wf::Rect> TaskbarStyler::ComputePillRects() const {
  std::vector<wf::Rect> rects;
  parts_.clear();
  const float width = static_cast<float>(backgroundGrid_.ActualWidth());
  const float height = static_cast<float>(backgroundGrid_.ActualHeight());
  if (width < 1 || height < 1) return rects;
  const float top = static_cast<float>(settings_.inset);
  const float pillHeight = std::max(8.0f, height - 2 * top);
  const float pad = static_cast<float>(settings_.padding);

  // Horizontal extent of an element, if it is visible and on screen (recycled buttons are parked far
  // outside the taskbar).
  auto span = [&](const wux::FrameworkElement& el, float& x0, float& x1) {
    if (!el || el.Visibility() != wux::Visibility::Visible || el.ActualWidth() < 1 || el.ActualHeight() < 1) {
      return false;
    }
    const auto b = el.TransformToVisual(backgroundGrid_)
                       .TransformBounds({0, 0, static_cast<float>(el.ActualWidth()), static_cast<float>(el.ActualHeight())});
    if (b.X < -1 || b.X + b.Width > width + 1 || b.Y < -1 || b.Y > height) return false;
    x0 = b.X;
    x1 = b.X + b.Width;
    return true;
  };

  // A button's extent from its layout position. Explorer animates buttons into a new order (an icon
  // dragged to a new place, one added or removed) by giving each a Translation from where it was and
  // sliding that to zero; measuring with it included puts the pills where the buttons used to be. The
  // layout position (ActualOffset) is where they end up.
  const auto repeaterOrigin = repeater_.TransformToVisual(backgroundGrid_).TransformPoint({0, 0});
  auto itemSpan = [&](const wux::FrameworkElement& item, const wux::FrameworkElement& target, float& x0, float& x1) {
    if (item.ActualWidth() < 1 || item.ActualHeight() < 1) return false;
    const auto offset = item.ActualOffset();
    float left = repeaterOrigin.X + offset.x;
    float w = static_cast<float>(item.ActualWidth());
    if (target) {
      if (target.Visibility() != wux::Visibility::Visible || target.ActualWidth() < 1 || target.ActualHeight() < 1) return false;
      const auto inner = target.TransformToVisual(item).TransformBounds(
          {0, 0, static_cast<float>(target.ActualWidth()), static_cast<float>(target.ActualHeight())});
      left += inner.X;
      w = inner.Width;
    }
    const float top0 = repeaterOrigin.Y + offset.y;
    if (left < -1 || left + w > width + 1 || top0 < -1 || top0 > height) return false;  // parked for reuse
    x0 = left;
    x1 = left + w;
    return true;
  };

  // App area: every button of the repeater, grouped where they are close together.
  std::vector<std::pair<float, float>> spans;
  float widgetsX0 = -1;
  widgetsEdge_ = 0;
  const int n = wuxm::VisualTreeHelper::GetChildrenCount(repeater_);
  for (int i = 0; i < n; ++i) {
    const auto item = wuxm::VisualTreeHelper::GetChild(repeater_, i).try_as<wux::FrameworkElement>();
    // Not skipped at opacity 0: Explorer hides a button that way during some of its animations, and
    // its pill must not split around the gap meanwhile.
    if (!item || item.Visibility() != wux::Visibility::Visible) continue;
    // The visible button shape is the BackgroundElement inside each item.
    auto target = FindByName(item, L"BackgroundElement", 4);
    float x0 = 0, x1 = 0;
    if (itemSpan(item, target, x0, x1)) {
      // Where the button sits without the Dock spread, so the groups stay the same while the
      // highlights slide apart (PlacePills widens the pill to follow them).
      const float shift = target ? effects_.ShiftOf(item) : 0.0f;
      spans.emplace_back(x0 - shift, x1 - shift);
      // The Widgets (weather) button at the left end: Vitrail's media pill goes just after its pill.
      if (x0 < width / 3 && winrt::get_class_name(item) == L"Taskbar.AugmentedEntryPointButton") {
        widgetsEdge_ = std::min(width, x1 + pad);
        widgetsX0 = x0 - shift;
      }
    }
  }
  std::sort(spans.begin(), spans.end());
  for (size_t i = 0; i < spans.size();) {
    float x0 = spans[i].first, x1 = spans[i].second;
    size_t j = i + 1;
    while (j < spans.size() && spans[j].first - x1 <= settings_.groupGap) x1 = std::max(x1, spans[j++].second);
    rects.push_back({std::max(0.0f, x0 - pad), top, std::min(width, x1 + pad) - std::max(0.0f, x0 - pad), pillHeight});
    // The group that starts with the Widgets button is the Widgets part (it is alone at the left end
    // unless app buttons sit right next to it).
    parts_.push_back(widgetsX0 >= 0 && Near(x0, widgetsX0) ? Part::Widgets : Part::Apps);
    i = j;
  }

  // Tray: one pill around the tray icons and clock, leaving out the thin "show desktop" strip.
  if (trayPanel_) {
    float t0 = width, t1 = 0;
    for (const auto& child : trayPanel_.Children()) {
      const auto fe = child.try_as<wux::FrameworkElement>();
      if (!fe || fe.Name() == L"ShowDesktopStack") continue;
      float x0 = 0, x1 = 0;
      if (span(fe, x0, x1)) {
        t0 = std::min(t0, x0);
        t1 = std::max(t1, x1);
      }
    }
    if (t1 > t0) {
      rects.push_back({std::max(0.0f, t0 - pad), top, std::min(width, t1 + pad) - std::max(0.0f, t0 - pad), pillHeight});
      parts_.push_back(Part::Tray);
    }
  }
  return rects;
}

bool TaskbarStyler::Apply(const GlassSettings& settings) {
  if (!backgroundGrid_) {
    if (!FindParts()) return false;
  } else if (!trayPanel_) {
    FindTray();  // it can come after the taskbar
    if (trayPanel_ && applied_) Log(L"The taskbar's tray is there now.");
  }
  settings_ = settings;
  reportedEdge_ = -2;  // tell a newly attached host where the Widgets pill ends

  // Rebuild pills from scratch so new brushes take effect.
  if (host_) {
    for (auto& pill : pills_) {
      if (pill.blur) ElementCompositionPreview::SetElementChildVisual(pill.blur, nullptr);
    }
    host_.Children().Clear();
  }
  pills_.clear();
  BuildBrushes();

  if (!applied_) {
    host_ = wuxc::Grid();
    host_.IsHitTestVisible(false);
    backgroundGrid_.Children().Append(host_);
    HideBackground(fill_, fillOpacity_, fillToken_);
    HideBackground(stroke_, strokeOpacity_, strokeToken_);
    if (const auto frame = frame_.get()) {
      layoutRevoker_ = frame.LayoutUpdated(winrt::auto_revoke, [this](const auto&, const auto&) {
        if (layoutHandler_) layoutHandler_();
      });
    }
    applied_ = true;
    Log(L"Taskbar styled (%s tray).", trayPanel_ ? L"with" : L"without");
  }
  UpdateLayout();
  try {
    effects_.OnSpreadChanged([this] { PlacePills(); });
    effects_.Apply(repeater_, settings_);
  } catch (...) {
    // The glass stays even if the button effects can't start.
    Log(L"Button effects could not start (0x%08X).", static_cast<unsigned>(winrt::to_hresult()));
    effects_.Restore();
  }
  return true;
}

void TaskbarStyler::UpdateLayout() {
  if (!applied_ || !Alive()) return;
  const auto rects = ComputePillRects();
  while (pills_.size() < rects.size()) {
    pills_.push_back(MakePill());
    host_.Children().Append(pills_.back().root);
  }
  while (pills_.size() > rects.size()) {
    uint32_t index = 0;
    if (host_.Children().IndexOf(pills_.back().root, index)) host_.Children().RemoveAt(index);
    pills_.pop_back();
  }
  baseRects_ = rects;
  try {
    effects_.Sync();  // buttons added, removed or resized
  } catch (...) {
    Log(L"Button effects failed (0x%08X); turning them off.", static_cast<unsigned>(winrt::to_hresult()));
    effects_.Restore();
  }
  PlacePills();
  ReportWidgetsEdge();
}

std::vector<RECT> TaskbarStyler::AppsArea() const {
  std::vector<RECT> area;
  if (!applied_ || !Alive() || parts_.size() != baseRects_.size()) return area;
  const auto root = backgroundGrid_.XamlRoot();
  if (!root) return area;
  const double scale = root.RasterizationScale();
  const float originX = backgroundGrid_.TransformToVisual(nullptr).TransformPoint({0, 0}).X;
  const auto px = [&](float x) { return static_cast<LONG>(std::lround((originX + x) * scale)); };
  const LONG height = static_cast<LONG>(std::ceil(root.Size().Height * scale));
  constexpr float kSpread = 160;
  for (size_t i = 0; i < baseRects_.size(); ++i) {
    if (parts_[i] != Part::Apps) continue;
    const auto& r = baseRects_[i];
    float left = std::max(0.0f, r.X - kSpread);
    float right = std::min(static_cast<float>(backgroundGrid_.ActualWidth()), r.X + r.Width + kSpread);
    for (size_t k = 0; k < baseRects_.size(); ++k) {
      if (parts_[k] == Part::Apps) continue;
      const auto& other = baseRects_[k];
      if (other.X + other.Width <= r.X) left = std::max(left, other.X + other.Width);
      else if (other.X >= r.X + r.Width) right = std::min(right, other.X);
    }
    area.push_back({px(left), 0, px(right), height});
  }
  return area;
}

void TaskbarStyler::ReportWidgetsEdge() {
  const auto root = backgroundGrid_.XamlRoot();
  const double scale = root ? root.RasterizationScale() : 1.0;
  const float originX = backgroundGrid_.TransformToVisual(nullptr).TransformPoint({0, 0}).X;
  const int edge = widgetsEdge_ > 0 ? static_cast<int>(std::lround((originX + widgetsEdge_) * scale)) : 0;
  if (edge == reportedEdge_) return;
  if (HWND host = FindWindowW(kMainWindowClass, nullptr)) {
    PostMessageW(host, WM_VITRAIL_WIDGETS_EDGE, static_cast<WPARAM>(edge), 0);
    reportedEdge_ = edge;
  }
}

// Places each pill at its natural rectangle, except the app pill under a Dock magnify, which widens
// to keep the spread-out icons inside it. Each pill is set once per pass: setting a value and then
// changing it back would start another layout pass.
void TaskbarStyler::PlacePills() {
  if (!applied_ || pills_.size() != baseRects_.size() || parts_.size() != baseRects_.size()) return;
  float originX = 0;
  if (effects_.Spreading()) originX = backgroundGrid_.TransformToVisual(nullptr).TransformPoint({0, 0}).X;
  for (size_t i = 0; i < baseRects_.size(); ++i) {
    wf::Rect r = baseRects_[i];
    const bool trayPill = parts_[i] == Part::Tray;
    const float anchor = effects_.AnchorX() - originX;
    if (effects_.Spreading() && !trayPill && anchor >= r.X && anchor <= r.X + r.Width) {
      const float left = effects_.MapX(r.X + originX) - originX;
      const float right = effects_.MapX(r.X + r.Width + originX) - originX;
      r.X = left;
      r.Width = right - left;
    }
    PlacePill(pills_[i], r, parts_[i]);
  }
}

void TaskbarStyler::Restore() {
  if (!applied_) return;
  applied_ = false;
  layoutRevoker_.revoke();
  try {
    effects_.Restore();
  } catch (...) {
  }
  try {
    for (auto& pill : pills_) {
      if (pill.blur) ElementCompositionPreview::SetElementChildVisual(pill.blur, nullptr);
    }
    pills_.clear();
    if (host_ && backgroundGrid_) {
      uint32_t index = 0;
      if (backgroundGrid_.Children().IndexOf(host_, index)) backgroundGrid_.Children().RemoveAt(index);
    }
  } catch (...) {
    Log(L"Removing the pills failed (0x%08X); the taskbar was probably recreated.",
        static_cast<unsigned>(winrt::to_hresult()));
  }
  host_ = nullptr;
  UntuneWindowsAcrylic();
  auto restore = [](const wuxs::Shape& shape, double opacity, int64_t& token) {
    if (!shape) return;
    try {
      if (token) shape.UnregisterPropertyChangedCallback(wux::UIElement::OpacityProperty(), token);
      shape.Opacity(opacity);
    } catch (...) {
    }
    token = 0;
  };
  restore(fill_, fillOpacity_, fillToken_);
  restore(stroke_, strokeOpacity_, strokeToken_);
  Log(L"Taskbar restored.");
}

}  // namespace vitrail::tap
