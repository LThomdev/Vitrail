#include "media_pill.h"

#include <windowsx.h>

#include <algorithm>
#include <cmath>

#include "../ui/text.h"
#include "draw.h"

namespace vitrail::media {
namespace {

constexpr float kPad = 6.0f;          // ends of the pill
constexpr float kCoverInset = 6.0f;   // cover art to the pill's top and bottom
constexpr float kGap = 8.0f;          // cover to text
constexpr float kButton = 26.0f;      // each playback button
constexpr float kTextWidth = 160.0f;  // title and artist; longer ones are cut off
constexpr float kTextMin = 48.0f;     // the same where the taskbar is short of space

float CoverSize(float heightDip) { return std::max(16.0f, heightDip - 2 * kCoverInset); }

}  // namespace

bool MediaPill::Create() {
  if (!GlassWindow::Create(WS_EX_TOOLWINDOW | WS_EX_TOPMOST | WS_EX_NOACTIVATE, L"Vitrail media")) return false;
  title_ = ui::MakeTextFormat(12.0f);
  artist_ = ui::MakeTextFormat(11.0f);
  icons_ = ui::MakeIconFormat(14.0f);
  iconsSmall_ = ui::MakeIconFormat(12.0f);
  return true;
}

void MediaPill::SetState(const MediaState* state) {
  state_ = state;
  Shown now;
  if (state) {
    now = {state->title.empty() ? state->appName : state->title, state->artist, state->cover, state->playing,
           state->canPrevious, state->canPlayPause, state->canNext};
  }
  if (now == shown_) return;
  shown_ = std::move(now);
  if (IsShown()) Invalidate();
}

float MediaPill::MinWidth(float heightDip) const {
  return std::ceil(kPad + CoverSize(heightDip) + kGap + kTextMin + 4 + 3 * kButton + kPad);
}

float MediaPill::PreferredWidth(float heightDip) const {
  return std::ceil(kPad + CoverSize(heightDip) + kGap + kTextWidth + 4 + 3 * kButton + kPad);
}

bool MediaPill::Enabled(Part part) const {
  if (!state_) return false;
  switch (part) {
    case kPrevious: return state_->canPrevious;
    case kPlay: return state_->canPlayPause;
    case kNext: return state_->canNext;
    case kBody: return true;
    default: return false;
  }
}

MediaPill::Part MediaPill::HitTest(LPARAM lp) const {
  RECT client{};
  GetClientRect(hwnd(), &client);
  const float w = client.right / Scale();
  const float x = GET_X_LPARAM(lp) / Scale();
  if (x < 0 || x > w) return kNone;
  const float next = w - kPad - kButton;
  if (x >= next) return kNext;
  if (x >= next - kButton) return kPlay;
  if (x >= next - 2 * kButton) return kPrevious;
  return kBody;
}

void MediaPill::SetHover(Part part) {
  if (part == hover_) return;
  hover_ = part;
  SetHighlight(part == kBody ? 1.0f : 0.0f);
  Invalidate();
}

void MediaPill::DrawContent(ID2D1DeviceContext* dc, float w, float h) {
  if (!state_) return;
  winrt::com_ptr<ID2D1SolidColorBrush> primary, secondary, brush;
  dc->CreateSolidColorBrush(TextPrimary(), primary.put());
  dc->CreateSolidColorBrush(TextSecondary(), secondary.put());
  dc->CreateSolidColorBrush(TextPrimary(0.1f), brush.put());

  // Cover art, or a music note where there is none.
  const float cover = CoverSize(h);
  const D2D1_RECT_F coverBox = D2D1::RectF(kPad + 2, (h - cover) / 2, kPad + 2 + cover, (h + cover) / 2);
  if (state_->cover) {
    DrawImageFill(dc, state_->cover.get(), coverBox, 5.0f);
  } else {
    dc->FillRoundedRectangle({coverBox, 5.0f, 5.0f}, brush.get());
    ui::DrawTextIn(dc, iconsSmall_.get(), kGlyphMusic, coverBox.left, coverBox.top, cover, cover, secondary.get(),
                   ui::Align::Center);
  }

  // Title and artist.
  const float next = w - kPad - kButton;
  const float textLeft = coverBox.right + kGap;
  const float textWidth = std::max(0.0f, next - 2 * kButton - 4 - textLeft);
  const std::wstring& title = state_->title.empty() ? state_->appName : state_->title;
  if (state_->artist.empty()) {
    ui::DrawTextIn(dc, title_.get(), title, textLeft, 0, textWidth, h, primary.get());
  } else {
    const float line = 15.0f;
    const float top = std::round((h - 2 * line) / 2);
    ui::DrawTextIn(dc, title_.get(), title, textLeft, top, textWidth, line, primary.get());
    ui::DrawTextIn(dc, artist_.get(), state_->artist, textLeft, top + line, textWidth, line, secondary.get());
  }

  // Previous, play/pause, next.
  const Part parts[3] = {kPrevious, kPlay, kNext};
  const wchar_t* glyphs[3] = {kGlyphPrevious, state_->playing ? kGlyphPause : kGlyphPlay, kGlyphNext};
  for (int i = 0; i < 3; ++i) {
    const float x = next - (2 - i) * kButton;
    const bool enabled = Enabled(parts[i]);
    if (enabled && (hover_ == parts[i] || pressed_ == parts[i])) {
      brush->SetColor(TextPrimary(pressed_ == parts[i] ? 0.18f : 0.1f));
      dc->FillEllipse(D2D1::Ellipse({x + kButton / 2, h / 2}, 12.0f, 12.0f), brush.get());
    }
    primary->SetColor(enabled ? TextPrimary() : TextPrimary(0.35f));
    ui::DrawTextIn(dc, (parts[i] == kPlay ? icons_ : iconsSmall_).get(), glyphs[i], x, 0, kButton, h, primary.get(),
                   ui::Align::Center);
  }
}

LRESULT MediaPill::OnMessage(UINT msg, WPARAM wp, LPARAM lp) {
  switch (msg) {
    case WM_MOUSEMOVE:
      if (!tracking_) {
        TRACKMOUSEEVENT tme{sizeof(tme), TME_LEAVE, hwnd(), 0};
        tracking_ = TrackMouseEvent(&tme) != FALSE;
      }
      SetHover(HitTest(lp));
      return 0;
    case WM_MOUSELEAVE:
      tracking_ = false;
      pressed_ = kNone;
      SetHover(kNone);
      return 0;
    case WM_LBUTTONDOWN:
      pressed_ = HitTest(lp);
      if (!Enabled(pressed_)) pressed_ = kNone;
      if (pressed_ == kBody) SetHighlight(1.6f);
      Invalidate();
      return 0;
    case WM_LBUTTONUP: {
      const Part was = pressed_;
      pressed_ = kNone;
      SetHighlight(hover_ == kBody ? 1.0f : 0.0f);
      Invalidate();
      if (was == kNone || HitTest(lp) != was) return 0;
      switch (was) {
        case kBody: if (onOpen) onOpen(); break;
        case kPrevious: if (onPrevious) onPrevious(); break;
        case kPlay: if (onPlayPause) onPlayPause(); break;
        case kNext: if (onNext) onNext(); break;
        default: break;
      }
      return 0;
    }
  }
  if (msg >= WM_APP && onOtherMessage) {
    onOtherMessage(msg, wp, lp);
    return 0;
  }
  return GlassWindow::OnMessage(msg, wp, lp);
}

}  // namespace vitrail::media
