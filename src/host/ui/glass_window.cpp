#include "glass_window.h"

#include <dwmapi.h>

#include <algorithm>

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

// DWM only hands a window its blurred backdrop while transparency effects are on and battery saver is
// off; otherwise the backdrop brush draws black. The taskbar's own glass shows no blur then, so the
// pills drop theirs too and keep only the tint.
bool BackdropAvailable() {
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
                  : L"Glass windows: battery saver or transparency effects are off, so no blur (tint only).");
  }
  logged = available;
}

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

  const BOOL on = TRUE;
  DwmSetWindowAttribute(hwnd_, kDwmUseHostBackdropBrush, &on, sizeof(on));
  powerNotify_[0] = RegisterPowerSettingNotification(hwnd_, &kPowerSavingStatus, DEVICE_NOTIFY_WINDOW_HANDLE);
  powerNotify_[1] = RegisterPowerSettingNotification(hwnd_, &kEnergySaverStatus, DEVICE_NOTIFY_WINDOW_HANDLE);

  auto& comp = Composition::Get();
  const auto compositor = comp.Compositor();
  auto desktop = compositor.as<ABI::Windows::UI::Composition::Desktop::ICompositorDesktopInterop>();
  winrt::check_hresult(desktop->CreateDesktopWindowTarget(
      hwnd_, TRUE,
      reinterpret_cast<ABI::Windows::UI::Composition::Desktop::IDesktopWindowTarget**>(winrt::put_abi(target_))));

  root_ = compositor.CreateContainerVisual();
  root_.RelativeSizeAdjustment({1.0f, 1.0f});
  clipGeometry_ = compositor.CreateRoundedRectangleGeometry();
  root_.Clip(compositor.CreateGeometricClip(clipGeometry_));
  backdrop_ = compositor.CreateSpriteVisual();
  backdrop_.RelativeSizeAdjustment({1.0f, 1.0f});
  content_ = compositor.CreateSpriteVisual();
  content_.RelativeSizeAdjustment({1.0f, 1.0f});
  surface_ = comp.GraphicsDevice().CreateDrawingSurface(
      {1, 1}, winrt::Windows::Graphics::DirectX::DirectXPixelFormat::B8G8R8A8UIntNormalized,
      winrt::Windows::Graphics::DirectX::DirectXAlphaMode::Premultiplied);
  content_.Brush(compositor.CreateSurfaceBrush(surface_));
  root_.Children().InsertAtTop(backdrop_);
  root_.Children().InsertAtTop(content_);
  target_.Root(root_);
  deviceToken_ = comp.OnDeviceReplaced([this] { Draw(); });

  BuildBackdrop();
  return true;
}

void GlassWindow::SetGlass(const GlassSettings& glass) {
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
    if (SolidWithoutBlur()) Draw();
  }
  if (!available) {
    backdrop_.Brush(nullptr);
    return;
  }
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

void GlassWindow::SetBounds(int x, int y, int width, int height) {
  if (!hwnd_) return;
  const bool resized = width != width_ || height != height_;
  width_ = width;
  height_ = height;
  SetWindowPos(hwnd_, nullptr, x, y, width, height, SWP_NOZORDER | SWP_NOACTIVATE | SWP_NOOWNERZORDER);
  if (resized) {
    UpdateVisualSizes();
    Draw();
  }
}

void GlassWindow::UpdateVisualSizes() {
  if (!clipGeometry_ || width_ <= 0 || height_ <= 0) return;
  const float w = static_cast<float>(width_), h = static_cast<float>(height_);
  const float radius = std::min(CornerRadius(w / scale_, h / scale_) * scale_, std::min(w, h) / 2.0f);
  clipGeometry_.Size({w, h});
  clipGeometry_.CornerRadius({radius, radius});
  surface_.as<ABI::Windows::UI::Composition::ICompositionDrawingSurfaceInterop>()->Resize({width_, height_});
}

void GlassWindow::Show(bool show, bool activate) {
  if (!hwnd_ || show == shown_) {
    if (show && activate && hwnd_) SetForegroundWindow(hwnd_);
    return;
  }
  shown_ = show;
  if (show) {
    ShowWindow(hwnd_, activate ? SW_SHOW : SW_SHOWNOACTIVATE);
    if (activate) SetForegroundWindow(hwnd_);
  } else {
    ShowWindow(hwnd_, SW_HIDE);
  }
}

void GlassWindow::Invalidate() { Draw(); }

void GlassWindow::SetHighlight(float amount) {
  if (amount == highlight_) return;
  highlight_ = amount;
  Draw();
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
  if (!surface_ || width_ <= 0 || height_ <= 0) return;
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

  winrt::com_ptr<ID2D1SolidColorBrush> brush;
  if (!blurAvailable_ && SolidWithoutBlur()) {
    dc->CreateSolidColorBrush(lightTheme_ ? D2D1::ColorF(0xF3F3F3) : D2D1::ColorF(0x202020), brush.put());
    dc->FillRoundedRectangle(shape, brush.get());
    brush->SetColor(FromArgb(glass_.tint));
  } else {
    dc->CreateSolidColorBrush(FromArgb(glass_.tint), brush.put());
  }
  dc->FillRoundedRectangle(shape, brush.get());
  if (highlight_ > 0) {
    brush->SetColor(lightTheme_ ? D2D1::ColorF(0xFFFFFF, 0.25f * highlight_) : D2D1::ColorF(0xFFFFFF, 0.08f * highlight_));
    dc->FillRoundedRectangle(shape, brush.get());
  }

  // Rim light: a 1 px edge that is brightest at the top, like the taskbar pills.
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
    const D2D1_ROUNDED_RECT edge{D2D1::RectF(0.5f, 0.5f, w - 0.5f, h - 0.5f), radius - 0.5f, radius - 0.5f};
    dc->DrawRoundedRectangle(edge, gradient.get(), 1.0f / scale_);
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

  DrawContent(dc.get(), w, h);
  hr = interop->EndDraw();
  if (FAILED(hr)) Composition::Get().RecoverFromDrawError(hr);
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
  switch (msg) {
    case WM_DPICHANGED:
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
        BuildBackdrop();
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
