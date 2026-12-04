#include "settings.h"

#include "paths.h"

namespace vitrail {
namespace {

constexpr UINT kAllowedModifiers = MOD_CONTROL | MOD_ALT | MOD_SHIFT | MOD_WIN;

const std::wstring& IniPath() {
  static const std::wstring path = DataFile(L"settings.ini");
  return path;
}

UINT ReadUInt(const wchar_t* section, const wchar_t* key, UINT fallback) {
  return GetPrivateProfileIntW(section, key, static_cast<INT>(fallback), IniPath().c_str());
}

void WriteUInt(const wchar_t* section, const wchar_t* key, UINT value) {
  WritePrivateProfileStringW(section, key, std::to_wstring(value).c_str(), IniPath().c_str());
}

}  // namespace

Settings Settings::Load() {
  Settings s;
  s.safeMode = ReadUInt(L"General", L"SafeMode", 0) != 0;

  const UINT mods = ReadUInt(L"KillSwitch", L"Modifiers", s.killModifiers) & kAllowedModifiers;
  const UINT key = ReadUInt(L"KillSwitch", L"VirtualKey", s.killKey);
  // A hotkey needs at least one modifier and a real key, or it would steal normal typing.
  if (mods != 0 && key > 0 && key < 0xFF) {
    s.killModifiers = mods;
    s.killKey = key;
  }
  return s;
}

void Settings::Save() const {
  WriteUInt(L"General", L"SafeMode", safeMode ? 1 : 0);
  WriteUInt(L"KillSwitch", L"Modifiers", killModifiers);
  WriteUInt(L"KillSwitch", L"VirtualKey", killKey);
}

}  // namespace vitrail
