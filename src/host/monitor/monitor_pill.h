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
class MonitorPill : public ui::GlassWindow {
 public:
  bool Create();

  // Shows the figures of this sample. Redraws only if a displayed figure changed.
  void SetSample(const Sample& sample);
  void SetFolded(bool folded);
  bool Folded() const { return folded_; }
  // Width the content needs, in DIPs.
  float PreferredWidth() const { return folded_ ? foldedWidth_ : width_; }

  std::function<void()> onClick;                // left click on the figures
  std::function<void()> onRightClick;           // right click anywhere
  std::function<void(bool folded)> onFold;      // the arrow was clicked
  std::function<void(UINT msg, WPARAM wp, LPARAM lp)> onOtherMessage;  // e.g. the sampler's notifications

 protected:
  void DrawContent(ID2D1DeviceContext* dc, float widthDip, float heightDip) override;
  bool Pill() const override { return Glass().pillMonitor; }
  LRESULT OnMessage(UINT msg, WPARAM wp, LPARAM lp) override;

 private:
  void MeasureLayout();
  bool OnArrow(LPARAM lp) const;
  void SetArrowHover(bool on);

  winrt::com_ptr<IDWriteTextFormat> font_;
  float labelWidth_ = 0, valueWidth_ = 0, arrowWidth_ = 0, rateWidth_ = 0, width_ = 200, foldedWidth_ = 80;
  std::wstring values_[6];  // cpu, ram, gpu, disk, down, up
  bool folded_ = false;
  bool hover_ = false;
  bool arrowHover_ = false;
  bool pressed_ = false;
  bool pressedArrow_ = false;
};

}  // namespace vitrail::monitor
