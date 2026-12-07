#include "glass_window.h"

#include <dwmapi.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <cstring>

#include "../../shared/blur_effect.h"
#include "../../shared/log.h"
#include "composition.h"

namespace vitrail::ui {
namespace {

constexpr wchar_t kGlassWindowClass[] = L"Vitrail.Glass";

// DWMWA_USE_HOSTBACKDROPBRUSH (Windows 11): lets a Win32 window use composition host backdrop brushes.
constexpr DWORD kDwmUseHostBackdropBrush = 17;

D2D1_COLOR_F FromArgb(UINT32 argb, float extraAlpha = 1.0f) {
  return D2D1::ColorF(((argb >> 16) & 0xFF) / 255.0f, ((argb >> 8) & 0xFF) / 255.0f, (argb & 0xFF) / 255.0f,
                      ((argb >> 24) & 0xFF) / 255.0f * extraAlpha);
}

// Battery saver (energy saver) changes. Windows 11 24H2 and later report energy saver with the second.
constexpr GUID kPowerSavingStatus = {0xE00958C0, 0xC213, 0x4ACE, {0xAC, 0x77, 0xFE, 0xCC, 0xED, 0x2E, 0xEE, 0xA5}};
constexpr GUID kEnergySaverStatus = {0x550E8400, 0xE29B, 0x41D4, {0xA7, 0x16, 0x44, 0x66, 0x55, 0x44, 0x00, 0x00}};

// The last value Windows sent for kEnergySaverStatus: 0 = off. On Windows 11 this is the only one that is
// right when energy saver starts by itself at a low battery; the two older ones still say "off" then.
DWORD g_energySaver = 0;
bool g_energySaverKnown = false;

// DWM only hands a window its blurred backdrop while transparency effects are on and battery saver is
// off; otherwise the backdrop brush draws black. The taskbar's acrylic turns into a plain colour then,
// so Vitrail's windows use that colour too (kPlainDark, kPlainLight).
bool BackdropAvailable() {
  if (g_energySaver != 0) return false;
  SYSTEM_POWER_STATUS power{};
  if (GetSystemPowerStatus(&power) && power.SystemStatusFlag != 0) return false;
  DWORD value = 1, size = sizeof(value);
  RegGetValueW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize",
               L"EnableTransparency", RRF_RT_REG_DWORD, nullptr, &value, &size);
  return value != 0;
}

void LogBackdrop(bool available) {
  static int logged = -1;
  if (logged == static_cast<int>(available)) return;
  if (logged != -1 || !available) {
    Log(available ? L"Glass windows: blur back on."
                  : L"Glass windows: battery saver or transparency effects are off, so no blur (plain colour).");
  }
  logged = available;
}

// What Windows' taskbar acrylic falls back to.
constexpr UINT32 kPlainDark = 0x1C1C1C, kPlainLight = 0xEEEEEE;

constexpr UINT_PTR kHideTimer = 0x7601, kResizeTimer = 0x7602, kSlideTimer = 0x7603, kDrawTimer = 0x7604,
                   kBlurTimer = 0x7605;
constexpr ULONGLONG kFrame = 16;  // ms, least time between two redraws
constexpr UINT kBlurDelay = 1000;  // ms from the end of energy saver until the blur comes back

// Milliseconds. Closing is quicker than opening, so nothing feels held up.
constexpr int kFadeIn = 130, kGrow = 240, kFadeOut = 120, kMove = 240;
constexpr float kOpenScale = 0.92f, kCloseScale = 0.96f;

// The curve everything moves with: fast at first, then settling (cubic-bezier, as in CSS).
constexpr wfn::float2 kCurve1{0.1f, 0.9f}, kCurve2{0.2f, 1.0f};

float Eased(float time) {
  const auto bezier = [](float a, float b, float t) {
    const float u = 1 - t;
    return 3 * u * u * t * a + 3 * u * t * t * b + t * t * t;
  };
  float low = 0, high = 1;
  for (int i = 0; i < 16; ++i) {
    const float mid = (low + high) / 2;
    (bezier(kCurve1.x, kCurve2.x, mid) < time ? low : high) = mid;
  }
  return bezier(kCurve1.y, kCurve2.y, low);
}

// Settings > Accessibility > Visual effects > Animation effects.
bool AnimationsOn() {
  BOOL on = TRUE;
  SystemParametersInfoW(SPI_GETCLIENTAREAANIMATION, 0, &on, 0);
  return on != FALSE;
}

wf::TimeSpan Ms(int ms) { return std::chrono::milliseconds(ms); }

void RegisterGlassClass() {
  static bool registered = false;
  if (registered) return;
  WNDCLASSEXW wc{};
  wc.cbSize = sizeof(wc);
  wc.lpfnWndProc = DefWindowProcW;  // replaced per window in Create
  wc.hInstance = GetModuleHandleW(nullptr);
  wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
  wc.lpszClassName = kGlassWindowClass;
  registered = RegisterClassExW(&wc) != 0;
}

}  // namespace

GlassWindow::~GlassWindow() {
  if (deviceToken_) Composition::Get().RemoveDeviceReplaced(deviceToken_);
  for (HPOWERNOTIFY& notify : powerNotify_) {
    if (notify) UnregisterPowerSettingNotification(notify);
    notify = nullptr;
  }
  if (hwnd_) {
    SetWindowLongPtrW(hwnd_, GWLP_USERDATA, 0);
    DestroyWindow(hwnd_);
  }
}

bool GlassWindow::Create(DWORD exStyle, const wchar_t* title) {
  RegisterGlassClass();
  hwnd_ = CreateWindowExW(exStyle | WS_EX_NOREDIRECTIONBITMAP, kGlassWindowClass, title, WS_POPUP, 0, 0, 1, 1, nullptr,
                          nullptr, GetModuleHandleW(nullptr), nullptr);
  if (!hwnd_) {
    Log(L"Creating the %s window failed (%lu).", title, GetLastError());
    return false;
  }
  SetWindowLongPtrW(hwnd_, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(this));
  SetWindowLongPtrW(hwnd_, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(StaticWndProc));
  scale_ = static_cast<float>(GetDpiForWindow(hwnd_)) / 96.0f;
  ReadTheme();

  powerNotify_[0] = RegisterPowerSettingNotification(hwnd_, &kPowerSavingStatus, DEVICE_NOTIFY_WINDOW_HANDLE);
  powerNotify_[1] = RegisterPowerSettingNotification(hwnd_, &kEnergySaverStatus, DEVICE_NOTIFY_WINDOW_HANDLE);
  // Windows answers with a message. The first window waits for it (a few ms): see AllowBackdrop.
  for (const ULONGLONG start = GetTickCount64(); !g_energySaverKnown && GetTickCount64() - start < 500;) {
    MSG msg;
    if (PeekMessageW(&msg, hwnd_, WM_POWERBROADCAST, WM_POWERBROADCAST, PM_REMOVE)) DispatchMessageW(&msg);
    else MsgWaitForMultipleObjectsEx(0, nullptr, 20, QS_ALLINPUT, 0);
  }
  if (!g_energySaverKnown) Log(L"Windows didn't report the energy saver state; assuming it is off.");
  g_energySaverKnown = true;

  auto& comp = Composition::Get();
  const auto compositor = comp.Compositor();
  auto desktop = compositor.as<ABI::Windows::UI::Composition::Desktop::ICompositorDesktopInterop>();
  winrt::check_hresult(desktop->CreateDesktopWindowTarget(
      hwnd_, TRUE,
      reinterpret_cast<ABI::Windows::UI::Composition::Desktop::IDesktopWindowTarget**>(winrt::put_abi(target_))));

  // The visuals hang from the window's top right corner (their x runs from -width to 0), because pills
  // unfold to the left.
  root_ = compositor.CreateContainerVisual();
  root_.RelativeOffsetAdjustment({1.0f, 0.0f, 0.0f});
  root_.Opacity(0.0f);
  clipGeometry_ = compositor.CreateRoundedRectangleGeometry();
  root_.Clip(compositor.CreateGeometricClip(clipGeometry_));
  backdrop_ = compositor.CreateSpriteVisual();
  content_ = compositor.CreateSpriteVisual();
  surfaceBrush_ = compositor.CreateSurfaceBrush();
  content_.Brush(surfaceBrush_);
  root_.Children().InsertAtTop(backdrop_);
  root_.Children().InsertAtTop(content_);
  target_.Root(root_);
  deviceToken_ = comp.OnDeviceReplaced([this] { Draw(); });

  BuildBackdrop();
  return true;
}

void GlassWindow::SetGlass(const GlassSettings& glass) {
  if (glass == glass_) return;  // any change to settings.ini gets here
  glass_ = glass;
  if (!hwnd_) return;
  BuildBackdrop();
  UpdateVisualSizes();
  Draw();
}

void GlassWindow::BuildBackdrop() {
  if (!backdrop_) return;
  const auto compositor = Composition::Get().Compositor();
  const bool available = BackdropAvailable();
  LogBackdrop(available);
  if (available != blurAvailable_) {
    blurAvailable_ = available;
    Draw();
  }
  if (!available) {
    backdrop_.Brush(nullptr);
    return;
  }
  if (shown_) AllowBackdrop();
  switch (glass_.blur) {
    case GlassSettings::Blur::None:
      backdrop_.Brush(nullptr);
      break;
    case GlassSettings::Blur::Acrylic:
      // DWM's host backdrop is already blurred the way system acrylic is.
      backdrop_.Brush(compositor.CreateHostBackdropBrush());
      break;
    case GlassSettings::Blur::Gaussian: {
      const auto effect = winrt::make<GaussianBlurEffect>(static_cast<float>(glass_.blurAmount),
                                                         wuc::CompositionEffectSourceParameter(L"backdrop"));
      auto brush = compositor.CreateEffectFactory(effect).CreateBrush();
      brush.SetSourceParameter(L"backdrop", compositor.CreateHostBackdropBrush());
      backdrop_.Brush(brush);
      break;
    }
  }
}

// DWM decides once whether a window gets a real backdrop: when a window that asks for one is first on
// screen. If energy saver is on at that moment, the backdrop stays black for good, also after energy
// saver ends. So ask only once there is a blur to be had.
void GlassWindow::AllowBackdrop() {
  if (backdropAllowed_ || !blurAvailable_) return;
  const BOOL on = TRUE;
  backdropAllowed_ = SUCCEEDED(DwmSetWindowAttribute(hwnd_, kDwmUseHostBackdropBrush, &on, sizeof(on)));
}

void GlassWindow::SetBounds(int x, int y, int width, int height, bool animate) {
  if (!hwnd_) return;
  const RECT next{x, y, x + width, y + height};
  if (EqualRect(&next, &bounds_) && !moved_) return;
  if (moved_) animate = false;
  moved_ = false;
  if (closing_) HideNow();
  FinishResize();
  const RECT old = bounds_;
  bounds_ = next;
  const bool resized = width != width_ || height != height_;
  const bool sameLine = animate && shown_ && y == old.top && height == height_ && AnimationsOn();

  if (sameLine && !resized && std::abs(x - old.left) < 400 * scale_) {
    RECT now{};
    GetWindowRect(hwnd_, &now);  // it may still be sliding
    slideFrom_ = now.left + slack_;
    slideStart_ = GetTickCount64();
    SetTimer(hwnd_, kSlideTimer, USER_TIMER_MINIMUM, nullptr);
    return;
  }
  const bool wasSliding = slideStart_ != 0;
  slideStart_ = 0;
  KillTimer(hwnd_, kSlideTimer);

  const int before = width_;
  const bool fromRight = sameLine && resized && next.right == old.right && !wasSliding;
  if (fromRight && width < before) {
    // The visible part of the window shrinks once the picture has.
    shrinking_ = true;
    AnimateWidth(before, width);
    SetTimer(hwnd_, kResizeTimer, kMove + 20, nullptr);
    return;
  }
  PlaceWindow();
  if (resized) {
    width_ = width;
    height_ = height;
    UpdateVisualSizes();
    Draw();
  }
  if (fromRight) AnimateWidth(before, width);
  else if (sameLine) FadeIn(false);  // it jumped to another part of the taskbar
}

void GlassWindow::PlaceWindow() {
  const int width = bounds_.right - bounds_.left, height = bounds_.bottom - bounds_.top;
  const int widest = static_cast<int>(std::ceil(MaxWidth() * scale_));
  slack_ = std::max(0, widest - width);
  if (widest > 0) SetWindowRgn(hwnd_, CreateRectRgn(slack_, 0, slack_ + width, height), FALSE);
  SetWindowPos(hwnd_, nullptr, bounds_.left - slack_, bounds_.top, width + slack_, height,
               SWP_NOZORDER | SWP_NOACTIVATE | SWP_NOOWNERZORDER);
}

// The left edge moves and the content moves with it: what a wider pill has more of comes into view at the
// right, and a narrower one loses it there.
void GlassWindow::AnimateWidth(int from, int to) {
  const auto compositor = Composition::Get().Compositor();
  const auto curve = compositor.CreateCubicBezierEasingFunction(kCurve1, kCurve2);
  const float a = static_cast<float>(from), b = static_cast<float>(to), h = static_cast<float>(height_);
  const auto pair = [&](wfn::float2 start, wfn::float2 end) {
    auto animation = compositor.CreateVector2KeyFrameAnimation();
    animation.InsertKeyFrame(0.0f, start);
    animation.InsertKeyFrame(1.0f, end, curve);
    animation.Duration(Ms(kMove));
    return animation;
  };
  clipGeometry_.StartAnimation(L"Offset", pair({-a, 0}, {-b, 0}));
  clipGeometry_.StartAnimation(L"Size", pair({a, h}, {b, h}));
  auto slide = compositor.CreateScalarKeyFrameAnimation();
  slide.InsertKeyFrame(0.0f, -a);
  slide.InsertKeyFrame(1.0f, -b, curve);
  slide.Duration(Ms(kMove));
  content_.StartAnimation(L"Offset.X", slide);
}

void GlassWindow::FinishResize() {
  if (!shrinking_) return;
  KillTimer(hwnd_, kResizeTimer);
  shrinking_ = false;
  width_ = bounds_.right - bounds_.left;
  height_ = bounds_.bottom - bounds_.top;
  PlaceWindow();
  UpdateVisualSizes();
  Draw();
}

// Sliding moves the window itself, a few times for a quarter of a second. Its content isn't redrawn.
void GlassWindow::SlideStep() {
  const float time = std::min(1.0f, static_cast<float>(GetTickCount64() - slideStart_) / kMove);
  const int x = slideFrom_ + static_cast<int>(std::lround((bounds_.left - slideFrom_) * Eased(time)));
  const bool done = time >= 1.0f;
  SetWindowPos(hwnd_, nullptr, (done ? bounds_.left : x) - slack_, bounds_.top, 0, 0,
               SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE | SWP_NOOWNERZORDER);
  if (done) {
    slideStart_ = 0;
    KillTimer(hwnd_, kSlideTimer);
  }
}

// Call Draw afterwards.
void GlassWindow::UpdateVisualSizes() {
  if (!clipGeometry_ || width_ <= 0 || height_ <= 0) return;
  const float w = static_cast<float>(width_), h = static_cast<float>(height_);
  const float radius = std::min(CornerRadius(w / scale_, h / scale_) * scale_, std::min(w, h) / 2.0f);
  clipGeometry_.StopAnimation(L"Offset");
  clipGeometry_.StopAnimation(L"Size");
  content_.StopAnimation(L"Offset.X");
  clipGeometry_.Offset({-w, 0});
  clipGeometry_.Size({w, h});
  clipGeometry_.CornerRadius({radius, radius});
  backdrop_.Offset({-w, 0, 0});
  backdrop_.Size({w, h});
  content_.Offset({-w, 0, 0});
  content_.Size({w, h});
  // A new surface instead of resizing the old one, which would go blank for a frame.
  surface_ = Composition::Get().GraphicsDevice().CreateDrawingSurface(
      {w, h}, winrt::Windows::Graphics::DirectX::DirectXPixelFormat::B8G8R8A8UIntNormalized,
      winrt::Windows::Graphics::DirectX::DirectXAlphaMode::Premultiplied);
  surfaceStale_ = true;
}

void GlassWindow::Show(bool show, bool activate) {
  if (!hwnd_ || show == shown_) {
    if (show && activate && hwnd_) SetForegroundWindow(hwnd_);
    return;
  }
  shown_ = show;
  if (show) {
    const bool wasClosing = closing_;
    closing_ = false;
    KillTimer(hwnd_, kHideTimer);
    if (wasClosing || drawPending_) Draw();
    if (activate) before_ = GetForegroundWindow();
    AllowBackdrop();
    FadeIn(wasClosing);
    ShowWindow(hwnd_, activate ? SW_SHOW : SW_SHOWNOACTIVATE);
    if (activate) SetForegroundWindow(hwnd_);
    return;
  }
  // The window stays for the fade, so the focus has to go back by hand. If there is nothing to give it to,
  // hide the window right away: Windows then picks the next one.
  if (!AnimationsOn() || (active_ && GetForegroundWindow() == hwnd_ && !GiveBackFocus())) {
    HideNow();
    return;
  }
  closing_ = true;
  FadeOut();
  SetTimer(hwnd_, kHideTimer, kFadeOut + 20, nullptr);
}

bool GlassWindow::GiveBackFocus() {
  if (!before_ || before_ == hwnd_ || !IsWindowVisible(before_) || IsIconic(before_)) return false;
  // Not to the taskbar: with the focus it stays in front of the pills and takes their clicks.
  if (before_ == FindWindowW(L"Shell_TrayWnd", nullptr)) return false;
  return SetForegroundWindow(before_) != FALSE;
}

void GlassWindow::HideNow() {
  closing_ = false;
  KillTimer(hwnd_, kHideTimer);
  ShowWindow(hwnd_, SW_HIDE);
  root_.StopAnimation(L"Opacity");
  root_.Opacity(0.0f);  // so the next opening can't flash
  if (Popup()) Composition::Get().Trim();
}

void GlassWindow::FadeIn(bool fromCurrent) {
  if (!AnimationsOn()) {
    root_.StopAnimation(L"Opacity");
    root_.StopAnimation(L"Scale");
    root_.Opacity(1.0f);
    root_.Scale({1.0f, 1.0f, 1.0f});
    return;
  }
  const auto compositor = Composition::Get().Compositor();
  auto fade = compositor.CreateScalarKeyFrameAnimation();
  if (!fromCurrent) fade.InsertKeyFrame(0.0f, 0.0f);
  fade.InsertKeyFrame(1.0f, 1.0f, compositor.CreateLinearEasingFunction());
  fade.Duration(Ms(kFadeIn));
  root_.StartAnimation(L"Opacity", fade);
  if (!Popup()) return;
  const float origin = static_cast<float>(std::clamp<LONG>(originX_, bounds_.left, bounds_.right) - bounds_.right);
  root_.CenterPoint({origin, static_cast<float>(height_), 0.0f});
  auto grow = compositor.CreateVector3KeyFrameAnimation();
  if (!fromCurrent) grow.InsertKeyFrame(0.0f, {kOpenScale, kOpenScale, 1.0f});
  grow.InsertKeyFrame(1.0f, {1.0f, 1.0f, 1.0f}, compositor.CreateCubicBezierEasingFunction(kCurve1, kCurve2));
  grow.Duration(Ms(kGrow));
  root_.StartAnimation(L"Scale", grow);
}

void GlassWindow::FadeOut() {
  const auto compositor = Composition::Get().Compositor();
  auto fade = compositor.CreateScalarKeyFrameAnimation();
  fade.InsertKeyFrame(1.0f, 0.0f, compositor.CreateLinearEasingFunction());
  fade.Duration(Ms(kFadeOut));
  root_.StartAnimation(L"Opacity", fade);
  if (!Popup()) return;
  auto shrink = compositor.CreateVector3KeyFrameAnimation();
  shrink.InsertKeyFrame(1.0f, {kCloseScale, kCloseScale, 1.0f}, compositor.CreateLinearEasingFunction());
  shrink.Duration(Ms(kFadeOut));
  root_.StartAnimation(L"Scale", shrink);
}

void GlassWindow::Invalidate() {
  if (drawPending_) return;
  if (GetTickCount64() - drawnAt_ >= kFrame) {
    Draw();
    return;
  }
  drawPending_ = SetTimer(hwnd_, kDrawTimer, USER_TIMER_MINIMUM, nullptr) != 0;
}

void GlassWindow::SetHighlight(float amount) {
  if (amount == highlight_) return;
  highlight_ = amount;
  Invalidate();
}

float GlassWindow::CornerRadius(float, float heightDip) const {
  return Pill() ? heightDip / 2.0f : std::min(static_cast<float>(glass_.cornerRadius), heightDip / 2.0f);
}

D2D1_COLOR_F GlassWindow::TextPrimary(float alpha) const {
  return lightTheme_ ? D2D1::ColorF(0x191919, alpha) : D2D1::ColorF(0xEFEFEF, alpha);
}

D2D1_COLOR_F GlassWindow::TextSecondary() const {
  return lightTheme_ ? D2D1::ColorF(0x666666) : D2D1::ColorF(0x9C9C9C);
}

void GlassWindow::ReadTheme() {
  DWORD value = 0, size = sizeof(value);
  lightTheme_ = RegGetValueW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize",
                             L"SystemUsesLightTheme", RRF_RT_REG_DWORD, nullptr, &value, &size) == ERROR_SUCCESS &&
                value != 0;
}

void GlassWindow::Draw() {
  if (drawPending_) KillTimer(hwnd_, kDrawTimer);
  drawPending_ = false;
  if (!surface_ || width_ <= 0 || height_ <= 0) return;
  drawnAt_ = GetTickCount64();
  if (closing_ || shrinking_) return;  // drawn again when that is over
  auto interop = surface_.as<ABI::Windows::UI::Composition::ICompositionDrawingSurfaceInterop>();
  winrt::com_ptr<ID2D1DeviceContext> dc;
  POINT offset{};
  HRESULT hr = interop->BeginDraw(nullptr, __uuidof(ID2D1DeviceContext), dc.put_void(), &offset);
  if (FAILED(hr)) {
    if (Composition::Get().RecoverFromDrawError(hr)) return;  // the device-replaced handler redraws
    Log(L"BeginDraw failed (0x%08X).", static_cast<unsigned>(hr));
    return;
  }
  const float ox = static_cast<float>(offset.x), oy = static_cast<float>(offset.y);
  dc->SetDpi(96.0f, 96.0f);
  dc->SetTransform(D2D1::Matrix3x2F::Identity());
  dc->PushAxisAlignedClip(D2D1::RectF(ox, oy, ox + width_, oy + height_), D2D1_ANTIALIAS_MODE_ALIASED);
  dc->Clear(D2D1::ColorF(0, 0.0f));
  dc->PopAxisAlignedClip();
  dc->SetTransform(D2D1::Matrix3x2F::Scale(scale_, scale_) * D2D1::Matrix3x2F::Translation(ox, oy));

  const float w = width_ / scale_, h = height_ / scale_;
  const float radius = std::min(CornerRadius(w, h), std::min(w, h) / 2.0f);
  const D2D1_ROUNDED_RECT shape{D2D1::RectF(0, 0, w, h), radius, radius};
  // The rim is one DIP in whole pixels. The tint stops at it, as on the taskbar pills (a XAML Border
  // doesn't paint its background under its border), so the edge is the bare blur plus the rim light.
  const float edgeWidth = std::max(1.0f, std::round(scale_)) / scale_, middle = edgeWidth / 2;
  const float innerRadius = std::max(0.0f, radius - edgeWidth);
  const D2D1_ROUNDED_RECT inner{D2D1::RectF(edgeWidth, edgeWidth, w - edgeWidth, h - edgeWidth), innerRadius, innerRadius};

  winrt::com_ptr<ID2D1SolidColorBrush> brush;
  if (!blurAvailable_ && glass_.blur != GlassSettings::Blur::None) {
    dc->CreateSolidColorBrush(D2D1::ColorF(lightTheme_ ? kPlainLight : kPlainDark), brush.put());
    dc->FillRoundedRectangle(shape, brush.get());
    brush->SetColor(FromArgb(glass_.tint));
  } else {
    dc->CreateSolidColorBrush(FromArgb(glass_.tint), brush.put());
  }
  dc->FillRoundedRectangle(inner, brush.get());
  if (highlight_ > 0) {
    brush->SetColor(lightTheme_ ? D2D1::ColorF(0xFFFFFF, 0.25f * highlight_) : D2D1::ColorF(0xFFFFFF, 0.08f * highlight_));
    dc->FillRoundedRectangle(inner, brush.get());
  }

  // Rim light: a thin edge that is brightest at the top, like the taskbar pills.
  const float rim = glass_.rimLight / 100.0f;
  if (rim > 0) {
    const UINT32 rgb = glass_.rimColor & 0xFFFFFF;
    const D2D1_GRADIENT_STOP stops[] = {{0.0f, D2D1::ColorF(rgb, rim)},
                                        {0.45f, D2D1::ColorF(rgb, rim * 0.25f)},
                                        {1.0f, D2D1::ColorF(rgb, rim * 0.12f)}};
    winrt::com_ptr<ID2D1GradientStopCollection> collection;
    dc->CreateGradientStopCollection(stops, 3, collection.put());
    winrt::com_ptr<ID2D1LinearGradientBrush> gradient;
    dc->CreateLinearGradientBrush(D2D1::LinearGradientBrushProperties({0, 0}, {0, h}), collection.get(),
                                  gradient.put());
    const D2D1_ROUNDED_RECT edge{D2D1::RectF(middle, middle, w - middle, h - middle), std::max(0.0f, radius - middle),
                                 std::max(0.0f, radius - middle)};
    dc->DrawRoundedRectangle(edge, gradient.get(), edgeWidth);
  }
  // Outline, the same as on the taskbar pills: inside the shape, outlineWidth DIPs wide.
  if (glass_.outlineWidth > 0) {
    const float stroke = static_cast<float>(glass_.outlineWidth);
    const float half = stroke / 2;
    brush->SetColor(FromArgb(glass_.outlineColor));
    const D2D1_ROUNDED_RECT edge{D2D1::RectF(half, half, w - half, h - half), std::max(0.0f, radius - half),
                                 std::max(0.0f, radius - half)};
    dc->DrawRoundedRectangle(edge, brush.get(), stroke);
  }

  try {
    DrawContent(dc.get(), w, h);
  } catch (...) {
    // EndDraw has to come all the same: without it no window could draw again.
    Log(L"Drawing a glass window failed (0x%08X).", static_cast<unsigned>(winrt::to_hresult()));
  }
  hr = interop->EndDraw();
  if (FAILED(hr)) {
    Composition::Get().RecoverFromDrawError(hr);
  } else if (surfaceStale_) {
    surfaceStale_ = false;
    surfaceBrush_.Surface(surface_);
  }
}

LRESULT CALLBACK GlassWindow::StaticWndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
  auto* self = reinterpret_cast<GlassWindow*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
  if (!self) return DefWindowProcW(hwnd, msg, wp, lp);
  try {
    return self->HandleMessage(msg, wp, lp);
  } catch (...) {
    Log(L"Error 0x%08X in a glass window (message %u).", static_cast<unsigned>(winrt::to_hresult()), msg);
    return DefWindowProcW(hwnd, msg, wp, lp);
  }
}

LRESULT GlassWindow::HandleMessage(UINT msg, WPARAM wp, LPARAM lp) {
  if (closing_) {
    if ((msg >= WM_MOUSEFIRST && msg <= WM_MOUSELAST) || (msg >= WM_KEYFIRST && msg <= WM_KEYLAST)) return 0;
    if (msg == WM_MOUSEACTIVATE) return MA_NOACTIVATEANDEAT;
  }
  switch (msg) {
    case WM_TIMER:
      if (wp == kHideTimer) HideNow();
      else if (wp == kResizeTimer) FinishResize();
      else if (wp == kSlideTimer) SlideStep();
      else if (wp == kDrawTimer) Draw();
      else if (wp == kBlurTimer) {
        KillTimer(hwnd_, kBlurTimer);
        BuildBackdrop();
      }
      else break;
      return 0;
    case WM_ACTIVATE:
      active_ = LOWORD(wp) != WA_INACTIVE;
      break;
    case WM_DISPLAYCHANGE:
      FinishResize();
      moved_ = true;
      break;
    case WM_DPICHANGED:
      FinishResize();
      moved_ = true;
      scale_ = static_cast<float>(HIWORD(wp)) / 96.0f;
      UpdateVisualSizes();
      Draw();
      break;  // the subclass repositions
    case WM_SETTINGCHANGE:
      if (lp && wcscmp(reinterpret_cast<const wchar_t*>(lp), L"ImmersiveColorSet") == 0) {
        ReadTheme();
        BuildBackdrop();  // transparency effects may have been switched
        Draw();
      }
      break;
    case WM_POWERBROADCAST:
      if (wp == PBT_POWERSETTINGCHANGE) {
        const auto* setting = reinterpret_cast<const POWERBROADCAST_SETTING*>(lp);
        if (setting && setting->PowerSetting == kEnergySaverStatus && setting->DataLength >= sizeof(DWORD)) {
          memcpy(&g_energySaver, setting->Data, sizeof(DWORD));
          g_energySaverKnown = true;
        }
        // The plain colour at once, the blur a moment after DWM has it again.
        if (backdrop_ && !blurAvailable_ && BackdropAvailable()) SetTimer(hwnd_, kBlurTimer, kBlurDelay, nullptr);
        else BuildBackdrop();
        return TRUE;
      }
      break;
    case WM_ERASEBKGND:
      return 1;
    case WM_MOUSEACTIVATE:
      if (GetWindowLongPtrW(hwnd_, GWL_EXSTYLE) & WS_EX_NOACTIVATE) return MA_NOACTIVATE;
      break;
  }
  return OnMessage(msg, wp, lp);
}

LRESULT GlassWindow::OnMessage(UINT msg, WPARAM wp, LPARAM lp) { return DefWindowProcW(hwnd_, msg, wp, lp); }

}  // namespace vitrail::ui
