#pragma once

#include <functional>
#include <vector>

#include "../ui/glass_window.h"
#include "audio_mixer.h"
#include "media_session.h"

namespace vitrail::media {

// The panel that opens from the media pill: large cover art, title, a seek bar, playback controls, a
// switcher when several apps have media, and the volume mixer (the device's volume and one row per app).
// The mixer and the position are refreshed once a second while it is open, and not at all otherwise.
class MediaPanel : public ui::GlassWindow {
 public:
  bool Create();

  static constexpr float kWidth = 340.0f;
  // Height in DIPs for the current state and mixer.
  float DesiredHeight() const;

  void Open(int x, int y, int width, int height);
  void Close();
  void SetState(const MediaState* state);
  void SetMixer(AudioMixer* mixer) { mixer_ = mixer; }

  std::function<void()> onClosed;
  std::function<void()> onResize;  // DesiredHeight() changed while open
  std::function<void()> onPrevious, onPlayPause, onNext;
  std::function<void(double seconds)> onSeek;
  std::function<void(int index)> onSelect;

 protected:
  float CornerRadius(float widthDip, float heightDip) const override;
  bool SolidWithoutBlur() const override { return true; }
  void DrawContent(ID2D1DeviceContext* dc, float widthDip, float heightDip) override;
  LRESULT OnMessage(UINT msg, WPARAM wp, LPARAM lp) override;

 private:
  enum class Kind { Previous, Play, Next, Seek, Session, MasterMute, MasterVolume, AppMute, AppVolume };
  struct Hit {
    D2D1_RECT_F rect;
    Kind kind;
    int index;  // session or app row
  };
  const Hit* HitAt(float x, float y) const;
  void Press(const Hit& hit, float x);
  void Drag(float x);
  void Refresh();
  void DrawSlider(ID2D1DeviceContext* dc, ID2D1SolidColorBrush* brush, const D2D1_RECT_F& row, float value,
                  bool dim, float knob);

  const MediaState* state_ = nullptr;
  AudioMixer* mixer_ = nullptr;
  winrt::com_ptr<IDWriteTextFormat> title_, body_, small_, heading_, icons_, iconsLarge_;
  std::vector<Hit> hits_;
  bool dragging_ = false;
  Hit drag_{};
  double seekPreview_ = -1;  // seconds while dragging the seek bar
  int hoverIndex_ = -1;      // index into hits_
  bool tracking_ = false;
  float lastHeight_ = 0;
};

}  // namespace vitrail::media
