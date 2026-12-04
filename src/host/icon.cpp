#include "icon.h"

#include <algorithm>
#include <cmath>
#include <cstdint>

namespace vitrail {
namespace {

struct Rgb {
  float r, g, b;
};

Rgb Mix(Rgb a, Rgb b, float t) {
  return {a.r + (b.r - a.r) * t, a.g + (b.g - a.g) * t, a.b + (b.b - a.b) * t};
}

float Clamp01(float v) { return std::clamp(v, 0.0f, 1.0f); }

// Signed distance from point (px, py) to a rounded square centred at c with half size h and radius r.
float RoundedBoxDistance(float px, float py, float c, float h, float r) {
  const float qx = std::fabs(px - c) - (h - r);
  const float qy = std::fabs(py - c) - (h - r);
  const float ox = std::max(qx, 0.0f);
  const float oy = std::max(qy, 0.0f);
  return std::sqrt(ox * ox + oy * oy) + std::min(std::max(qx, qy), 0.0f) - r;
}

}  // namespace

HICON CreateAppIcon(int size) {
  size = std::max(size, 16);

  BITMAPV5HEADER header{};
  header.bV5Size = sizeof(header);
  header.bV5Width = size;
  header.bV5Height = -size;  // top-down
  header.bV5Planes = 1;
  header.bV5BitCount = 32;
  header.bV5Compression = BI_BITFIELDS;
  header.bV5RedMask = 0x00FF0000;
  header.bV5GreenMask = 0x0000FF00;
  header.bV5BlueMask = 0x000000FF;
  header.bV5AlphaMask = 0xFF000000;

  void* bits = nullptr;
  HDC screen = GetDC(nullptr);
  HBITMAP color = CreateDIBSection(screen, reinterpret_cast<BITMAPINFO*>(&header), DIB_RGB_COLORS, &bits,
                                   nullptr, 0);
  ReleaseDC(nullptr, screen);
  if (!color || !bits) return nullptr;
  HBITMAP mask = CreateBitmap(size, size, 1, 1, nullptr);

  const float s = static_cast<float>(size);
  const float centre = s / 2.0f;
  const float half = s * 0.46f;
  const float radius = s * 0.24f;
  const float leadHalfWidth = std::max(0.6f, s * 0.035f);
  const float leadX = s * 0.53f;
  const float leadY = s * 0.45f;

  // Four panes: teal, blue, violet, amber.
  const Rgb panes[4] = {{0.18f, 0.77f, 0.71f}, {0.30f, 0.61f, 1.00f}, {0.61f, 0.42f, 1.00f}, {1.00f, 0.71f, 0.28f}};
  const Rgb lead = {0.10f, 0.12f, 0.17f};
  const Rgb white = {1.0f, 1.0f, 1.0f};

  auto* out = static_cast<uint32_t*>(bits);
  for (int y = 0; y < size; ++y) {
    for (int x = 0; x < size; ++x) {
      const float px = x + 0.5f;
      const float py = y + 0.5f;
      const float d = RoundedBoxDistance(px, py, centre, half, radius);
      const float coverage = Clamp01(0.5f - d);
      if (coverage <= 0.0f) {
        out[y * size + x] = 0;
        continue;
      }
      const int pane = (px < leadX ? 0 : 1) + (py < leadY ? 0 : 2);
      Rgb c = panes[pane];
      // Glass highlight: brighter toward the top-left.
      c = Mix(c, white, 0.28f * Clamp01(1.0f - (px + py) / (1.4f * s)));
      // Lead lines between panes.
      const float leadCoverage = std::max(Clamp01(leadHalfWidth + 0.5f - std::fabs(px - leadX)),
                                          Clamp01(leadHalfWidth + 0.5f - std::fabs(py - leadY)));
      c = Mix(c, lead, leadCoverage);
      // Rim light along the inside of the edge.
      c = Mix(c, white, 0.45f * Clamp01(1.0f - std::fabs(d + 1.0f) / 1.2f));

      const float a = coverage;
      const auto ch = [a](float v) { return static_cast<uint32_t>(std::lround(Clamp01(v) * a * 255.0f)); };
      out[y * size + x] = (static_cast<uint32_t>(std::lround(a * 255.0f)) << 24) | (ch(c.r) << 16) |
                          (ch(c.g) << 8) | ch(c.b);
    }
  }

  ICONINFO info{};
  info.fIcon = TRUE;
  info.hbmMask = mask;
  info.hbmColor = color;
  HICON icon = CreateIconIndirect(&info);
  DeleteObject(color);
  if (mask) DeleteObject(mask);
  return icon;
}

}  // namespace vitrail
