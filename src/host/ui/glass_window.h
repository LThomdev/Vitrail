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
//
// Motion: opening, closing and resizing are composition animations of the visuals that are there
// anyway. DWM runs them; there are no extra surfaces, and nothing is redrawn per frame. With Windows'
// "Animation effects" off everything happens at once.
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

  // Position and size in physical pixels. Redraws if the size changed. animate: if the window is shown
  // and stays on its line, a new width grows or shrinks from the right edge, and a new place is slid to.
  void SetBounds(int x, int y, int width, int height, bool animate = false);
  // Where the window is, or is on its way to.
  const RECT& Bounds() const { return bounds_; }
  // Popups: the screen position (x) they grow out of when they open, usually the middle of their pill.
  void SetOrigin(int screenX) { originX_ = screenX; }
  // Hiding takes effect at once (IsShown, input, focus); the picture fades out after it.
  void Show(bool show, bool activate = false);
  bool IsShown() const { return shown_; }
  // Redraws the content: now, or a moment later if it was drawn less than a frame ago. A fast mouse asks
  // for hundreds of redraws a second, and the graphics driver keeps memory for every one it is behind.
  void Invalidate();

  float Scale() const { return scale_; }  // DPI / 96
  bool LightTheme() const { return lightTheme_; }

 protected:
  // Corner radius in DIPs for a window of this size. Default: fully rounded if Pill(), else
  // GlassSettings::cornerRadius.
  virtual float CornerRadius(float widthDip, float heightDip) const;
  // Whether this window is drawn as a pill (the matching GlassSettings::pill* option).
  virtual bool Pill() const { return true; }
  // Panels return true: they grow out of their pill when they open. Pills only fade.
  virtual bool Popup() const { return false; }
  // Widest this window gets, in DIPs, if its width is animated (0 = it isn't). The window then always has
  // this width, with a region that leaves only Bounds() visible and clickable: DWM can drop a window's
  // content for a frame when the window is resized.
  virtual float MaxWidth() const { return 0; }
  // Where Bounds() starts in client coordinates (pixels).
  int ContentLeft() const { return slack_; }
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
  void AllowBackdrop();
  void UpdateVisualSizes();
  void Draw();
  void ReadTheme();
  void FadeIn(bool fromCurrent);
  void FadeOut();
  void HideNow();
  bool GiveBackFocus();
  void AnimateWidth(int from, int to);
  void FinishResize();
  void PlaceWindow();
  void SlideStep();

  HWND hwnd_ = nullptr;
  bool shown_ = false;
  float scale_ = 1.0f;
  bool lightTheme_ = false;
  float highlight_ = 0;
  int width_ = 0;   // of the drawn content
  int height_ = 0;
  RECT bounds_{};
  int slack_ = 0;  // the window starts this many pixels left of bounds_
  bool moved_ = false;  // Windows may have moved the window, so bounds_ may be wrong
  int originX_ = 0;
  bool active_ = false;    // has the focus
  bool closing_ = false;   // fading out: no input, no redraws
  bool shrinking_ = false; // the old content is still shown: no redraws
  HWND before_ = nullptr;  // had the focus when this window took it
  ULONGLONG drawnAt_ = 0;
  bool drawPending_ = false;
  int slideFrom_ = 0;
  ULONGLONG slideStart_ = 0;  // 0 = not sliding
  int deviceToken_ = 0;
  HPOWERNOTIFY powerNotify_[2] = {};
  bool blurAvailable_ = true;
  bool backdropAllowed_ = false;  // DWMWA_USE_HOSTBACKDROPBRUSH is set
  GlassSettings glass_;

  wuc::Desktop::DesktopWindowTarget target_{nullptr};
  wuc::ContainerVisual root_{nullptr};
  wuc::SpriteVisual backdrop_{nullptr};
  wuc::SpriteVisual content_{nullptr};
  wuc::CompositionDrawingSurface surface_{nullptr};
  wuc::CompositionSurfaceBrush surfaceBrush_{nullptr};
  bool surfaceStale_ = false;  // surfaceBrush_ still shows the surface before surface_
  wuc::CompositionRoundedRectangleGeometry clipGeometry_{nullptr};
};

}  // namespace vitrail::ui
