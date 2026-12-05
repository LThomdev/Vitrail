#include "glass_layer.h"

#include <algorithm>
#include <cmath>

#include "../shared/log.h"

namespace vitrail::shell {
namespace {

winrt::Windows::UI::Color ArgbColor(UINT32 argb) {
  return {static_cast<uint8_t>(argb >> 24), static_cast<uint8_t>(argb >> 16), static_cast<uint8_t>(argb >> 8),
          static_cast<uint8_t>(argb)};
}

winrt::Windows::UI::Color WithOpacity(UINT32 rgb, double opacity) {
  return {static_cast<uint8_t>(std::lround(std::clamp(opacity, 0.0, 1.0) * 255)), static_cast<uint8_t>(rgb >> 16),
          static_cast<uint8_t>(rgb >> 8), static_cast<uint8_t>(rgb)};
}

}  // namespace

GlassLayer::GlassLayer(const wux::FrameworkElement& panel) : panel_(winrt::make_weak(panel)) {
  isBorder_ = panel.try_as<wuxc::Border>() != nullptr;
}

GlassLayer::~GlassLayer() {
  try {
    Restore();
  } catch (...) {
  }
}

wuxm::Brush GlassLayer::Background(const wux::FrameworkElement& panel) const {
  if (isBorder_) return panel.as<wuxc::Border>().Background();
  return panel.as<wuxc::Panel>().Background();
}

void GlassLayer::SetBackground(const wux::FrameworkElement& panel, const wuxm::Brush& brush) const {
  if (isBorder_) panel.as<wuxc::Border>().Background(brush);
  else panel.as<wuxc::Panel>().Background(brush);
}

wux::DependencyProperty GlassLayer::BackgroundProperty() const {
  return isBorder_ ? wuxc::Border::BackgroundProperty() : wuxc::Panel::BackgroundProperty();
}

wux::DependencyProperty GlassLayer::CornerRadiusProperty() const {
  return isBorder_ ? wuxc::Border::CornerRadiusProperty() : wuxc::Grid::CornerRadiusProperty();
}

void GlassLayer::Tune(const wuxm::AcrylicBrush& brush) {
  for (const auto& t : tuned_) {
    if (t.brush == brush) return;
  }
  TunedBrush t;
  t.brush = brush;
  t.tintOpacity = brush.TintOpacity();
  t.luminosity = brush.TintLuminosityOpacity();
  tuned_.push_back(t);
  // Windows' blur without Windows' tint: Vitrail's tint lies on top.
  brush.TintOpacity(0.0);
  brush.TintLuminosityOpacity(wf::IReference<double>(0.0));
}

void GlassLayer::UntuneAll() {
  for (const auto& t : tuned_) {
    try {
      t.brush.TintOpacity(t.tintOpacity);
      t.brush.TintLuminosityOpacity(t.luminosity);
    } catch (...) {
    }
  }
  tuned_.clear();
}

void GlassLayer::FixBackground(const wux::FrameworkElement& panel) {
  const auto now = Background(panel);
  if (clearBackground_) {
    if (now != clear_) {
      original_ = now;
      SetBackground(panel, clear_);
    }
  } else if (const auto acrylic = now.try_as<wuxm::AcrylicBrush>()) {
    Tune(acrylic);
  }
}

bool GlassLayer::Intact() const {
  const auto panel = panel_.get();
  if (!panel || !overlay_ || !parent_) return false;
  if (wuxm::VisualTreeHelper::GetParent(overlay_) != parent_) return false;
  const auto background = Background(panel);
  if (clearBackground_) return background == clear_;
  const auto acrylic = background.try_as<wuxm::AcrylicBrush>();
  return !acrylic || acrylic.TintOpacity() == 0.0;
}

bool GlassLayer::Apply(const GlassSettings& settings) {
  const auto panel = panel_.get();
  if (!panel) return false;
  wuxc::Panel parent = isBorder_ ? wuxm::VisualTreeHelper::GetParent(panel).try_as<wuxc::Panel>()
                                 : panel.try_as<wuxc::Panel>();
  if (!parent) return false;

  // Start from Windows' state, then apply these settings.
  RemoveOverlay();
  const bool wantClear = settings.blur == GlassSettings::Blur::None;
  if (clearBackground_ && !wantClear && original_) {
    SetBackground(panel, original_);
    original_ = nullptr;
  }
  if (wantClear) UntuneAll();
  clearBackground_ = wantClear;
  if (!clear_) clear_ = wuxm::SolidColorBrush(winrt::Windows::UI::Color{0, 0, 0, 0});
  FixBackground(panel);
  if (!watching_) {
    // Windows may set a new background (a theme change): give it the same treatment.
    backgroundToken_ = panel.RegisterPropertyChangedCallback(
        BackgroundProperty(), [this](const wux::DependencyObject& sender, const wux::DependencyProperty&) {
          FixBackground(sender.as<wux::FrameworkElement>());
        });
    watching_ = true;
  }

  const double radius = std::min(settings.cornerRadius, 24);
  const wux::CornerRadius corners{radius, radius, radius, radius};
  if (!cornersSet_) {
    originalCorners_ = panel.ReadLocalValue(CornerRadiusProperty());
    cornersSet_ = true;
  }
  panel.SetValue(CornerRadiusProperty(), winrt::box_value(corners));

  overlay_ = wuxc::Grid();
  overlay_.IsHitTestVisible(false);

  wuxm::LinearGradientBrush rim;
  rim.StartPoint({0, 0});
  rim.EndPoint({0, 1});
  const double r = settings.rimLight / 100.0;
  // A panel is much taller than a pill: keep the light near the top edge.
  const std::pair<double, double> stops[] = {{0.0, r}, {0.08, r * 0.25}, {1.0, r * 0.12}};
  for (const auto& [offset, opacity] : stops) {
    wuxm::GradientStop stop;
    stop.Offset(offset);
    stop.Color(WithOpacity(settings.rimColor, opacity));
    rim.GradientStops().Append(stop);
  }
  wuxc::Border tint;
  tint.CornerRadius(corners);
  tint.Background(wuxm::SolidColorBrush(ArgbColor(settings.tint)));
  tint.BorderBrush(rim);
  tint.BorderThickness({1, 1, 1, 1});
  overlay_.Children().Append(tint);
  if (settings.outlineWidth > 0) {
    wuxc::Border outline;
    outline.CornerRadius(corners);
    outline.BorderBrush(wuxm::SolidColorBrush(ArgbColor(settings.outlineColor)));
    const double w = settings.outlineWidth;
    outline.BorderThickness({w, w, w, w});
    overlay_.Children().Append(outline);
  }

  const auto children = parent.Children();
  if (isBorder_) {
    // Same place and size as the Border, just in front of it (it has no content of its own).
    overlay_.Margin(panel.Margin());
    overlay_.HorizontalAlignment(panel.HorizontalAlignment());
    overlay_.VerticalAlignment(panel.VerticalAlignment());
    overlay_.Width(panel.Width());
    overlay_.Height(panel.Height());
    wuxc::Grid::SetRow(overlay_, wuxc::Grid::GetRow(panel));
    wuxc::Grid::SetColumn(overlay_, wuxc::Grid::GetColumn(panel));
    wuxc::Grid::SetRowSpan(overlay_, wuxc::Grid::GetRowSpan(panel));
    wuxc::Grid::SetColumnSpan(overlay_, wuxc::Grid::GetColumnSpan(panel));
    uint32_t index = 0;
    if (!children.IndexOf(panel, index)) return false;
    children.InsertAt(index + 1, overlay_);
  } else {
    // First child of the Grid (drawn over its background, under the rest), across all of it.
    if (const auto grid = parent.try_as<wuxc::Grid>()) {
      wuxc::Grid::SetRowSpan(overlay_, std::max<int32_t>(1, static_cast<int32_t>(grid.RowDefinitions().Size())));
      wuxc::Grid::SetColumnSpan(overlay_,
                                std::max<int32_t>(1, static_cast<int32_t>(grid.ColumnDefinitions().Size())));
      const auto p = grid.Padding();
      overlay_.Margin({-p.Left, -p.Top, -p.Right, -p.Bottom});
    }
    children.InsertAt(0, overlay_);
  }
  parent_ = parent;

  unloadedRevoker_ = panel.Unloaded(winrt::auto_revoke, [this](auto&&, auto&&) {
    if (unloadedHandler_) unloadedHandler_();
  });
  return true;
}

void GlassLayer::RemoveOverlay() {
  if (overlay_ && parent_) {
    uint32_t index = 0;
    if (parent_.Children().IndexOf(overlay_, index)) parent_.Children().RemoveAt(index);
  }
  overlay_ = nullptr;
  parent_ = nullptr;
}

void GlassLayer::Restore() {
  unloadedRevoker_.revoke();
  RemoveOverlay();
  const auto panel = panel_.get();
  if (watching_) {
    if (panel) panel.UnregisterPropertyChangedCallback(BackgroundProperty(), backgroundToken_);
    watching_ = false;
  }
  UntuneAll();
  if (panel && clearBackground_ && original_) SetBackground(panel, original_);
  original_ = nullptr;
  clearBackground_ = false;
  if (panel && cornersSet_) {
    if (originalCorners_ == wux::DependencyProperty::UnsetValue()) {
      panel.ClearValue(CornerRadiusProperty());
    } else {
      try {
        panel.SetValue(CornerRadiusProperty(), originalCorners_);
      } catch (...) {
        panel.ClearValue(CornerRadiusProperty());
      }
    }
  }
  cornersSet_ = false;
  originalCorners_ = nullptr;
}

}  // namespace vitrail::shell
