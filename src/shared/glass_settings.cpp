#include "glass_settings.h"

#include <algorithm>
#include <cwchar>

#include "paths.h"

namespace vitrail {
namespace {

int ReadInt(const wchar_t* key, int fallback, int lo, int hi) {
  const int v = static_cast<int>(
      GetPrivateProfileIntW(L"Glass", key, fallback, DataFile(L"settings.ini").c_str()));
  return std::clamp(v, lo, hi);
}

std::wstring ReadString(const wchar_t* key, const wchar_t* fallback) {
  wchar_t buf[64] = {};
  GetPrivateProfileStringW(L"Glass", key, fallback, buf, 64, DataFile(L"settings.ini").c_str());
  return buf;
}

// Accepts #AARRGGBB or #RRGGBB.
bool ParseColor(const std::wstring& text, UINT32& out) {
  if (text.size() != 7 && text.size() != 9) return false;
  if (text[0] != L'#') return false;
  wchar_t* end = nullptr;
  const unsigned long v = wcstoul(text.c_str() + 1, &end, 16);
  if (!end || *end != L'\0') return false;
  out = text.size() == 7 ? (0xFF000000u | static_cast<UINT32>(v)) : static_cast<UINT32>(v);
  return true;
}

constexpr char kDefaults[] =
    "; Vitrail settings. Changes are applied as soon as the file is saved.\r\n"
    "\r\n"
    "[Glass]\r\n"
    "; Blur behind the pills and panels: acrylic (Windows' own blur), gaussian (Windows' blur plus extra\r\n"
    "; blur, see BlurAmount) or none. Windows' blur is the weakest available: no setting goes below it.\r\n"
    "Blur=acrylic\r\n"
    "; Extra Gaussian blur on top of Windows' blur, 1-60 (only used when Blur=gaussian). The difference\r\n"
    "; is subtle, since what Windows hands over is already blurred.\r\n"
    "BlurAmount=12\r\n"
    "; Tint laid over the blur, #AARRGGBB (AA = opacity)\r\n"
    "Tint=#33101018\r\n"
    "; Brightness of the light edge along the top of each pill, 0-100\r\n"
    "RimLight=30\r\n"
    "; Corner radius in pixels, or -1 for fully rounded pills\r\n"
    "CornerRadius=-1\r\n"
    "; Gap above and below the pills, in pixels (the \"floating\" look)\r\n"
    "Inset=4\r\n"
    "; Space between the buttons and the pill edge, in pixels\r\n"
    "Padding=4\r\n"
    "; Buttons further apart than this many pixels get separate pills\r\n"
    "GroupGap=24\r\n"
    "\r\n";

}  // namespace

GlassSettings GlassSettings::Load() {
  GlassSettings s;
  const std::wstring blur = ReadString(L"Blur", L"acrylic");
  if (_wcsicmp(blur.c_str(), L"none") == 0) s.blur = Blur::None;
  else if (_wcsicmp(blur.c_str(), L"gaussian") == 0) s.blur = Blur::Gaussian;
  else s.blur = Blur::Acrylic;
  s.blurAmount = ReadInt(L"BlurAmount", s.blurAmount, 1, 60);
  ParseColor(ReadString(L"Tint", L"#33101018"), s.tint);
  s.rimLight = ReadInt(L"RimLight", s.rimLight, 0, 100);
  s.cornerRadius = ReadInt(L"CornerRadius", s.cornerRadius, -1, 64);
  s.inset = ReadInt(L"Inset", s.inset, 0, 16);
  s.padding = ReadInt(L"Padding", s.padding, 0, 24);
  s.groupGap = ReadInt(L"GroupGap", s.groupGap, 0, 400);
  return s;
}

void GlassSettings::WriteDefaultsIfMissing() {
  const std::wstring path = DataFile(L"settings.ini");
  HANDLE file = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr);
  if (file == INVALID_HANDLE_VALUE) return;  // already exists
  DWORD written = 0;
  WriteFile(file, kDefaults, sizeof(kDefaults) - 1, &written, nullptr);
  CloseHandle(file);
}

}  // namespace vitrail
