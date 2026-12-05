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
  const float column = labelWidth_ + kLabelGap + valueWidth_;
  width_ = std::ceil(kArrowZone + column + kColumnGap + column + kColumnGap + arrowWidth_ + kLabelGap + rateWidth_ +
                     kPadding);
  foldedWidth_ = std::ceil(kArrowZone + column + kPadding);
}

void MonitorPill::SetFolded(bool folded) {
  if (folded == folded_) return;
  folded_ = folded;
  if (IsShown()) Invalidate();  // the owner resizes the window to PreferredWidth()
}

// Where the content starts: the window may be wider than the content needs.
static float ContentLeft(HWND hwnd, float scale, float contentWidth) {
  RECT r{};
  GetClientRect(hwnd, &r);
  return std::max(0.0f, ((r.right - r.left) / scale - contentWidth) / 2.0f);
}

bool MonitorPill::OnArrow(LPARAM lp) const {
  const float x = GET_X_LPARAM(lp) / Scale() - ContentLeft(hwnd(), Scale(), PreferredWidth());
  return x < kArrowZone;
}

void MonitorPill::SetArrowHover(bool on) {
  if (on == arrowHover_) return;
  arrowHover_ = on;
  Invalidate();
}

void MonitorPill::SetSample(const Sample& s) {
  const std::wstring next[6] = {FormatPercent(s.cpu),       FormatPercent(s.ram),   FormatPercent(s.gpu),
                                FormatPercent(s.disk),      FormatRate(s.netDown), FormatRate(s.netUp)};
  if (std::equal(std::begin(next), std::end(next), std::begin(values_))) return;
  std::copy(std::begin(next), std::end(next), std::begin(values_));
  if (IsShown()) Invalidate();
}

void MonitorPill::DrawContent(ID2D1DeviceContext* dc, float widthDip, float heightDip) {
  winrt::com_ptr<ID2D1SolidColorBrush> primary, secondary;
  dc->CreateSolidColorBrush(TextPrimary(), primary.put());
  dc->CreateSolidColorBrush(TextSecondary(), secondary.put());

  // Center the content in case the window is wider than needed.
  const float start = std::max(0.0f, (widthDip - PreferredWidth()) / 2.0f);

  // The fold arrow: › folds toward the tray, ‹ unfolds.
  {
    winrt::com_ptr<ID2D1Factory> factory;
    dc->GetFactory(factory.put());
    winrt::com_ptr<ID2D1PathGeometry> path;
    factory->CreatePathGeometry(path.put());
    winrt::com_ptr<ID2D1GeometrySink> sink;
    path->Open(sink.put());
    const float cx = start + kArrowX, cy = std::round(heightDip / 2.0f);
    const float tip = folded_ ? -kArrowHalfWidth : kArrowHalfWidth;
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
    if (folded_) {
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
      x += column + kColumnGap;
    }
    ui::DrawTextIn(dc, font_.get(), row == 0 ? kDown : kUp, x, y, arrowWidth_ + 2, kRowHeight, secondary.get());
    ui::DrawTextIn(dc, font_.get(), values_[4 + row], x + arrowWidth_ + kLabelGap, y, rateWidth_, kRowHeight,
                   primary.get(), ui::Align::Right);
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
          if (OnArrow(lp)) {
            SetFolded(!folded_);
            if (onFold) onFold(folded_);
          }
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
  if (msg >= WM_APP && onOtherMessage) {
    onOtherMessage(msg, wp, lp);
    return 0;
  }
  return GlassWindow::OnMessage(msg, wp, lp);
}

}  // namespace vitrail::monitor
