#include "monitor_panel.h"

#include <windowsx.h>

#include <algorithm>
#include <cmath>

#include "../ui/composition.h"
#include "../ui/text.h"
#include "format.h"

namespace vitrail::monitor {
namespace {

constexpr UINT WM_PROCESSES_READY = WM_APP + 70;

// Layout in DIPs.
constexpr float kPad = 16.0f;
constexpr float kTitleHeight = 24.0f;
constexpr float kChartHeader = 20.0f;
constexpr float kChartHeight = 40.0f;
constexpr float kChartGap = 12.0f;
constexpr float kSectionHeader = 26.0f;
constexpr float kRowHeight = 20.0f;
constexpr int kProcessRows = 8;
constexpr int kCharts = 5;

// Chart colors: slots 1 and 2 of the validated categorical palette, stepped for each theme.
D2D1_COLOR_F SeriesColor(int slot, bool light) {
  if (slot == 0) return light ? D2D1::ColorF(0x257DE0) : D2D1::ColorF(0x338CED);
  return light ? D2D1::ColorF(0xF47230) : D2D1::ColorF(0xE76624);
}

D2D1_COLOR_F WithAlpha(D2D1_COLOR_F c, float a) {
  c.a = a;
  return c;
}

std::wstring SecondsAgo(size_t index, size_t count) {
  const size_t ago = count - 1 - index;
  if (ago == 0) return L"now";
  wchar_t buf[24];
  swprintf_s(buf, L"%zu s ago", ago);
  return buf;
}

// A round upper bound for the network chart, so its scale label reads well.
double NiceCeiling(double value) {
  const double minimum = 64.0 * 1024;  // 64 KB/s, so idle traffic is not blown up to full height
  value = std::max(value, minimum);
  const double magnitude = std::pow(2.0, std::ceil(std::log2(value)));
  return magnitude;
}

}  // namespace

MonitorPanel::~MonitorPanel() {
  if (work_) {
    WaitForThreadpoolWorkCallbacks(work_, TRUE);
    CloseThreadpoolWork(work_);
  }
}

bool MonitorPanel::Create() {
  if (!GlassWindow::Create(WS_EX_TOOLWINDOW | WS_EX_TOPMOST, L"Vitrail system monitor details")) return false;
  title_ = ui::MakeTextFormat(14.0f, DWRITE_FONT_WEIGHT_SEMI_BOLD);
  heading_ = ui::MakeTextFormat(12.0f, DWRITE_FONT_WEIGHT_SEMI_BOLD);
  body_ = ui::MakeTextFormat(12.0f);
  small_ = ui::MakeTextFormat(11.0f);
  work_ = CreateThreadpoolWork(ProcessWork, this, nullptr);
  return true;
}

float MonitorPanel::Height() {
  return kPad + kTitleHeight + 6.0f + kCharts * (kChartHeader + kChartHeight + kChartGap) + kSectionHeader +
         kProcessRows * kRowHeight + kPad;
}

float MonitorPanel::CornerRadius(float, float) const {
  return static_cast<float>(std::min(Glass().cornerRadius, 24));
}

void MonitorPanel::Open(int x, int y, int width, int height, History history) {
  history_ = std::move(history);
  hoverChart_ = hoverIndex_ = -1;
  SetBounds(x, y, width, height);
  Invalidate();
  Show(true, true);
  QueryProcesses();
}

void MonitorPanel::Close() {
  if (!IsShown()) return;
  Show(false);
  processes_.clear();
  processesLoaded_ = false;
  if (onClosed) onClosed();
}

void MonitorPanel::SetHistory(History history) {
  history_ = std::move(history);
  // The crosshair stays at the same "seconds ago" position; the data scrolls under it.
  if (hoverIndex_ >= 0) hoverIndex_ = std::min(hoverIndex_, static_cast<int>(history_.samples.size()) - 1);
  QueryProcesses();
  Invalidate();
}

void MonitorPanel::QueryProcesses() {
  if (!work_ || !IsShown()) return;
  if (InterlockedCompareExchange(&querying_, 1, 0) != 0) return;  // the previous query is still running
  SubmitThreadpoolWork(work_);
}

VOID CALLBACK MonitorPanel::ProcessWork(PTP_CALLBACK_INSTANCE, PVOID context, PTP_WORK) {
  auto* self = static_cast<MonitorPanel*>(context);
  auto result = TopMemoryProcesses(kProcessRows);
  AcquireSRWLockExclusive(&self->lock_);
  self->pending_ = std::move(result);
  self->pendingReady_ = true;
  ReleaseSRWLockExclusive(&self->lock_);
  InterlockedExchange(&self->querying_, 0);
  PostMessageW(self->hwnd(), WM_PROCESSES_READY, 0, 0);
}

void MonitorPanel::DrawContent(ID2D1DeviceContext* dc, float w, float) {
  const bool light = LightTheme();
  winrt::com_ptr<ID2D1SolidColorBrush> primary, secondary, brush;
  dc->CreateSolidColorBrush(TextPrimary(), primary.put());
  dc->CreateSolidColorBrush(TextSecondary(), secondary.put());
  dc->CreateSolidColorBrush(TextPrimary(), brush.put());
  const float inner = w - 2 * kPad;
  float y = kPad;

  ui::DrawTextIn(dc, title_.get(), L"System monitor", kPad, y, inner, kTitleHeight, primary.get());
  ui::DrawTextIn(dc, small_.get(), L"Last 60 seconds", kPad, y, inner, kTitleHeight, secondary.get(), ui::Align::Right);
  y += kTitleHeight + 6.0f;

  const auto& samples = history_.samples;
  const size_t n = samples.size();
  const bool hovering = hoverChart_ >= 0 && hoverIndex_ >= 0 && static_cast<size_t>(hoverIndex_) < n;
  const size_t shown = hovering ? static_cast<size_t>(hoverIndex_) : (n ? n - 1 : 0);
  const Sample current = n ? samples[shown] : Sample{};

  auto column = [&](auto getter) {
    std::vector<float> v;
    v.reserve(n);
    for (const auto& s : samples) v.push_back(static_cast<float>(getter(s)));
    return v;
  };

  for (int chart = 0; chart < kCharts; ++chart) {
    const wchar_t* names[kCharts] = {L"CPU", L"Memory", L"GPU", L"Disk", L"Network"};
    std::wstring value, detail;
    Series series[2];
    int seriesCount = 1;
    float maxValue = 100.0f;
    series[0].color = SeriesColor(0, light);
    switch (chart) {
      case 0:
        value = FormatPercent(current.cpu);
        series[0].values = column([](const Sample& s) { return s.cpu; });
        break;
      case 1:
        value = FormatPercent(current.ram);
        detail = FormatBytes(static_cast<double>(current.ramUsed)) + L" of " +
                 FormatBytes(static_cast<double>(current.ramTotal));
        series[0].values = column([](const Sample& s) { return s.ram; });
        break;
      case 2:
        value = FormatPercent(current.gpu);
        detail = current.gpu < 0 ? L"Not available" : L"Busiest engine";
        series[0].values = column([](const Sample& s) { return s.gpu; });
        break;
      case 3:
        value = FormatPercent(current.disk);
        detail = current.disk < 0 ? L"Not available"
                                  : L"Read " + FormatRate(current.diskRead) + L" · Write " + FormatRate(current.diskWrite);
        series[0].values = column([](const Sample& s) { return s.disk; });
        break;
      case 4: {
        seriesCount = 2;
        series[0].values = column([](const Sample& s) { return s.netDown; });
        series[1].values = column([](const Sample& s) { return s.netUp; });
        series[1].color = SeriesColor(1, light);
        double peak = 0;
        for (const auto& s : samples) peak = std::max({peak, s.netDown, s.netUp});
        maxValue = static_cast<float>(NiceCeiling(peak));
        break;
      }
    }

    // Header: name and value on the left; detail, or the legend for network, on the right.
    const float nameWidth = ui::MeasureText(heading_.get(), names[chart]);
    ui::DrawTextIn(dc, heading_.get(), names[chart], kPad, y, nameWidth + 2, kChartHeader, primary.get());
    if (!value.empty()) {
      ui::DrawTextIn(dc, body_.get(), value, kPad + nameWidth + 8, y, 60, kChartHeader, primary.get());
    }
    if (chart == 4) {
      // Legend with direct labels: colored dot, then the value in text color.
      const std::wstring labels[2] = {L"↓ " + FormatRate(current.netDown), L"↑ " + FormatRate(current.netUp)};
      float x = kPad + inner;
      for (int i = 1; i >= 0; --i) {
        const float tw = ui::MeasureText(small_.get(), labels[i]);
        x -= tw;
        ui::DrawTextIn(dc, small_.get(), labels[i], x, y, tw + 1, kChartHeader, primary.get());
        x -= 10.0f;
        brush->SetColor(series[i].color);
        dc->FillEllipse(D2D1::Ellipse({x + 4.0f, y + kChartHeader / 2}, 4.0f, 4.0f), brush.get());
        x -= 12.0f;
      }
      if (hovering) {
        ui::DrawTextIn(dc, small_.get(), SecondsAgo(shown, n), kPad + nameWidth + 8, y, 80, kChartHeader,
                       secondary.get());
      }
    } else {
      std::wstring right = hovering ? SecondsAgo(shown, n) : detail;
      if (hovering && !detail.empty() && chart != 2) right = detail + L"  ·  " + right;
      ui::DrawTextIn(dc, small_.get(), right, kPad + nameWidth + 70, y, inner - nameWidth - 70, kChartHeader,
                     secondary.get(), ui::Align::Right);
    }
    y += kChartHeader;

    const D2D1_RECT_F box = D2D1::RectF(kPad, y, kPad + inner, y + kChartHeight);
    chartBoxes_[chart] = box;
    DrawChart(dc, box, series, seriesCount, maxValue, chart);
    if (chart == 4) {
      ui::DrawTextIn(dc, small_.get(), FormatRate(maxValue), box.left + 6, box.top + 1, 100, 14, secondary.get());
    }
    y += kChartHeight + kChartGap;
  }

  // Processes using the most memory.
  ui::DrawTextIn(dc, heading_.get(), L"Top memory", kPad, y, inner, kSectionHeader, primary.get());
  ui::DrawTextIn(dc, small_.get(), L"Private working set", kPad, y, inner, kSectionHeader, secondary.get(),
                 ui::Align::Right);
  y += kSectionHeader;
  if (!processesLoaded_) {
    ui::DrawTextIn(dc, body_.get(), L"Loading…", kPad, y, inner, kRowHeight, secondary.get());
    return;
  }
  for (const auto& p : processes_) {
    const float valueWidth = 70.0f;
    const float nameMax = inner - valueWidth - 40.0f;
    const float nameWidth = std::min(ui::MeasureText(body_.get(), p.name), nameMax);
    ui::DrawTextIn(dc, body_.get(), p.name, kPad, y, nameWidth + 1, kRowHeight, primary.get());
    if (p.count > 1) {
      ui::DrawTextIn(dc, small_.get(), L"×" + std::to_wstring(p.count), kPad + nameWidth + 6, y, 40, kRowHeight,
                     secondary.get());
    }
    ui::DrawTextIn(dc, body_.get(), FormatBytes(static_cast<double>(p.privateBytes)), kPad + inner - valueWidth, y,
                   valueWidth, kRowHeight, primary.get(), ui::Align::Right);
    y += kRowHeight;
  }
}

void MonitorPanel::DrawChart(ID2D1DeviceContext* dc, const D2D1_RECT_F& box, const Series* series, int count,
                             float maxValue, int /*chartIndex*/) {
  winrt::com_ptr<ID2D1SolidColorBrush> brush;
  dc->CreateSolidColorBrush(TextPrimary(0.05f), brush.put());
  dc->FillRoundedRectangle(D2D1::RoundedRect(box, 4.0f, 4.0f), brush.get());
  // A faint midline; the chart's frame is the background box.
  brush->SetColor(TextPrimary(0.08f));
  const float mid = std::round((box.top + box.bottom) / 2.0f) + 0.5f;
  dc->DrawLine({box.left + 4, mid}, {box.right - 4, mid}, brush.get(), 1.0f);

  const float inset = 3.0f;  // keeps the 2 DIP line inside the box at 0 and 100%
  const float top = box.top + inset, bottom = box.bottom - inset;
  const float step = (box.right - box.left) / static_cast<float>(kHistoryLength - 1);
  auto* factory = ui::Composition::Get().D2D();
  const size_t n = history_.samples.size();

  for (int s = count - 1; s >= 0; --s) {
    const auto& values = series[s].values;
    // Longest run of valid values at the end (GPU or disk can be "not available").
    size_t first = values.size();
    while (first > 0 && values[first - 1] >= 0) --first;
    if (values.size() - first < 2) continue;
    auto point = [&](size_t i) {
      const float x = box.right - static_cast<float>(values.size() - 1 - i) * step;
      const float v = std::clamp(values[i] / maxValue, 0.0f, 1.0f);
      return D2D1::Point2F(x, bottom - v * (bottom - top));
    };
    winrt::com_ptr<ID2D1PathGeometry> line, area;
    factory->CreatePathGeometry(line.put());
    factory->CreatePathGeometry(area.put());
    winrt::com_ptr<ID2D1GeometrySink> ls, as;
    line->Open(ls.put());
    area->Open(as.put());
    ls->BeginFigure(point(first), D2D1_FIGURE_BEGIN_HOLLOW);
    as->BeginFigure({point(first).x, box.bottom}, D2D1_FIGURE_BEGIN_FILLED);
    for (size_t i = first; i < values.size(); ++i) {
      if (i > first) ls->AddLine(point(i));
      as->AddLine(point(i));
    }
    as->AddLine({point(values.size() - 1).x, box.bottom});
    ls->EndFigure(D2D1_FIGURE_END_OPEN);
    as->EndFigure(D2D1_FIGURE_END_CLOSED);
    ls->Close();
    as->Close();

    dc->PushAxisAlignedClip(box, D2D1_ANTIALIAS_MODE_ALIASED);
    brush->SetColor(WithAlpha(series[s].color, 0.16f));
    dc->FillGeometry(area.get(), brush.get());
    brush->SetColor(series[s].color);
    winrt::com_ptr<ID2D1StrokeStyle> round;
    factory->CreateStrokeStyle(D2D1::StrokeStyleProperties(D2D1_CAP_STYLE_ROUND, D2D1_CAP_STYLE_ROUND,
                                                           D2D1_CAP_STYLE_ROUND, D2D1_LINE_JOIN_ROUND),
                               nullptr, 0, round.put());
    dc->DrawGeometry(line.get(), brush.get(), 2.0f, round.get());
    dc->PopAxisAlignedClip();
  }

  // Hover: a crosshair at the same second on every chart, and a marker on each series.
  if (hoverChart_ >= 0 && hoverIndex_ >= 0 && static_cast<size_t>(hoverIndex_) < n) {
    const float x = box.right - static_cast<float>(n - 1 - hoverIndex_) * step;
    brush->SetColor(TextPrimary(0.35f));
    dc->DrawLine({x, box.top + 2}, {x, box.bottom - 2}, brush.get(), 1.0f);
    for (int s = 0; s < count; ++s) {
      const float v = series[s].values[hoverIndex_];
      if (v < 0) continue;
      const float py = bottom - std::clamp(v / maxValue, 0.0f, 1.0f) * (bottom - top);
      brush->SetColor(LightTheme() ? D2D1::ColorF(0xFFFFFF) : D2D1::ColorF(0x191919));
      dc->FillEllipse(D2D1::Ellipse({x, py}, 6.0f, 6.0f), brush.get());  // 2 DIP ring in the surface color
      brush->SetColor(series[s].color);
      dc->FillEllipse(D2D1::Ellipse({x, py}, 4.0f, 4.0f), brush.get());
    }
  }
}

void MonitorPanel::UpdateHover(float x, float y) {
  int chart = -1, index = -1;
  const size_t n = history_.samples.size();
  for (int i = 0; i < kCharts && n > 0; ++i) {
    const auto& b = chartBoxes_[i];
    // A generous target: the chart plus its header row.
    if (x >= b.left && x <= b.right && y >= b.top - kChartHeader && y <= b.bottom) {
      const float step = (b.right - b.left) / static_cast<float>(kHistoryLength - 1);
      const int back = static_cast<int>(std::lround((b.right - x) / step));
      index = std::clamp(static_cast<int>(n) - 1 - back, 0, static_cast<int>(n) - 1);
      chart = i;
      break;
    }
  }
  if (chart != hoverChart_ || index != hoverIndex_) {
    hoverChart_ = chart;
    hoverIndex_ = index;
    Invalidate();
  }
}

LRESULT MonitorPanel::OnMessage(UINT msg, WPARAM wp, LPARAM lp) {
  switch (msg) {
    case WM_ACTIVATE:
      if (LOWORD(wp) == WA_INACTIVE) Close();
      return 0;
    case WM_KEYDOWN:
      if (wp == VK_ESCAPE) Close();
      return 0;
    case WM_MOUSEMOVE:
      if (!tracking_) {
        TRACKMOUSEEVENT tme{sizeof(tme), TME_LEAVE, hwnd(), 0};
        tracking_ = TrackMouseEvent(&tme) != FALSE;
      }
      UpdateHover(GET_X_LPARAM(lp) / Scale(), GET_Y_LPARAM(lp) / Scale());
      return 0;
    case WM_MOUSELEAVE:
      tracking_ = false;
      UpdateHover(-1, -1);
      return 0;
    case WM_PROCESSES_READY: {
      if (!IsShown()) return 0;
      AcquireSRWLockExclusive(&lock_);
      const bool ready = pendingReady_;  // not if an earlier message already took this list
      if (ready) processes_ = std::move(pending_);
      pendingReady_ = false;
      ReleaseSRWLockExclusive(&lock_);
      if (!ready) return 0;
      processesLoaded_ = true;
      Invalidate();
      return 0;
    }
  }
  return GlassWindow::OnMessage(msg, wp, lp);
}

}  // namespace vitrail::monitor
