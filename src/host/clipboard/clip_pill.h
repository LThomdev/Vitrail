#pragma once

#include <functional>

#include "../ui/glass_window.h"

namespace vitrail::clipboard {

// The round clipboard button on the taskbar, beside the system monitor pill. Its window also receives the
// clipboard notifications, the hotkey and the timers, shown or not.
class ClipPill : public ui::GlassWindow {
 public:
  bool Create();

  std::function<void()> onClick;
  // Returns true if it handled the message.
  std::function<bool(UINT msg, WPARAM wp, LPARAM lp)> onOtherMessage;

 protected:
  void DrawContent(ID2D1DeviceContext* dc, float widthDip, float heightDip) override;
  bool Pill() const override { return Glass().pillMonitor; }  // same shape as its neighbour
  LRESULT OnMessage(UINT msg, WPARAM wp, LPARAM lp) override;

 private:
  winrt::com_ptr<IDWriteTextFormat> icon_;
  bool tracking_ = false;
  bool pressed_ = false;
};

}  // namespace vitrail::clipboard
