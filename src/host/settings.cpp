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

namespace {

constexpr int kMaxRestarts = 2;
constexpr ULONGLONG kRestartWindowSeconds = 300;

ULONGLONG NowSeconds() {
  FILETIME ft;
  GetSystemTimeAsFileTime(&ft);
  return ((static_cast<ULONGLONG>(ft.dwHighDateTime) << 32) | ft.dwLowDateTime) / 10000000ULL;
}

}  // namespace

bool RecordExplorerRestart() {
  wchar_t buf[512] = {};
  GetPrivateProfileStringW(L"CrashGuard", L"Restarts", L"", buf, 512, IniPath().c_str());
  const ULONGLONG now = NowSeconds();
  std::wstring kept;
  int count = 1;  // this restart
  for (wchar_t* context = nullptr, *tok = wcstok_s(buf, L",", &context); tok; tok = wcstok_s(nullptr, L",", &context)) {
    const ULONGLONG t = _wcstoui64(tok, nullptr, 10);
    if (t != 0 && t <= now && now - t < kRestartWindowSeconds) {
      kept += std::to_wstring(t) + L",";
      ++count;
    }
  }
  kept += std::to_wstring(now);
  WritePrivateProfileStringW(L"CrashGuard", L"Restarts", kept.c_str(), IniPath().c_str());
  return count >= kMaxRestarts;
}

void ResetExplorerRestarts() {
  WritePrivateProfileStringW(L"CrashGuard", L"Restarts", L"", IniPath().c_str());
}

void Settings::Save() const {
  WriteUInt(L"General", L"SafeMode", safeMode ? 1 : 0);
  WriteUInt(L"KillSwitch", L"Modifiers", killModifiers);
  WriteUInt(L"KillSwitch", L"VirtualKey", killKey);
}

}  // namespace vitrail
