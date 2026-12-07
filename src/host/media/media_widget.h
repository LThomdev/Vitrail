#pragma once

#include <functional>
#include <memory>

#include "../../shared/glass_settings.h"
#include "../ui/taskbar_tracker.h"
#include "audio_mixer.h"
#include "media_panel.h"
#include "media_pill.h"
#include "media_session.h"

namespace vitrail::media {

// [Media] section of settings.ini.
struct MediaSettings {
  bool enabled = true;
  static MediaSettings Load();
  static void WriteDefaultsIfMissing();
};

// Goal 3: the media pill (bottom left, next to the Widgets button) and its panel with the volume mixer.
// Runs in Vitrail's own process and windows. The pill is shown only while some app has media.
class MediaWidget {
 public:
  MediaWidget(const MediaSettings& settings, const GlassSettings& glass, const ui::TaskbarTracker& tracker);
  ~MediaWidget();

  bool Ok() const { return ok_; }
  void ApplySettings(const MediaSettings& settings, const GlassSettings& glass);
  // Places the pill. `neighbor` is the system monitor pill's rectangle when it is shown, so the two
  // never overlap.
  void Position(const RECT* neighbor);
  bool PillRect(RECT& rect) const;  // false while it is hidden
  std::function<void()> onLayout;   // the pill may have come, gone or changed its width
  // Right edge of the Widgets button's pill in pixels from the taskbar's left edge, from VitrailTap.dll
  // (0 = no Widgets button, -1 = not known: safe mode or Explorer still starting).
  void SetWidgetsEdge(int pixels);

 private:
  void OnChanged();
  void TogglePanel();
  void PlacePanel();

  bool ok_ = false;
  MediaSettings settings_;
  const ui::TaskbarTracker& tracker_;
  MediaPill pill_;
  MediaPanel panel_;
  AudioMixer mixer_;
  std::unique_ptr<MediaSessions> sessions_;
  int widgetsEdge_ = -1;
  RECT neighbor_{};
  bool hasNeighbor_ = false;
  bool present_ = false;  // as of the last OnChanged
  ULONGLONG panelClosedAt_ = 0;
  bool loggedNoRoom_ = false;
};

}  // namespace vitrail::media
