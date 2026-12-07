#pragma once

#include <memory>

#include "../../shared/glass_settings.h"
#include "../ui/taskbar_tracker.h"
#include "clip_capture.h"
#include "clip_panel.h"
#include "clip_pill.h"
#include "clip_store.h"
#include "clipboard_settings.h"

namespace vitrail::clipboard {

// Goal 4: the clipboard history. Windows tells it when the clipboard changes (no polling). Runs in
// Vitrail's own process and windows.
class ClipWidget {
 public:
  ClipWidget(const ClipboardSettings& settings, const GlassSettings& glass, const ui::TaskbarTracker& tracker);
  ~ClipWidget();

  bool Ok() const { return ok_; }
  // False if another app has the hotkey.
  bool HotkeyOk() const { return settings_.hotkeyKey == 0 || hotkeyRegistered_; }
  void ApplySettings(const ClipboardSettings& settings, const GlassSettings& glass);
  // Places the pill beside the system monitor pill (`monitor`, null if that isn't shown).
  void Position(const RECT* monitor);
  // Pixels the pill needs beside the monitor pill, with the gap between them. 0 if it is turned off.
  int SpaceNeeded() const;
  // The pill's screen rectangle, if it is shown.
  bool PillRect(RECT& rect) const;
  // Deletes the whole history, pinned items too.
  void ClearAll();

 private:
  bool OnMessage(UINT msg, WPARAM wp, LPARAM lp);
  void OnCaptured();
  void Changed();
  void RegisterKey();
  void TogglePanel();
  void Use(UINT64 id);
  bool PutOnClipboard(const Clip& clip);
  void RenderImage();
  void TryPaste();

  bool ok_ = false;
  ClipboardSettings settings_;
  const ui::TaskbarTracker& tracker_;
  ClipStore store_;
  ClipPill pill_;
  ClipPanel panel_;
  std::unique_ptr<Capture> capture_;
  Bytes offered_;  // the PNG Vitrail put on the clipboard, for apps that ask for a plain bitmap
  bool listening_ = false;
  bool hotkeyRegistered_ = false;
  HWND target_ = nullptr;  // the window in front when the panel opened
  int pasteTries_ = 0;
  ULONGLONG panelClosedAt_ = 0;
  bool placed_ = false;  // the pill has been given its place at least once
  bool loggedNoRoom_ = false;
};

}  // namespace vitrail::clipboard
