#pragma once

#include <functional>
#include <string>

#include "../ui/glass_window.h"
#include "sampler.h"

namespace vitrail::monitor {

// The compact system monitor on the taskbar: two rows of figures in a glass pill, with an arrow at
// its left end that folds it down to CPU and RAM.
//   ›  CPU 12%   GPU 3%    ↓ 1.2 MB/s        ‹  CPU 12%
//      RAM 67%   Disk 1%   ↑ 45 KB/s            RAM 67%
// Where the taskbar has too little room for all of it, the unfolded pill can be narrower: closer together
// with short rates ("1.2M"), or without the network column.
class MonitorPill : public ui::GlassWindow {
 public:
  enum class View { Full, Compact, NoNetwork, Folded };  // from wide to narrow

  bool Create();

  // Shows the figures of this sample. Redraws only if a figure in the current view changed.
  void SetSample(const Sample& sample);
  // What the pill shows. The owner then gives it the width that needs, which redraws it.
  void SetView(View view) { view_ = view; }
  // Width a view needs, in DIPs.
  float WidthFor(View view) const;

  std::function<void()> onClick;                // left click on the figures
  std::function<void()> onRightClick;           // right click anywhere
  std::function<void(bool folded)> onFold;      // the arrow was clicked
  std::function<void(UINT msg, WPARAM wp, LPARAM lp)> onOtherMessage;  // e.g. the sampler's notifications

 protected:
  void DrawContent(ID2D1DeviceContext* dc, float widthDip, float heightDip) override;
  bool Pill() const override { return Glass().pillMonitor; }
  float MaxWidth() const override { return WidthFor(View::Full); }
  LRESULT OnMessage(UINT msg, WPARAM wp, LPARAM lp) override;

 private:
  void MeasureLayout();
  bool OnArrow(LPARAM lp) const;
  bool Folded() const { return view_ == View::Folded; }
  bool InView(size_t value) const;
  float ColumnGap() const;
  float RateWidth() const { return view_ == View::Compact ? shortRateWidth_ : rateWidth_; }
  void SetArrowHover(bool on);

  winrt::com_ptr<IDWriteTextFormat> font_;
  float labelWidth_ = 0, valueWidth_ = 0, arrowWidth_ = 0, rateWidth_ = 0, shortRateWidth_ = 0;
  std::wstring values_[8];  // cpu, ram, gpu, disk, down, up, and the last two in short
  View view_ = View::Full;
  bool hover_ = false;
  bool arrowHover_ = false;
  bool pressed_ = false;
  bool pressedArrow_ = false;
};

}  // namespace vitrail::monitor
