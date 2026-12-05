#pragma once

#include <wincodec.h>

#include <algorithm>

#include "../ui/winrt_host.h"

namespace vitrail::media {

// Draws `image` filling `box` (cropped to its center, like a cover), with rounded corners.
inline void DrawImageFill(ID2D1DeviceContext* dc, IWICBitmapSource* image, const D2D1_RECT_F& box, float radius,
                          float opacity = 1.0f) {
  if (!image) return;
  winrt::com_ptr<ID2D1Bitmap> bitmap;
  if (FAILED(dc->CreateBitmapFromWicBitmap(image, nullptr, bitmap.put()))) return;
  const auto size = bitmap->GetSize();  // DIPs at 96 dpi = pixels
  if (size.width <= 0 || size.height <= 0) return;
  const float w = box.right - box.left, h = box.bottom - box.top;
  const float k = std::max(w / size.width, h / size.height);
  const float dx = box.left + (w - size.width * k) / 2, dy = box.top + (h - size.height * k) / 2;
  winrt::com_ptr<ID2D1BitmapBrush> brush;
  const auto props = D2D1::BitmapBrushProperties(D2D1_EXTEND_MODE_CLAMP, D2D1_EXTEND_MODE_CLAMP,
                                                 D2D1_BITMAP_INTERPOLATION_MODE_LINEAR);
  if (FAILED(dc->CreateBitmapBrush(bitmap.get(), props, D2D1::BrushProperties(opacity), brush.put()))) return;
  brush->SetTransform(D2D1::Matrix3x2F::Scale(k, k) * D2D1::Matrix3x2F::Translation(dx, dy));
  dc->FillRoundedRectangle({box, radius, radius}, brush.get());
}

inline D2D1_COLOR_F WithAlpha(D2D1_COLOR_F c, float a) {
  c.a = a;
  return c;
}

inline bool Inside(const D2D1_RECT_F& r, float x, float y) {
  return x >= r.left && x < r.right && y >= r.top && y < r.bottom;
}

// Glyphs of Segoe Fluent Icons.
inline constexpr wchar_t kGlyphPrevious[] = L"";
inline constexpr wchar_t kGlyphNext[] = L"";
inline constexpr wchar_t kGlyphPlay[] = L"";
inline constexpr wchar_t kGlyphPause[] = L"";
inline constexpr wchar_t kGlyphMusic[] = L"";
inline constexpr wchar_t kGlyphVolume[] = L"";
inline constexpr wchar_t kGlyphMute[] = L"";

}  // namespace vitrail::media
