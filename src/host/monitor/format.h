#pragma once

#include <cmath>
#include <cstdio>
#include <string>

namespace vitrail::monitor {

// "12%". Negative values mean "not available".
inline std::wstring FormatPercent(float value) {
  if (value < 0) return L"–";
  wchar_t buf[16];
  swprintf_s(buf, L"%.0f%%", std::round(value));
  return buf;
}

// Bytes with binary units: "340 KB", "1.2 MB", "15.4 GB". Fixed width-ish so pills don't jump.
inline std::wstring FormatBytes(double bytes) {
  const wchar_t* units[] = {L"KB", L"MB", L"GB", L"TB"};
  double v = bytes / 1024.0;
  int u = 0;
  while (v >= 1000.0 && u < 3) {
    v /= 1024.0;
    ++u;
  }
  wchar_t buf[24];
  // One decimal for small MB values and for GB and up (memory sizes like "10.3 GB").
  if (u > 0 && (v < 10.0 || (u >= 2 && v < 100.0))) swprintf_s(buf, L"%.1f %s", v, units[u]);
  else swprintf_s(buf, L"%.0f %s", v, units[u]);
  return buf;
}

inline std::wstring FormatRate(double bytesPerSecond) { return FormatBytes(bytesPerSecond) + L"/s"; }

// "340K", "1.2M": for where FormatRate doesn't fit.
inline std::wstring FormatRateShort(double bytesPerSecond) {
  std::wstring text = FormatBytes(bytesPerSecond);  // "1.2 MB"
  const size_t space = text.find(L' ');
  return text.substr(0, space) + text[space + 1];
}

}  // namespace vitrail::monitor
