#pragma once

#include <functional>

#include "../ui/glass_window.h"
#include "media_session.h"

namespace vitrail::media {

// The media pill on the taskbar, next to the Widgets button:
//   ( [cover] Title           |<  >  >| )
//   (         Artist                    )
// Clicking the cover or text opens the panel; the buttons control playback directly.
class MediaPill : public ui::GlassWindow {
 public:
  bool Create();

  // Shows this state (owned by MediaSessions, which outlives the pill's use of it). Redraws only if
  // something the pill shows changed: apps report their position every few seconds, even while paused.
  void SetState(const MediaState* state);
  // Width wanted, and the narrowest that still works, in DIPs, for a pill this tall. Neither depends on
  // what is playing, so the buttons stay where they are from one song to the next.
  float PreferredWidth(float heightDip) const;
  float MinWidth(float heightDip) const;

  std::function<void()> onOpen, onPrevious, onPlayPause, onNext;
  std::function<void(UINT msg, WPARAM wp, LPARAM lp)> onOtherMessage;

 protected:
  void DrawContent(ID2D1DeviceContext* dc, float widthDip, float heightDip) override;
  bool Pill() const override { return Glass().pillMedia; }
  LRESULT OnMessage(UINT msg, WPARAM wp, LPARAM lp) override;

 private:
  enum Part { kNone = -1, kBody, kPrevious, kPlay, kNext };
  Part HitTest(LPARAM lp) const;
  void SetHover(Part part);
  bool Enabled(Part part) const;

  struct Shown {
    std::wstring title, artist;
    winrt::com_ptr<IWICBitmapSource> cover;
    bool playing = false, canPrevious = false, canPlayPause = false, canNext = false;
    bool operator==(const Shown&) const = default;
  };

  const MediaState* state_ = nullptr;
  Shown shown_;
  winrt::com_ptr<IDWriteTextFormat> title_, artist_, icons_, iconsSmall_;
  Part hover_ = kNone;
  Part pressed_ = kNone;
  bool tracking_ = false;
};

}  // namespace vitrail::media
