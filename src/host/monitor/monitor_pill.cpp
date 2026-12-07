#include "monitor_pill.h"

#include <windowsx.h>

#include <algorithm>
#include <cmath>

#include "../ui/text.h"
#include "format.h"

namespace vitrail::monitor {
namespace {

constexpr float kFontSize = 11.0f;
constexpr float kPadding = 14.0f;    // right end inside the pill
constexpr float kArrowZone = 24.0f;  // the fold arrow's clickable strip at the left end
constexpr float kArrowX = 12.0f;     // its center
constexpr float kArrowHalfWidth = 2.5f, kArrowHalfHeight = 4.5f;
constexpr float kLabelGap = 5.0f;    // label to value
constexpr float kColumnGap = 12.0f;  // between the three columns
constexpr float kColumnGapCompact = 8.0f, kPaddingCompact = 9.0f;
constexpr float kRowHeight = 14.0f;

const wchar_t* const kLabels[4] = {L"CPU", L"RAM", L"GPU", L"Disk"};
constexpr wchar_t kDown[] = L"↓";
constexpr wchar_t kUp[] = L"↑";

}  // namespace

bool MonitorPill::Create() {
  if (!GlassWindow::Create(WS_EX_TOOLWINDOW | WS_EX_TOPMOST | WS_EX_NOACTIVATE, L"Vitrail system monitor")) return false;
  font_ = ui::MakeTextFormat(kFontSize);
  MeasureLayout();
  return true;
}

void MonitorPill::MeasureLayout() {
  labelWidth_ = 0;
  for (const auto* label : kLabels) labelWidth_ = std::max(labelWidth_, ui::MeasureText(font_.get(), label));
  valueWidth_ = ui::MeasureText(font_.get(), L"100%");
  arrowWidth_ = std::max(ui::MeasureText(font_.get(), kDown), ui::MeasureText(font_.get(), kUp));
  rateWidth_ = ui::MeasureText(font_.get(), L"999 MB/s");
  shortRateWidth_ = std::max(ui::MeasureText(font_.get(), L"999M"), ui::MeasureText(font_.get(), L"999K"));
}

float MonitorPill::ColumnGap() const { return view_ == View::Compact ? kColumnGapCompact : kColumnGap; }

float MonitorPill::WidthFor(View view) const {
  const float column = labelWidth_ + kLabelGap + valueWidth_;
  float width = kArrowZone + column + (view == View::Compact ? kPaddingCompact : kPadding);
  const float gap = view == View::Compact ? kColumnGapCompact : kColumnGap;
  if (view != View::Folded) width += gap + column;
  if (view == View::Full) width += gap + arrowWidth_ + kLabelGap + rateWidth_;
  if (view == View::Compact) width += gap + arrowWidth_ + kLabelGap + shortRateWidth_;
  return std::ceil(width);
}

bool MonitorPill::OnArrow(LPARAM lp) const { return (GET_X_LPARAM(lp) - ContentLeft()) / Scale() < kArrowZone; }

void MonitorPill::SetArrowHover(bool on) {
  if (on == arrowHover_) return;
  arrowHover_ = on;
  Invalidate();
}

void MonitorPill::SetSample(const Sample& s) {
  const std::wstring next[8] = {FormatPercent(s.cpu),       FormatPercent(s.ram),
                                FormatPercent(s.gpu),       FormatPercent(s.disk),
                                FormatRate(s.netDown),      FormatRate(s.netUp),
                                FormatRateShort(s.netDown), FormatRateShort(s.netUp)};
  bool changed = false;
  for (size_t i = 0; i < std::size(values_); ++i) {
    if (next[i] == values_[i]) continue;
    values_[i] = next[i];
    changed = changed || InView(i);
  }
  if (changed && IsShown()) Invalidate();
}

bool MonitorPill::InView(size_t value) const {
  if (value < 2) return true;  // CPU and RAM
  if (value < 4) return !Folded();
  return view_ == (value < 6 ? View::Full : View::Compact);
}

void MonitorPill::DrawContent(ID2D1DeviceContext* dc, float widthDip, float heightDip) {
  winrt::com_ptr<ID2D1SolidColorBrush> primary, secondary;
  dc->CreateSolidColorBrush(TextPrimary(), primary.put());
  dc->CreateSolidColorBrush(TextSecondary(), secondary.put());

  // Center the content in case the window is wider than needed.
  const float start = std::max(0.0f, (widthDip - WidthFor(view_)) / 2.0f);

  // The fold arrow: › folds toward the tray, ‹ unfolds.
  {
    winrt::com_ptr<ID2D1Factory> factory;
    dc->GetFactory(factory.put());
    winrt::com_ptr<ID2D1PathGeometry> path;
    factory->CreatePathGeometry(path.put());
    winrt::com_ptr<ID2D1GeometrySink> sink;
    path->Open(sink.put());
    const float cx = start + kArrowX, cy = std::round(heightDip / 2.0f);
    const float tip = Folded() ? -kArrowHalfWidth : kArrowHalfWidth;
    sink->BeginFigure({cx - tip, cy - kArrowHalfHeight}, D2D1_FIGURE_BEGIN_HOLLOW);
    sink->AddLine({cx + tip, cy});
    sink->AddLine({cx - tip, cy + kArrowHalfHeight});
    sink->EndFigure(D2D1_FIGURE_END_OPEN);
    sink->Close();
    winrt::com_ptr<ID2D1StrokeStyle> round;
    factory->CreateStrokeStyle(D2D1::StrokeStyleProperties(D2D1_CAP_STYLE_ROUND, D2D1_CAP_STYLE_ROUND,
                                                           D2D1_CAP_STYLE_ROUND, D2D1_LINE_JOIN_ROUND),
                               nullptr, 0, round.put());
    dc->DrawGeometry(path.get(), arrowHover_ ? primary.get() : secondary.get(), 1.4f, round.get());
  }

  const float left = start + kArrowZone;
  const float top = (heightDip - 2 * kRowHeight) / 2.0f;
  const float column = labelWidth_ + kLabelGap + valueWidth_;
  for (int row = 0; row < 2; ++row) {
    const float y = top + row * kRowHeight;
    float x = left;
    if (Folded()) {
      ui::DrawTextIn(dc, font_.get(), kLabels[row], x, y, labelWidth_ + 2, kRowHeight, secondary.get());
      ui::DrawTextIn(dc, font_.get(), values_[row], x + labelWidth_ + kLabelGap, y, valueWidth_, kRowHeight,
                     primary.get(), ui::Align::Right);
      continue;
    }
    for (int col = 0; col < 2; ++col) {
      const int metric = col * 2 + row;  // CPU, RAM / GPU, Disk
      ui::DrawTextIn(dc, font_.get(), kLabels[metric], x, y, labelWidth_ + 2, kRowHeight, secondary.get());
      ui::DrawTextIn(dc, font_.get(), values_[metric], x + labelWidth_ + kLabelGap, y, valueWidth_, kRowHeight,
                     primary.get(), ui::Align::Right);
      x += column + ColumnGap();
    }
    if (view_ == View::NoNetwork) continue;
    ui::DrawTextIn(dc, font_.get(), row == 0 ? kDown : kUp, x, y, arrowWidth_ + 2, kRowHeight, secondary.get());
    ui::DrawTextIn(dc, font_.get(), values_[(view_ == View::Compact ? 6 : 4) + row], x + arrowWidth_ + kLabelGap, y,
                   RateWidth(), kRowHeight, primary.get(), ui::Align::Right);
  }
}

LRESULT MonitorPill::OnMessage(UINT msg, WPARAM wp, LPARAM lp) {
  switch (msg) {
    case WM_MOUSEMOVE:
      if (!hover_) {
        hover_ = true;
        TRACKMOUSEEVENT tme{sizeof(tme), TME_LEAVE, hwnd(), 0};
        TrackMouseEvent(&tme);
        SetHighlight(1.0f);
      }
      SetArrowHover(OnArrow(lp));
      return 0;
    case WM_MOUSELEAVE:
      hover_ = false;
      pressed_ = false;
      SetArrowHover(false);
      SetHighlight(0.0f);
      return 0;
    case WM_LBUTTONDOWN:
      pressed_ = true;
      pressedArrow_ = OnArrow(lp);
      SetHighlight(1.6f);
      return 0;
    case WM_LBUTTONUP:
      if (pressed_) {
        pressed_ = false;
        SetHighlight(hover_ ? 1.0f : 0.0f);
        if (pressedArrow_) {
          if (OnArrow(lp) && onFold) onFold(!Folded());
        } else if (onClick) {
          onClick();
        }
      }
      return 0;
    case WM_RBUTTONDOWN:
      return 0;
    case WM_RBUTTONUP:
      if (onRightClick) onRightClick();
      return 0;
  }
  if ((msg >= WM_APP || msg == WM_DEVICECHANGE) && onOtherMessage) {
    onOtherMessage(msg, wp, lp);
    return msg == WM_DEVICECHANGE ? TRUE : 0;
  }
  return GlassWindow::OnMessage(msg, wp, lp);
}

}  // namespace vitrail::monitor
