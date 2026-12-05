#pragma once

#include "../../shared/glass_settings.h"
#include "winrt_host.h"

namespace vitrail::ui {

// A borderless top-level window that looks like the taskbar pills: blurred backdrop of whatever is
// behind it (DWM's host backdrop, optionally blurred further with a Gaussian blur), a tint, a light
// rim along the top edge and rounded corners. Subclasses draw their content with Direct2D.
//
// Rendering: Windows.UI.Composition through a DesktopWindowTarget. The window has no redirection
// bitmap; DWMWA_USE_HOSTBACKDROPBRUSH lets it sample the desktop behind it.
class GlassWindow {
 public:
  GlassWindow() = default;
  virtual ~GlassWindow();
  GlassWindow(const GlassWindow&) = delete;
  GlassWindow& operator=(const GlassWindow&) = delete;

  // exStyle is added to WS_EX_NOREDIRECTIONBITMAP. The window starts hidden.
  bool Create(DWORD exStyle, const wchar_t* title);
  HWND hwnd() const { return hwnd_; }

  void SetGlass(const GlassSettings& glass);
  const GlassSettings& Glass() const { return glass_; }

  // Position and size in physical pixels. Redraws if the size changed.
  void SetBounds(int x, int y, int width, int height);
  void Show(bool show, bool activate = false);
  bool IsShown() const { return shown_; }
  // Redraws the content now.
  void Invalidate();

  float Scale() const { return scale_; }  // DPI / 96
  bool LightTheme() const { return lightTheme_; }

 protected:
  // Corner radius in DIPs for a window of this size. Default: fully rounded if Pill(), else
  // GlassSettings::cornerRadius.
  virtual float CornerRadius(float widthDip, float heightDip) const;
  // Whether this window is drawn as a pill (the matching GlassSettings::pill* option).
  virtual bool Pill() const { return true; }
  // Panels return true: with no blur available (battery saver, transparency effects off) they get a
  // solid background, as Windows' own flyouts do, so text stays readable over busy windows. Pills stay
  // see-through to match the taskbar.
  virtual bool SolidWithoutBlur() const { return false; }
  // Draws on top of the tint and rim. The device context is set up in DIPs with (0,0) at top left.
  virtual void DrawContent(ID2D1DeviceContext* dc, float widthDip, float heightDip) = 0;
  // Window messages not handled by the base class. Return DefWindowProc for anything unhandled.
  virtual LRESULT OnMessage(UINT msg, WPARAM wp, LPARAM lp);

  // Text inks for the current theme.
  D2D1_COLOR_F TextPrimary(float alpha = 1.0f) const;
  D2D1_COLOR_F TextSecondary() const;

  // Extra brightness drawn over the tint, 0-1 (hover feedback).
  void SetHighlight(float amount);

 private:
  static LRESULT CALLBACK StaticWndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp);
  LRESULT HandleMessage(UINT msg, WPARAM wp, LPARAM lp);
  void BuildBackdrop();
  void UpdateVisualSizes();
  void Draw();
  void ReadTheme();

  HWND hwnd_ = nullptr;
  bool shown_ = false;
  float scale_ = 1.0f;
  bool lightTheme_ = false;
  float highlight_ = 0;
  int width_ = 0;
  int height_ = 0;
  int deviceToken_ = 0;
  HPOWERNOTIFY powerNotify_[2] = {};
  bool blurAvailable_ = true;
  GlassSettings glass_;

  wuc::Desktop::DesktopWindowTarget target_{nullptr};
  wuc::ContainerVisual root_{nullptr};
  wuc::SpriteVisual backdrop_{nullptr};
  wuc::SpriteVisual content_{nullptr};
  wuc::CompositionDrawingSurface surface_{nullptr};
  wuc::CompositionRoundedRectangleGeometry clipGeometry_{nullptr};
};

}  // namespace vitrail::ui
