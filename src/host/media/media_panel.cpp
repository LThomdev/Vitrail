#include "media_panel.h"

#include <windowsx.h>

#include <algorithm>
#include <cmath>

#include "../ui/text.h"
#include "draw.h"

namespace vitrail::media {
namespace {

constexpr UINT_PTR kRefreshTimer = 1;

// Layout in DIPs.
constexpr float kPad = 16.0f;
constexpr float kCover = 88.0f;
constexpr float kSeekRow = 20.0f;
constexpr float kControlsRow = 44.0f;
constexpr float kChipsRow = 26.0f;
constexpr float kHeading = 24.0f;
constexpr float kVolumeRow = 36.0f;
constexpr float kMoreRow = 20.0f;
constexpr int kMaxAppRows = 8;
constexpr float kNameWidth = 112.0f;
constexpr float kPercentWidth = 36.0f;

std::wstring Clock(double seconds) {
  const int s = static_cast<int>(std::max(0.0, seconds));
  wchar_t buf[24];
  if (s >= 3600) swprintf_s(buf, L"%d:%02d:%02d", s / 3600, s / 60 % 60, s % 60);
  else swprintf_s(buf, L"%d:%02d", s / 60, s % 60);
  return buf;
}

std::wstring Percent(float v) {
  wchar_t buf[8];
  swprintf_s(buf, L"%d", static_cast<int>(std::lround(v * 100)));
  return buf;
}

}  // namespace

bool MediaPanel::Create() {
  if (!GlassWindow::Create(WS_EX_TOOLWINDOW | WS_EX_TOPMOST, L"Vitrail media and volume")) return false;
  title_ = ui::MakeTextFormat(15.0f, DWRITE_FONT_WEIGHT_SEMI_BOLD);
  heading_ = ui::MakeTextFormat(12.0f, DWRITE_FONT_WEIGHT_SEMI_BOLD);
  body_ = ui::MakeTextFormat(12.0f);
  small_ = ui::MakeTextFormat(11.0f);
  icons_ = ui::MakeIconFormat(16.0f);
  iconsLarge_ = ui::MakeIconFormat(20.0f);
  return true;
}

float MediaPanel::CornerRadius(float, float) const {
  return static_cast<float>(std::min(Glass().cornerRadius, 24));
}

float MediaPanel::DesiredHeight() const {
  float h = kPad + kCover + 12 + kSeekRow + 4 + kControlsRow + 8;
  if (state_ && state_->sessions.size() > 1) h += kChipsRow + 12;
  h += 12 + kHeading;  // divider and "Volume"
  const size_t apps = mixer_ ? mixer_->Apps().size() : 0;
  h += kVolumeRow * (1 + std::min<size_t>(apps, kMaxAppRows));
  if (apps > kMaxAppRows) h += kMoreRow;
  return h + 12;
}

void MediaPanel::Open(int x, int y, int width, int height) {
  hoverIndex_ = -1;
  dragging_ = false;
  seekPreview_ = -1;
  lastHeight_ = DesiredHeight();
  SetBounds(x, y, width, height);
  Invalidate();
  Show(true, true);
  SetTimer(hwnd(), kRefreshTimer, 1000, nullptr);
}

void MediaPanel::Close() {
  if (!IsShown()) return;
  KillTimer(hwnd(), kRefreshTimer);
  if (dragging_) ReleaseCapture();
  dragging_ = false;
  Show(false);
  if (onClosed) onClosed();
}

void MediaPanel::SetState(const MediaState* state) {
  state_ = state;
  if (!IsShown()) return;
  if (DesiredHeight() != lastHeight_) {
    lastHeight_ = DesiredHeight();
    if (onResize) onResize();
  }
  Invalidate();
}

void MediaPanel::Refresh() {
  if (mixer_ && !dragging_) mixer_->Snapshot();
  if (DesiredHeight() != lastHeight_) {
    lastHeight_ = DesiredHeight();
    if (onResize) onResize();
  }
  Invalidate();
}

void MediaPanel::DrawSlider(ID2D1DeviceContext* dc, ID2D1SolidColorBrush* brush, const D2D1_RECT_F& r, float value,
                            bool dim, float knob) {
  const float cy = (r.top + r.bottom) / 2;
  const float x = r.left + (r.right - r.left) * std::clamp(value, 0.0f, 1.0f);
  brush->SetColor(TextPrimary(0.18f));
  dc->FillRoundedRectangle({D2D1::RectF(r.left, cy - 2, r.right, cy + 2), 2, 2}, brush);
  brush->SetColor(dim ? TextPrimary(0.4f) : TextPrimary(0.9f));
  if (x > r.left) dc->FillRoundedRectangle({D2D1::RectF(r.left, cy - 2, x, cy + 2), 2, 2}, brush);
  if (knob > 0) dc->FillEllipse(D2D1::Ellipse({x, cy}, knob, knob), brush);
}

void MediaPanel::DrawContent(ID2D1DeviceContext* dc, float w, float) {
  if (!state_) {
    hits_.clear();
    hoverIndex_ = -1;
    return;
  }
  winrt::com_ptr<ID2D1SolidColorBrush> primary, secondary, brush;
  dc->CreateSolidColorBrush(TextPrimary(), primary.put());
  dc->CreateSolidColorBrush(TextSecondary(), secondary.put());
  dc->CreateSolidColorBrush(TextPrimary(0.1f), brush.put());
  // hits_ is rebuilt as we draw; hoverIndex_ points into the previous frame's list.
  std::vector<Hit> previous;
  previous.swap(hits_);
  const auto wasHovered = [&](Kind kind, int index) {
    return hoverIndex_ >= 0 && hoverIndex_ < static_cast<int>(previous.size()) && previous[hoverIndex_].kind == kind &&
           previous[hoverIndex_].index == index;
  };

  // Cover art and what is playing.
  const D2D1_RECT_F cover = D2D1::RectF(kPad, kPad, kPad + kCover, kPad + kCover);
  if (state_->cover) {
    DrawImageFill(dc, state_->cover.get(), cover, 8.0f);
  } else {
    dc->FillRoundedRectangle({cover, 8.0f, 8.0f}, brush.get());
    ui::DrawTextIn(dc, iconsLarge_.get(), kGlyphMusic, cover.left, cover.top, kCover, kCover, secondary.get(),
                   ui::Align::Center);
  }
  const float tx = cover.right + 14, tw = w - kPad - tx;
  ui::DrawTextIn(dc, small_.get(), state_->appName, tx, kPad + 4, tw, 16, secondary.get());
  ui::DrawTextIn(dc, title_.get(), state_->title.empty() ? std::wstring(L"Nothing playing") : state_->title, tx,
                 kPad + 22, tw, 22, primary.get());
  ui::DrawTextIn(dc, body_.get(), state_->artist, tx, kPad + 44, tw, 18, secondary.get());

  // Seek bar with elapsed and total time.
  float y = kPad + kCover + 12;
  if (state_->duration > 0) {
    const double pos = seekPreview_ >= 0 ? seekPreview_ : state_->PositionNow();
    ui::DrawTextIn(dc, small_.get(), Clock(pos), kPad, y, 40, kSeekRow, secondary.get());
    ui::DrawTextIn(dc, small_.get(), Clock(state_->duration), w - kPad - 40, y, 40, kSeekRow, secondary.get(),
                   ui::Align::Right);
    const D2D1_RECT_F bar = D2D1::RectF(kPad + 44, y, w - kPad - 44, y + kSeekRow);
    const bool active = state_->canSeek && (wasHovered(Kind::Seek, 0) || (dragging_ && drag_.kind == Kind::Seek));
    DrawSlider(dc, brush.get(), bar, static_cast<float>(pos / state_->duration), false, active ? 6.0f : 0.0f);
    if (state_->canSeek) hits_.push_back({bar, Kind::Seek, 0});
  } else {
    ui::DrawTextIn(dc, small_.get(), state_->present ? L"No timeline from this app" : L"", kPad, y, w - 2 * kPad,
                   kSeekRow, secondary.get(), ui::Align::Center);
  }

  // Previous, play/pause, next.
  y += kSeekRow + 4;
  const float cx = w / 2, cy = y + kControlsRow / 2;
  struct Button {
    Kind kind;
    float x, r;
    const wchar_t* glyph;
    bool enabled;
  } buttons[3] = {{Kind::Previous, cx - 56, 18, kGlyphPrevious, state_->canPrevious},
                  {Kind::Play, cx, 22, state_->playing ? kGlyphPause : kGlyphPlay, state_->canPlayPause},
                  {Kind::Next, cx + 56, 18, kGlyphNext, state_->canNext}};
  for (const auto& b : buttons) {
    const bool hot = b.enabled && wasHovered(b.kind, 0);
    if (b.kind == Kind::Play || hot) {
      brush->SetColor(TextPrimary(b.kind == Kind::Play ? (hot ? 0.2f : 0.12f) : 0.1f));
      dc->FillEllipse(D2D1::Ellipse({b.x, cy}, b.r, b.r), brush.get());
    }
    primary->SetColor(b.enabled ? TextPrimary() : TextPrimary(0.35f));
    ui::DrawTextIn(dc, (b.kind == Kind::Play ? iconsLarge_ : icons_).get(), b.glyph, b.x - b.r, cy - b.r, 2 * b.r,
                   2 * b.r, primary.get(), ui::Align::Center);
    if (b.enabled) hits_.push_back({D2D1::RectF(b.x - b.r, cy - b.r, b.x + b.r, cy + b.r), b.kind, 0});
  }
  primary->SetColor(TextPrimary());
  y += kControlsRow + 8;

  // Apps with media: pick which one the pill follows.
  if (state_->sessions.size() > 1) {
    float x = kPad;
    for (size_t i = 0; i < state_->sessions.size(); ++i) {
      const auto& s = state_->sessions[i];
      const float width = std::min(140.0f, ui::MeasureText(small_.get(), s.appName) + 24);
      if (x + width > w - kPad) break;
      const D2D1_RECT_F chip = D2D1::RectF(x, y, x + width, y + kChipsRow);
      const bool selected = static_cast<int>(i) == state_->selected;
      brush->SetColor(TextPrimary(selected ? 0.16f : (wasHovered(Kind::Session, static_cast<int>(i)) ? 0.1f : 0.05f)));
      dc->FillRoundedRectangle({chip, kChipsRow / 2, kChipsRow / 2}, brush.get());
      ui::DrawTextIn(dc, small_.get(), s.appName, chip.left + 12, chip.top, width - 24, kChipsRow,
                     selected ? primary.get() : secondary.get(), ui::Align::Center);
      hits_.push_back({chip, Kind::Session, static_cast<int>(i)});
      x += width + 6;
    }
    y += kChipsRow + 12;
  }

  // Divider, then the mixer.
  brush->SetColor(TextPrimary(0.1f));
  dc->FillRectangle(D2D1::RectF(kPad, y + 5.5f, w - kPad, y + 6.5f), brush.get());
  y += 12;
  ui::DrawTextIn(dc, heading_.get(), L"Volume", kPad, y, w - 2 * kPad, kHeading - 4, primary.get());
  y += kHeading;
  if (!mixer_) return;

  const float sliderLeft = kPad + 32 + kNameWidth + 8;
  const float sliderRight = w - kPad - kPercentWidth - 6;
  const auto row = [&](float top, const VolumeRow& v, Kind mute, Kind volume, int index, bool device) {
    const D2D1_RECT_F iconBox = D2D1::RectF(kPad, top + 6, kPad + 24, top + 30);
    if (wasHovered(mute, index)) {
      brush->SetColor(TextPrimary(0.1f));
      dc->FillRoundedRectangle({D2D1::RectF(iconBox.left - 2, iconBox.top - 2, iconBox.right + 2, iconBox.bottom + 2),
                                6, 6},
                               brush.get());
    }
    if (device || !v.icon) {
      const wchar_t* glyph = v.muted ? kGlyphMute : kGlyphVolume;
      ui::DrawTextIn(dc, icons_.get(), glyph, iconBox.left, iconBox.top, 24, 24, primary.get(), ui::Align::Center);
    } else {
      DrawImageFill(dc, v.icon.get(), D2D1::RectF(iconBox.left + 2, iconBox.top + 2, iconBox.right - 2, iconBox.bottom - 2),
                    3.0f, v.muted ? 0.35f : 1.0f);
      if (v.muted) {  // a slash across the icon
        brush->SetColor(TextPrimary());
        dc->DrawLine({iconBox.left + 3, iconBox.bottom - 3}, {iconBox.right - 3, iconBox.top + 3}, brush.get(), 2.0f);
      }
    }
    hits_.push_back({iconBox, mute, index});
    ui::DrawTextIn(dc, body_.get(), v.name, kPad + 32, top, kNameWidth, kVolumeRow, v.muted ? secondary.get() : primary.get());
    const D2D1_RECT_F slider = D2D1::RectF(sliderLeft, top, sliderRight, top + kVolumeRow);
    const bool active = wasHovered(volume, index) || (dragging_ && drag_.kind == volume && drag_.index == index);
    DrawSlider(dc, brush.get(), D2D1::RectF(slider.left + 6, slider.top, slider.right - 6, slider.bottom), v.volume,
               v.muted, active ? 7.0f : 5.0f);
    hits_.push_back({slider, volume, index});
    ui::DrawTextIn(dc, small_.get(), Percent(v.volume), w - kPad - kPercentWidth, top, kPercentWidth, kVolumeRow,
                   secondary.get(), ui::Align::Right);
  };

  row(y, mixer_->Master(), Kind::MasterMute, Kind::MasterVolume, 0, true);
  y += kVolumeRow;
  const auto& apps = mixer_->Apps();
  for (size_t i = 0; i < apps.size() && i < kMaxAppRows; ++i) {
    row(y, apps[i], Kind::AppMute, Kind::AppVolume, static_cast<int>(i), false);
    y += kVolumeRow;
  }
  if (apps.size() > kMaxAppRows) {
    wchar_t more[48];
    swprintf_s(more, L"%zu more in Windows' volume mixer", apps.size() - kMaxAppRows);
    ui::DrawTextIn(dc, small_.get(), more, kPad + 32, y, w - 2 * kPad, kMoreRow, secondary.get());
  }

  // The same item may have another place in the new list.
  int hover = -1;
  for (size_t i = 0; i < hits_.size() && hover < 0; ++i) {
    if (wasHovered(hits_[i].kind, hits_[i].index)) hover = static_cast<int>(i);
  }
  hoverIndex_ = hover;
}

const MediaPanel::Hit* MediaPanel::HitAt(float x, float y) const {
  for (const auto& h : hits_) {
    if (Inside(h.rect, x, y)) return &h;
  }
  return nullptr;
}

void MediaPanel::Press(const Hit& hit, float x) {
  switch (hit.kind) {
    case Kind::Previous: if (onPrevious) onPrevious(); break;
    case Kind::Play: if (onPlayPause) onPlayPause(); break;
    case Kind::Next: if (onNext) onNext(); break;
    case Kind::Session: if (onSelect) onSelect(hit.index); break;
    case Kind::MasterMute:
      if (mixer_) mixer_->SetMasterMute(!mixer_->Master().muted);
      break;
    case Kind::AppMute:
      if (mixer_ && hit.index < static_cast<int>(mixer_->Apps().size())) {
        const auto& app = mixer_->Apps()[hit.index];
        mixer_->SetAppMute(app.key, !app.muted);
      }
      break;
    case Kind::Seek:
    case Kind::MasterVolume:
    case Kind::AppVolume:
      dragging_ = true;
      drag_ = hit;
      SetCapture(hwnd());
      Drag(x);
      return;
  }
  Invalidate();
}

void MediaPanel::Drag(float x) {
  const D2D1_RECT_F& r = drag_.rect;
  const float inset = drag_.kind == Kind::Seek ? 0.0f : 6.0f;  // volume tracks are drawn 6 DIPs in
  const float value = std::clamp((x - r.left - inset) / std::max(1.0f, r.right - r.left - 2 * inset), 0.0f, 1.0f);
  switch (drag_.kind) {
    case Kind::Seek:
      if (state_) seekPreview_ = value * state_->duration;
      break;
    case Kind::MasterVolume:
      if (mixer_) mixer_->SetMasterVolume(value);
      break;
    case Kind::AppVolume:
      if (mixer_ && drag_.index < static_cast<int>(mixer_->Apps().size())) {
        mixer_->SetAppVolume(mixer_->Apps()[drag_.index].key, value);
      }
      break;
    default:
      break;
  }
  Invalidate();
}

LRESULT MediaPanel::OnMessage(UINT msg, WPARAM wp, LPARAM lp) {
  const float x = GET_X_LPARAM(lp) / Scale(), y = GET_Y_LPARAM(lp) / Scale();
  switch (msg) {
    case WM_ACTIVATE:
      if (LOWORD(wp) == WA_INACTIVE) Close();
      return 0;
    case WM_KEYDOWN:
      if (wp == VK_ESCAPE) Close();
      return 0;
    case WM_TIMER:
      if (wp == kRefreshTimer) Refresh();
      return 0;
    case WM_MOUSEMOVE: {
      if (!tracking_) {
        TRACKMOUSEEVENT tme{sizeof(tme), TME_LEAVE, hwnd(), 0};
        tracking_ = TrackMouseEvent(&tme) != FALSE;
      }
      if (dragging_) {
        Drag(x);
        return 0;
      }
      const Hit* hit = HitAt(x, y);
      const int index = hit ? static_cast<int>(hit - hits_.data()) : -1;
      if (index != hoverIndex_) {
        hoverIndex_ = index;
        Invalidate();
      }
      return 0;
    }
    case WM_MOUSELEAVE:
      tracking_ = false;
      if (hoverIndex_ != -1 && !dragging_) {
        hoverIndex_ = -1;
        Invalidate();
      }
      return 0;
    case WM_LBUTTONDOWN:
      if (const Hit* hit = HitAt(x, y)) {
        const Hit copy = *hit;
        Press(copy, x);
      }
      return 0;
    case WM_LBUTTONUP:
      if (dragging_) {
        dragging_ = false;
        ReleaseCapture();
        if (drag_.kind == Kind::Seek && seekPreview_ >= 0 && onSeek) onSeek(seekPreview_);
        seekPreview_ = -1;
        Invalidate();
      }
      return 0;
    case WM_CAPTURECHANGED:
      if (dragging_) {
        dragging_ = false;
        seekPreview_ = -1;
        Invalidate();
      }
      return 0;
    case WM_MOUSEWHEEL: {
      // Scroll over a volume row to change it in 2% steps.
      POINT p{GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
      ScreenToClient(hwnd(), &p);
      const Hit* hit = HitAt(p.x / Scale(), p.y / Scale());
      if (!hit || !mixer_) return 0;
      const float step = 0.02f * GET_WHEEL_DELTA_WPARAM(wp) / WHEEL_DELTA;
      if (hit->kind == Kind::MasterVolume || hit->kind == Kind::MasterMute) {
        mixer_->SetMasterVolume(mixer_->Master().volume + step);
      } else if ((hit->kind == Kind::AppVolume || hit->kind == Kind::AppMute) &&
                 hit->index < static_cast<int>(mixer_->Apps().size())) {
        const auto& app = mixer_->Apps()[hit->index];
        mixer_->SetAppVolume(app.key, app.volume + step);
      }
      Invalidate();
      return 0;
    }
  }
  return GlassWindow::OnMessage(msg, wp, lp);
}

}  // namespace vitrail::media
