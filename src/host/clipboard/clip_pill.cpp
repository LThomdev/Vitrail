#include "clip_pill.h"

#include "../ui/text.h"

namespace vitrail::clipboard {
namespace {

constexpr wchar_t kGlyphClipboard[] = L"\xF0E3";  // Segoe Fluent Icons: ClipboardList

}  // namespace

bool ClipPill::Create() {
  if (!GlassWindow::Create(WS_EX_TOOLWINDOW | WS_EX_TOPMOST | WS_EX_NOACTIVATE, L"Vitrail clipboard")) return false;
  icon_ = ui::MakeIconFormat(16.0f);
  return true;
}

void ClipPill::DrawContent(ID2D1DeviceContext* dc, float w, float h) {
  winrt::com_ptr<ID2D1SolidColorBrush> brush;
  dc->CreateSolidColorBrush(TextPrimary(), brush.put());
  ui::DrawTextIn(dc, icon_.get(), kGlyphClipboard, 0, 0, w, h, brush.get(), ui::Align::Center);
}

LRESULT ClipPill::OnMessage(UINT msg, WPARAM wp, LPARAM lp) {
  if (onOtherMessage && onOtherMessage(msg, wp, lp)) return 0;
  switch (msg) {
    case WM_MOUSEMOVE:
      if (!tracking_) {
        TRACKMOUSEEVENT tme{sizeof(tme), TME_LEAVE, hwnd(), 0};
        tracking_ = TrackMouseEvent(&tme) != FALSE;
      }
      SetHighlight(pressed_ ? 1.6f : 1.0f);
      return 0;
    case WM_MOUSELEAVE:
      tracking_ = pressed_ = false;
      SetHighlight(0.0f);
      return 0;
    case WM_LBUTTONDOWN:
      pressed_ = true;
      SetHighlight(1.6f);
      return 0;
    case WM_LBUTTONUP: {
      const bool click = pressed_;
      pressed_ = false;
      SetHighlight(1.0f);
      if (click && onClick) onClick();
      return 0;
    }
  }
  return GlassWindow::OnMessage(msg, wp, lp);
}

}  // namespace vitrail::clipboard
