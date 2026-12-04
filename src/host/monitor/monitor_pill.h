#pragma once

#include <functional>
#include <string>

#include "../ui/glass_window.h"
#include "sampler.h"

namespace vitrail::monitor {

// The compact system monitor on the taskbar: two rows of figures in a glass pill.
//   CPU 12%   GPU 3%    ↓ 1.2 MB/s
//   RAM 67%   Disk 1%   ↑ 45 KB/s
class MonitorPill : public ui::GlassWindow {
 public:
  bool Create();

  // Shows the figures of this sample. Redraws only if a displayed figure changed.
  void SetSample(const Sample& sample);
  // Width the content needs, in DIPs.
  float PreferredWidth() const { return width_; }

  std::function<void()> onClick;
  std::function<void(UINT msg, WPARAM wp, LPARAM lp)> onOtherMessage;  // e.g. the sampler's notifications

 protected:
  void DrawContent(ID2D1DeviceContext* dc, float widthDip, float heightDip) override;
  LRESULT OnMessage(UINT msg, WPARAM wp, LPARAM lp) override;

 private:
  void MeasureLayout();

  winrt::com_ptr<IDWriteTextFormat> font_;
  float labelWidth_ = 0, valueWidth_ = 0, arrowWidth_ = 0, rateWidth_ = 0, width_ = 200;
  std::wstring values_[6];  // cpu, ram, gpu, disk, down, up
  bool hover_ = false;
  bool pressed_ = false;
};

}  // namespace vitrail::monitor
